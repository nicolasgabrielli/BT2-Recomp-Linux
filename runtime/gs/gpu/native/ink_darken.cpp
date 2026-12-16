// Native pass "ink-darken": the ink outline's darkening, flat sprites blended over a rectangle of a PSMCT32 frame
// (docs/plans/graphics/SMOOTH_EVERYWHERE_PLAN.md, 2026-12-16: toward 240 pictures a second). After the outline's band is
// in the frame's alpha (ink-band), BT2's fights darken the frame by it: 32 flat sprites over the whole frame blending
// Cd - Cs x Ad (A 0, B the source, C the frame's alpha, D the frame). The renderer drew them at 0.41 ms a picture at 8x;
// here each sample is blended as the GS blends it (shaders/ink_darken.comp), GS memory as the renderer leaves it
// (BT2_GS_MEMORY_HASHES equal at 1x and with 32 samples).
#include "gs/gpu/native/native_pass.h"
#include "gs/gpu/native/shaders/ink_darken_spv.h"
#include <algorithm>
#include <climits>

namespace {
using namespace ParallelGS;

struct Push {std::uint32_t origin[2],size[2],block,width,plane,samples,reference,colour,blend,fix,mask;};

std::uint32_t field(std::uint32_t bits,int offset,int count) {return (bits>>offset)&((1u<<count)-1u);}
}

// A flat sprite blending Cd - Cs x Ad into a PSMCT32 frame, without texture, fog, depth test or write, alpha or
// destination alpha test, per-pixel blend switch or dither.
bool inkDarkenDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(PRIMType(prim.PRIM)!=PRIMType::Sprite || prim.TME || !prim.ABE || prim.FGE || prim.AA1)return false;
    const auto& alpha=ctx.alpha.desc;
    return alpha.A==2 && alpha.B==0 && alpha.C==1 && alpha.D==1 && ctx.frame.desc.PSM==PSMCT32 && ctx.zbuf.desc.ZMSK
        && (!ctx.test.desc.ZTE || ctx.test.desc.ZTST==1) && !ctx.test.desc.ATE && !ctx.test.desc.DATE && !registers.pabe.desc.PABE
        && !registers.dthe.desc.DTHE;
}

bool inkDarken(const NativeRenderPass& pass,NativeContext& context) {
    auto& gs=context.gs;
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.num_textures || rp.has_aa1 || rp.has_scanmsk || rp.feedback_mode!=RenderPass::None || !rp.num_primitives)return false;
    const auto& inst=rp.instances[0];
    if(inst.fb.frame.desc.PSM!=PSMCT32 || inst.z_write || inst.channel_shuffle)return false;
    const std::uint32_t samples=1u<<(inst.sampling_rate_x_log2+inst.sampling_rate_y_log2);
    if(samples>64)return false;
    // One flat colour, blend and mask for every sprite; sprites at whole pixels tiling a rectangle (no sample blended twice).
    std::uint32_t colour=0,blend=0,fix=0,mask=0;
    int lo_x=INT_MAX,lo_y=INT_MAX,hi_x=INT_MIN,hi_y=INT_MIN;
    std::uint64_t area=0;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if(!(prim.state&(1u<<STATE_BIT_SPRITE)) || (prim.state&(1u<<STATE_BIT_Z_WRITE)))return false;
        for(int v=0;v<2;++v) {
            const auto& p=pass.positions[3*n+v].pos;
            if((p.x|p.y)&((1<<PGS_SUBPIXEL_BITS)-1))return false;
        }
        const auto& state=rp.states[field(prim.state,STATE_INDEX_BIT_OFFSET,STATE_INDEX_BIT_COUNT)];
        const std::uint32_t b=state.blend_mode;
        if((state.combiner&(COMBINER_TME_BIT|COMBINER_FOG_BIT)) || !(b&BLEND_MODE_ABE_BIT)
           || (b&(BLEND_MODE_ATE_BIT|BLEND_MODE_DATE_BIT|BLEND_MODE_PABE_BIT|BLEND_MODE_DTHE_BIT)))return false;
        const std::uint32_t c0=pass.attributes[3*n].rgba,c1=pass.attributes[3*n+1].rgba;
        const std::uint32_t prim_blend=field(b,BLEND_MODE_A_MODE_OFFSET,BLEND_MODE_A_MODE_BITS)
            |(field(b,BLEND_MODE_B_MODE_OFFSET,BLEND_MODE_B_MODE_BITS)<<2)|(field(b,BLEND_MODE_C_MODE_OFFSET,BLEND_MODE_C_MODE_BITS)<<4)
            |(field(b,BLEND_MODE_D_MODE_OFFSET,BLEND_MODE_D_MODE_BITS)<<6)|0x100u|((b&BLEND_MODE_COLCLAMP_BIT)?0x200u:0u)
            |((b&BLEND_MODE_FB_ALPHA_BIT)?0x400u:0u);
        const std::uint32_t prim_fix=field(prim.alpha,ALPHA_AFIX_OFFSET,ALPHA_AFIX_BITS);
        if(c0!=c1 || (n && (c0!=colour || prim_blend!=blend || prim_fix!=fix || prim.fbmsk!=mask)))return false;
        colour=c0;blend=prim_blend;fix=prim_fix;mask=prim.fbmsk;
        const auto& bb=prim.bb;
        if(bb.z<bb.x || bb.w<bb.y)return false;
        for(std::uint32_t m=0;m<n;++m) {
            const auto& o=pass.primitives[m].bb;
            if(bb.x<=o.z && o.x<=bb.z && bb.y<=o.w && o.y<=bb.w)return false;
        }
        lo_x=std::min<int>(lo_x,bb.x);lo_y=std::min<int>(lo_y,bb.y);hi_x=std::max<int>(hi_x,bb.z);hi_y=std::max<int>(hi_y,bb.w);
        area+=std::uint64_t(bb.z-bb.x+1)*std::uint64_t(bb.w-bb.y+1);
    }
    if(area!=std::uint64_t(hi_x-lo_x+1)*std::uint64_t(hi_y-lo_y+1))return false;
    const Push push{{std::uint32_t(lo_x),std::uint32_t(lo_y)},{std::uint32_t(hi_x-lo_x+1),std::uint32_t(hi_y-lo_y+1)},
                    inst.fb.frame.desc.FBP*32u,inst.fb.frame.desc.FBW,gs.get_vram_size()/4u,samples,pass.super_sample_reference?1u:0u,
                    colour,blend,fix,mask};
    auto* program=nativeComputeProgram(context.device,ink_darken_spv,1,sizeof push);
    recordNative(context,"ink-darken",[&](Vulkan::CommandBuffer& cmd) {
        cmd.set_program(program);
        cmd.set_storage_buffer(0,0,gs.get_vram_buffer());
        cmd.push_constants(&push,0,sizeof push);
        cmd.dispatch((push.size[0]+7)/8,(push.size[1]+7)/8,1);
    });
    return true;
}
