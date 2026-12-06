// Native pass "depth-shuffle": the frame's bytes BT2 copies from its depth buffer through 16-bit views, per sample.
// After the scene of a fight (before its depth of field, tint and glow), the game draws sprites into a PSMCT16 view of the
// 32-bit frame (twice its height) that read a PSMZ16 view of the depth buffer one texel per pixel, eight pixels to the
// left, with FBMSK 0x3FFF: each 16-bit pixel's high byte is the depth's, its low byte kept. The sprites are 8-pixel columns,
// every other one (x 8 to 15, 24 to 31 ...), so only one of the two 16-bit pixels of each 32-bit word is written. paraLLEl-GS draws such a
// "channel shuffle" pass single-sampled (as its author notes in gs_interface.cpp: resolving super-samples in the 16-bit
// domain gives bogus results), and so every sample of the frame drawn before it was dropped: the stage, the trees and
// the effects drawn with them looked like 1x at any resolution while the fighters, drawn after, did not (the user,
// 2026-12-06: "effects and backgrounds pixelated, you can count the pixels"). This pass writes the bytes per sample
// instead (shaders/depth_shuffle.comp); at 1x it leaves GS memory as the renderer does (BT2_DEPTH_SHUFFLE_1X=1 runs it
// there too, to compare).
#include "gs/gpu/native/native_pass.h"
#include "gs/gpu/native/shaders/depth_shuffle_spv.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <string_view>

namespace {
using namespace ParallelGS;

struct Push {std::int32_t lo[2],hi[2],base[2],offset[2];std::uint32_t mask[2],frame,frame_width,depth,depth_width,plane,samples,reference,rects;};
constexpr std::uint32_t maxRects=64;
struct Rects {std::int32_t rect[maxRects][4];}; // shaders/depth_shuffle.comp: each sprite's pixels, first and last x and y.

int floorDiv16(int v) {return v>>4;}
int ceilDiv16(int v) {return (v+15)>>4;}
constexpr std::uint32_t shuffle_mask=0x00003FFFu; // FBMSK: in a 16-bit frame, each pixel's high byte written.
}

// Sprites into a PSMCT16 frame with FBMSK 0x3FFF reading a PSMZ16 texture as it is (DECAL with its alpha), without
// blending, fog, antialiasing, alpha or destination alpha test or depth writes. TEXA keeps a 16-bit texel's top bit through
// the 32-bit colour and back (AEM 0, TA0 below 0x80, TA1 from 0x80), so the copy is exact.
bool depthShuffleDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(PRIMType(prim.PRIM)!=PRIMType::Sprite || !prim.TME || prim.ABE || prim.FGE || prim.AA1)return false;
    const auto& tex0=ctx.tex0.desc;
    const auto& texa=registers.texa.desc;
    return ctx.frame.desc.PSM==PSMCT16 && std::uint32_t(ctx.frame.desc.FBMSK)==shuffle_mask && tex0.PSM==PSMZ16 && tex0.TFX==1 && tex0.TCC
        && ctx.zbuf.desc.ZMSK && !ctx.test.desc.ATE && !ctx.test.desc.DATE && (!ctx.test.desc.ZTE || ctx.test.desc.ZTST==1)
        && !texa.AEM && texa.TA0<0x80 && texa.TA1>=0x80;
}

bool depthShuffle(const NativeRenderPass& pass,NativeContext& context) {
    const std::uint32_t samples=1u<<(pass.sampling_rate_x_log2+pass.sampling_rate_y_log2);
    if(samples==1 && !(std::getenv("BT2_DEPTH_SHUFFLE_1X") && std::string_view(std::getenv("BT2_DEPTH_SHUFFLE_1X"))=="1"))
        return false; // The renderer's own result at 1x.
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.num_textures!=1 || rp.has_aa1 || rp.has_scanmsk || rp.feedback_mode!=RenderPass::None || !rp.num_primitives)
        return false;
    const auto& inst=rp.instances[0];
    const auto& frame=inst.fb.frame.desc;
    const auto& tex0=pass.tex0[0];
    if(frame.PSM!=PSMCT16 || inst.z_write || tex0.PSM!=PSMZ16)return false;
    // The texture: one view, entries of a render pass that read its parts.
    for(std::uint32_t t=1;t<rp.num_textures;++t)
        if(pass.tex0[t].PSM!=PSMZ16 || pass.tex0[t].TBP0!=tex0.TBP0 || pass.tex0[t].TBW!=tex0.TBW || pass.tex0[t].TW!=tex0.TW || pass.tex0[t].TH!=tex0.TH)return false;
    // Sprites reading the texture 1:1 at one whole-pixel offset, nearest, none overlapping another.
    if(rp.num_primitives>maxRects)return false;
    Rects rects{};
    int lo_x=INT_MAX,lo_y=INT_MAX,hi_x=INT_MIN,hi_y=INT_MIN,offset_x=0,offset_y=0;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if(!(prim.state&(1u<<STATE_BIT_SPRITE)) || (prim.state&(1u<<STATE_BIT_PERSPECTIVE)) || prim.fbmsk!=shuffle_mask)return false;
        if(prim.tex&(TEX_SAMPLER_MAG_LINEAR_BIT|TEX_SAMPLER_MIN_LINEAR_BIT|TEX_SAMPLER_MIPMAP_LINEAR_BIT|TEX_REPLACEMENT_BIT))return false;
        const auto& state=rp.states[(prim.state>>STATE_INDEX_BIT_OFFSET)&((1u<<STATE_INDEX_BIT_COUNT)-1u)];
        if((state.combiner&COMBINER_FOG_BIT) || !(state.combiner&COMBINER_TME_BIT) || !(state.combiner&COMBINER_TCC_BIT)
           || (state.combiner&((1u<<COMBINER_MODE_BITS)-1u))!=COMBINER_DECAL)return false;
        if(state.blend_mode&(BLEND_MODE_ABE_BIT|BLEND_MODE_ATE_BIT|BLEND_MODE_DATE_BIT|BLEND_MODE_PABE_BIT|BLEND_MODE_FB_ALPHA_BIT|BLEND_MODE_DTHE_BIT))
            return false;
        const auto& p0=pass.positions[3*n].pos;const auto& p1=pass.positions[3*n+1].pos;
        const auto& a0=pass.attributes[3*n];const auto& a1=pass.attributes[3*n+1];
        if(int(a1.uv.x)-int(a0.uv.x)!=p1.x-p0.x || int(a1.uv.y)-int(a0.uv.y)!=p1.y-p0.y)return false;
        const int ox=floorDiv16(int(a0.uv.x)-p0.x),oy=floorDiv16(int(a0.uv.y)-p0.y);
        if(n && (ox!=offset_x || oy!=offset_y))return false;
        offset_x=ox;offset_y=oy;
        // The pixels the GS covers (top-left rule) within the scissor, which clipped the box.
        const int x0=std::max(ceilDiv16(std::min(p0.x,p1.x)),int(prim.bb.x)),y0=std::max(ceilDiv16(std::min(p0.y,p1.y)),int(prim.bb.y));
        const int x1=std::min(ceilDiv16(std::max(p0.x,p1.x))-1,int(prim.bb.z)),y1=std::min(ceilDiv16(std::max(p0.y,p1.y))-1,int(prim.bb.w));
        if(x1<x0 || y1<y0)return false;
        for(std::uint32_t m=0;m<n;++m) {
            const auto* o=rects.rect[m];
            if(x0<=o[2] && o[0]<=x1 && y0<=o[3] && o[1]<=y1)return false;
        }
        rects.rect[n][0]=x0;rects.rect[n][1]=y0;rects.rect[n][2]=x1;rects.rect[n][3]=y1;
        lo_x=std::min(lo_x,x0);lo_y=std::min(lo_y,y0);hi_x=std::max(hi_x,x1);hi_y=std::max(hi_y,y1);
    }

    auto& gs=context.gs;
    const int base_x=lo_x&~15;
    const Push push{{lo_x,lo_y},{hi_x,hi_y},{base_x,lo_y},{offset_x,offset_y},{(1u<<tex0.TW)-1u,(1u<<tex0.TH)-1u},
                    frame.FBP*32u,frame.FBW,tex0.TBP0,tex0.TBW,gs.get_vram_size()/4u,samples,pass.super_sample_reference?1u:0u,rp.num_primitives};
    const std::uint32_t width=std::uint32_t(hi_x-base_x+1),height=std::uint32_t(hi_y-lo_y+1);
    auto* program=nativeComputeProgram(context.device,depth_shuffle_spv,1,sizeof push,1);
    recordNative(context,"depth-shuffle",[&](Vulkan::CommandBuffer& cmd) {
        cmd.set_program(program);
        cmd.set_storage_buffer(0,0,gs.get_vram_buffer());
        *static_cast<Rects*>(cmd.allocate_constant_data(0,1,sizeof rects))=rects;
        cmd.push_constants(&push,0,sizeof push);
        cmd.dispatch((width+7)/8,(height+7)/8,1);
    });
    return true;
}
