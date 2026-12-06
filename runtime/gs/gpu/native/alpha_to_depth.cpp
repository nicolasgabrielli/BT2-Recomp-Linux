// Native pass "alpha-to-depth": the frame's alpha (the fighters' material ids) copied into the depth buffer's top byte,
// per sample, without losing the depth's samples (docs/plans/graphics/QUALITY_BEYOND_4X_PLAN.md, item 7). Before the
// ink outline BT2's fights draw sprites into the depth buffer's memory as a PSMCT32 frame that writes only the alpha
// byte, reading the scene's frame as a PSMCT32 texture one texel per pixel (GS dump of a fight, flip 1,500, transfer
// 7,782). paraLLEl-GS drew it per sample but took the target's words as a colour: a 24-bit depth buffer's words, whose
// samples are marked for their low 24 bits only, came in as their one resolved value, so the ids kept their samples and
// the depth lost them. The dust and effects drawn after the fighters, depth-tested against it, then met their outline in
// light game-pixel blocks (peeks of the depth buffer before and after). This pass copies each sample's alpha and keeps
// each sample's depth (shaders/alpha_to_depth.comp). At 1x it is the GS's copy.
#include "gs/gpu/native/native_pass.h"
#include "gs/gpu/native/shaders/alpha_to_depth_spv.h"
#include <algorithm>
#include <climits>

namespace {
using namespace ParallelGS;
struct Push {std::uint32_t origin[2],size[2],target,target_width,source,source_width,plane,samples,reference;};
int floorDiv16(int v) {return v>>4;}
int ceilDiv16(int v) {return (v+15)>>4;}
}

// Sprites into a PSMCT32 frame at the depth buffer's own address writing only the alpha byte, from a PSMCT32 texture
// (DECAL with its alpha), without depth writes or test, alpha or destination alpha test.
bool alphaToDepthDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(PRIMType(prim.PRIM)!=PRIMType::Sprite || !prim.TME || prim.FGE || prim.AA1)return false;
    const auto& tex0=ctx.tex0.desc;
    return ctx.frame.desc.PSM==PSMCT32 && std::uint32_t(ctx.frame.desc.FBMSK)==0x00FFFFFFu && ctx.frame.desc.FBP==ctx.zbuf.desc.ZBP
        && tex0.PSM==PSMCT32 && tex0.TFX==1 && tex0.TCC && tex0.TBP0!=ctx.frame.desc.FBP*32u && ctx.zbuf.desc.ZMSK
        && (!ctx.test.desc.ZTE || ctx.test.desc.ZTST==1) && !ctx.test.desc.ATE && !ctx.test.desc.DATE;
}

bool alphaToDepth(const NativeRenderPass& pass,NativeContext& context) {
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.num_textures!=1 || rp.feedback_mode!=RenderPass::None || !rp.num_primitives)return false;
    const auto& inst=rp.instances[0];
    const auto& frame=inst.fb.frame.desc;
    const auto& tex0=pass.tex0[0];
    if(frame.PSM!=PSMCT32 || tex0.PSM!=PSMCT32 || frame.FBP!=inst.fb.z.desc.ZBP || inst.z_write)return false;
    // The sprites read their texels one per pixel at the pixel's own place and tile a rectangle.
    int x0=INT_MAX,y0=INT_MAX,x1=INT_MIN,y1=INT_MIN;
    std::uint64_t covered=0;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if(!(prim.state&(1u<<STATE_BIT_SPRITE)) || (prim.state&(1u<<STATE_BIT_PERSPECTIVE)) || prim.fbmsk!=0x00FFFFFFu)return false;
        const auto& p0=pass.positions[3*n].pos;const auto& p1=pass.positions[3*n+1].pos;
        const auto& a0=pass.attributes[3*n];const auto& a1=pass.attributes[3*n+1];
        if(int(a1.uv.x)-int(a0.uv.x)!=p1.x-p0.x || int(a1.uv.y)-int(a0.uv.y)!=p1.y-p0.y || floorDiv16(int(a0.uv.x)-p0.x)!=0
           || floorDiv16(int(a0.uv.y)-p0.y)!=0)return false;
        const int rx0=std::max(ceilDiv16(std::min(p0.x,p1.x)),int(prim.bb.x)),ry0=std::max(ceilDiv16(std::min(p0.y,p1.y)),int(prim.bb.y));
        const int rx1=std::min(ceilDiv16(std::max(p0.x,p1.x))-1,int(prim.bb.z)),ry1=std::min(ceilDiv16(std::max(p0.y,p1.y))-1,int(prim.bb.w));
        if(rx1<rx0 || ry1<ry0)return false;
        covered+=std::uint64_t(rx1-rx0+1)*std::uint64_t(ry1-ry0+1);
        x0=std::min(x0,rx0);y0=std::min(y0,ry0);x1=std::max(x1,rx1);y1=std::max(y1,ry1);
    }
    if(covered!=std::uint64_t(x1-x0+1)*std::uint64_t(y1-y0+1))return false;
    auto& gs=context.gs;
    const std::uint32_t width=std::uint32_t(x1-x0+1),height=std::uint32_t(y1-y0+1);
    const Push push{{std::uint32_t(x0),std::uint32_t(y0)},{width,height},frame.FBP*32u,frame.FBW,tex0.TBP0,tex0.TBW,gs.get_vram_size()/4u,
                    1u<<(pass.sampling_rate_x_log2+pass.sampling_rate_y_log2),pass.super_sample_reference?1u:0u};
    auto* program=nativeComputeProgram(context.device,alpha_to_depth_spv,1,sizeof push);
    recordNative(context,"alpha-to-depth",[&](Vulkan::CommandBuffer& cmd) {
        cmd.set_program(program);
        cmd.set_storage_buffer(0,0,gs.get_vram_buffer());
        cmd.push_constants(&push,0,sizeof push);
        cmd.dispatch((width+7)/8,(height+7)/8,1);
    });
    return true;
}
