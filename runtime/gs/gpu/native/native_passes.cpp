#include "gs/gpu/native/native_passes.h"
#include "gs/gpu/native/native_pass.h"
#include "gs/gpu/native/effect_settings.h"
#include "device.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <set>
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
bool noDistanceBlur() {return effectSettings().dof_strength==0;}
bool farIdsUnread() {return effectSettings().dof_strength==0 && !effectSettings().depth_tint;}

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
    // The outline's darkening by its band in the frame's alpha (Cd - Cs x Ad), blended per sample as the renderer blends
    // it, in about a third of its time at 8x (ink_darken.cpp); on.
    NativePass{"ink-darken",always,inkDarkenDraw,inkDarken},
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
    NativePass{"glare-off",glareLeftOut,glareDraw,glareOff,true},
    // The tint by depth left out, with the setting "Depth tint: Off" (depth_tint.cpp).
    NativePass{"depth-tint-off",depthTintLeftOut,depthTintDraw,depthTintOff,true},
    // The depth of field's blends back left out with "Distance blur: Off", where its weights are 0 (blends_left_out.cpp).
    NativePass{"distance-blur-off",noDistanceBlur,dofBlendDraw,distanceBlurOff,true},
    // The ids written into the depth buffer's top byte at the far plane left out with "Distance blur: Off" and "Depth
    // tint: Off", which read that byte (blends_left_out.cpp).
    NativePass{"far-ids-off",farIdsUnread,farIdsDraw,farIdsOff,true},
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

// BT2_PASS_LOG=<file> (diagnostics): each render pass the main renderer is about to draw, in order, with the flips between
// them (passLogFlip): its frame buffer, the primitives' blends, textures and screen area, and the native pass that took it.
std::mutex pass_log_lock;
std::ofstream& passLog() {static std::ofstream out=[] {const char* p=std::getenv("BT2_PASS_LOG");return p?std::ofstream(p):std::ofstream();}();return out;}
void logPass(const NativeRenderPass& pass,const char* taken) {
    using namespace ParallelGS;
    const auto& rp=pass.rp;
    std::set<std::string> kinds;double area=0;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        const auto& s=rp.states[prim.state&((1u<<STATE_INDEX_BIT_COUNT)-1u)];
        const unsigned b=s.blend_mode;
        char text[160];
        const bool textured=(s.combiner&COMBINER_TME_BIT)!=0;
        const unsigned t=prim.tex&((1u<<TEX_TEXTURE_INDEX_BITS)-1u);
        std::snprintf(text,sizeof text,"%s%s abe%u %u%u%u%u msk %x z%u%u",(prim.state&(1u<<STATE_BIT_SPRITE))?"sprite":"tri",
            textured?"":" untex",(b&BLEND_MODE_ABE_BIT)?1u:0u,(b>>BLEND_MODE_A_MODE_OFFSET)&3u,(b>>BLEND_MODE_B_MODE_OFFSET)&3u,(b>>BLEND_MODE_C_MODE_OFFSET)&3u,
            (b>>BLEND_MODE_D_MODE_OFFSET)&3u,prim.fbmsk,(prim.state>>STATE_BIT_Z_TEST)&1u,(prim.state>>STATE_BIT_Z_WRITE)&1u);
        std::string kind(text);
        // A depth-tested sprite's depth (flat): its second vertex's.
        if((prim.state&(1u<<STATE_BIT_SPRITE)) && (prim.state&(1u<<STATE_BIT_Z_TEST))) {
            char z[32];std::snprintf(z,sizeof z," at %x",unsigned(pass.positions[3*n+1].z));kind+=z;
        }
        if(textured && t<rp.num_textures) {
            char tex[64];std::snprintf(tex,sizeof tex," tex %x/%u",unsigned(pass.tex0[t].TBP0),unsigned(pass.tex0[t].PSM));kind+=tex;
        }
        kinds.insert(kind);
        const auto& p=pass.positions;
        const int verts=(prim.state&(1u<<STATE_BIT_SPRITE))?2:3;
        float x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f;
        for(int v=0;v<verts;++v) {x0=std::min(x0,float(p[3*n+v].pos.x)/16);y0=std::min(y0,float(p[3*n+v].pos.y)/16);x1=std::max(x1,float(p[3*n+v].pos.x)/16);y1=std::max(y1,float(p[3*n+v].pos.y)/16);}
        x0=std::max(x0,float(prim.bb.x));y0=std::max(y0,float(prim.bb.y));x1=std::min(x1,float(prim.bb.z)+1);y1=std::min(y1,float(prim.bb.w)+1);
        if(x1>x0 && y1>y0)area+=double(x1-x0)*double(y1-y0)*(verts==3?0.5:1.0);
    }
    const auto& fb=rp.instances[0].fb.frame.desc;
    std::lock_guard hold(pass_log_lock);
    auto& out=passLog();
    out<<"pass fb "<<std::hex<<unsigned(fb.FBP)<<std::dec<<" psm "<<unsigned(fb.PSM)<<" w "<<unsigned(fb.FBW)<<" prims "<<rp.num_primitives
       <<" area "<<int(area/(512.0*448.0)*100)/100.0<<" rate "<<rp.instances[0].sampling_rate_x_log2<<rp.instances[0].sampling_rate_y_log2;
    if(*taken)out<<" native "<<taken;
    out<<'\n';
    for(const auto& k:kinds)out<<"    "<<k<<'\n';
}
}

void passLogFlip(unsigned flip) {
    if(!passLog().is_open())return;
    std::lock_guard hold(pass_log_lock);passLog()<<"flip "<<flip<<'\n';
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
    std::atomic<bool> new_frame{false}; // newFrame: zero_alpha emptied before the next render pass.
    // The passes running, in order: taken at the start and at each frame (newFrame, with the GS thread drained), so a draw's
    // kind (asked at most draws: a tenth of the second renderer's GS thread when each asked the settings) reads no settings.
    std::array<std::uint8_t,passes.size()> running{};std::size_t running_count=0;
    void refresh() {running_count=0;for(std::size_t n=0;n<passes.size();++n)if(::running(forced,n))running[running_count++]=std::uint8_t(n);}
};

NativePasses::NativePasses(ParallelGS::GSInterface& gs,Vulkan::Device& device):state_(std::make_unique<State>(gs,device)) {
    state_->forced=forcedPasses();state_->refresh();
    // Hooked even with no pass enabled: skipDrawing uses the hook.
    static std::atomic<ParallelGS::GSInterface*> logged{nullptr};
    if(std::getenv("BT2_PASS_LOG")) {ParallelGS::GSInterface* none=nullptr;logged.compare_exchange_strong(none,&gs);}
    gs.native_render_pass=[state=state_.get(),gs_at=&gs](const NativeRenderPass& pass) {
        if(state->skip.load(std::memory_order_relaxed))return true;
        auto& context=state->context;
        if(state->new_frame.exchange(false,std::memory_order_relaxed))context.zero_alpha.clear();
        const auto zero_before=context.zero_alpha;
        followAlpha(pass,context);
        int taken=-1;
        for(std::size_t r=0;r<state->running_count;++r) {
            const std::size_t n=state->running[r];
            if(passes[n].run(pass,context)) {++state->runs[n];taken=int(n);break;}
        }
        if(taken>=0 && passes[std::size_t(taken)].leaves_out)context.zero_alpha=zero_before;
        if(logged.load()==gs_at)logPass(pass,taken<0?"":passes[std::size_t(taken)].name);
        return taken>=0;
    };
    // A draw's kind: 1 + the first running pass it may belong to, 0 for none.
    gs.native_draw_kind=[state=state_.get()](const ParallelGS::RegisterState& registers)->std::uint32_t {
        for(std::size_t r=0;r<state->running_count;++r)if(passes[state->running[r]].draws(registers))return std::uint32_t(state->running[r]+1);
        return 0;
    };
    state_->hooked=&gs;
}

NativePasses::~NativePasses() {
    if(!state_->hooked)return;
    state_->hooked->native_render_pass=nullptr;state_->hooked->native_draw_kind=nullptr;
}

void NativePasses::skipDrawing(bool skip) {state_->skip=skip;}
void NativePasses::newFrame() {state_->new_frame=true;state_->refresh();}

std::string NativePasses::summary() const {
    std::string text;
    for(std::size_t n=0;n<passes.size();++n) {
        if(!state_->runs[n])continue;
        text+=(text.empty()?"Native passes: ":", ")+std::string(passes[n].name)+" "+std::to_string(state_->runs[n].load());
    }
    return text;
}
