// GS rendering on the GPU through paraLLEl-GS (docs/plans/graphics/GPU_RENDERING_PLAN.md).
// Built only with BT2_GPU_GS; Vulkan and Granite stay behind this interface.
#pragma once
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <vector>
#include <string>
#include <utility>

struct DisplayFrame;
class GsTextureNames;
class WindowPresenter;

class HdTexturePack;

class GpuGsBackend {
public:
    GpuGsBackend();
    ~GpuGsBackend();
    // Creates the Vulkan device and the GS; throws a named error when no usable device exists.
    // `super_sampling` (1, 2, 4, 8, 16 or 64 samples per pixel): with 4 or more the scanout is at twice the
    // resolution, built from the samples (docs/plans/graphics/IMAGE_QUALITY_PLAN.md). 64 ("8x") is drawn where the
    // graphics card has subgroups of 64 lanes (tools/graphics/gpu/parallel_gs_64_samples.patch), else 16.
    void init(unsigned super_sampling=1);
    // Whether init (or initShared) finished: a device and a GS to draw with.
    bool ready() const {return state_!=nullptr;}
    // A second renderer on `primary`'s device (the in-between pictures of 60 fps battles), with its own
    // GS state; its pictures can be shown in `primary`'s window (showPictureOf).
    // `graphics_queue`: its work on the graphics queue rather than beside it on the async compute queue (120 and 240
    // pictures a second, initShared).
    void initShared(GpuGsBackend& primary,unsigned super_sampling=1,bool graphics_queue=false);
    // The window shows `source`'s last scanout (null or this: its own).
    void showPictureOf(const GpuGsBackend* source);
    // The most the scanout magnifies the game's picture, 2, 4 or 8: with 16 samples four times is one sample per pixel
    // (tools/graphics/gpu/parallel_gs_quad_scanout.patch), with 64 eight times (parallel_gs_64_samples.patch); fewer
    // samples stop at twice. `down`: with 32 samples at eight times, four times down instead (each pixel one sample:
    // parallel_gs_wide_scanout.patch), for a screen under four times the game's height; 0 for `most`. From the next
    // scanout, any thread.
    void setScanoutScale(unsigned most,unsigned down=0);
    // The samples per pixel while the game runs (the in-game menu's "Resolution"), on the thread that makes this
    // renderer's calls. GS memory is made for the samples at the start (paraLLEl-GS's dynamic super-sampling) and made
    // larger when more are asked (GSRenderer::grow_vram); more than the graphics card draws are drawn as its most (said in
    // the log). The samples start again from the game's pixels and fill in as the game draws. Returns the samples drawn.
    unsigned setSuperSampling(unsigned super_sampling);
    unsigned superSampling() const; // The samples per pixel drawn now.
    // Pictures kept for showing later (the delayed pictures of 60 fps battles): the last scanout into one of
    // held_slots slots, and the window shows `source`'s held picture in `slot` (showHeld with slot -1: its
    // last scanout again, as showPictureOf).
    static constexpr unsigned held_slots=4;
    void holdPicture(unsigned slot);
    void showHeld(const GpuGsBackend* source,int slot);
    // From `source`'s own thread: its last picture shown in this renderer's window `after` the last picture of the
    // game's own was presented, left out when more than `late` behind that (GpuWindowPresenter::showPicture; the
    // window's layout as last shown). False without a window.
    bool presentPictureOf(const GpuGsBackend& source,std::chrono::steady_clock::duration after,
                          std::chrono::steady_clock::duration late=std::chrono::steady_clock::duration::max(),std::uint64_t tag=0);
    // From `source`'s own thread: its last picture, or the one it holds in `held` (holdPicture), presented at `at`
    // (GpuWindowPresenter::showPictureAt). False without a window.
    bool presentPictureAt(const GpuGsBackend& source,std::chrono::steady_clock::time_point at,std::chrono::steady_clock::duration late,bool main,std::uint64_t tag,int held=-1);
    unsigned picturesDroppedLate() const; // The window's in-between pictures left out as late.
    std::chrono::steady_clock::time_point lastMainPresent() const; // The window's last main picture (GpuWindowPresenter::lastMainPresent).
    double videoMemoryUse() const; // The share of the video memory's budget in use (the largest device-local heap; 0 when unknown).
    // BT2_MEMORY_REPORT (diagnostics): the largest device-local heap's use in MiB (the device's, Granite's, and of that the
    // freed blocks Granite keeps for reuse) and this renderer's GS memory and kept states.
    std::string memoryReport() const;
    void skipDrawing(bool skip); // NativePasses::skipDrawing: render passes followed, not drawn.
    unsigned picturesReplaced() const;    // The window's in-between pictures replaced by newer ones while waiting.
    // GIF data in 128-bit units, as the GIF receives it on PATH3.
    void transfer(std::span<const std::uint8_t> data);
    // A picture resampled as the window resamples one it shows at another size by less than twice (present_scale.h), or
    // by FSR 1 (present_fsr.h), read back: for the filters' tests.
    DisplayFrame scaledPicture(const DisplayFrame& picture,unsigned width,unsigned height,bool fsr=false);
    // A window of `width` x `height` with `picture` copied to its columns from `first` (as wide as the picture, the same
    // height) and the bars beside it filled as the window fills them (present_sides.h), read back: for its test.
    DisplayFrame sidesPicture(const DisplayFrame& picture,unsigned width,unsigned height,int first);
    // Completes queued work and returns GS memory (4 MB, GS address order) for comparison.
    std::span<const std::uint32_t> readVram();
    // The renderer's state on the GPU (GS memory with its super-samples, and the CLUT) kept in one of
    // kept_slots slots after a flush (keepState; three, as the in-between pictures may run a frame behind), and a second renderer on the same device set to a kept state
    // (takeState; its cached textures are dropped): the in-between pictures of 60 fps battles start from
    // the main renderer's state. Copies on the GPU in submission order; neither waits for the GPU
    // (tools/graphics/gpu/parallel_gs_vram_backup.patch).
    static constexpr unsigned kept_slots=3;
    // `taker_samples`: the samples per pixel of the renderer that will take it, if fewer than this one's (0: as many).
    void keepState(unsigned slot,unsigned taker_samples=0);
    // The kept slots' memory given back (half of GS memory each, 264 MB at 8x), once no second renderer takes them.
    void dropKeptStates();
    // The slot must have been kept for this renderer's samples per pixel (keepState's taker_samples).
    void takeState(const GpuGsBackend& primary,unsigned slot);
    // The next quadwords of the local->host transfer the last TRXDIR started (zero past its end).
    void readFifo(std::span<std::uint8_t> out);
    // Submits queued work at a frame boundary (each flip) and advances the frame context: endFrame, then changeFrame,
    // which alone needs every other renderer on the device to stand still with no command buffer open.
    void flush();
    void endFrame();
    void changeFrame();
    // Before a frame change of the device (flush, readback, a picture shown in the window): waits for the GPU
    // work that Granite's frame change waits for while it holds the device's lock (the frame context it
    // reuses: 7 changes back), so that wait stops no other thread. markFrameChange, right before the change itself
    // (where the other renderers stand still), marks the end of the frame's work for that wait: marked any earlier, the
    // other renderers' work submitted after it in the same frame context was not waited for (3 ms at each flip of
    // headless runs, where the GPU is behind; 2026-11-02).
    // Two frame changes from different threads whose waits come between each other's marks find the slot already
    // waited for, and Granite then waits itself.
    void awaitFrameChange();
    void markFrameChange();
    // A point on the GPU after the work submitted so far (an empty submission with a fence on the graphics queue, where
    // the scanouts go), and whether the GPU has passed the last point marked (true when none was): the 120 and 240 fps
    // pictures after a frame's first are drawn only into the GPU's idle time, and a fight whose frames the GPU does not
    // finish in time lowers its frame rate (in_between_frames.cpp, probe/entry_probe.cpp). Any thread.
    void markGpuPoint();
    bool gpuPassedPoint() const;
    bool gpuPassedPointBefore() const; // The point marked before the last (true when none was): one picture in flight.
    // Submits the work taken so far without ending the frame. Between flips the renderer holds a command
    // buffer, and the device's next frame context (a readback, the window presenter) waits for it.
    void submit();
    // Called once on a GS thread (gs/gpu/gs_render_thread.h): the main renderer's (index 0) records with
    // the game thread's command pools, which the two use one at a time; a second renderer's has index 1.
    static void registerRenderThread(unsigned index);
    // Privileged register by its index in the 0x12000000 block (address offset / 16).
    void privileged(unsigned index,std::uint64_t value);
    // Scans out the displayed circuits for one field and reads the image back (empty when nothing is displayed).
    DisplayFrame scanout(unsigned field);
    // Scans out the displayed circuits for one field and keeps the image: its size, {0, 0} when nothing
    // is displayed. readback() copies the kept image to the processor; the window presenter shows it.
    std::pair<unsigned,unsigned> vsync(unsigned field);
    DisplayFrame readback(int held=-1); // `held`: the picture held in that slot (holdPicture) instead of the last.
    // Shows pictures in a window on this device (host/window_presenter.h), on a thread of its own that runs
    // each of its frames through `around_frame` (gpu_window_presenter.h); made at the first call.
    WindowPresenter& windowPresenter(std::function<void(const std::function<void()>&)> around_frame);
    void closeWindowPresenter(); // Stops its thread (before what around_frame uses goes).
    // HD textures (docs/plans/graphics/HD_TEXTURES_PLAN.md): each texture the renderer caches is named by
    // `names` (kept in step with the renderer by the GS sink) and drawn with the pack's replacement when
    // it has one. The summary line says what was found, loaded and dropped. `budget_bytes` 0: half of the video
    // memory the card has free now (at least 256 MB, at most 8 GB). `playstation_buttons`: the pack's
    // PlayStation button art (else its Xbox art).
    void enableHdTextures(const std::filesystem::path& pack,std::uint64_t budget_bytes,GsTextureNames& names,bool playstation_buttons=true,
                          const std::filesystem::path& overrides={});
    std::string hdTextureSummary() const;
    std::string nativePassSummary() const; // gs/gpu/native/native_passes.h
    HdTexturePack* hdTexturePack(); // The pack (null without one), for tests.
    // The second renderer draws with `primary`'s pack (one copy in video memory), named by its own `names`;
    // `late_palettes`: it draws each frame after the primary's flip, so the palettes the primary drew reach
    // it one flip late (else at once, for a renderer that draws a frame while the primary does).
    void shareHdTextures(const GpuGsBackend& primary,GsTextureNames& names,bool late_palettes);
    // GPU time by the renderer's stages (paraLLEl-GS timestamps), switched on before the first transfer;
    // the summary gives milliseconds per frame (per flush).
    void enableTimestamps();
    std::string timestampSummary() const;
    // BT2_GPU_TIMESTAMPS: the named GPU intervals on the device (state copies, the window's pictures), main renderer only.
    std::string intervalSummary() const;
private:
    void copyDrawnPalettes(); // After a flush: the drawn palettes back to the texture names.
    void copyPageBeforeUpload(unsigned page); // GsTextureNames::on_late_upload.
    void replaceTextures(GsTextureNames& names);
    void dumpTexture(GsTextureNames& names,std::uint64_t tex0,const std::string& name); // BT2_TEXTURE_DUMP.
    void peek(); // BT2_GS_PEEK.
    struct State;
    std::unique_ptr<State> state_;
};
