#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include "gs/gpu/gpu_window_presenter.h"
#include "gs/gpu/present_panel.h"
#include "gs/gpu/present_sides.h"
#include "gs/gpu/present_fsr.h"
#include "gs/gpu/present_scale.h"
#include "thread_id.hpp"
#include "wsi.hpp"
#ifdef _WIN32
#include <vulkan/vulkan_win32.h>
#else
// Linux: the viewer's window is an SDL3 window (host/linux/viewer_window.h), whose surface SDL makes.
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <immintrin.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
// Granite's WSI asks its platform for the surface and its size; here that is the viewer's window.
#ifdef _WIN32
using NativeWindow=HWND;
#else
using NativeWindow=SDL_Window*;
#endif
class WindowPlatform final : public Vulkan::WSIPlatform {
public:
    explicit WindowPlatform(NativeWindow window):window_(window) {}
#ifdef _WIN32
    VkSurfaceKHR create_surface(VkInstance instance,VkPhysicalDevice) override {
        const auto create=reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(vkGetInstanceProcAddr(instance,"vkCreateWin32SurfaceKHR"));
        if(!create)return VK_NULL_HANDLE;
        VkWin32SurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        info.hinstance=GetModuleHandleA(nullptr);info.hwnd=window_;
        VkSurfaceKHR surface=VK_NULL_HANDLE;
        return create(instance,&info,nullptr,&surface)==VK_SUCCESS?surface:VK_NULL_HANDLE;
    }
    std::vector<const char*> get_instance_extensions() override {return {"VK_KHR_surface","VK_KHR_win32_surface"};}
#else
    VkSurfaceKHR create_surface(VkInstance instance,VkPhysicalDevice) override {
        VkSurfaceKHR surface=VK_NULL_HANDLE;
        return SDL_Vulkan_CreateSurface(window_,instance,nullptr,&surface)?surface:VK_NULL_HANDLE;
    }
    std::vector<const char*> get_instance_extensions() override {
        Uint32 count=0;
        const char* const* names=SDL_Vulkan_GetInstanceExtensions(&count);
        return names?std::vector<const char*>(names,names+count):std::vector<const char*>{};
    }
#endif
    uint32_t get_surface_width() override {return width_;}
    uint32_t get_surface_height() override {return height_;}
    bool alive(Vulkan::WSI&) override {return true;}
    void poll_input() override {}
    void poll_input_async(Granite::InputTrackerHandler*) override {}
    uintptr_t get_native_window() override {return reinterpret_cast<uintptr_t>(window_);}
    // The client area's size; a change makes the WSI build the swapchain again at the next frame.
    void size(unsigned width,unsigned height) {
        if(width==width_ && height==height_)return;
        width_=width;height_=height;resize=true;
    }
private:
    NativeWindow window_;unsigned width_=1,height_=1;
};

VkOffset3D corner(int x,int y) {return {x,y,0};}
VkOffset3D extent(int width,int height) {return {width,height,1};}

// BT2_SHARP_SCALING=0: the bilinear stretch as before (for comparing pictures).
bool sharpScaling() {static const bool on=!(std::getenv("BT2_SHARP_SCALING") && std::string_view(std::getenv("BT2_SHARP_SCALING"))=="0");return on;}

}

struct GpuWindowPresenter::State {
    NativeWindow window=nullptr;
    std::unique_ptr<WindowPlatform> platform;
    std::unique_ptr<Vulkan::WSI> wsi;
    Vulkan::ImageHandle enlarged; // The picture at whole multiples of its size, kept while the size stays.
    Vulkan::ImageHandle scaled; // scaleSharp's picture, kept while the size stays.
    FsrImages fsr; // scaleFsr's, kept while the sizes stay.
    // The in-game menu over the picture: the window's picture composed first (kept while its size stays), and the menu's
    // picture uploaded (kept while it is the same).
    Vulkan::ImageHandle composed,panel;const DisplayFrame* panel_of=nullptr;std::shared_ptr<const DisplayFrame> panel_kept;
    Vulkan::ImageHandle side_small,side_tiny; // fillSides.
    ~State() {enlarged.reset();scaled.reset();fsr={};wsi.reset();} // The swapchain goes before its platform.
};

GpuWindowPresenter::GpuWindowPresenter(Vulkan::ContextHandle context,Vulkan::DeviceHandle device,std::function<Vulkan::ImageHandle()> renderer_picture,
                                       std::function<void(const std::function<void()>&)> around_frame,std::function<void()> before_change)
    :state_(std::make_unique<State>()),context_(std::move(context)),device_(std::move(device)),
     renderer_picture_(std::move(renderer_picture)),around_frame_(std::move(around_frame)),before_change_(std::move(before_change)),thread_([this]{run();}) {}

GpuWindowPresenter::~GpuWindowPresenter() {
    {std::lock_guard guard(lock_);stop_=true;}
    changed_.notify_all();
    thread_.join();
    if(device_)device_->wait_idle();
    state_.reset();
}

void GpuWindowPresenter::show(void* window,const DisplayFrame* frame,Rect at,unsigned client_width,unsigned client_height,bool smooth,
                              const DisplayFrame& status,Rect status_at) {
    Request request;
    request.window=window;request.at=at;request.client_width=client_width;request.client_height=client_height;request.smooth=smooth;
    request.status=status;request.status_at=status_at;
    if(frame)request.frame=*frame;else request.picture=renderer_picture_();
    {
        std::lock_guard guard(lock_);
        if(failure_) {auto failure=failure_;failure_=nullptr;std::rethrow_exception(failure);}
        layout_.emplace();layout_->window=window;layout_->at=at;layout_->client_width=client_width;layout_->client_height=client_height;layout_->smooth=smooth;
        layout_->status=status;layout_->status_at=status_at; // The status line (frame rate, fast forward) on every picture.
        layout_->panel=panel_;request.panel=panel_;
        request.main=true;request.tag=next_tag_;next_tag_=0;
        if(next_at_) {request.present_at=*next_at_;next_at_.reset();}
        request.due=std::max(std::chrono::steady_clock::now(),request.present_at);request.free_run=free_run_;
        request.queued_us=std::chrono::duration_cast<std::chrono::microseconds>(request.due.time_since_epoch()).count();
        if(pending_.size()==2) {if(!pending_.back().main)++replaced_in_between_;pending_.back()=std::move(request);}else pending_.push_back(std::move(request));
    }
    changed_.notify_all();
}

bool GpuWindowPresenter::showPicture(Vulkan::ImageHandle picture,std::chrono::steady_clock::duration after,std::chrono::steady_clock::duration late,std::uint64_t tag) {
    {
        std::lock_guard guard(lock_);
        if(!layout_ || failure_)return false;
        Request request=*layout_;
        request.picture=std::move(picture);request.after_last=after;request.late=late;request.main=false;request.tag=tag;
        request.due=std::chrono::steady_clock::now();
        request.queued_us=std::chrono::duration_cast<std::chrono::microseconds>(request.due.time_since_epoch()).count();
        // Up to seven in-between pictures of a frame may wait for their times (240 a second).
        if(pending_.size()==8) {if(!pending_.back().main)++replaced_in_between_;pending_.back()=std::move(request);}else pending_.push_back(std::move(request));
    }
    changed_.notify_all();
    return true;
}

bool GpuWindowPresenter::showPictureAt(Vulkan::ImageHandle picture,std::chrono::steady_clock::time_point at,std::chrono::steady_clock::duration late,bool main,std::uint64_t tag) {
    {
        std::lock_guard guard(lock_);
        if(!layout_ || failure_)return false;
        Request request=*layout_;
        request.picture=std::move(picture);request.at_time=at;request.late=main?std::chrono::steady_clock::duration::max():late;request.main=main;request.tag=tag;
        request.due=std::chrono::steady_clock::now();
        request.queued_us=std::chrono::duration_cast<std::chrono::microseconds>(request.due.time_since_epoch()).count();
        if(pending_.size()==8) {if(!pending_.back().main)++replaced_in_between_;pending_.back()=std::move(request);}else pending_.push_back(std::move(request));
    }
    changed_.notify_all();
    return true;
}

void GpuWindowPresenter::setLayout(void* window,Rect at,unsigned client_width,unsigned client_height,bool smooth,const DisplayFrame& status,Rect status_at) {
    std::lock_guard guard(lock_);
    layout_.emplace();layout_->window=window;layout_->at=at;layout_->client_width=client_width;layout_->client_height=client_height;layout_->smooth=smooth;
    layout_->status=status;layout_->status_at=status_at;layout_->panel=panel_;
}

bool GpuWindowPresenter::showAgain(const DisplayFrame& status) {
    {
        std::lock_guard guard(lock_);
        if(!last_shown_ || failure_ || !pending_.empty())return false;
        Request request=*last_shown_;
        request.status=status;request.status_at={request.at.x+6,request.at.y+4,int(status.width),int(status.height)};
        request.panel=panel_;
        request.due=std::chrono::steady_clock::now();request.present_at={};request.after_last.reset();request.free_run=true;request.main=false;
        request.queued_us=std::chrono::duration_cast<std::chrono::microseconds>(request.due.time_since_epoch()).count();
        pending_.push_back(std::move(request));
    }
    changed_.notify_all();
    return true;
}

void GpuWindowPresenter::setPanel(DisplayFrame panel) {
    std::lock_guard guard(lock_);
    panel_=panel.width?std::make_shared<const DisplayFrame>(std::move(panel)):nullptr;
    if(layout_)layout_->panel=panel_;
}

void GpuWindowPresenter::run() {
    Util::register_thread_index(thread_index);
    for(;;) {
        Request request;std::size_t waiting=0;
        {
            std::unique_lock guard(lock_);
            changed_.wait(guard,[this]{return !pending_.empty() || stop_;});
            if(pending_.empty())return;
            request=std::move(pending_.front());pending_.pop_front();
            waiting=pending_.size();
        }
        const auto taken=std::chrono::steady_clock::now();
        try {
            // An in-between picture that would go out later than its time allows is left out before anything is drawn.
            if(request.after_last && request.late!=std::chrono::steady_clock::duration::max()
               && std::chrono::steady_clock::now()>last_main_present_+*request.after_last+request.late) {++dropped_late_;continue;}
            if(request.at_time && request.late!=std::chrono::steady_clock::duration::max()
               && std::chrono::steady_clock::now()>*request.at_time+request.late) {++dropped_late_;continue;}
            bool presenting=false;Vulkan::Fence copied;
            const auto started=std::max(std::chrono::steady_clock::now(),request.due);
            std::chrono::steady_clock::time_point entered{},submitted{};
            around_frame_([&]{entered=std::chrono::steady_clock::now();presenting=present(request,copied);submitted=std::chrono::steady_clock::now();});
            if(!presenting)continue;
            // A picture scheduled ahead is ready now (copied, its frame ended) and waits for its time, so only its
            // present comes then (a newer picture handed over meanwhile queues behind it). Its time: a field after
            // the last picture, or a steady time after it was handed over that covers its GPU work (header). The GPU
            // work is timed from when this thread took the picture: a picture that waited behind another would
            // otherwise count its wait, and hold the pictures after it longer, and they would keep waiting.
            if(copied)copied->wait();
            const auto done=std::chrono::steady_clock::now();
            if(request.main && request.at_time) {std::lock_guard guard(lock_);scheduled_done_tag_=request.tag;scheduled_done_=done;}
            // A free run's pictures (fast loading saturates the GPU: about 60 ms each) would hold the paced ones after
            // it for 120 pictures; they are presented when done.
            const auto at=request.at_time?*request.at_time:request.after_last?last_main_present_+*request.after_last:request.free_run?done:request.due+usualCompletion(done-started);
            {
                // A wait's wake-up on Windows is late by up to the system's timer tick (about 0.9 ms measured, the
                // in-between picture then 17.6 instead of 16.7 ms after the flip's): the last millisecond is waited
                // for by yielding, as the frame pacer does.
                std::unique_lock guard(lock_);
                const auto early=at-std::chrono::milliseconds(1);
                while(!stop_ && std::chrono::steady_clock::now()<early)changed_.wait_until(guard,early);
                if(stop_)return;
            }
#ifdef _WIN32
            while(std::chrono::steady_clock::now()<at)YieldProcessor();
#else
            while(std::chrono::steady_clock::now()<at)_mm_pause(); // What YieldProcessor is on x64.
#endif
            last_present_=std::chrono::steady_clock::now();
            if(request.main) {last_main_present_=last_present_;main_present_=last_present_.time_since_epoch().count();}
            // BT2_PRESENT_TIMES=<file>: each present (steady clock, microseconds) and whether it was a picture of the game's
            // own (1) or an in-between one (0), on any system (the latency log's presents need DXGI's statistics).
            static std::ofstream present_times=[] {const char* p=std::getenv("BT2_PRESENT_TIMES");return p?std::ofstream(p):std::ofstream();}();
            // Also: when the presenter took it, when its copy was done, when it was due, how many waited behind it, when its
            // present began and was submitted, and its tag (the display list it shows, by the field that sent it; 0: none).
            const auto us=[](std::chrono::steady_clock::time_point t){return std::chrono::duration_cast<std::chrono::microseconds>(t.time_since_epoch()).count();};
            if(present_times.is_open())present_times<<us(last_present_)<<' '<<(request.main?1:0)<<' '<<us(taken)<<' '<<us(done)<<' '<<us(at)<<' '<<waiting<<' '<<us(entered)<<' '<<us(submitted)<<' '<<request.tag<<'\n';
            if(!state_->wsi->end_frame())throw std::runtime_error("GPU presenter: presenting failed");
            logPresent(request.queued_us,done);
            std::lock_guard guard(lock_);last_shown_=std::move(request);
        }
        catch(...) {std::lock_guard guard(lock_);if(!failure_)failure_=std::current_exception();}
    }
}

std::chrono::steady_clock::duration GpuWindowPresenter::usualCompletion(std::chrono::steady_clock::duration took) {
    completion_[completion_next_++%completion_.size()]=std::max(took,std::chrono::steady_clock::duration::zero());
    completion_count_=std::min(completion_count_+1,completion_.size());
    auto recent=completion_;std::sort(recent.begin(),recent.begin()+completion_count_);
    return recent[std::min(completion_count_-1,completion_count_*99/100)]+std::chrono::microseconds(500);
}

void GpuWindowPresenter::logPresent(long long queued_us,std::chrono::steady_clock::time_point done) {
    static std::ofstream log=[] {const char* p=std::getenv("BT2_LATENCY_LOG");return p?std::ofstream(std::string(p)+".presents"):std::ofstream();}();
    if(!log.is_open())return;
    const auto now_us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::uint64_t last=0,shown=0;std::int64_t shown_qpc=0;
    if(!state_->wsi->get_dxgi_frame_statistics(last,shown,shown_qpc))return;
    log<<"present,"<<last<<','<<queued_us<<','<<now_us<<','<<std::chrono::duration_cast<std::chrono::microseconds>(done.time_since_epoch()).count()<<'\n';
#ifdef _WIN32 // Other systems have no DXGI statistics: the return above.
    static std::uint64_t logged_shown=0;
    if(shown!=logged_shown) {
        // The steady clock counts QueryPerformanceCounter's ticks on Windows: the same time base.
        static const long long frequency=[] {LARGE_INTEGER f;QueryPerformanceFrequency(&f);return f.QuadPart;}();
        log<<"shown,"<<shown<<','<<static_cast<long long>(static_cast<double>(shown_qpc)*1e6/static_cast<double>(frequency))<<'\n';
        logged_shown=shown;
    }
#else
    (void)shown;(void)shown_qpc;
#endif
}

bool GpuWindowPresenter::present(const Request& request,Vulkan::Fence& done) {
    void* window=request.window;const Rect at=request.at;const bool smooth=request.smooth;
    const unsigned client_width=request.client_width,client_height=request.client_height;
    const DisplayFrame* frame=request.frame?&*request.frame:nullptr;
    const DisplayFrame& status=request.status;const Rect status_at=request.status_at;
    auto& s=*state_;
    // A minimized window has no area to present to (its swapchain cannot be made at its size): the picture is skipped,
    // and the game goes on; the next picture after the window is restored is shown. The "waiting for the other player"
    // line of an online battle repeats the last picture at its old size, which once stalled a minimized game.
#ifdef _WIN32
    if(IsIconic(static_cast<HWND>(window)))return false;
#else
    if(SDL_GetWindowFlags(static_cast<SDL_Window*>(window))&SDL_WINDOW_MINIMIZED)return false;
#endif
    if(s.window!=static_cast<NativeWindow>(window)) { // The first picture (or a new window): its swapchain.
        s.wsi.reset();
        s.window=static_cast<NativeWindow>(window);
        s.platform=std::make_unique<WindowPlatform>(s.window);
        s.platform->size(client_width,client_height);
        s.wsi=std::make_unique<Vulkan::WSI>();
        s.wsi->set_platform(s.platform.get());
        // Our pacer decides when a picture appears. A Vulkan swapchain must not wait for the display's refresh:
        // its present holds the device, so every renderer would wait with it.
        s.wsi->set_present_mode(Vulkan::PresentMode::UnlockedMaybeTear);
        s.wsi->set_backbuffer_format(Vulkan::BackbufferFormat::UNORM); // The picture's values as they are.
        s.wsi->set_extra_usage_flags(VK_IMAGE_USAGE_TRANSFER_DST_BIT);   // Pictures are copied in.
        s.wsi->set_end_frame_context_by_caller(true); // Ended in around_frame, presented after it (run).
        if(!s.wsi->init_from_existing_context(context_) || !s.wsi->init_device(device_) || !s.wsi->init_surface_swapchain())
            throw std::runtime_error("GPU presenter: no swapchain for the window");
        // On Windows the picture goes out through a DXGI flip-model swapchain (granite_dxgi_copy_target.patch),
        // presented on D3D12's queue without holding the Vulkan device: it is shown at the display's refresh,
        // without tearing. With the setting "Variable refresh rate" (BT2_VARIABLE_REFRESH=1) it is presented at
        // once, tearing allowed: a VRR display then refreshes when the picture comes, so each picture stays exactly
        // its time. A fixed refresh rounds it to whole refreshes instead (at 144 Hz a field's picture stays 2 or 3
        // refreshes, 13.9 or 20.8 ms: uneven motion) and queues it behind the last (docs/plans/graphics/
        // HIGH_FRAME_RATE_PLAN.md, the user's report of 2026-11-03).
        applied_vsync_=~0u; // The present mode is chosen below, for this swapchain.
    }
    // The present mode, again whenever the settings "VSync" or "Variable refresh rate" change (setVsync, from the in-game
    // menu): the swapchain is made again at the next frame.
    if(const unsigned setting=vsync_;setting!=applied_vsync_) {
        applied_vsync_=setting;
        const unsigned vsync=setting&3u;const bool variable_refresh=(setting&4u)!=0;
        if(vsync==1)s.wsi->set_present_mode(Vulkan::PresentMode::SyncToVBlank); // On: wait for the refresh (FIFO).
        else if(vsync==2)s.wsi->set_present_mode(Vulkan::PresentMode::UnlockedForceTearing); // Off: at once (IMMEDIATE; may tear).
        else if(s.wsi->uses_dxgi())s.wsi->set_present_mode(variable_refresh?Vulkan::PresentMode::UnlockedMaybeTear:Vulkan::PresentMode::SyncToVBlank);
        else {
#ifndef _WIN32
            // Linux: the compositor shows the newest picture at its next refresh (MAILBOX), which neither tears nor holds
            // the device, as Windows' flip model does; with "Variable refresh rate" a picture may go out at once
            // (IMMEDIATE where the driver has it), the display following the pictures.
            s.wsi->set_present_mode(variable_refresh?Vulkan::PresentMode::UnlockedMaybeTear:Vulkan::PresentMode::UnlockedNoTearing);
#else
            s.wsi->set_present_mode(Vulkan::PresentMode::UnlockedMaybeTear);
#endif
        }
    }
    s.platform->size(client_width,client_height);
    auto& device=*device_;
    if(!s.wsi->begin_frame())throw std::runtime_error("GPU presenter: the swapchain was lost");
    // The source: a picture of the processor's uploaded for this frame, or the renderer's scanout.
    Vulkan::ImageHandle uploaded,status_image;
    const auto upload=[&](const DisplayFrame& picture) {
        auto info=Vulkan::ImageCreateInfo::immutable_2d_image(picture.width,picture.height,VK_FORMAT_B8G8R8A8_UNORM);
        // Sampled too: the scalers sample it where it is (present_scale.h).
        info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;info.initial_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        const Vulkan::ImageInitialData data{picture.bgra.data(),0,0};
        return device.create_image(info,&data);
    };
    const Vulkan::Image* source=nullptr;
    if(frame) {if(frame->width)uploaded=upload(*frame);source=uploaded.get();}
    else source=request.picture.get();
    if(status.width)status_image=upload(status);
    auto& target=device.get_swapchain_view().get_image();
    const int width=int(target.get_width()),height=int(target.get_height());
    auto cmd=device.request_command_buffer();
    // BT2_GPU_TIMESTAMPS: the window's picture (resampling, sides, panel, the copy to the swapchain) as a GPU interval.
    static const bool timed=std::getenv("BT2_GPU_TIMESTAMPS")!=nullptr;
    Vulkan::QueryPoolHandle started;
    if(timed)started=cmd->write_timestamp(VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
    cmd->image_barrier(target,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_NONE,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkClearValue black{};
    cmd->clear_image(target,black);
    // With the in-game menu over it, or the bars beside a narrower picture filled (present_sides.h), the picture is composed
    // in an image of the window's size first, the menu laid over it there (present_panel.h), then copied to the window.
    const bool with_panel=request.panel && request.panel->width;
    const bool sides=side_fill_ && source && at.width>0 && (at.x>0 || at.x+at.width<width);
    const bool composing=(with_panel || sides) && width>0 && height>0;
    if(composing) {
        if(!s.composed || s.composed->get_width()!=unsigned(width) || s.composed->get_height()!=unsigned(height)) {
            auto info=Vulkan::ImageCreateInfo::immutable_2d_image(unsigned(width),unsigned(height),VK_FORMAT_R8G8B8A8_UNORM);
            info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_STORAGE_BIT;info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
            s.composed=device.create_image(info);
        }
        if(with_panel && s.panel_of!=request.panel.get()) {
            const DisplayFrame& panel=*request.panel;
            auto info=Vulkan::ImageCreateInfo::immutable_2d_image(panel.width,panel.height,VK_FORMAT_B8G8R8A8_UNORM);
            info.usage=VK_IMAGE_USAGE_SAMPLED_BIT;info.initial_layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            const Vulkan::ImageInitialData data{panel.bgra.data(),0,0};
            s.panel=device.create_image(info,&data);s.panel_of=request.panel.get();s.panel_kept=request.panel;
        }
        cmd->image_barrier(*s.composed,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
        cmd->clear_image(*s.composed,black);
    }
    auto& drawn=composing?*s.composed:target;
    cmd->barrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    if(sides && composing) {
        cmd->image_barrier(*s.composed,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        fillSides(device,*cmd,*source,s.side_small,s.side_tiny,*s.composed,at.x,at.x+at.width);
        cmd->image_barrier(*s.composed,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    }
    // A rectangle of the source copied into one of the picture drawn, both cut to the target's area.
    const auto blit=[&](const Vulkan::Image& from,Rect to,VkFilter filter) {
        const int x0=std::max(to.x,0),y0=std::max(to.y,0),x1=std::min(to.x+to.width,width),y1=std::min(to.y+to.height,height);
        if(x0>=x1 || y0>=y1 || to.width<=0 || to.height<=0)return;
        const double sx=double(from.get_width())/to.width,sy=double(from.get_height())/to.height;
        const int u0=int((x0-to.x)*sx+0.5),v0=int((y0-to.y)*sy+0.5),u1=int((x1-to.x)*sx+0.5),v1=int((y1-to.y)*sy+0.5);
        if(u0>=u1 || v0>=v1)return;
        cmd->blit_image(drawn,from,corner(x0,y0),extent(x1-x0,y1-y0),corner(u0,v0),extent(u1-u0,v1-v0),0,0,0,0,1,filter);
    };
    // A change of size by less than twice in both directions is resampled by Lanczos-2 (scaleSharp): enlarged (the 4x
    // picture on a 4K screen: 1.5 x 1.2) bilinear made every edge soft (the user, 2026-11-10); made smaller along an axis
    // (the 8x picture on a 1440-line screen: 1.5 x 2.5 smaller) a bilinear blit skips source lines, so the filter is
    // stretched over each screen pixel's share of the source.
    // With the setting "Upscaling: FSR 1", a picture enlarged along an axis by up to four times is enlarged by FSR 1
    // (present_fsr.h; an axis made smaller is made smaller first by Lanczos-2): the 4x picture on a 21:9 screen
    // (2560 x 1792 in 3440 x 1440) had its edges rebuilt instead of only resampled.
    const bool resized=source && smooth && at.width>0 && at.height>0
                       && (unsigned(at.width)!=source->get_width() || unsigned(at.height)!=source->get_height());
    const bool fsr=resized && upscaler_==1 && (unsigned(at.width)>source->get_width() || unsigned(at.height)>source->get_height())
                   && unsigned(at.width)<=4*source->get_width() && unsigned(at.height)<=4*source->get_height();
    const bool sharp=resized && !fsr && sharpScaling()
                     && unsigned(at.width)<2*source->get_width() && unsigned(at.height)<2*source->get_height();
    if(fsr)source=&scaleFsr(device,*cmd,*source,unsigned(at.width),unsigned(at.height),fsrSharpness(),s.fsr);
    else if(sharp) {
        scaleSharp(device,*cmd,*source,unsigned(at.width),unsigned(at.height),s.scaled);
        source=s.scaled.get();
    }
    // A larger stretch that is not a whole multiple (widescreen, scaling off) is done in two steps: first the
    // largest whole multiple that fits, pixels copied, then the rest filtered. A plain filtered stretch
    // makes one-pixel lines thinner or thicker with where they fall, so thin edges pulse as the
    // picture moves; this way only the lines' edges are smoothed.
    else if(source && smooth && at.width>0 && at.height>0) {
        const unsigned kx=std::max(1u,unsigned(at.width)/source->get_width()),ky=std::max(1u,unsigned(at.height)/source->get_height());
        if(kx>1 || ky>1) {
            const unsigned w=source->get_width()*kx,h=source->get_height()*ky;
            if(!s.enlarged || s.enlarged->get_width()!=w || s.enlarged->get_height()!=h) {
                auto info=Vulkan::ImageCreateInfo::render_target(w,h,VK_FORMAT_R8G8B8A8_UNORM);
                info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;info.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
                s.enlarged=device.create_image(info);
            }
            auto& enlarged=*s.enlarged;
            cmd->image_barrier(enlarged,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
            cmd->blit_image(enlarged,*source,corner(0,0),extent(int(w),int(h)),corner(0,0),
                extent(int(source->get_width()),int(source->get_height())),0,0,0,0,1,VK_FILTER_NEAREST);
            cmd->image_barrier(enlarged,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
            source=&enlarged;
        }
    }
    if(source)blit(*source,at,smooth?VK_FILTER_LINEAR:VK_FILTER_NEAREST);
    if(status_image)blit(*status_image,status_at,VK_FILTER_NEAREST);
    if(composing) {
        cmd->image_barrier(*s.composed,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_READ_BIT|VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        if(with_panel)blendPanel(device,*cmd,*s.panel,*s.composed);
        cmd->image_barrier(*s.composed,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
        cmd->blit_image(target,*s.composed,corner(0,0),extent(width,height),corner(0,0),extent(width,height),0,0,0,0,1,VK_FILTER_NEAREST);
    }
    cmd->image_barrier(target,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_NONE,0);
    cmd->swapchain_touch_in_stages(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    if(started)device.register_time_interval("GPU",std::move(started),cmd->write_timestamp(VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT),request.main?"window picture (main)":"window picture (in-between)");
    device.submit(cmd,&done);
    if(before_change_)before_change_();
    device.end_frame_context();
    return true;
}
