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
//
// Native pass "far-ids-off" (2026-12-16, toward 240 pictures a second at 8x): after the scene the game writes a value per
// material id into the top byte of the depth buffer where the scene lies at the far plane (sprites into a PSMCT32 view of
// the depth buffer writing only its top byte, reading the frame's ids as PSMT8H through a palette, depth-tested against a
// depth just in front of the far plane: 0.68 ms a picture at 8x). Only the depth's weights for the distance blur and the
// tint by depth read that byte before the outline's ids overwrite it (alpha-to-depth, over the whole frame): with
// "Distance blur: Off" (the weights then 0 without reading it, dof_weight.cpp) and "Depth tint: Off" (its pass left out)
// nothing does, so the pass is left out. GS memory after each flip equal to the renderer's drawing of it with 32 samples
// (1,500 flips of the CPU fight) and at 1x but for 2 flips (451 and 452), where the renderer, drawing it, split the
// tint's render pass that follows it so that depth-tint-off did not see it whole and the tint was drawn there.
// A native pass drawing it per sample was tried first: equal while nothing read its byte, but not with the tint drawn.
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

// Sprites into a PSMCT32 frame at the 24-bit depth buffer's own address writing only the top byte, reading a PSMT8H
// texture through a PSMCT32 palette (DECAL with its alpha), depth-tested without depth writes, alpha or destination alpha
// test.
bool farIdsDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(PRIMType(prim.PRIM)!=PRIMType::Sprite || !prim.TME || prim.FGE || prim.AA1)return false;
    const auto& tex0=ctx.tex0.desc;
    return ctx.frame.desc.PSM==PSMCT32 && std::uint32_t(ctx.frame.desc.FBMSK)==0x00FFFFFFu && ctx.frame.desc.FBP==ctx.zbuf.desc.ZBP
        && (ctx.zbuf.desc.PSM|ZBUFBits::PSM_MSB)==PSMZ24 && ctx.zbuf.desc.ZMSK && tex0.PSM==PSMT8H && tex0.CPSM==PSMCT32 && tex0.TFX==1 && tex0.TCC
        && tex0.TBP0!=ctx.frame.desc.FBP*32u && ctx.test.desc.ZTE && ctx.test.desc.ZTST>=2 && !ctx.test.desc.ATE && !ctx.test.desc.DATE;
}

// Every primitive such a sprite writing only the depth buffer's top byte: the pass would write nothing read before the
// outline's ids overwrite it. Records nothing.
bool farIdsOff(const NativeRenderPass& pass,NativeContext&) {
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.num_textures!=1 || rp.feedback_mode!=RenderPass::None || !rp.num_primitives)return false;
    const auto& inst=rp.instances[0];
    const auto& tex0=pass.tex0[0];
    if(inst.fb.frame.desc.PSM!=PSMCT32 || inst.fb.frame.desc.FBP!=inst.fb.z.desc.ZBP || (inst.fb.z.desc.PSM|ZBUFBits::PSM_MSB)!=PSMZ24 || inst.z_write
       || tex0.PSM!=PSMT8H)return false;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if(!(prim.state&(1u<<STATE_BIT_SPRITE)) || prim.fbmsk!=0x00FFFFFFu || (prim.state&(1u<<STATE_BIT_Z_WRITE)))return false;
    }
    return true;
}
