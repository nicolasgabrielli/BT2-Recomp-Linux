#include "gs/gpu/native/native_passes.h"
#include "gs/gpu/native/native_pass.h"
#include "gs/gpu/native/effect_settings.h"
#include "device.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
bool always() {return true;}
bool never() {return false;}
bool outlineEdges() {const auto o=effectSettings().outline.load();return o==Outline::Fine || o==Outline::Thick || o==Outline::AsGame;}
bool outlineBand() {const auto o=effectSettings().outline.load();return o==Outline::Fine || o==Outline::Off;}
bool lighterDof() {return effectSettings().dof_strength<256;}
bool glareLeftOut() {return !effectSettings().glare;}
bool depthTintLeftOut() {return !effectSettings().depth_tint;}

// Every pass, in the order a render pass is offered to them.
constexpr std::array passes{
    // The frame's bytes the game copies from its depth buffer through 16-bit views, per sample (depth_shuffle.cpp): drawn
    // single-sampled by the renderer, the pass dropped the samples of everything drawn before it (the stage); on.
    NativePass{"depth-shuffle",always,depthShuffleDraw,depthShuffle},
    // The ink outline's edges per sample: the game's at 1x, its thickness with smooth edges with super-sampling
    // (docs/plans/graphics/HYBRID_RENDERING_PLAN.md step 2), or thin for the outline "Fine"; with the outlines Fine,
    // Thick and As the game (effect_settings.h).
    NativePass{"ink-edges",outlineEdges,inkEdgesDraw,inkEdges},
    // The frame's alpha (the material ids) copied into the depth buffer's top byte per sample, so the depth keeps its
    // samples for the draws tested against it afterwards (alpha_to_depth.cpp); on.
    NativePass{"alpha-to-depth",always,alphaToDepthDraw,alphaToDepth},
    // The ink outline's band put into the frame's alpha in place of the game's copies: thin with smoothed edges for the
    // outline "Fine", none for "Off" (ink_band.cpp).
    NativePass{"ink-band",outlineBand,inkBandDraw,inkBand},
    // The flat alpha byte written over a rectangle of a frame (the groundwork's check of the hook; the depth of field
    // clears the frame's alpha so): on since 2026-12-06, when the stage kept its samples (depth-shuffle) and the
    // renderer's clears cost 1.2 ms each at 8x, against about 0.1 here. After ink-band: a draw takes the first pass that
    // may draw it, and the outline's band starts with such a clear, which must stay in ink-band's render pass.
    NativePass{"alpha-fill",always,alphaFillDraw,alphaFill},
    // A super attack's glow and the blended layers between its quads, shaded once per game pixel with super-sampling
    // (docs/plans/graphics/HYBRID_RENDERING_PLAN.md step 3); on (the user's decision of 2026-10-27).
    NativePass{"glow",always,glowDraw,glow},
    // The fighters' render passes by the GPU's rasterizer (docs/plans/graphics/NATIVE_FIGHT_RENDERING_PLAN.md step 1):
    // off by default (the user's decision of 2026-11-03). It needs the graphics queue, so with 60 fps it kept the
    // in-between renderer there, ahead of every main picture's work on a GPU with one graphics queue: a main picture
    // on screen 16.7 ms after its flip against 6.9 without it, for about 1 ms of the main renderer's GPU time.
    NativePass{"fighters",never,fightersDraw,fighters},
    // The depth of field's weights scaled by the setting "Distance blur" (docs/plans/graphics/IMAGE_QUALITY_PLAN.md
    // step 5b); at the game's strength the renderer draws the pass.
    NativePass{"dof-weight",lighterDof,dofWeightDraw,dofWeight},
    // The picture under water drawn back through the game's wave from the frame's samples instead of its half-height copy
    // (underwater.cpp); with super-sampling only, on (the user, 2026-11-12: the underwater render low resolution).
    NativePass{"underwater",always,underwaterDraw,underwater},
    // The glare's sum over the frame left out, with the setting "Glare: Off" (glare.cpp).
    NativePass{"glare-off",glareLeftOut,glareDraw,glareOff},
    // The tint by depth left out, with the setting "Depth tint: Off" (depth_tint.cpp).
    NativePass{"depth-tint-off",depthTintLeftOut,depthTintDraw,depthTintOff},
};

// BT2_NATIVE_PASSES: the passes named (comma-separated) run and no others, "none" runs none; names written "-name"
// keep a pass from running. Without it (or for passes it leaves free) each pass runs while it is wanted. 0: not
// running, 1: running, 2: free.
std::array<std::uint8_t,passes.size()> forcedPasses() {
    std::array<std::uint8_t,passes.size()> forced;forced.fill(2);
    const char* setting=std::getenv("BT2_NATIVE_PASSES");
    if(!setting)return forced;
    const std::string_view text(setting);
    if(!text.starts_with('-'))forced.fill(0);
    if(text=="none")return forced;
    for(std::size_t at=0;at<=text.size();) {
        const auto end=std::min(text.find(',',at),text.size());
        auto name=text.substr(at,end-at);
        const bool remove=name.starts_with('-');
        if(remove)name.remove_prefix(1);
        std::size_t n=0;
        while(n<passes.size() && name!=passes[n].name)++n;
        if(n==passes.size())throw std::runtime_error("BT2_NATIVE_PASSES: no native pass named '"+std::string(name)+"'");
        forced[n]=remove?0:1;at=end+1;
    }
    return forced;
}
bool running(const std::array<std::uint8_t,passes.size()>& forced,std::size_t n) {return forced[n]==2?passes[n].wanted():forced[n]==1;}
}

bool nativePassEnabled(std::string_view name) {
    const auto forced=forcedPasses();
    for(std::size_t n=0;n<passes.size();++n)if(name==passes[n].name)return running(forced,n);
    return false;
}

Vulkan::Program* nativeComputeProgram(Vulkan::Device& device,std::span<const std::uint32_t> spirv,unsigned buffers,unsigned push_bytes,unsigned uniforms,unsigned textures,unsigned spec_constants) {
    Vulkan::ResourceLayout layout;
    for(unsigned b=0;b<buffers;++b) {layout.sets[0].storage_buffer_mask|=1u<<b;layout.sets[0].meta[b].array_size=1;}
    for(unsigned b=buffers;b<buffers+uniforms;++b) {layout.sets[0].uniform_buffer_mask|=1u<<b;layout.sets[0].meta[b].array_size=1;}
    for(unsigned b=buffers+uniforms;b<buffers+uniforms+textures;++b) {
        layout.sets[0].sampled_image_mask|=1u<<b;layout.sets[0].fp_mask|=1u<<b;layout.sets[0].meta[b].array_size=1;
    }
    layout.push_constant_size=push_bytes;
    layout.spec_constant_mask=(1u<<spec_constants)-1u;
    return device.request_program(spirv.data(),spirv.size_bytes(),&layout);
}

void recordNative(NativeContext& context,const char* name,const std::function<void(Vulkan::CommandBuffer&)>& record) {
    static const bool timed=std::getenv("BT2_GPU_TIMESTAMPS")!=nullptr;
    if(!timed) {context.gs.record_native_work(record);return;}
    context.gs.record_native_work([&](Vulkan::CommandBuffer& cmd) {
        auto started=cmd.write_timestamp(VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
        record(cmd);
        context.device.register_time_interval("GPU",std::move(started),cmd.write_timestamp(VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT),std::string("native ")+name);
    });
}

const Vulkan::Buffer& NativeContext::scratch(VkDeviceSize bytes) {
    if(!scratch_buffer || scratch_buffer->get_create_info().size<bytes) {
        Vulkan::BufferCreateInfo info{};info.domain=Vulkan::BufferDomain::Device;
        info.size=bytes;info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        scratch_buffer=device.create_buffer(info);
    }
    return *scratch_buffer;
}

struct NativePasses::State {
    explicit State(ParallelGS::GSInterface& gs,Vulkan::Device& device):context{gs,device,{}} {}
    NativeContext context;
    ParallelGS::GSInterface* hooked=nullptr;
    std::array<std::uint8_t,passes.size()> forced{};
    std::array<std::atomic<std::uint64_t>,passes.size()> runs{};
    std::atomic<bool> skip{false}; // skipDrawing.
};

NativePasses::NativePasses(ParallelGS::GSInterface& gs,Vulkan::Device& device):state_(std::make_unique<State>(gs,device)) {
    state_->forced=forcedPasses();
    // Hooked even with no pass enabled: skipDrawing uses the hook.
    gs.native_render_pass=[state=state_.get()](const NativeRenderPass& pass) {
        if(state->skip.load(std::memory_order_relaxed))return true;
        for(std::size_t n=0;n<passes.size();++n)
            if(running(state->forced,n) && passes[n].run(pass,state->context)) {++state->runs[n];return true;}
        return false;
    };
    // A draw's kind: 1 + the first running pass it may belong to, 0 for none.
    gs.native_draw_kind=[state=state_.get()](const ParallelGS::RegisterState& registers)->std::uint32_t {
        for(std::size_t n=0;n<passes.size();++n)if(running(state->forced,n) && passes[n].draws(registers))return std::uint32_t(n+1);
        return 0;
    };
    state_->hooked=&gs;
}

NativePasses::~NativePasses() {
    if(!state_->hooked)return;
    state_->hooked->native_render_pass=nullptr;state_->hooked->native_draw_kind=nullptr;
}

void NativePasses::skipDrawing(bool skip) {state_->skip=skip;}

std::string NativePasses::summary() const {
    std::string text;
    for(std::size_t n=0;n<passes.size();++n) {
        if(!state_->runs[n])continue;
        text+=(text.empty()?"Native passes: ":", ")+std::string(passes[n].name)+" "+std::to_string(state_->runs[n].load());
    }
    return text;
}
