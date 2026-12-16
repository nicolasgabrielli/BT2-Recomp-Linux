// Native pass "distance-blur-off": render passes left out because, with the player's effect settings, drawing them would
// leave GS memory as it is (docs/plans/graphics/SMOOTH_EVERYWHERE_PLAN.md, 2026-12-15: 120 pictures a second at 8x).
//
// With "Distance blur: Off" the depth of field's weight pass (dof_weight.cpp) writes alpha 0 over the whole frame, and the
// game's blends back of its blurred copies, (Cs - Cd) x A + Cd with A the frame's alpha or the copy's (made from that
// frame), return Cd for every sample: at 8x two full-screen passes of 0.39 ms each a picture. Which buffers hold alpha 0
// is followed render pass by render pass (followAlpha): set by the weight pass, kept by copies whose alpha comes from such
// a buffer, dropped by any other write of a buffer's alpha. A blend is left out only when its A is known to be 0.
// GS memory stays equal to the renderer's drawing of them at 1x and 32 samples (hashes after each of 1,500 flips of the
// CPU fight). Left out as well and then dropped: the byte of depth the game writes for the weights and the tint (0.48 ms
// at 8x), which changed the frame at 1x in 2 of those flips.
#include "gs/gpu/native/effect_settings.h"
#include "gs/gpu/native/native_pass.h"
#include <algorithm>

namespace {
using namespace ParallelGS;
bool knownZero(const NativeContext& context,std::uint32_t page) {
    return std::find(context.zero_alpha.begin(),context.zero_alpha.end(),page)!=context.zero_alpha.end();
}
std::uint32_t field(std::uint32_t bits,int offset,int count) {return (bits>>offset)&((1u<<count)-1u);}
}

void followAlpha(const NativeRenderPass& pass,NativeContext& context) {
    const auto& rp=pass.rp;
    auto& zero=context.zero_alpha;
    if(zero.empty())return;
    for(std::uint32_t i=0;i<rp.num_instances;++i) {
        const auto& frame=rp.instances[i].fb.frame.desc;
        const std::uint32_t page=frame.FBP;
        bool writes=false,copies_zero=frame.PSM==PSMCT32;
        for(std::uint32_t n=0;n<rp.num_primitives;++n) {
            const auto& prim=pass.primitives[n];
            if(field(prim.state,STATE_VERTEX_RENDER_PASS_INSTANCE_OFFSET,STATE_VERTEX_RENDER_PASS_INSTANCE_COUNT)!=i)continue;
            if(frame.PSM==PSMCT32 && (prim.fbmsk&0xFF000000u)==0xFF000000u)continue; // Colour only.
            writes=true;
            const auto& s=rp.states[field(prim.state,STATE_INDEX_BIT_OFFSET,STATE_INDEX_BIT_COUNT)];
            const std::uint32_t t=field(prim.tex,TEX_TEXTURE_INDEX_OFFSET,TEX_TEXTURE_INDEX_BITS);
            // The alpha written is the texture's (DECAL) or the texture's times the vertex's (MODULATE).
            const bool from_zero=(s.combiner&COMBINER_TME_BIT) && t<rp.num_textures && pass.tex0[t].TCC && pass.tex0[t].TFX<=1
                                 && pass.tex0[t].PSM==PSMCT32 && pass.tex0[t].TBP0%32u==0 && knownZero(context,pass.tex0[t].TBP0/32u);
            copies_zero=copies_zero && from_zero;
        }
        if(!writes)continue;
        zero.erase(std::remove(zero.begin(),zero.end(),page),zero.end());
        if(copies_zero)zero.push_back(page);
    }
}

// (Cs - Cd) x A + Cd into a PSMCT32 frame writing only colour, A the frame's alpha or the texture's (DECAL or MODULATE),
// without depth test or writes, alpha tests, per-pixel blend switch or dither.
bool dofBlendDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(!prim.ABE || prim.AA1)return false;
    const auto& alpha=ctx.alpha.desc;
    const auto& tex0=ctx.tex0.desc;
    if(alpha.A!=0 || alpha.B!=1 || alpha.D!=1 || (alpha.C!=1 && !(alpha.C==0 && prim.TME && tex0.TCC && tex0.TFX<=1 && tex0.PSM==PSMCT32)))return false;
    return ctx.frame.desc.PSM==PSMCT32 && (std::uint32_t(ctx.frame.desc.FBMSK)&0xFF000000u)==0xFF000000u && ctx.zbuf.desc.ZMSK
        && (!ctx.test.desc.ZTE || ctx.test.desc.ZTST==1) && !ctx.test.desc.ATE && !ctx.test.desc.DATE && !registers.pabe.desc.PABE
        && !registers.dthe.desc.DTHE;
}

// Every primitive's A known to be 0 (followAlpha): the pass would leave the frame as it is. Records nothing.
bool distanceBlurOff(const NativeRenderPass& pass,NativeContext& context) {
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.feedback_mode!=RenderPass::None || !rp.num_primitives || context.zero_alpha.empty())return false;
    const auto& frame=rp.instances[0].fb.frame.desc;
    if(frame.PSM!=PSMCT32)return false;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if((prim.fbmsk&0xFF000000u)!=0xFF000000u || (prim.state&(1u<<STATE_BIT_Z_WRITE)))return false;
        const auto& s=rp.states[field(prim.state,STATE_INDEX_BIT_OFFSET,STATE_INDEX_BIT_COUNT)];
        const std::uint32_t b=s.blend_mode;
        if(!(b&BLEND_MODE_ABE_BIT) || (b&(BLEND_MODE_ATE_BIT|BLEND_MODE_DATE_BIT|BLEND_MODE_PABE_BIT|BLEND_MODE_DTHE_BIT))
           || field(b,BLEND_MODE_A_MODE_OFFSET,BLEND_MODE_A_MODE_BITS)!=0 || field(b,BLEND_MODE_B_MODE_OFFSET,BLEND_MODE_B_MODE_BITS)!=1
           || field(b,BLEND_MODE_D_MODE_OFFSET,BLEND_MODE_D_MODE_BITS)!=1)return false;
        const std::uint32_t c=field(b,BLEND_MODE_C_MODE_OFFSET,BLEND_MODE_C_MODE_BITS);
        if(c==1) {if(!knownZero(context,frame.FBP))return false;continue;}
        const std::uint32_t t=field(prim.tex,TEX_TEXTURE_INDEX_OFFSET,TEX_TEXTURE_INDEX_BITS);
        if(c!=0 || !(s.combiner&COMBINER_TME_BIT) || t>=rp.num_textures)return false;
        const auto& tex0=pass.tex0[t];
        if(!tex0.TCC || tex0.TFX>1 || tex0.PSM!=PSMCT32 || tex0.TBP0%32u!=0 || !knownZero(context,tex0.TBP0/32u))return false;
    }
    return true;
}
