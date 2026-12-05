// Native pass "depth-tint-off": the fights' tint by depth left out, with the setting "Depth tint: Off" (effect_settings.h;
// the Tenkaichi 3 port's "Depth tint"). After the scene, BT2 adds a colour by distance over the whole frame: sprites read
// the depth buffer's top byte (a byte of depth the game copied there) as a T8H texture through a palette it uploads each
// frame, and add the palette's colour times its alpha, (Cs - 0) x As + Cd (GS dump of a fight, docs/plans/graphics/
// QUALITY_BEYOND_4X_PLAN.md, item 7): a light haze, about 6 levels on average in the CPU fight. This pass takes the
// tint's render pass and records nothing, so the renderer skips it.
#include "gs/gpu/native/native_pass.h"
#include <algorithm>
#include <climits>

namespace {
using namespace ParallelGS;
int floorDiv16(int v) {return v>>4;}
int ceilDiv16(int v) {return (v+15)>>4;}
}

// Sprites adding a T8H texture's palette colour times its alpha to a PSMCT32 frame ((Cs - 0) x As + Cd, DECAL with the
// texture's alpha), every channel written, without depth test or writes, alpha or destination alpha test.
bool depthTintDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(PRIMType(prim.PRIM)!=PRIMType::Sprite || !prim.TME || !prim.ABE || prim.FGE || prim.AA1)return false;
    const auto& alpha=ctx.alpha.desc;
    const auto& tex0=ctx.tex0.desc;
    return ctx.frame.desc.PSM==PSMCT32 && std::uint32_t(ctx.frame.desc.FBMSK)==0 && tex0.PSM==PSMT8H && tex0.CPSM==PSMCT32 && tex0.CSM==0
        && tex0.TFX==1 && tex0.TCC && alpha.A==0 && alpha.B==2 && alpha.C==0 && alpha.D==1 && ctx.zbuf.desc.ZMSK
        && (!ctx.test.desc.ZTE || ctx.test.desc.ZTST==1) && !ctx.test.desc.ATE && !ctx.test.desc.DATE;
}

// The tint over the whole frame: its texture is the depth buffer, read one texel per pixel by sprites tiling a rectangle
// as wide as the frame and at least three quarters as tall.
bool depthTintOff(const NativeRenderPass& pass,NativeContext&) {
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.num_textures!=1 || rp.feedback_mode!=RenderPass::None || !rp.num_primitives)return false;
    const auto& frame=rp.instances[0].fb.frame.desc;
    const auto& zbuf=rp.instances[0].fb.z.desc;
    if(frame.PSM!=PSMCT32 || pass.tex0[0].PSM!=PSMT8H || pass.tex0[0].TBP0!=zbuf.ZBP*32u)return false;
    int x0=INT_MAX,y0=INT_MAX,x1=INT_MIN,y1=INT_MIN;
    std::uint64_t covered=0;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if(!(prim.state&(1u<<STATE_BIT_SPRITE)) || (prim.state&(1u<<STATE_BIT_PERSPECTIVE)) || prim.fbmsk)return false;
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
    const int width=x1-x0+1,height=y1-y0+1;
    return covered==std::uint64_t(width)*std::uint64_t(height) && x0==0 && std::uint32_t(width)==frame.FBW*64u && height*4>=width*3;
}
