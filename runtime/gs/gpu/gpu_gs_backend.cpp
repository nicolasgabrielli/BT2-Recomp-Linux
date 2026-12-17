#include "gs/gpu/gpu_gs_backend.h"
#include "gs/gpu/present_sides.h"
#include "gs/gpu/hd_texture_image.h"
#include "gs/gpu/gpu_window_presenter.h"
#include "gs/gpu/present_fsr.h"
#include "gs/gpu/present_scale.h"
#include "gs/gpu/sample_planes.h"
#include "gs/gpu/texture_upscale.h"
#include "gs/gpu/native/native_passes.h"
#include "gs/textures/gs_texture_names.h"
#include "host/display_frame.h"
#include "context.hpp"
#include "device.hpp"
#include "gs_interface.hpp"
#include "thread_id.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <span>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {
// The device's frame contexts: how far the GPU may be behind before a frame change waits. Memory freed while a context's
// work may still run is given back when that context comes round again, so with 64 samples (65-layer textures made again
// for every in-between picture) 8 contexts held the card's 16 GB full and the GPU fell further behind (2026-12-06): 4 then.
// BT2_FRAME_CONTEXTS=<2..8> sets it (for measurements).
unsigned frameContexts(unsigned super_sampling) {
    if(const char* set=std::getenv("BT2_FRAME_CONTEXTS"))return std::clamp(unsigned(std::strtoul(set,nullptr,10)),2u,8u);
    return super_sampling>=32?4:8;
}
// With super-sampling, the game's buffers are read as textures with their samples (paraLLEl-GS's super-sampled
// textures): its depth of field, the pause's blurred scene and other effects that draw the picture again keep
// the resolution instead of falling back to game pixels (docs/plans/graphics/IMAGE_QUALITY_PLAN.md, step 4).
// BT2_SUPER_SAMPLED_TEXTURES=0 turns it off (for comparisons).
bool superSampledTextures(unsigned super_sampling) {
    const char* setting=std::getenv("BT2_SUPER_SAMPLED_TEXTURES");
    return super_sampling>1 && !(setting && std::string(setting)=="0");
}
}

struct GpuGsBackend::State {
    Vulkan::ContextHandle context=Util::make_handle<Vulkan::Context>();
    Vulkan::DeviceHandle device=Util::make_handle<Vulkan::Device>();
    ParallelGS::GSInterface gs;
    std::unique_ptr<NativePasses> native; // After the GS: unhooked first.
    std::shared_ptr<HdTexturePack> pack; // After the GS: destroyed first. Shared with a second renderer on the device.
    bool high_resolution=false,timestamps=false;unsigned scanouts=0;
    bool second=false;unsigned vsyncs=0; // initShared's renderer, which never ends a frame: its pictures (vsync) count instead.
    unsigned samples=1; // Super-sampling now (init, setSuperSampling): which part of GS memory a state copy moves.
    std::atomic<unsigned> scanout_scale{2},scanout_down{2}; // setScanoutScale.
    Vulkan::ImageHandle picture; // The last scanout.
    std::array<Vulkan::ImageHandle,GpuGsBackend::held_slots> held; // holdPicture.
    int shown_slot=-1; // showHeld: the held picture the window shows (-1: the last scanout).
    const GpuGsBackend* shown_from=nullptr; // The renderer whose picture the window shows (null: this one).
    std::unique_ptr<GpuWindowPresenter> presenter; // Destroyed first: it waits for the device.
    // keepState's slots. A second renderer on the compute queue takes one there: `written` (keepState's copy
    // done) is waited for by its takeState, `read` (takeState's copy done) by the next keepState into the slot.
    struct Kept {Vulkan::BufferHandle vram,clut;Vulkan::Semaphore written,read;unsigned samples=0;}; // samples: as kept for the taker.
    std::array<Kept,kept_slots> kept;std::mutex kept_lock; // The game's thread and the second renderer's.
    Vulkan::CommandBuffer::Type queue=Vulkan::CommandBuffer::Type::Generic; // The rendering work's (initShared).
    // Drawn palettes (gs/textures/gs_texture_names.h): the pages the names watch, copied back after each
    // frame into host memory in turn; a copy the GPU finished goes to every names object of the pack.
    // before_buffer and before_pages: pages copied during the frame before an upload over a palette the game drew there
    // (GsTextureNames::on_late_upload), in their own buffer (a page may be copied at the frame's end as well).
    struct PaletteCopy {Vulkan::BufferHandle buffer,before_buffer;Vulkan::Fence fence;std::vector<unsigned> pages,before_pages;bool pending=false;};
    std::array<PaletteCopy,3> palette_copies;unsigned next_palette_copy=0;
    // The names that take the copies: this renderer's, and a second renderer's, at once when it draws a
    // frame as this one does, or one flip late when it draws each frame after its flip (with the copies
    // this renderer had when it drew it; gs/gpu/in_between_frames.h).
    struct PaletteTarget {GsTextureNames* names;bool late;};
    GsTextureNames* names=nullptr;std::vector<PaletteTarget> palette_targets;
    GpuGsBackend* shared_from=nullptr; // shareHdTextures' primary: its palette target for these names goes with this renderer.
    struct LatePage {unsigned page;bool before_upload;std::vector<std::uint32_t> words;};
    std::vector<LatePage> late_pages; // For the late ones.
    // The lit variant chosen for each drawn palette (texture and format mixed, palette); none: drawn as the original.
    struct PairHash {std::size_t operator()(const std::pair<std::uint64_t,std::uint64_t>& k) const {return std::size_t(k.first^(k.second*0xC2B2AE3D27D4EB4Full));}};
    std::unordered_map<std::pair<std::uint64_t,std::uint64_t>,std::optional<HdTexturePack::Key>,PairHash> variants;    Vulkan::ImageHandle missing_marker; // BT2_HD_SHOW_MISSING: drawn for a texture without a replacement.
    std::filesystem::path dump_folder;std::unordered_set<std::string> dumped; // BT2_TEXTURE_DUMP.
    // BT2_GIF_DUMP=<first flip>:<flips>:<file>: the main renderer's input over those flips, as records
    // 'T' size data (a GIF transfer), 'P' index value (a privileged register), 'F' flip (a flip's end);
    // tools/graphics/gpu/gif_dump_draws.py lists the draws.
    std::ofstream gif_dump;unsigned gif_dump_from=0,gif_dump_to=0,gif_dump_transfers=0;
    std::ofstream memory_hashes; // BT2_GS_MEMORY_HASHES (init).
    std::ofstream pass_times; // BT2_GPU_PASS_TIMES (init).
    // BT2_GS_PEEK=<transfer>[,<transfer>...]:<path prefix> with BT2_GS_PEEK_BUFFERS=<block>,<width>,<psm>[;...] (hex
    // block address, width in 64 pixels, psm number): before those transfers of the dump, each buffer is scanned
    // out as the display shows a picture and written to <prefix>-<transfer>-<block>.ppm, its alpha to
    // <prefix>-<transfer>-<block>-alpha.ppm (a diagnostic of passes). With BT2_GS_PEEK_MEMORY=1 also GS memory itself
    // (4 MB, the resolved plane) to <prefix>-<transfer>.gsmem.
    std::vector<unsigned> peek_transfers;std::string peek_prefix;bool peek_memory=false;
    struct PeekBuffer {unsigned block,width,psm;};std::vector<PeekBuffer> peek_buffers;
    bool dumpingGif() const {return gif_dump.is_open() && scanouts>=gif_dump_from && scanouts<gif_dump_to;}
    template<class T> void dumpRecord(char kind,const T& value,std::span<const std::uint8_t> data={}) {
        gif_dump.put(kind);gif_dump.write(reinterpret_cast<const char*>(&value),sizeof value);
        gif_dump.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()));
    }
    // The work before each of the last frame changes (awaitFrameChange, markFrameChange): one fewer than the frame contexts.
    std::vector<Vulkan::Fence> frame_changes;unsigned next_frame_change=0; // One fewer than the frame contexts (init).
    std::mutex frame_change_lock; // The game's thread and the presenter's thread.
    mutable Vulkan::Fence gpu_point,gpu_point_before;mutable std::mutex gpu_point_lock; // markGpuPoint (its wait is not const).
    ~State() {presenter.reset();picture.reset();for(auto& h:held)h.reset();}
};

GpuGsBackend::GpuGsBackend()=default;
GpuGsBackend::~GpuGsBackend() {
    if(state_ && state_->shared_from && state_->names)
        std::erase_if(state_->shared_from->state_->palette_targets,[this](const State::PaletteTarget& t){return t.names==state_->names;});
}

namespace {
void checkSuperSampling(unsigned super_sampling) {
    if(super_sampling!=1 && super_sampling!=2 && super_sampling!=4 && super_sampling!=8 && super_sampling!=16 && super_sampling!=32 && super_sampling!=64)
        throw std::runtime_error("GPU GS: super-sampling must be 1, 2, 4, 8, 16, 32 or 64");
}
// The game's 2D art upscaled as the renderer caches it (texture_upscale.h), on both renderers alike (the in-between
// pictures must equal the main ones).
template<typename State> void upscaleTextures(State& state) {
    if(!textureUpscalingEnabled())return;
    state.gs.texture_upscale=textureUpscale;
    state.gs.set_texture_upscale_record([device=state.device.get()](Vulkan::CommandBuffer& cmd,const Vulkan::Image& source,const Vulkan::Image& target) {
        recordTextureUpscale(*device,cmd,source,target);
    });
}
// The largest budget of the device's own memory heaps (VK_EXT_memory_budget), and how much of it is in use: the most
// used share of any of them (0 when none is known).
VkDeviceSize deviceLocalBudget(Vulkan::Device& device) {
    Vulkan::HeapBudget heaps[VK_MAX_MEMORY_HEAPS]={};
    device.get_memory_budget(heaps);
    VkDeviceSize most=0;
    const auto& properties=device.get_memory_properties();
    for(std::uint32_t h=0;h<properties.memoryHeapCount;++h)
        if(properties.memoryHeaps[h].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)most=std::max(most,heaps[h].budget_size);
    return most;
}
// The share in use of the largest device-local heap, the card's video memory. Not the most used of them: the small one
// the processor writes through (256 MB, about 140 of it in the budget) fills at 8x and spills to other memory without
// harm, and counted so it turned 60 fps fights off with 6.6 of 16 GB in use (2026-12-15). Freed memory blocks Granite keeps
// for an allocation of the same size (granite_recycled_memory.patch; released when one would exceed the budget) are not
// in use: counted, they filled the 16 GB within seconds at 8x and 120 pictures a second, and the fight fell to 30 for 8
// seconds while 14 GB sat unused (2026-12-15).
double deviceLocalUse(Vulkan::Device& device) {
    Vulkan::HeapBudget heaps[VK_MAX_MEMORY_HEAPS]={};
    device.get_memory_budget(heaps);
    const auto& properties=device.get_memory_properties();
    std::uint32_t largest=VK_MAX_MEMORY_HEAPS;
    for(std::uint32_t h=0;h<properties.memoryHeapCount;++h)
        if((properties.memoryHeaps[h].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
           && (largest==VK_MAX_MEMORY_HEAPS || properties.memoryHeaps[h].size>properties.memoryHeaps[largest].size))largest=h;
    if(largest==VK_MAX_MEMORY_HEAPS || !heaps[largest].budget_size)return 0;
    const VkDeviceSize used=heaps[largest].device_usage>heaps[largest].recycled_usage?heaps[largest].device_usage-heaps[largest].recycled_usage:0;
    return double(used)/double(heaps[largest].budget_size);
}
// The samples paraLLEl-GS draws for `asked`: no more than the device can (64 needs subgroups of 64 lanes: AMD's); GS memory
// is made larger for more than it holds (set_super_sampling_rate). Said in the log when fewer.
unsigned drawnSamples(const ParallelGS::GSInterface& gs,unsigned asked) {
    const unsigned drawn=std::min(asked,unsigned(gs.get_max_supported_super_sampling()));
    if(drawn<asked)std::fprintf(stderr,"GPU GS: %u samples per pixel asked, %u drawn (the most this graphics card draws)\n",asked,drawn);
    return drawn;
}
}

void GpuGsBackend::init(unsigned super_sampling) {
    checkSuperSampling(super_sampling);
    if(!Vulkan::Context::init_loader(nullptr))throw std::runtime_error("GPU GS: Vulkan loader unavailable");
    auto state=std::make_unique<State>();
    // 0: the game's thread and the GS thread, one at a time; 1: the second renderer's (gpu_gs_mirror.h); 2: the
    // window presenter's thread (gpu_window_presenter.h); 3: the HD textures' loader (hd_texture_pack.h).
    state->context->set_num_thread_indices(4);
    // The surface extensions let the window presenter make a swapchain on this device.
#ifdef _WIN32
    std::vector<const char*> instance_extensions{"VK_KHR_surface","VK_KHR_win32_surface"};
#else
    // Linux: the window's desktop is Wayland or X11, whichever SDL3 chose (host/linux/viewer_window.h); every one of
    // their surface extensions the system has is asked for.
    std::vector<const char*> instance_extensions{"VK_KHR_surface"};
    {
        std::uint32_t count=0;
        vkEnumerateInstanceExtensionProperties(nullptr,&count,nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateInstanceExtensionProperties(nullptr,&count,available.data());
        for(const char* surface:{"VK_KHR_wayland_surface","VK_KHR_xlib_surface","VK_KHR_xcb_surface"})
            if(std::any_of(available.begin(),available.end(),[surface](const VkExtensionProperties& e){return std::strcmp(e.extensionName,surface)==0;}))
                instance_extensions.push_back(surface);
    }
#endif
    const char* device_extensions[]{"VK_KHR_swapchain"};
    if(!state->context->init_instance_and_device(instance_extensions.data(),unsigned(instance_extensions.size()),device_extensions,1,Vulkan::CONTEXT_CREATION_ENABLE_PUSH_DESCRIPTOR_BIT))
        throw std::runtime_error("GPU GS: no usable Vulkan device");
    state->device->set_context(*state->context);
    const unsigned contexts=frameContexts(super_sampling);
    state->device->init_frame_contexts(contexts);state->frame_changes.resize(contexts-1);
    ParallelGS::GSOptions options;options.super_sampling=ParallelGS::SuperSampling(super_sampling);
    options.super_sampled_textures=superSampledTextures(super_sampling);
    options.dynamic_super_sampling=true; // setSuperSampling.
    // GS memory for the starting resolution's samples (24 MB at 1x, 144 MB at 4x, 272 at 8x), made larger when the
    // resolution is raised while the game runs (setSuperSampling; parallel_gs_less_memory.patch). Made for 16 samples
    // whatever the start, 1x and 2x held 120 and 96 MB more than they use.
    options.dynamic_super_sampling_limit=ParallelGS::SuperSampling(super_sampling);
    if(!state->gs.init(state->device.get(),options))throw std::runtime_error("GPU GS: paraLLEl-GS initialization failed");
    state->samples=drawnSamples(state->gs,super_sampling);state->high_resolution=state->samples>=4;
    upscaleTextures(*state);
    // Its flushes only submit: the device changes its frame at a flip, a readback or a picture shown
    // (flush, readback, the window presenter), never in the middle of a frame on the GS thread, where it
    // would wait for the second renderer's open work and for the GPU while holding the device.
    state->gs.set_frame_boundaries(false);
    state->native=std::make_unique<NativePasses>(state->gs,*state->device);
    // BT2_GS_MEMORY_HASHES=<file>: after each flip, the flip and a hash of GS memory (its first plane), to compare
    // runs with and without native passes at 1x (docs/plans/graphics/HYBRID_RENDERING_PLAN.md).
    if(const char* hashes=std::getenv("BT2_GS_MEMORY_HASHES")) {
        state->memory_hashes.open(hashes);
        if(!state->memory_hashes)throw std::runtime_error("BT2_GS_MEMORY_HASHES: cannot write the file");
    }
    // BT2_GPU_PASS_TIMES=<file>: the main renderer's GPU time of each render pass's shading and each native pass, one
    // line each: the flips before it, milliseconds, its kind (GSRenderer::on_pass_timestamp). Turns timestamps on.
    if(const char* times=std::getenv("BT2_GPU_PASS_TIMES")) {
        state->pass_times.open(times);
        if(!state->pass_times)throw std::runtime_error("BT2_GPU_PASS_TIMES: cannot write the file");
        ParallelGS::DebugMode mode;mode.timestamps=true;
        state->gs.set_debug_mode(mode);state->timestamps=true;
        state->gs.set_pass_timestamps([out=&state->pass_times](std::uint32_t frame,const std::string& kind,double seconds) {
            char line[48];std::snprintf(line,sizeof line,"%u %.4f ",frame,seconds*1000);*out<<line<<kind<<'\n';
        });
    }
    if(const char* dump=std::getenv("BT2_GIF_DUMP")) {
        unsigned from=0,count=0;int used=0;
        if(std::sscanf(dump,"%u:%u:%n",&from,&count,&used)!=2 || !used)throw std::runtime_error("BT2_GIF_DUMP: expected <first flip>:<flips>:<file>");
        state->gif_dump.open(dump+used,std::ios::binary);
        if(!state->gif_dump)throw std::runtime_error("BT2_GIF_DUMP: cannot write the file");
        state->gif_dump_from=from;state->gif_dump_to=from+count;
        if(const char* peek=std::getenv("BT2_GS_PEEK")) {
            std::string text(peek);const auto colon=text.find(':');
            if(colon==std::string::npos)throw std::runtime_error("BT2_GS_PEEK: expected <transfer>[,...]:<path prefix>");
            for(std::size_t at=0;at<colon;) {state->peek_transfers.push_back(unsigned(std::strtoul(text.c_str()+at,nullptr,10)));at=text.find(',',at);if(at==std::string::npos || at>colon)break;++at;}
            state->peek_prefix=text.substr(colon+1);
            state->peek_memory=std::getenv("BT2_GS_PEEK_MEMORY") && std::string(std::getenv("BT2_GS_PEEK_MEMORY"))=="1";
            std::string buffers=std::getenv("BT2_GS_PEEK_BUFFERS")?std::getenv("BT2_GS_PEEK_BUFFERS"):"";
            for(std::size_t at=0;at<buffers.size();) {
                unsigned block=0,width=0,psm=0;
                if(std::sscanf(buffers.c_str()+at,"%x,%u,%u",&block,&width,&psm)!=3)throw std::runtime_error("BT2_GS_PEEK_BUFFERS: expected <block>,<width>,<psm>[;...]");
                state->peek_buffers.push_back({block,width,psm});
                at=buffers.find(';',at);if(at==std::string::npos)break;++at;
            }
        }
    }
    state_=std::move(state);
}

void GpuGsBackend::initShared(GpuGsBackend& primary,unsigned super_sampling,bool graphics_queue) {
    auto state=std::make_unique<State>();
    state->context=primary.state_->context;state->device=primary.state_->device;
    state->frame_changes.resize(primary.state_->frame_changes.size()); // The device's frame contexts (init).
    ParallelGS::GSOptions options;options.super_sampling=ParallelGS::SuperSampling(super_sampling);
    options.super_sampled_textures=superSampledTextures(super_sampling);
    options.dynamic_super_sampling=true; // setSuperSampling.
    // GS memory for its own samples only: the states it takes are kept as it holds them (keepState's taker_samples), and
    // its samples never change (it is made again when they would). At 1x 24 MB instead of the 144 a primary made for 16
    // samples has, at 16 beside a primary made for 64 384 MB less.
    options.dynamic_super_sampling_limit=ParallelGS::SuperSampling(super_sampling);
    // Its work on the async compute queue runs beside the main renderer's on the graphics queue instead of after
    // it (docs/plans/ee/PERFORMANCE_PLAN.md, item 4d); its scanouts stay on the graphics queue.
    // BT2_IN_BETWEEN_GRAPHICS_QUEUE=1 keeps it on the graphics queue (for comparisons). The native pass "fighters"
    // draws with the GPU's rasterizer, which the compute queue has not: with it the renderer stays on the graphics queue.
    // With 120 or 240 pictures a second (`graphics_queue`) it stays on the graphics queue: its scanouts there wait for its
    // work on the compute queue, and with several pictures a frame the window's copies queued behind such a wait for
    // 7 ms each (a picture every 8.3 ms: the window fell behind and caught up in bursts); on one queue they waited under
    // 2 ms and every picture went out on time (the developer's RX 9070 XT, 2026-12-05). The probe asks for it below 4x
    // only (graphics_queue_for in probe/entry_probe.cpp; at 4x the compute queue did better by 2026-12-16).
    options.compute_queue=!graphics_queue && !std::getenv("BT2_IN_BETWEEN_GRAPHICS_QUEUE") && !nativePassEnabled("fighters");
    if(options.compute_queue)state->queue=Vulkan::CommandBuffer::Type::AsyncCompute;
    if(!state->gs.init(state->device.get(),options))throw std::runtime_error("GPU GS: paraLLEl-GS initialization failed (second renderer)");
    state->samples=drawnSamples(state->gs,super_sampling);state->high_resolution=state->samples>=4;state->second=true;
    upscaleTextures(*state);
    // Its flushes only submit: the primary moves the shared device to its next frame context, so this
    // renderer can flush while the primary's frame is open.
    state->gs.set_frame_boundaries(false);
    // The game's local->host transfers are answered by the primary; this renderer replays them with the rest of the
    // stream, but nothing reads its data back, so it never waits for the GPU to finish the source (that wait, about
    // 60 ms each, stalled its GS thread: an in-between picture lost).
    ParallelGS::Hacks hacks;hacks.unsynced_readbacks=true;
    state->gs.set_hacks(hacks);
    // Its pool of recycled images at a quarter of paraLLEl-GS's own (a third of the video memory budget each): an
    // in-between picture makes its textures again from each state it takes, so at 8x (65 layers each) the pool filled
    // 5 GB beside the main renderer's, the card's 16 GB were used up and the GPU fell behind (2026-12-06).
    state->gs.set_image_slab_limit(deviceLocalBudget(*state->device)/12);
    state->native=std::make_unique<NativePasses>(state->gs,*state->device);
    state_=std::move(state);
}

void GpuGsBackend::showPictureOf(const GpuGsBackend* source) {state_->shown_from=source==this?nullptr:source;state_->shown_slot=-1;}
void GpuGsBackend::setScanoutScale(unsigned most,unsigned down) {state_->scanout_scale=most;state_->scanout_down=down?down:most;}
unsigned GpuGsBackend::setSuperSampling(unsigned super_sampling) {
    checkSuperSampling(super_sampling);
    const unsigned drawn=drawnSamples(state_->gs,super_sampling);
    state_->gs.set_super_sampling_rate(ParallelGS::SuperSampling(drawn),true,superSampledTextures(drawn)); // Ordered, as init's.
    state_->high_resolution=drawn>=4;state_->samples=drawn;
    return drawn;
}
unsigned GpuGsBackend::superSampling() const {return state_->samples;}
void GpuGsBackend::holdPicture(unsigned slot) {state_->held.at(slot)=state_->picture;}
void GpuGsBackend::showHeld(const GpuGsBackend* source,int slot) {state_->shown_from=source==this?nullptr:source;state_->shown_slot=slot;}

namespace {void reportSampled(Vulkan::Device& device,const Vulkan::Buffer& vram,std::uint32_t vram_size,unsigned flip,bool transfer=false);}

void GpuGsBackend::transfer(std::span<const std::uint8_t> data) {
    if(data.size()%16)throw std::runtime_error("GPU GS: GIF transfer size is not a multiple of 16");
    if(state_->dumpingGif()) {
        if(std::find(state_->peek_transfers.begin(),state_->peek_transfers.end(),state_->gif_dump_transfers)!=state_->peek_transfers.end())peek();
        if(state_->samples>1 && std::getenv("BT2_SAMPLED_TRANSFERS")) {state_->gs.flush();reportSampled(*state_->device,state_->gs.get_vram_buffer(),state_->gs.get_vram_size(),state_->gif_dump_transfers,true);}
        ++state_->gif_dump_transfers;
        state_->dumpRecord('T',std::uint32_t(data.size()),data);
    }
    state_->gs.gif_transfer(3,data.data(),data.size());
}

void GpuGsBackend::peek() {
    auto& s=*state_;
    if(s.peek_memory) {
        const auto words=readVram();
        std::ofstream(s.peek_prefix+"-"+std::to_string(s.gif_dump_transfers)+".gsmem",std::ios::binary)
            .write(reinterpret_cast<const char*>(words.data()),std::streamsize(words.size_bytes()));
    }
    auto& priv=s.gs.get_priv_register_state();
    const auto saved=priv;
    const auto pmode=priv.qwords_lo[0];
    const auto display=priv.qwords_lo[(pmode&2)?20:16];
    for(const auto& b:s.peek_buffers) {
        priv.qwords_lo[14]=std::uint64_t(b.block/32)|(std::uint64_t(b.width)<<9)|(std::uint64_t(b.psm)<<15);
        priv.qwords_lo[16]=display;
        char name[64];std::snprintf(name,sizeof name,"-%u-%x.ppm",s.gif_dump_transfers,b.block);
        priv.qwords_lo[0]=1u|(1u<<5)|(0xFFu<<8); // Circuit 1 alone, opaque.
        vsync(0);
        writePpm(s.peek_prefix+name,readback());
        // The alpha: circuit 1 over a black and a white background, weighted by its own alpha.
        priv.qwords_lo[0]=1u|(1u<<7);
        priv.qwords_lo[28]=0;vsync(0);auto black=readback();
        priv.qwords_lo[28]=0xFFFFFF;vsync(0);auto white=readback();
        for(std::size_t i=0;i<black.bgra.size() && i<white.bgra.size();++i) {
            const unsigned transparent=((white.bgra[i]>>8)&255)-((black.bgra[i]>>8)&255); // (1 - A) * 255, green.
            const unsigned a=255-std::min(255u,transparent);
            black.bgra[i]=0xFF000000u|(a<<16)|(a<<8)|a;
        }
        std::snprintf(name,sizeof name,"-%u-%x-alpha.ppm",s.gif_dump_transfers,b.block);
        writePpm(s.peek_prefix+name,black);
    }
    priv=saved;
}

std::span<const std::uint32_t> GpuGsBackend::readVram() {
    constexpr std::size_t size=4*1024*1024;
    state_->gs.flush();
    const auto* words=static_cast<const std::uint32_t*>(state_->gs.map_vram_read(0,size));
    return {words,size/4};
}

namespace {
// BT2_GPU_TIMESTAMPS=1: the state copies are also timed on the GPU, as named intervals (intervalSummary).
bool gpuIntervals() {static const bool on=std::getenv("BT2_GPU_TIMESTAMPS")!=nullptr;return on;}
// A copy between buffers on `queue`, ordered after all earlier work on it and before all later, and after `wait` (a
// semaphore of work on another queue; may be empty). Returns a semaphore of its end.
// `vram_used`: of the GS memory buffer (the first copy) only that much: paraLLEl-GS keeps GS memory in 4 MB slices
// (single-rate, reference, one per sample) and the same slices again in its second half, a shadow it fills itself right
// before each read (the marked pages before a copy that reads them, a depth's slices before shading that reads them as a
// texture), so a state needs only the first half: a kept slot is half the buffer. The buffer is made for 16 samples
// (dynamic super-sampling), or 64, so at lower resolutions most of it is unused. The other copies are of equal sizes.
// `slices`: instead, of the GS memory buffer only these slices (a renderer with fewer samples taking a state:
// takeState), each to its place.
Vulkan::Semaphore copyBuffers(Vulkan::Device& device,Vulkan::CommandBuffer::Type queue,Vulkan::Semaphore wait,
                              std::initializer_list<std::pair<const Vulkan::Buffer*,const Vulkan::Buffer*>> copies,VkDeviceSize vram_used,const char* tag,
                              std::span<const VkBufferCopy> slices={}) {
    auto cmd=device.request_command_buffer(queue);
    cmd->barrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_READ_BIT|VK_ACCESS_2_TRANSFER_WRITE_BIT);
    Vulkan::QueryPoolHandle started;
    if(gpuIntervals())started=cmd->write_timestamp(VK_PIPELINE_STAGE_2_COPY_BIT);
    bool first=true;
    for(const auto& [to,from]:copies) {
        const VkDeviceSize size=to->get_create_info().size;
        if(first && !slices.empty()) {
            for(const auto& slice:slices)
                if(slice.dstOffset+slice.size>size || slice.srcOffset+slice.size>from->get_create_info().size)throw std::runtime_error("GPU GS: state copy larger than its buffers");
            cmd->copy_buffer(*to,*from,slices.data(),slices.size());
        } else if(first) {
            if(vram_used>size || vram_used>from->get_create_info().size)throw std::runtime_error("GPU GS: state copy larger than its buffers");
            cmd->copy_buffer(*to,0,*from,0,vram_used);
        } else {
            if(size!=from->get_create_info().size)throw std::runtime_error("GPU GS: state copy between buffers of different sizes");
            cmd->copy_buffer(*to,*from);
        }
        first=false;
    }
    if(started)device.register_time_interval("GPU",std::move(started),cmd->write_timestamp(VK_PIPELINE_STAGE_2_COPY_BIT),tag);
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT);
    Vulkan::Semaphore done;
    device.submit_waiting(cmd,1,&wait,VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,1,&done);
    return done;
}
}

void GpuGsBackend::keepState(unsigned slot,unsigned taker_samples) {
    auto& s=*state_;
    const auto& vram=s.gs.get_vram_buffer();const auto& clut=s.gs.get_clut_buffer();
    // Kept as the renderer that takes it holds GS memory: with fewer samples than this one (lighter in-between pictures,
    // 16 beside 32), the single-rate and reference slices and, for each of its samples, this renderer's at the same place
    // (sample_planes.h). Each slot is as large as that: at 8x with lighter in-between pictures 72 MB instead of 136, at 1x
    // 4 MB instead of the 72 that GS memory made for 16 samples took (three slots).
    const unsigned samples=taker_samples?taker_samples:s.samples;
    const VkDeviceSize slice=s.gs.get_vram_size(),size=slice*(samples>1?2+samples:1);
    std::vector<VkBufferCopy> slices;
    if(samples!=s.samples) {
        const auto taken=sample_planes::taken(s.samples,samples);
        if(samples<4 || s.samples<samples || taken.empty())
            throw std::runtime_error("GPU GS: a state with "+std::to_string(s.samples)+" samples per pixel kept for a renderer with "+std::to_string(samples));
        slices.push_back({0,0,2*slice});
        for(unsigned n=0;n<taken.size();++n)slices.push_back({(2+taken[n])*slice,(2+n)*slice,slice});
    }
    std::lock_guard guard(s.kept_lock);
    auto& k=s.kept.at(slot);
    if(!k.vram || k.vram->get_create_info().size!=size) {
        Vulkan::BufferCreateInfo info{};info.domain=Vulkan::BufferDomain::Device;
        info.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        info.size=size;k.vram=s.device->create_buffer(info);
        info.size=clut.get_create_info().size;k.clut=s.device->create_buffer(info);
    }
    k.samples=samples;
    k.written=copyBuffers(*s.device,s.queue,std::move(k.read),{{k.vram.get(),&vram},{k.clut.get(),&clut}},size,"state kept (keepState)",slices);
}

void GpuGsBackend::takeState(const GpuGsBackend& primary,unsigned slot) {
    auto& s=*state_;
    s.gs.flush(); // This renderer's work so far goes first.
    if(s.native)s.native->newFrame();
    auto& p=*primary.state_;
    {
        std::lock_guard guard(p.kept_lock);
        auto& k=p.kept.at(slot);
        if(!k.vram)throw std::runtime_error("GPU GS: no kept state in that slot");
        if(k.samples!=s.samples)
            throw std::runtime_error("GPU GS: a state kept for "+std::to_string(k.samples)+" samples per pixel taken by a renderer with "+std::to_string(s.samples));
        // A slot taken again waits for nothing new: the queue waited for its copy the first time.
        k.read=copyBuffers(*s.device,s.queue,std::move(k.written),{{&s.gs.get_vram_buffer(),k.vram.get()},{&s.gs.get_clut_buffer(),k.clut.get()}},k.vram->get_create_info().size,"state taken (takeState)");
    }
    s.gs.invalidate_vram();
}

void GpuGsBackend::dropKeptStates() {
    std::lock_guard guard(state_->kept_lock);
    for(auto& k:state_->kept)k=State::Kept{};
}

void GpuGsBackend::readFifo(std::span<std::uint8_t> out) {
    if(out.size()%16)throw std::runtime_error("GPU GS: FIFO read size is not a multiple of 16");
    state_->gs.read_transfer_fifo(out.data(),std::uint32_t(out.size()/16));
    // BT2_READBACK_DUMP=<file> (diagnostics): every byte the GS hands back to the game, in order.
    static std::ofstream dump=[] {const char* p=std::getenv("BT2_READBACK_DUMP");return p?std::ofstream(p,std::ios::binary):std::ofstream();}();
    if(dump.is_open())dump.write(reinterpret_cast<const char*>(out.data()),std::streamsize(out.size()));
}

void GpuGsBackend::flush() {endFrame();changeFrame();}

namespace {
// BT2_SAMPLED_REPORT=<flip>[,<flip>...] (diagnostics): after those flips, the share of GS memory words with super-samples
// in the 512 x 448 buffers at blocks 0x0 and 0xE00 (a fight's two frames) and 0x1C00 (its depth, Z24) and in all of GS
// memory.
// BT2_SAMPLED_TRANSFERS=<transfer>[,...] with BT2_GIF_DUMP: the same before those transfers of the dump.
std::vector<unsigned> numberList(const char* name) {
    std::vector<unsigned> list;
    if(const char* text=std::getenv(name))for(const char* at=text;*at;) {list.push_back(unsigned(std::strtoul(at,const_cast<char**>(&at),10)));if(*at==',')++at;else break;}
    return list;
}
void reportSampled(Vulkan::Device& device,const Vulkan::Buffer& vram,std::uint32_t vram_size,unsigned flip,bool transfer) {
    static const std::vector<unsigned> flips=numberList("BT2_SAMPLED_REPORT"),transfers=numberList("BT2_SAMPLED_TRANSFERS");
    const auto& list=transfer?transfers:flips;
    if(std::find(list.begin(),list.end(),flip)==list.end())return;
    Vulkan::BufferCreateInfo info{};info.domain=Vulkan::BufferDomain::CachedHost;info.size=vram_size;info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    auto readback=device.create_buffer(info);
    auto cmd=device.request_command_buffer();
    cmd->barrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_WRITE_BIT,VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
    cmd->copy_buffer(*readback,0,vram,vram_size,vram_size); // The reference plane.
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_HOST_BIT,VK_ACCESS_2_HOST_READ_BIT);
    Vulkan::Fence fence;device.submit(cmd,&fence);fence->wait();
    const auto* words=static_cast<const std::uint32_t*>(device.map_host_buffer(*readback,Vulkan::MEMORY_ACCESS_READ_BIT));
    // A colour word holds samples with the reference ~0; a Z24 word with its low 24 bits set (its top byte stays single).
    const auto share=[&](std::size_t from,std::size_t count,std::uint32_t mask) {
        std::size_t n=0;for(std::size_t w=from;w<from+count;++w)n+=(words[w]&mask)==mask;return 100.0*double(n)/double(count);
    };
    std::fprintf(stderr,"Sampled words %s %u: frames 0x0 %.1f%% and 0xE00 %.1f%%, depth 0x1C00 %.1f%% (Z24), all of GS memory %.1f%%\n",
                 transfer?"before transfer":"after flip",flip,share(0,512*448,~0u),share(0xE00*64,512*448,~0u),share(0x1C00*64,512*448,0xFFFFFFu),
                 share(0,vram_size/4,~0u));
    device.unmap_host_buffer(*readback,Vulkan::MEMORY_ACCESS_READ_BIT);
}
}

void GpuGsBackend::endFrame() {
    if(state_->dumpingGif())state_->dumpRecord('F',std::uint32_t(state_->scanouts));
    state_->gs.flush();++state_->scanouts;
    if(state_->native)state_->native->newFrame();
    if(!state_->second && state_->samples>1)reportSampled(*state_->device,state_->gs.get_vram_buffer(),state_->gs.get_vram_size(),state_->scanouts);
    if(state_->pass_times.is_open())state_->gs.set_timestamp_frame(state_->scanouts);
    if(!state_->second)passLogFlip(state_->scanouts);
    if(state_->memory_hashes.is_open()) {
        std::uint64_t hash=0xCBF29CE484222325ull; // FNV-1a over the words.
        const auto words=readVram();
        for(const std::uint32_t word:words)hash=(hash^word)*0x100000001B3ull;
        state_->memory_hashes<<state_->scanouts<<' '<<std::hex<<hash<<std::dec<<'\n';
        // BT2_GS_MEMORY_DUMP=<flip>[,<flip>...]: with the hashes, GS memory after those flips (<hashes file>-<flip>.gsmem).
        static const std::string dump_flips=std::getenv("BT2_GS_MEMORY_DUMP")?","+std::string(std::getenv("BT2_GS_MEMORY_DUMP"))+",":"";
        if(!dump_flips.empty() && dump_flips.find(","+std::to_string(state_->scanouts)+",")!=std::string::npos)
            std::ofstream(std::string(std::getenv("BT2_GS_MEMORY_HASHES"))+"-"+std::to_string(state_->scanouts)+".gsmem",std::ios::binary)
                .write(reinterpret_cast<const char*>(words.data()),std::streamsize(words.size_bytes()));
    }
    if(state_->pack) {
        copyDrawnPalettes();
        if(!state_->shared_from)state_->pack->startFrame(); // The main renderer's flip starts the pack's frame.
    }
}

void GpuGsBackend::changeFrame() {markFrameChange();state_->device->next_frame_context();}

namespace {void copyPages(Vulkan::Device& device,const Vulkan::Buffer& vram,Vulkan::CommandBuffer& cmd,Vulkan::BufferHandle& buffer,const std::vector<unsigned>& pages);}

void GpuGsBackend::copyDrawnPalettes() {
    auto& s=*state_;
    if(!s.names)return;
    auto& device=*s.device;
    for(const auto& late:s.late_pages)for(const auto& target:s.palette_targets)if(target.late) {
        if(late.before_upload)target.names->takeLatePage(late.page,late.words.data());else target.names->takeDrawnPage(late.page,late.words.data());
    }
    s.late_pages.clear();
    // Finished copies, oldest first, so the newest is what the names keep.
    for(unsigned k=1;k<=s.palette_copies.size();++k) {
        auto& copy=s.palette_copies[(s.next_palette_copy+k)%s.palette_copies.size()];
        if(!copy.pending || !copy.fence->wait_timeout(0))continue;
        const auto hand=[&](const Vulkan::BufferHandle& buffer,const std::vector<unsigned>& pages,bool before_upload) {
            if(pages.empty())return;
            const auto* words=static_cast<const std::uint32_t*>(device.map_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT));
            for(const auto page:pages) {
                const auto* page_words=words+std::size_t(page)*2048;
                bool late=false;
                for(const auto& target:s.palette_targets) {
                    if(target.late)late=true;
                    else if(before_upload)target.names->takeLatePage(page,page_words);
                    else target.names->takeDrawnPage(page,page_words);
                }
                if(late)s.late_pages.push_back({page,before_upload,std::vector<std::uint32_t>(page_words,page_words+2048)});
            }
            device.unmap_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT);
        };
        hand(copy.buffer,copy.pages,false);hand(copy.before_buffer,copy.before_pages,true);
        copy.pages.clear();copy.before_pages.clear();
        copy.pending=false;copy.fence.reset();
    }
    auto pages=s.names->drawnPalettePages();
    auto& copy=s.palette_copies[s.next_palette_copy];
    if(copy.pending)return; // The GPU is three frames behind: this frame's palettes are skipped.
    if(pages.empty() && copy.before_pages.empty())return;
    s.next_palette_copy=(s.next_palette_copy+1)%unsigned(s.palette_copies.size());
    auto cmd=device.request_command_buffer();
    if(!pages.empty())copyPages(device,s.gs.get_vram_buffer(),*cmd,copy.buffer,pages);
    device.submit(cmd,&copy.fence); // Also the fence of the copies made during the frame (submitted before it).
    copy.pages=std::move(pages);copy.pending=true;
}

namespace {
// Pages of GS memory (`vram`'s first 4 MB, laid out as the host lays it) into `buffer` at the same places, for the host.
void copyPages(Vulkan::Device& device,const Vulkan::Buffer& vram,Vulkan::CommandBuffer& cmd,Vulkan::BufferHandle& buffer,const std::vector<unsigned>& pages) {
    if(!buffer) {
        Vulkan::BufferCreateInfo info{};info.domain=Vulkan::BufferDomain::CachedHost;
        info.size=4*1024*1024;info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        buffer=device.create_buffer(info);
    }
    std::vector<VkBufferCopy> regions;regions.reserve(pages.size());
    for(const auto page:pages)regions.push_back({VkDeviceSize(page)*8192,VkDeviceSize(page)*8192,8192});
    cmd.barrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_WRITE_BIT,VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
    cmd.copy_buffer(*buffer,vram,regions.data(),regions.size());
    // For the host's read, and before later copies: the next upload into GS memory must not overwrite these pages while
    // this copy still reads them (found by the synchronization validation, 2026-11-09).
    cmd.barrier(VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_HOST_BIT|VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_HOST_READ_BIT);
}
}

void GpuGsBackend::copyPageBeforeUpload(unsigned page) {
    auto& s=*state_;
    auto& copy=s.palette_copies[s.next_palette_copy];
    // The slot the frame's end submits; while the GPU is three frames behind it is still busy, and the page is not copied.
    if(copy.pending || std::find(copy.before_pages.begin(),copy.before_pages.end(),page)!=copy.before_pages.end())return;
    s.gs.flush(); // The draws so far, the palette's among them, go to the GPU before the copy.
    auto cmd=s.device->request_command_buffer();
    copyPages(*s.device,s.gs.get_vram_buffer(),*cmd,copy.before_buffer,{page});
    s.device->submit(cmd);
    copy.before_pages.push_back(page);
}

void GpuGsBackend::privileged(unsigned index,std::uint64_t value) {
    if(index>14)throw std::runtime_error("GPU GS: privileged register index out of range");
    if(state_->dumpingGif()) {state_->dumpRecord('P',std::uint32_t(index));state_->gif_dump.write(reinterpret_cast<const char*>(&value),8);}
    state_->gs.get_priv_register_state().qwords_lo[index*2]=value; // Same order as the PS2 register block.
}

void GpuGsBackend::submit() {state_->gs.flush();}

void GpuGsBackend::awaitFrameChange() {
    auto& s=*state_;
    std::lock_guard guard(s.frame_change_lock);
    if(auto& fence=s.frame_changes[s.next_frame_change])fence->wait();
}

void GpuGsBackend::markFrameChange() {
    auto& s=*state_;
    std::lock_guard guard(s.frame_change_lock);
    auto& fence=s.frame_changes[s.next_frame_change];
    fence.reset();s.device->submit_empty(Vulkan::CommandBuffer::Type::Generic,&fence);
    s.next_frame_change=(s.next_frame_change+1)%unsigned(s.frame_changes.size());
}

void GpuGsBackend::markGpuPoint() {
    auto& s=*state_;
    Vulkan::Fence fence;s.device->submit_empty(Vulkan::CommandBuffer::Type::Generic,&fence);
    std::lock_guard guard(s.gpu_point_lock);
    s.gpu_point_before=std::move(s.gpu_point);s.gpu_point=std::move(fence);
}

bool GpuGsBackend::gpuPassedPointBefore() const {
    const auto& s=*state_;
    std::lock_guard guard(s.gpu_point_lock);
    return !s.gpu_point_before || s.gpu_point_before->wait_timeout(0);
}

bool GpuGsBackend::gpuPassedPoint() const {
    const auto& s=*state_;
    std::lock_guard guard(s.gpu_point_lock);
    return !s.gpu_point || s.gpu_point->wait_timeout(0);
}

void GpuGsBackend::registerRenderThread(unsigned index) {Util::register_thread_index(index);}

DisplayFrame GpuGsBackend::scanout(unsigned field) {
    vsync(field);
    return readback();
}

std::pair<unsigned,unsigned> GpuGsBackend::vsync(unsigned field) {
    ParallelGS::VSyncInfo info{};
    info.phase=field&1;
    // Read by a copy (readback) or a blit (the window presenter).
    info.dst_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    info.dst_stage=VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    info.dst_access=VK_ACCESS_2_TRANSFER_READ_BIT;
    info.force_progressive=true;info.anti_blur=true;info.high_resolution_scanout=state_->high_resolution;
    info.quad_resolution_scanout=state_->scanout_scale>=4;info.octo_resolution_scanout=state_->scanout_scale>=8;
    info.wide_scanout=state_->scanout_down<state_->scanout_scale;
    const auto result=state_->gs.vsync(info);
    ++state_->vsyncs;
    state_->picture=result.image;
    if(!result.image)return {0,0};
    return {result.image->get_width(),result.image->get_height()};
}

DisplayFrame GpuGsBackend::readback(int held) {
    DisplayFrame frame;
    const auto& picture=held>=0?state_->held.at(unsigned(held)):state_->picture;
    if(!picture)return frame;
    submit(); // Between flips (the in-game menu opens there); the next frame context below waits for it.
    auto& device=*state_->device;
    const auto& image=*picture;
    frame.width=image.get_width();frame.height=image.get_height();
    Vulkan::BufferCreateInfo buffer_info{};
    buffer_info.domain=Vulkan::BufferDomain::CachedHost;
    buffer_info.size=VkDeviceSize(frame.width)*frame.height*4;
    buffer_info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const auto buffer=device.create_buffer(buffer_info);
    auto cmd=device.request_command_buffer();
    cmd->copy_image_to_buffer(*buffer,image,0,{0,0,0},{frame.width,frame.height,1},0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1});
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_HOST_BIT,VK_ACCESS_2_HOST_READ_BIT);
    Vulkan::Fence fence;
    device.submit(cmd,&fence);
    fence->wait();
    const auto* rgba=static_cast<const std::uint32_t*>(device.map_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT));
    frame.bgra.resize(std::size_t(frame.width)*frame.height);
    for(std::size_t i=0;i<frame.bgra.size();++i) { // RGBA8 to the window's BGRA, opaque.
        const auto p=rgba[i];
        frame.bgra[i]=0xFF000000u|((p&0xFF)<<16)|(p&0xFF00)|((p>>16)&0xFF);
    }
    device.unmap_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT);
    markFrameChange();
    device.next_frame_context();
    return frame;
}

DisplayFrame GpuGsBackend::scaledPicture(const DisplayFrame& picture,unsigned width,unsigned height,bool fsr) {
    auto& device=*state_->device;
    auto info=Vulkan::ImageCreateInfo::immutable_2d_image(picture.width,picture.height,VK_FORMAT_B8G8R8A8_UNORM);
    info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;info.initial_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const Vulkan::ImageInitialData data{picture.bgra.data(),0,0};
    const auto source=device.create_image(info,&data);
    Vulkan::ImageHandle scaled;
    Vulkan::BufferCreateInfo buffer_info{};
    buffer_info.domain=Vulkan::BufferDomain::CachedHost;
    buffer_info.size=VkDeviceSize(width)*height*4;
    buffer_info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const auto buffer=device.create_buffer(buffer_info);
    auto cmd=device.request_command_buffer();
    FsrImages fsr_images;
    const Vulkan::Image* result=nullptr;
    if(fsr)result=&scaleFsr(device,*cmd,*source,width,height,fsrSharpness(),fsr_images);
    else {scaleSharp(device,*cmd,*source,width,height,scaled);result=scaled.get();}
    cmd->copy_image_to_buffer(*buffer,*result,0,{0,0,0},{width,height,1},0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1});
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_HOST_BIT,VK_ACCESS_2_HOST_READ_BIT);
    Vulkan::Fence fence;
    device.submit(cmd,&fence);
    fence->wait();
    DisplayFrame frame;frame.width=width;frame.height=height;frame.bgra.resize(std::size_t(width)*height);
    const auto* rgba=static_cast<const std::uint32_t*>(device.map_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT));
    for(std::size_t i=0;i<frame.bgra.size();++i) {const auto p=rgba[i];frame.bgra[i]=0xFF000000u|((p&0xFF)<<16)|(p&0xFF00)|((p>>16)&0xFF);}
    device.unmap_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT);
    return frame;
}

DisplayFrame GpuGsBackend::sidesPicture(const DisplayFrame& picture,unsigned width,unsigned height,int first) {
    auto& device=*state_->device;
    auto info=Vulkan::ImageCreateInfo::immutable_2d_image(picture.width,picture.height,VK_FORMAT_B8G8R8A8_UNORM);
    info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;info.initial_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const Vulkan::ImageInitialData data{picture.bgra.data(),0,0};
    const auto source=device.create_image(info,&data);
    auto window=Vulkan::ImageCreateInfo::immutable_2d_image(width,height,VK_FORMAT_R8G8B8A8_UNORM);
    window.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_STORAGE_BIT;window.initial_layout=VK_IMAGE_LAYOUT_UNDEFINED;
    const auto composed=device.create_image(window);
    Vulkan::ImageHandle small,tiny;
    Vulkan::BufferCreateInfo buffer_info{};
    buffer_info.domain=Vulkan::BufferDomain::CachedHost;buffer_info.size=VkDeviceSize(width)*height*4;buffer_info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const auto buffer=device.create_buffer(buffer_info);
    auto cmd=device.request_command_buffer();
    cmd->image_barrier(*composed,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_2_NONE,0,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    fillSides(device,*cmd,*source,small,tiny,*composed,first,first+int(picture.width));
    cmd->image_barrier(*composed,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    cmd->blit_image(*composed,*source,{first,0,0},{int(picture.width),int(picture.height),1},{0,0,0},{int(picture.width),int(picture.height),1},0,0,0,0,1,VK_FILTER_NEAREST);
    cmd->image_barrier(*composed,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
    cmd->copy_image_to_buffer(*buffer,*composed,0,{0,0,0},{width,height,1},0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1});
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_HOST_BIT,VK_ACCESS_2_HOST_READ_BIT);
    Vulkan::Fence fence;
    device.submit(cmd,&fence);
    fence->wait();
    DisplayFrame frame;frame.width=width;frame.height=height;frame.bgra.resize(std::size_t(width)*height);
    const auto* rgba=static_cast<const std::uint32_t*>(device.map_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT));
    for(std::size_t i=0;i<frame.bgra.size();++i) {const auto p=rgba[i];frame.bgra[i]=0xFF000000u|((p&0xFF)<<16)|(p&0xFF00)|((p>>16)&0xFF);}
    device.unmap_host_buffer(*buffer,Vulkan::MEMORY_ACCESS_READ_BIT);
    return frame;
}

WindowPresenter& GpuGsBackend::windowPresenter(std::function<void(const std::function<void()>&)> around_frame) {
    if(!state_->presenter)
        state_->presenter=std::make_unique<GpuWindowPresenter>(state_->context,state_->device,[this]{
            const auto& from=state_->shown_from?*state_->shown_from->state_:*state_;
            return state_->shown_slot>=0?from.held[unsigned(state_->shown_slot)]:from.picture;
        },std::move(around_frame),[this]{markFrameChange();});
    return *state_->presenter;
}

void GpuGsBackend::closeWindowPresenter() {state_->presenter.reset();}

bool GpuGsBackend::presentPictureOf(const GpuGsBackend& source,std::chrono::steady_clock::duration after,std::chrono::steady_clock::duration late,std::uint64_t tag) {
    return state_->presenter && source.state_->picture && state_->presenter->showPicture(source.state_->picture,after,late,tag);
}
bool GpuGsBackend::presentPictureAt(const GpuGsBackend& source,std::chrono::steady_clock::time_point at,std::chrono::steady_clock::duration late,bool main,std::uint64_t tag,int held) {
    const auto& picture=held>=0?source.state_->held.at(unsigned(held)):source.state_->picture;
    return state_->presenter && picture && state_->presenter->showPictureAt(picture,at,late,main,tag);
}
unsigned GpuGsBackend::picturesDroppedLate() const {return state_ && state_->presenter?state_->presenter->droppedLate():0;}
double GpuGsBackend::videoMemoryUse() const {return state_?deviceLocalUse(*state_->device):0;}
std::string GpuGsBackend::memoryReport() const {
    if(!state_)return {};
    auto& s=*state_;
    Vulkan::HeapBudget heaps[VK_MAX_MEMORY_HEAPS]={};
    s.device->get_memory_budget(heaps);
    const auto& properties=s.device->get_memory_properties();
    std::uint32_t largest=0;
    for(std::uint32_t h=0;h<properties.memoryHeapCount;++h)
        if((properties.memoryHeaps[h].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && properties.memoryHeaps[h].size>properties.memoryHeaps[largest].size)largest=h;
    const auto mib=[](VkDeviceSize bytes){return std::to_string(bytes>>20);};
    VkDeviceSize kept=0;
    {std::lock_guard guard(s.kept_lock);for(const auto& k:s.kept)if(k.vram)kept+=k.vram->get_create_info().size+k.clut->get_create_info().size;}
    return "heap "+mib(heaps[largest].device_usage)+" MiB used (Granite "+mib(heaps[largest].tracked_usage)+", of it "+mib(heaps[largest].recycled_usage)
           +" freed blocks kept), GS memory "+mib(s.gs.get_vram_buffer().get_create_info().size)+" MiB, kept states "+mib(kept)+" MiB, recycled images "
           +mib(s.gs.get_image_slab_size())+" MiB";
}
void GpuGsBackend::skipDrawing(bool skip) {if(state_ && state_->native)state_->native->skipDrawing(skip);}
std::chrono::steady_clock::time_point GpuGsBackend::lastMainPresent() const {return state_ && state_->presenter?state_->presenter->lastMainPresent():std::chrono::steady_clock::time_point{};}
unsigned GpuGsBackend::picturesReplaced() const {return state_ && state_->presenter?state_->presenter->replacedInBetween():0;}

void GpuGsBackend::enableHdTextures(const std::filesystem::path& folder,std::uint64_t budget_bytes,GsTextureNames& names,bool playstation_buttons,
                                    const std::filesystem::path& overrides) {
    if(!budget_bytes) {
        // The largest device-local heap's room left (VK_EXT_memory_budget), halved: the rest for the renderer and others.
        auto& device=*state_->device;
        Vulkan::HeapBudget heaps[VK_MAX_MEMORY_HEAPS]{};device.get_memory_budget(heaps);
        const auto& properties=device.get_memory_properties();
        std::uint64_t room=0;
        for(std::uint32_t h=0;h<properties.memoryHeapCount;++h)
            if((properties.memoryHeaps[h].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heaps[h].budget_size>heaps[h].device_usage)
                room=std::max<std::uint64_t>(room,heaps[h].budget_size-heaps[h].device_usage);
        budget_bytes=std::clamp<std::uint64_t>(room/2,256ull<<20,8ull<<30);
    }
    state_->pack=std::make_shared<HdTexturePack>(*state_->device,folder,budget_bytes,playstation_buttons,overrides);
    replaceTextures(names);
}

void GpuGsBackend::shareHdTextures(const GpuGsBackend& primary,GsTextureNames& names,bool late_palettes) {
    if(!primary.state_->pack)return;
    state_->pack=primary.state_->pack;
    primary.state_->palette_targets.push_back({&names,late_palettes}); // Drawn palettes from the primary's copies.
    state_->shared_from=const_cast<GpuGsBackend*>(&primary);
    if(primary.state_->names)names.shareHashesWith(*primary.state_->names); // It names the same textures.
    replaceTextures(names);
}

void GpuGsBackend::dumpTexture(GsTextureNames& names,std::uint64_t tex0,const std::string& name) {
    if(!state_->dumped.insert(name).second)return;
    const auto pixels=names.pixels(tex0);
    if(pixels.empty())return;
    const unsigned width=1u<<((tex0>>26)&15),height=1u<<((tex0>>30)&15);
    // Uncompressed 32-bit TGA, rows from the top.
    std::uint8_t header[18]{};
    header[2]=2;header[12]=std::uint8_t(width);header[13]=std::uint8_t(width>>8);
    header[14]=std::uint8_t(height);header[15]=std::uint8_t(height>>8);header[16]=32;header[17]=0x28;
    std::ofstream out(state_->dump_folder/(name+".tga"),std::ios::binary);
    out.write(reinterpret_cast<const char*>(header),sizeof header);
    for(const std::uint32_t p:pixels) {
        const char bgra[4]{char((p>>16)&0xFF),char((p>>8)&0xFF),char(p&0xFF),char(p>>24)};
        out.write(bgra,4);
    }
}

void GpuGsBackend::replaceTextures(GsTextureNames& names) {
    if(!state_->names) {state_->names=&names;state_->palette_targets.push_back({&names,false});}
    names.on_late_upload=[this](unsigned page){copyPageBeforeUpload(page);};
    state_->gs.texture_replacement=[this,&names](const ParallelGS::TextureDescriptor& desc)->Vulkan::ImageHandle {
        const auto name=names.name(desc.tex0.bits,desc.texa.bits);
        if(!name)return {};
        // A drawn palette overwritten later in the frame, before a copy of it as drawn came back (gs_texture_names.h): the
        // original is drawn.
        if(name->palette_unknown) {++state_->pack->palettes_unknown;return {};}
        // As older PCSX2 versions named it (the used palette entries), then as newer ones do (the whole palette).
        const auto key=[&](std::uint64_t palette){return HdTexturePack::Key{name->texture,palette,name->format,name->has_palette};};
        bool loading=false;
        const auto look=[&](std::uint64_t palette){const auto found=state_->pack->find(key(palette));loading=loading || found.loading;return found.image;};
        const auto* image=name->has_palette?look(name->palette_used):nullptr;
        if(!image)image=look(name->palette);
        // A palette the game drew (the fighters' lit bodies) without a file of its own: the closest lit
        // variant (step 9), chosen once per palette.
        if(!image && !loading && name->has_palette && name->palette_drawn) {
            const auto at=std::make_pair(name->texture^(std::uint64_t(name->format)*0x9E3779B97F4A7C15ull),name->palette);
            auto chosen=state_->variants.find(at);
            if(chosen==state_->variants.end()) {
                if(const auto colours=names.colours(desc.tex0.bits,desc.texa.bits)) {
                    const auto choice=state_->pack->closest(name->texture,name->format,*colours);
                    if(choice.loading)loading=true;
                    else {
                        if(state_->variants.size()>=4096)state_->variants.clear();
                        chosen=state_->variants.emplace(at,choice.key).first;
                    }
                }
            }
            if(chosen!=state_->variants.end() && chosen->second)image=look(chosen->second->palette);
        }
        if(!image && loading)state_->gs.texture_replacement_pending=true; // The original is not kept meanwhile.
        if(!image && !loading && !state_->dump_folder.empty())dumpTexture(names,desc.tex0.bits,name->has_palette?name->textUsed():name->text());
        if(!image && !loading && state_->missing_marker)return state_->missing_marker;
        return image?image->handle:Vulkan::ImageHandle{};
    };
    // BT2_TEXTURE_DUMP=<folder> (a diagnostic): each texture the pack has no replacement for is written once, by its
    // name, as a TGA (the main renderer's only), to see which pieces of a screen are still the original's.
    if(const char* folder=std::getenv("BT2_TEXTURE_DUMP"); folder && !state_->shared_from) {
        state_->dump_folder=folder;std::filesystem::create_directories(state_->dump_folder);
    }
    // BT2_HD_SHOW_MISSING=1 (a diagnostic): a texture the pack has no replacement for is drawn magenta, so a
    // picture shows which areas are still the original's.
    if(std::getenv("BT2_HD_SHOW_MISSING") && !state_->missing_marker) {
        const std::uint8_t magenta[8]{0x1F,0xF8,0x1F,0xF8,0,0,0,0}; // One BC1 block, both colours 0xF81F.
        const Vulkan::ImageInitialData initial{magenta,0,0};
        state_->missing_marker=state_->device->create_image(Vulkan::ImageCreateInfo::immutable_2d_image(4,4,VK_FORMAT_BC1_RGBA_UNORM_BLOCK),&initial);
    }
}

void GpuGsBackend::enableTimestamps() {
    ParallelGS::DebugMode mode;mode.timestamps=true;
    state_->gs.set_debug_mode(mode);state_->timestamps=true;
}

std::string GpuGsBackend::timestampSummary() const {
    if(!state_ || !state_->timestamps)return {};
    // The main renderer per frame; the second renderer per picture it scanned out.
    const unsigned count=state_->second?state_->vsyncs:state_->scanouts;
    if(!count)return {};
    static constexpr const char* names[]{"host to VRAM","VRAM copies","palettes","texture uploads","triangle setup","binning","shading","readback","scanout","native passes"};
    double total=0;std::string parts;
    for(int n=0;n<int(ParallelGS::TimestampType::Count);++n) {
        const double ms=state_->gs.get_accumulated_timestamps(ParallelGS::TimestampType(n))*1000/count;total+=ms;
        char text[64];std::snprintf(text,sizeof text,"%s%s %.3f",parts.empty()?"":", ",names[n],ms);parts+=text;
    }
    char head[128];std::snprintf(head,sizeof head,state_->second?"GPU time per in-between picture (%u pictures): %.3f ms: ":"GPU time per frame (%u frames): %.3f ms: ",count,total);
    return head+parts;
}

std::string GpuGsBackend::intervalSummary() const {
    if(!state_ || state_->second || !gpuIntervals())return {};
    std::string out;
    state_->device->timestamp_log([&](const std::string& tag,const Vulkan::TimestampIntervalReport& r) {
        char line[200];std::snprintf(line,sizeof line,"%sGPU interval %s: %.3f ms each, %.2f per frame context",out.empty()?"":"\n",tag.c_str(),r.time_per_accumulation*1000,r.accumulations_per_frame_context);
        out+=line;
    });
    return out;
}

std::string GpuGsBackend::nativePassSummary() const {return state_ && state_->native?state_->native->summary():std::string();}

HdTexturePack* GpuGsBackend::hdTexturePack() {return state_?state_->pack.get():nullptr;}

std::string GpuGsBackend::hdTextureSummary() const {
    if(!state_ || !state_->pack)return {};
    const auto& p=*state_->pack;
    return "HD textures: "+std::to_string(p.names())+" in the pack ("+std::to_string(p.duplicates)+" duplicate names), "
        +std::to_string(p.found)+" draws replaced, "+std::to_string(p.missing)+" without a replacement; "+std::to_string(p.variants_chosen)+" drawn palettes by a lit variant, "
        +std::to_string(p.variants_too_far)+" with none near enough, "+std::to_string(p.palettes_unknown)+" draws of a palette drawn and overwritten left original, "+std::to_string(p.read_ahead)+" variants read ahead; "+std::to_string(p.loaded)+" loaded, "
        +std::to_string(p.late)+" not ready at their first draw, "+std::to_string(p.evicted)+" dropped for the budget, "+std::to_string(p.refused)+" files refused; peak "+std::to_string(p.peak_bytes>>20)+" MB of a budget of "+std::to_string(p.budget()>>20)+" MB; reading "+std::to_string(int(p.read_seconds*1000))+" ms (all readers), making images "+std::to_string(int(p.image_seconds*1000))+" ms";
}
