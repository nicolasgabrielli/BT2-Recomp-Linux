// One native pass (native_passes.h): its name for BT2_NATIVE_PASSES, whether it runs by default, whether a draw may
// belong to its sequence (by the GS registers as the draw starts: paraLLEl-GS then keeps such draws in render passes
// of their own), and the function that checks a render pass and, when it recognises it, records its work
// (GSInterface::record_native_work).
#pragma once
#include "gs_interface.hpp"
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

using NativeRenderPass=ParallelGS::GSInterface::NativeRenderPass;

// The samples per pixel of a sampling rate whose layout the passes that place samples know (shaders/sample_grid.h): an
// ordered grid (1, 4, 16 or 64: the x and y rates equal) or 32 as a checkerboard on the 8 x 8 grid (x rate 2, y rate 3).
// 0 for any other layout.
inline std::uint32_t gridSamples(std::uint32_t x_log2,std::uint32_t y_log2) {
    if(x_log2==y_log2 && x_log2<=3)return 1u<<(x_log2+y_log2);
    return x_log2==2 && y_log2==3?32u:0u;
}

// What a pass's work may use besides GS memory: the renderer's device and a scratch buffer of its own (one per
// renderer, reused: the renderer's work is ordered on its queue).
struct NativeContext {
    ParallelGS::GSInterface& gs;
    Vulkan::Device& device;
    Vulkan::BufferHandle scratch_buffer;
    const Vulkan::Buffer& scratch(VkDeviceSize bytes);
    // Buffers (FBP, in pages) whose alpha is known to be 0 where the game reads it, from one frame's render passes so far
    // (followAlpha, blends_left_out.cpp); emptied at each flip and state taken.
    std::vector<std::uint32_t> zero_alpha;
};

struct NativePass {
    const char* name;
    // Whether it runs without BT2_NATIVE_PASSES naming it: asked at every render pass and draw, so passes that follow
    // the player's effect settings (effect_settings.h) start and stop as those change.
    bool (*wanted)();
    bool (*draws)(const ParallelGS::RegisterState& registers);
    bool (*run)(const NativeRenderPass& pass,NativeContext& context);
    bool leaves_out=false; // Its run records nothing: the render pass is left out (GS memory as before it).
};

// GSInterface::record_native_work for a pass named `name`: with BT2_GPU_TIMESTAMPS also timed on the GPU under that name
// (GpuGsBackend::intervalSummary).
void recordNative(NativeContext& context,const char* name,const std::function<void(Vulkan::CommandBuffer&)>& record);

// A compute program of one of the passes' shaders: `buffers` storage buffers at set 0, bindings 0 on, then
// `uniforms` uniform buffers, then `textures` combined image samplers, `push_bytes` of push constants and
// `spec_constants` specialization constants from id 0 (the build has no shader reflection).
Vulkan::Program* nativeComputeProgram(Vulkan::Device& device,std::span<const std::uint32_t> spirv,unsigned buffers,unsigned push_bytes,unsigned uniforms=0,unsigned textures=0,unsigned spec_constants=0);

// The passes (one file each).
bool alphaFillDraw(const ParallelGS::RegisterState& registers); // alpha_fill.cpp
bool alphaFill(const NativeRenderPass& pass,NativeContext& context);
bool inkDarkenDraw(const ParallelGS::RegisterState& registers); // ink_darken.cpp
bool inkDarken(const NativeRenderPass& pass,NativeContext& context);
bool inkEdgesDraw(const ParallelGS::RegisterState& registers); // ink_edges.cpp
bool inkEdges(const NativeRenderPass& pass,NativeContext& context);
bool glowDraw(const ParallelGS::RegisterState& registers); // glow.cpp
bool glow(const NativeRenderPass& pass,NativeContext& context);
bool fightersDraw(const ParallelGS::RegisterState& registers); // fighters.cpp
bool fighters(const NativeRenderPass& pass,NativeContext& context);
bool dofWeightDraw(const ParallelGS::RegisterState& registers); // dof_weight.cpp
bool dofWeight(const NativeRenderPass& pass,NativeContext& context);
bool inkBandDraw(const ParallelGS::RegisterState& registers); // ink_band.cpp
bool inkBand(const NativeRenderPass& pass,NativeContext& context);
bool glareDraw(const ParallelGS::RegisterState& registers); // glare.cpp
bool glareOff(const NativeRenderPass& pass,NativeContext& context);
bool alphaToDepthDraw(const ParallelGS::RegisterState& registers); // alpha_to_depth.cpp
bool alphaToDepth(const NativeRenderPass& pass,NativeContext& context);
bool depthTintDraw(const ParallelGS::RegisterState& registers); // depth_tint.cpp
bool depthTintOff(const NativeRenderPass& pass,NativeContext& context);
bool depthShuffleDraw(const ParallelGS::RegisterState& registers); // depth_shuffle.cpp
bool depthShuffle(const NativeRenderPass& pass,NativeContext& context);
bool underwaterDraw(const ParallelGS::RegisterState& registers); // underwater.cpp
bool underwater(const NativeRenderPass& pass,NativeContext& context);
bool dofBlendDraw(const ParallelGS::RegisterState& registers); // blends_left_out.cpp
bool distanceBlurOff(const NativeRenderPass& pass,NativeContext& context);
bool farIdsDraw(const ParallelGS::RegisterState& registers);
bool farIdsOff(const NativeRenderPass& pass,NativeContext& context);
// Follows which buffers hold alpha 0 (NativeContext::zero_alpha) through a render pass drawn as the GS would.
void followAlpha(const NativeRenderPass& pass,NativeContext& context);
