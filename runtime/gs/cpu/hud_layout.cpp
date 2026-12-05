#include "gs/cpu/hud_layout.h"
#include <algorithm>
#include <cmath>
#include <cstring>

bool hudLayout(std::span<const std::uint8_t> data,const HudLayoutState& state,std::vector<std::uint8_t>& copy) {
    if(state.stretch<=1.001f || state.scene_frame==~0u || !state.regs)return false;
    const auto& regs=*state.regs;
    auto read=[&](std::size_t offset) {std::uint64_t v;std::memcpy(&v,data.data()+offset,8);return v;};
    // The registers that decide, followed through the transfer.
    std::uint64_t prim=regs[0x00],prmodecont=regs[0x1A],prmode=regs[0x1B];
    std::array<std::uint64_t,2> frame{regs[0x4C],regs[0x4D]},test{regs[0x47],regs[0x48]},offset{regs[0x18],regs[0x19]},
                               scissor{regs[0x40],regs[0x41]};
    // Each vertex (its X is the low 16 bits of the XYZ write at `at`, 12.4 fixed point with the context's XYOFFSET; its Y
    // the next 16 bits in a register's form, bits 32 to 47 in PACKED's), the primitive and the GIF tag it belongs to,
    // whether it is drawn as 2D over the scene, and the frame's width and the scissor's height.
    struct Vertex {std::size_t at;double x,y;unsigned group,tag;bool hud;std::uint16_t ofx;unsigned width,height;};
    unsigned tag_number=0;
    std::vector<Vertex> vertices;
    unsigned group=0,in_group=0,per_group=0; // per_group: vertices per primitive (0: the whole strip or fan).
    auto setPrim=[&](std::uint64_t value) {
        prim=value;++group;in_group=0;
        const unsigned type=unsigned(value&7);
        per_group=type==0?1:type==1?2:type==3?3:type==6?2:0;
    };
    auto setRegister=[&](unsigned reg,std::uint64_t value) {
        switch(reg) {
        case 0x00:setPrim(value);break;
        case 0x1A:prmodecont=value;break;
        case 0x1B:prmode=value;break;
        case 0x4C:case 0x4D:frame[reg-0x4C]=value;break;
        case 0x47:case 0x48:test[reg-0x47]=value;break;
        case 0x18:case 0x19:offset[reg-0x18]=value;break;
        case 0x40:case 0x41:scissor[reg-0x40]=value;break;
        default:break;
        }
    };
    auto vertex=[&](std::size_t at,bool packed) {
        const unsigned ctx=drawContext(prim,prmodecont,prmode);
        std::uint16_t x,y;std::memcpy(&x,data.data()+at,2);std::memcpy(&y,data.data()+at+(packed?4:2),2);
        const auto ofx=std::uint16_t(offset[ctx]&0xFFFF),ofy=std::uint16_t((offset[ctx]>>32)&0xFFFF);
        const unsigned height=unsigned((scissor[ctx]>>48)&0x7FF)-unsigned((scissor[ctx]>>32)&0x7FF)+1;
        vertices.push_back({at,(double(x)-double(ofx))/16.0,(double(y)-double(ofy))/16.0,group,tag_number,hudDraw(frame[ctx],test[ctx],state.scene_frame),ofx,
                            unsigned((frame[ctx]>>16)&0x3F)*64,height});
        if(per_group && ++in_group==per_group) {++group;in_group=0;}
    };
    std::size_t at=std::min<std::size_t>(std::size_t(state.image_left)*16,data.size());
    while(at+16<=data.size()) {
        const auto tag=read(at),descriptors=read(at+8);at+=16;++tag_number;
        const unsigned nloop=unsigned(tag&0x7FFF),flg=unsigned((tag>>58)&3);
        const unsigned nreg=unsigned((tag>>60)&15)?unsigned((tag>>60)&15):16;
        if((tag>>46)&1)setPrim((tag>>47)&0x7FF); // PRE: PRIM from the tag.
        if(flg==0) { // PACKED.
            for(unsigned l=0;l<nloop;++l)for(unsigned r=0;r<nreg && at+16<=data.size();++r,at+=16) {
                const unsigned d=unsigned((descriptors>>(4*r))&15);
                if(d==0x0)setPrim(read(at)&0x7FF);
                else if(d==0x4 || d==0x5)vertex(at,true); // XYZF2, XYZ2 in PACKED's form.
                else if(d==0xC || d==0xD)vertex(at,false); // XYZF3, XYZ3: the register's form.
                else if(d==0xE) {
                    const unsigned reg=unsigned(read(at+8)&0xFF);
                    if(reg==0x04 || reg==0x05 || reg==0x0C || reg==0x0D)vertex(at,false);else setRegister(reg,read(at));
                }
            }
        } else if(flg==1) { // REGLIST: 64-bit register values.
            const std::size_t words=std::size_t(nloop)*nreg;
            for(std::size_t w=0;w<words && at+w*8+8<=data.size();++w) {
                const unsigned d=unsigned((descriptors>>(4*(w%nreg)))&15);
                if(d==0x0)setPrim(read(at+w*8)&0x7FF);
                else if(d==0x4 || d==0x5 || d==0xC || d==0xD)vertex(at+w*8,false);
            }
            at+=((words+1)/2)*16;
        } else at+=std::size_t(nloop)*16; // IMAGE (to the transfer's end at most).
    }
    // A full-frame pass (blur, depth of field, a fade) may be drawn in strips (32 sprites 16 pixels wide): a GIF tag whose
    // 2D covers 90% of the frame's width and half its height is left as it is, and so is any primitive taller than half
    // the frame.
    std::vector<bool> full_pass(tag_number+1,false);
    {
        std::vector<std::array<double,4>> box(tag_number+1,{1e9,1e9,-1e9,-1e9});
        for(const auto& v:vertices)if(v.hud) {auto& b=box[v.tag];b={std::min(b[0],v.x),std::min(b[1],v.y),std::max(b[2],v.x),std::max(b[3],v.y)};}
        for(const auto& v:vertices)
            if(v.hud && box[v.tag][2]-box[v.tag][0]>=0.9*v.width && box[v.tag][3]-box[v.tag][1]>=0.5*v.height)full_pass[v.tag]=true;
    }
    // A GIF tag's 2D narrower than three quarters of the frame is one element (a name, a number): anchored as a whole by
    // its middle, so a long name that crosses the frame's middle stays in one piece (both fighters' gauges together are
    // wider).
    std::vector<std::array<double,2>> extent(tag_number+1,{1e9,-1e9});
    for(const auto& v:vertices)if(v.hud) {auto& e=extent[v.tag];e={std::min(e[0],v.x),std::max(e[1],v.x)};}
    // Each other primitive drawn wholly as 2D over the scene and narrower than 90% of the frame: anchored and narrowed.
    bool changed=false;
    for(std::size_t first=0;first<vertices.size();) {
        std::size_t last=first;
        bool hud=true;double lo=vertices[first].x,hi=lo,top=vertices[first].y,bottom=top;
        while(last<vertices.size() && vertices[last].group==vertices[first].group) {
            const auto& v=vertices[last];
            hud=hud && v.hud && !full_pass[v.tag];lo=std::min(lo,v.x);hi=std::max(hi,v.x);top=std::min(top,v.y);bottom=std::max(bottom,v.y);++last;
        }
        const double width=vertices[first].width;
        if(hud && width>0 && hi-lo<0.9*width && bottom-top<0.5*vertices[first].height) {
            const auto& element=extent[vertices[first].tag];
            const bool whole=element[1]-element[0]<0.75*width;
            const double centre=whole?(element[0]+element[1])/2:(lo+hi)/2;
            const double anchor=std::abs(centre-width/2)<=width/40?width/2:centre<width/2?0.0:width;
            if(!changed) {copy.assign(data.begin(),data.end());changed=true;}
            for(std::size_t v=first;v<last;++v) {
                const double x=anchor+(vertices[v].x-anchor)/state.stretch;
                const auto fixed=std::uint16_t(std::clamp(std::lround(x*16)+long(vertices[v].ofx),0L,65535L));
                std::memcpy(copy.data()+vertices[v].at,&fixed,2);
            }
        }
        first=last;
    }
    return changed;
}
