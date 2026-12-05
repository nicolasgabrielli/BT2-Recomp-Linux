// Native pass "glare-off": the glare left out, with the setting "Glare: Off" (effect_settings.h; the Tenkaichi 3 port's
// "Glow"). BT2 builds its glare each frame from the finished scene: a reduced copy of the frame (256 x 256, PSMCT32),
// darkened, blurred and brightened through 64 x 64 and 128 x 128 buffers, then added over the whole frame by sprites
// that enlarge it: (Cs - 0) x FIX / 128 + Cd with FIX 0x80, the texture's colour only, no depth test (GS dump of a fight,
// docs/plans/graphics/QUALITY_BEYOND_4X_PLAN.md, item 7). This pass takes that sum's render pass and records nothing, so
// the renderer skips it and the frame stays as the scene left it; the reduced buffers are still drawn.
#include "gs/gpu/native/native_pass.h"
#include <algorithm>
#include <climits>
#include <cmath>

namespace {
using namespace ParallelGS;
int ceilDiv16(int v) {return (v+15)>>4;}
}

// Sprites adding a PSMCT32 texture's colour to a PSMCT32 frame ((Cs - 0) x FIX + Cd, FIX 0x80, MODULATE, alpha not
// taken from the texture), every channel written, without depth test or writes, alpha or destination alpha test.
bool glareDraw(const RegisterState& registers) {
    const auto& prim=registers.prim.desc;
    const auto& ctx=registers.ctx[prim.CTXT];
    if(PRIMType(prim.PRIM)!=PRIMType::Sprite || !prim.TME || !prim.ABE || prim.FGE || prim.AA1)return false;
    const auto& alpha=ctx.alpha.desc;
    const auto& tex0=ctx.tex0.desc;
    return ctx.frame.desc.PSM==PSMCT32 && std::uint32_t(ctx.frame.desc.FBMSK)==0 && tex0.PSM==PSMCT32 && tex0.TFX==0 && !tex0.TCC
        && alpha.A==0 && alpha.B==2 && alpha.C==2 && alpha.D==1 && alpha.FIX==0x80 && ctx.zbuf.desc.ZMSK
        && (!ctx.test.desc.ZTE || ctx.test.desc.ZTST==1) && !ctx.test.desc.ATE && !ctx.test.desc.DATE && tex0.TBP0!=ctx.frame.desc.FBP*32u;
}

// The sum over the whole frame: one texture, sprites tiling a rectangle as wide as the frame and at least three quarters as
// tall, which read at most half as many texels as they cover (an enlargement of a reduced copy).
bool glareOff(const NativeRenderPass& pass,NativeContext&) {
    const auto& rp=pass.rp;
    if(rp.num_instances!=1 || rp.num_textures!=1 || rp.feedback_mode!=RenderPass::None || !rp.num_primitives)return false;
    const auto& frame=rp.instances[0].fb.frame.desc;
    if(frame.PSM!=PSMCT32 || pass.tex0[0].PSM!=PSMCT32)return false;
    int x0=INT_MAX,y0=INT_MAX,x1=INT_MIN,y1=INT_MIN;
    std::uint64_t covered=0;double texels=0;
    for(std::uint32_t n=0;n<rp.num_primitives;++n) {
        const auto& prim=pass.primitives[n];
        if(!(prim.state&(1u<<STATE_BIT_SPRITE)) || (prim.state&(1u<<STATE_BIT_PERSPECTIVE)) || prim.fbmsk)return false;
        const auto& p0=pass.positions[3*n].pos;const auto& p1=pass.positions[3*n+1].pos;
        const auto& a0=pass.attributes[3*n];const auto& a1=pass.attributes[3*n+1];
        const int rx0=std::max(ceilDiv16(std::min(p0.x,p1.x)),int(prim.bb.x)),ry0=std::max(ceilDiv16(std::min(p0.y,p1.y)),int(prim.bb.y));
        const int rx1=std::min(ceilDiv16(std::max(p0.x,p1.x))-1,int(prim.bb.z)),ry1=std::min(ceilDiv16(std::max(p0.y,p1.y))-1,int(prim.bb.w));
        if(rx1<rx0 || ry1<ry0)return false;
        covered+=std::uint64_t(rx1-rx0+1)*std::uint64_t(ry1-ry0+1);
        texels+=std::abs(double(int(a1.uv.x)-int(a0.uv.x))/16.0*double(int(a1.uv.y)-int(a0.uv.y))/16.0);
        x0=std::min(x0,rx0);y0=std::min(y0,ry0);x1=std::max(x1,rx1);y1=std::max(y1,ry1);
    }
    const int width=x1-x0+1,height=y1-y0+1;
    if(covered!=std::uint64_t(width)*std::uint64_t(height) || x0!=0 || std::uint32_t(width)!=frame.FBW*64u || height*4<width*3)return false;
    return texels*2.0<=double(covered);
}
