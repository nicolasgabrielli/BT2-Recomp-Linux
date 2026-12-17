// The viewer window's pictures on the GPU (host/window_presenter.h): a swapchain on the window
// (Granite's WSI on the renderer's own device) into which the renderer's scanout, or a picture drawn
// by the processor, is copied scaled (docs/plans/ee/PERFORMANCE_PLAN.md, presenting without readback).
// The pictures are presented on a thread of their own: in a window the driver's present waits until the
// desktop compositor has taken the last picture (about 4 ms on average with 60 pictures a second,
// measured 2026-10-26), and Granite holds the device's lock meanwhile, so the caller only hands the
// picture over and goes on. A picture handed over while the one before still waits replaces it; a picture
// scheduled ahead (presentAt, showPicture) is prepared first and waits on the thread for its time, so only
// its present comes at that time; the next one queues behind it.
// A picture is presented only once its copy is done on the GPU: a VRR display shows a picture when its GPU
// work is done, not when it is presented, and a picture of a frame just drawn is done about 8.5 ms after
// one drawn ahead (a 60 fps fight at 16x with HD, 2026-11-03), so pictures presented a field apart appeared
// 10 and 24 ms apart. A picture shown on its own is presented a steady time after it was handed over, as
// late as nearly all recent ones were done (usualCompletion); an in-between picture of a fight (showPicture) its
// time after the last picture of the game's own as presented: a field with 60 pictures a second, a quarter or an
// eighth of a frame apart with 120 or 240, and left out when it would go out later than its time allows.
// Built only with BT2_GPU_GS; used by gpu_gs_backend.cpp.
#pragma once
#include "host/window_presenter.h"
#include "context.hpp"
#include "device.hpp"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <string_view>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

class GpuWindowPresenter final : public WindowPresenter {
public:
    // `renderer_picture`: the renderer's picture to show (empty when there is none), in
    // TRANSFER_SRC_OPTIMAL and visible to transfer reads; taken when a picture is handed over.
    // `around_frame` runs the thread's frame (where the device changes its frame) given to it; `before_change` runs
    // in it right before the device's frame change (GpuGsBackend::markFrameChange).
    GpuWindowPresenter(Vulkan::ContextHandle context,Vulkan::DeviceHandle device,std::function<Vulkan::ImageHandle()> renderer_picture,
                       std::function<void(const std::function<void()>&)> around_frame,std::function<void()> before_change);
    ~GpuWindowPresenter() override;
    // Hands the picture over to the thread; rethrows a failure of the thread's.
    void show(void* window,const DisplayFrame* frame,Rect at,unsigned client_width,unsigned client_height,bool smooth,
              const DisplayFrame& status,Rect status_at) override;
    void presentAt(std::chrono::steady_clock::time_point at) override {std::lock_guard guard(lock_);next_at_=at;}
    void freeRun(bool free_run) override {std::lock_guard guard(lock_);free_run_=free_run;}
    // The settings "VSync" (0 the port's choice, 1 on, 2 off) and "Variable refresh rate": from the next picture.
    // BT2_VSYNC and BT2_VARIABLE_REFRESH give the first.
    void setVsync(unsigned mode,bool variable_refresh) override {vsync_=mode|(variable_refresh?4u:0u);}
    // From any thread: `picture` shown with the window's layout as last shown, `after` the last picture of the game's
    // own (show) was presented; left out when it would go out more than `late` after that time. False before any
    // picture was shown (no layout yet).
    bool showPicture(Vulkan::ImageHandle picture,std::chrono::steady_clock::duration after,
                     std::chrono::steady_clock::duration late=std::chrono::steady_clock::duration::max(),std::uint64_t tag=0);
    // From any thread: `picture` presented at `at` (a fight's pictures drawn from its display lists read a frame early,
    // ee/display_list_prediction.h); `main` for a picture of the game's own frame, which in-between pictures are timed from
    // and which is never left out; another is left out when it would go out more than `late` after `at`.
    bool showPictureAt(Vulkan::ImageHandle picture,std::chrono::steady_clock::time_point at,std::chrono::steady_clock::duration late,bool main,std::uint64_t tag);
    // The window, placement and status line for pictures shown from other threads, without presenting one (the game's
    // thread while those threads show every picture of a fight).
    void setLayout(void* window,Rect at,unsigned client_width,unsigned client_height,bool smooth,const DisplayFrame& status,Rect status_at) override;
    // The next main picture's tag (tagNext), written with each present to BT2_PRESENT_TIMES: which display list it shows.
    void tagNext(std::uint64_t tag) override {std::lock_guard guard(lock_);next_tag_=tag;}
    std::optional<std::chrono::steady_clock::time_point> scheduledMainDone(std::uint64_t tag) override {
        std::lock_guard guard(lock_);
        return scheduled_done_tag_==tag && tag?std::optional<std::chrono::steady_clock::time_point>(scheduled_done_):std::nullopt;
    }
    unsigned droppedLate() const {return dropped_late_;} // In-between pictures left out as late.
    // When the last main picture (not an in-between one) was presented; any thread (the in-between pictures place theirs
    // after it).
    std::chrono::steady_clock::time_point lastMainPresent() const {return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(main_present_.load()));}
    unsigned replacedInBetween() const {return replaced_in_between_;} // In-between pictures replaced while waiting.
    bool showAgain(const DisplayFrame& status) override;
    void setPanel(DisplayFrame panel) override;
    void setSideFill(bool on) override {side_fill_=on;}
    // The setting "Upscaling": from the next picture. FSR 1 to start with; BT2_UPSCALING=sharp gives Lanczos-2.
    void setUpscaler(unsigned upscaler) override {upscaler_=upscaler;}
    static constexpr unsigned thread_index=2; // The thread's command pools (gpu_gs_backend.h).
private:
    std::atomic<unsigned> vsync_{[] { // The mode, plus 4 with variable refresh.
        const char* v=std::getenv("BT2_VSYNC");const char* vrr=std::getenv("BT2_VARIABLE_REFRESH");
        return (v && std::string_view(v)=="on"?1u:v && std::string_view(v)=="off"?2u:0u)|(vrr && std::string_view(vrr)=="1"?4u:0u);
    }()};
    unsigned applied_vsync_=~0u;
    std::atomic<unsigned> upscaler_{[] {const char* v=std::getenv("BT2_UPSCALING");return v && std::string_view(v)=="sharp"?0u:1u;}()};
    std::atomic<bool> side_fill_{false}; // setSideFill. // On the presenter's thread: the vsync_ its swapchain was set to.
    struct Request {
        void* window=nullptr;std::optional<DisplayFrame> frame;Vulkan::ImageHandle picture;Rect at;
        unsigned client_width=0,client_height=0;bool smooth=false;DisplayFrame status;Rect status_at;
        std::shared_ptr<const DisplayFrame> panel; // The in-game menu laid over it (setPanel), or none.
        long long queued_us=0; // When it was handed over (the steady clock), for the latency log.
        std::chrono::steady_clock::time_point due{}; // When it was handed over, or its presentAt time if later.
        bool free_run=false; // Handed over in a free run (freeRun): presented when done, not counted in usualCompletion.
        std::chrono::steady_clock::time_point present_at{}; // Presented no earlier (presentAt).
        std::optional<std::chrono::steady_clock::duration> after_last; // Presented this long after the last main picture (showPicture).
        std::chrono::steady_clock::duration late=std::chrono::steady_clock::duration::max(); // showPicture's.
        bool main=false; // A picture of the game's own (show), which the in-between pictures are timed from.
        std::optional<std::chrono::steady_clock::time_point> at_time; // Presented at this time (showPictureAt).
        std::uint64_t tag=0; // Written to BT2_PRESENT_TIMES (tagNext, showPicture, showPictureAt).
    };
    // BT2_LATENCY_LOG=<path>: <path>.presents gets each present (its DXGI present count, when it was handed
    // over, when presented and when its copy was done on the GPU) and each present the display has shown
    // since (its count and the refresh's time), in microseconds of the steady clock.
    void logPresent(long long queued_us,std::chrono::steady_clock::time_point done);
    // On the thread: the picture copied into the swapchain and the device's frame context ended; whether
    // it is to be presented (WSI::end_frame, after around_frame). `done`: signalled when the copy is done.
    bool present(const Request& request,Vulkan::Fence& done);
    // How long after handover a picture shown on its own is presented: when 99% of the last 120 such pictures
    // were done on the GPU, plus half a millisecond. `took`: this one's (run).
    std::chrono::steady_clock::duration usualCompletion(std::chrono::steady_clock::duration took);
    void run();
    struct State;
    std::unique_ptr<State> state_;
    Vulkan::ContextHandle context_;Vulkan::DeviceHandle device_;
    std::function<Vulkan::ImageHandle()> renderer_picture_;
    std::function<void(const std::function<void()>&)> around_frame_;
    std::function<void()> before_change_;
    std::mutex lock_;std::condition_variable changed_;
    // Pictures handed over and not yet taken: at most two (a picture and the one scheduled a field after
    // it); a further one replaces the newer.
    std::deque<Request> pending_;bool stop_=false;std::exception_ptr failure_;
    std::optional<std::chrono::steady_clock::time_point> next_at_;bool free_run_=false;std::uint64_t next_tag_=0;
    std::uint64_t scheduled_done_tag_=0;std::chrono::steady_clock::time_point scheduled_done_{}; // scheduledMainDone.
    std::optional<Request> layout_; // The last picture's window, placement and status line (show), for showPicture.
    std::optional<Request> last_shown_; // The last picture presented, for showAgain.
    std::shared_ptr<const DisplayFrame> panel_; // setPanel's, for every picture from then on.
    std::chrono::steady_clock::time_point last_present_{}; // On the thread: when the last picture was presented.
    std::chrono::steady_clock::time_point last_main_present_{}; // On the thread: when the last main picture was.
    std::atomic<std::chrono::steady_clock::rep> main_present_{0}; // last_main_present_ for other threads (lastMainPresent).
    std::atomic<unsigned> dropped_late_{0},replaced_in_between_{0};
    std::array<std::chrono::steady_clock::duration,120> completion_{};std::size_t completion_next_=0,completion_count_=0; // usualCompletion.
    std::thread thread_; // Last: it starts in the constructor.
};
