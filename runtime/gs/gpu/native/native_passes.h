// Native passes inside paraLLEl-GS (docs/plans/graphics/HYBRID_RENDERING_PLAN.md). Each render pass the renderer is
// about to draw is offered to the enabled passes in turn; one that recognises it, by what the GS was given (buffers,
// formats, primitives, state), records GPU work of its own that leaves GS memory as the renderer's drawing would, and
// the renderer skips it (tools/graphics/gpu/parallel_gs_native_passes.patch). Anything not recognised in full is
// drawn as before. BT2_NATIVE_PASSES=<name>[,<name>...] (or "none") chooses them for runs; without it, each pass runs
// while the player's effect settings want it (effect_settings.h), checked at every render pass.
#pragma once
#include <memory>
#include <string>
#include <string_view>

namespace ParallelGS {class GSInterface;}
namespace Vulkan {class Device;}

// Whether the pass `name` runs (the settings above).
bool nativePassEnabled(std::string_view name);
// BT2_PASS_LOG: a flip between the render passes logged (native_passes.cpp).
void passLogFlip(unsigned flip);

class NativePasses {
public:
    // Hooks the enabled passes into `gs`, which draws on `device`; nothing when none is enabled.
    NativePasses(ParallelGS::GSInterface& gs,Vulkan::Device& device);
    ~NativePasses();
    std::string summary() const; // How often each pass ran; empty when none did.
    // Every render pass taken as drawn without recording anything, while on: the renderer keeps following the GS (its
    // registers, transfers and palettes) and draws nothing. For a second renderer's frames that only keep it in step
    // (InBetweenFrames' replays): the next picture takes the main renderer's GS memory anyway.
    void skipDrawing(bool skip);
    // A flip, or GS memory taken from another renderer (with the GS thread drained): what the passes followed through the
    // frame's render passes so far (NativeContext::zero_alpha) no longer holds, and the passes that run follow the
    // settings (effect_settings.h) as they are now.
    void newFrame();
private:
    struct State;
    std::unique_ptr<State> state_;
};
