#include "gs/cpu/menu_layout.h"
#include "gs/cpu/hud_layout.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

void MenuLayout::newFrame(std::span<const std::uint32_t> display_frames) {
    display_frames_.assign(display_frames.begin(),display_frames.end());
    placed_.clear();moved_last_frame=moved;moved=0;reads_=0;refreshed_=false;
    if(visible_.size()>1024)visible_.clear();
    if(last_at_.size()>1024)last_at_.clear();
}

MenuLayout::Visible MenuLayout::visible(std::uint64_t tex0,std::uint64_t texa,int u0,int v0,int u1,int v1) {
    names_.count_drawn=false;
    const auto name=names_.name(tex0,texa);
    if(!name)return {0,u1-u0-1,0,v1-v0-1,0}; // Not read: all of it visible, not opaque.
    const std::uint64_t region=std::uint64_t(u0&0xFFFF)|(std::uint64_t(v0&0xFFFF)<<16)|(std::uint64_t(u1&0xFFFF)<<32)|(std::uint64_t(v1&0xFFFF)<<48);
    const Key key{name->texture,name->palette_used^(std::uint64_t(name->format)<<32),region};
    if(const auto found=visible_.find(key);found!=visible_.end())return found->second;
    // Reading the texels costs most, and an animated palette is new each frame: where a texture of that place and region
    // was read before, that result serves and one such texture a frame is read again; a new place is read at once, a few a
    // frame.
    const Key place{tex0&0x3FFFFFFFFull,tex0>>37,region};
    if(const auto found=last_at_.find(place);found!=last_at_.end()) {
        if(refreshed_)return found->second;
        refreshed_=true;
    } else if(reads_>=reads_per_frame)return {0,u1-u0-1,0,v1-v0-1,0};
    else ++reads_;
    Visible result{0,u1-u0-1,0,v1-v0-1,0};
    const auto pixels=names_.pixels(tex0);
    const int width=1<<int((tex0>>26)&15),height=1<<int((tex0>>30)&15);
    if(!pixels.empty()) {
        result={1,0,1,0,0};
        std::size_t opaque=0,texels=0;
        int left=u1,right=u0-1,top=v1,bottom=v0-1;
        for(int v=v0;v<v1;++v) {
            const std::uint32_t* row=pixels.data()+std::size_t(std::clamp(v,0,height-1))*width;
            for(int u=u0;u<u1;++u) {
                const std::uint32_t a=row[std::clamp(u,0,width-1)]>>24;
                if(a>16) {left=std::min(left,u);right=std::max(right,u);top=std::min(top,v);bottom=std::max(bottom,v);}
                opaque+=a>=0xF0;
            }
            texels+=std::size_t(u1-u0);
        }
        if(left<=right)result={left-u0,right-u0,top-v0,bottom-v0,0};
        result.opaque=texels?double(opaque)/double(texels):0;
    }
    last_at_[place]=result;
    return visible_[key]=result;
}

bool MenuLayout::layout(std::span<const std::uint8_t> data,const std::array<std::uint64_t,0x64>& regs,unsigned image_left,std::vector<std::uint8_t>& copy) {
    if(stretch<=1.001f)return false;
    auto read=[&](std::size_t offset) {std::uint64_t v;std::memcpy(&v,data.data()+offset,8);return v;};
    // The registers that decide, followed through the transfer; the copy of GS memory takes the rest.
    std::uint64_t prim=regs[0x00],prmodecont=regs[0x1A],prmode=regs[0x1B],texa=regs[0x3B],uv=regs[0x03];
    std::array<std::uint64_t,2> frame{regs[0x4C],regs[0x4D]},test{regs[0x47],regs[0x48]},offset{regs[0x18],regs[0x19]},
                               scissor{regs[0x40],regs[0x41]},tex0{regs[0x06],regs[0x07]};
    // Each vertex: where its X is (as in hud_layout.cpp), its place and texel, the primitive and GIF tag it belongs to,
    // whether it is 2D into the shown frame, the primitive's texture.
    struct Vertex {std::size_t at;double x,y,u,v;unsigned group,tag;bool flat,textured;std::uint64_t tex0;std::uint16_t ofx;unsigned width,height;};
    std::vector<Vertex> vertices;
    unsigned tag_number=0,group=0,in_group=0,per_group=0;
    auto setPrim=[&](std::uint64_t value) {
        prim=value;++group;in_group=0;
        const unsigned type=unsigned(value&7);
        per_group=type==0?1:type==1?2:type==3?3:type==6?2:0;
    };
    const auto shown=[this](std::uint64_t value) {
        return std::find(display_frames_.begin(),display_frames_.end(),std::uint32_t(value&0x1FF))!=display_frames_.end();
    };
    auto setRegister=[&](unsigned reg,std::uint64_t value) {
        switch(reg) {
        case 0x00:setPrim(value);break;
        case 0x03:uv=value;break;
        case 0x1A:prmodecont=value;break;
        case 0x1B:prmode=value;break;
        case 0x3B:texa=value;break;
        case 0x06:case 0x07:tex0[reg-0x06]=value;break;
        case 0x4C:case 0x4D:frame[reg-0x4C]=value;break;
        case 0x47:case 0x48:test[reg-0x47]=value;break;
        case 0x18:case 0x19:offset[reg-0x18]=value;break;
        case 0x40:case 0x41:scissor[reg-0x40]=value;break;
        default:break;
        }
        // The copy of GS memory and the CLUT: uploads, CLUT loads and what the texture's name reads (not the vertices).
        if(reg!=0x01 && reg!=0x02 && reg!=0x03 && reg!=0x04 && reg!=0x05 && reg!=0x0A && reg!=0x0C && reg!=0x0D)names_.reg(reg,value);
    };
    auto vertex=[&](std::size_t at,bool packed) {
        const std::uint64_t attributes=((prmodecont&1)?prim:prmode);
        const unsigned ctx=drawContext(prim,prmodecont,prmode);
        std::uint16_t x,y;std::memcpy(&x,data.data()+at,2);std::memcpy(&y,data.data()+at+(packed?4:2),2);
        const auto ofx=std::uint16_t(offset[ctx]&0xFFFF),ofy=std::uint16_t((offset[ctx]>>32)&0xFFFF);
        const unsigned height=unsigned((scissor[ctx]>>48)&0x7FF)-unsigned((scissor[ctx]>>32)&0x7FF)+1;
        const bool textured=((attributes>>4)&1) && ((attributes>>8)&1); // TME with UV (FST).
        vertices.push_back({at,(double(x)-double(ofx))/16.0,(double(y)-double(ofy))/16.0,double(uv&0x3FFF)/16.0,double((uv>>16)&0x3FFF)/16.0,
                            group,tag_number,shown(frame[ctx]) && hudDraw(frame[ctx],test[ctx],std::uint32_t(frame[ctx]&0x1FF)),textured,tex0[ctx],ofx,
                            unsigned((frame[ctx]>>16)&0x3F)*64,height});
        if(per_group && ++in_group==per_group) {++group;in_group=0;}
    };
    // IMAGE data left over from the last transfer goes to the copy of GS memory first.
    std::size_t at=std::min<std::size_t>(std::size_t(image_left)*16,data.size());
    if(at)names_.image(data.subspan(0,at));
    while(at+16<=data.size()) {
        const auto tag=read(at),descriptors=read(at+8);at+=16;++tag_number;
        const unsigned nloop=unsigned(tag&0x7FFF),flg=unsigned((tag>>58)&3);
        const unsigned nreg=unsigned((tag>>60)&15)?unsigned((tag>>60)&15):16;
        if((tag>>46)&1)setPrim((tag>>47)&0x7FF); // PRE: PRIM from the tag.
        if(flg==0) { // PACKED.
            for(unsigned l=0;l<nloop;++l)for(unsigned r=0;r<nreg && at+16<=data.size();++r,at+=16) {
                const unsigned d=unsigned((descriptors>>(4*r))&15);
                if(d==0x0)setPrim(read(at)&0x7FF);
                else if(d==0x3)uv=(read(at)&0x3FFF)|(((read(at)>>32)&0x3FFF)<<16); // UV in PACKED's form.
                else if(d==0x4 || d==0x5)vertex(at,true);
                else if(d==0xC || d==0xD)vertex(at,false);
                else if(d==0xE) {
                    const unsigned reg=unsigned(read(at+8)&0xFF);
                    if(reg==0x04 || reg==0x05 || reg==0x0C || reg==0x0D)vertex(at,false);else setRegister(reg,read(at));
                }
            }
        } else if(flg==1) { // REGLIST.
            const std::size_t words=std::size_t(nloop)*nreg;
            for(std::size_t w=0;w<words && at+w*8+8<=data.size();++w) {
                const unsigned d=unsigned((descriptors>>(4*(w%nreg)))&15);
                if(d==0x0)setPrim(read(at+w*8)&0x7FF);
                else if(d==0x3)uv=read(at+w*8);
                else if(d==0x4 || d==0x5 || d==0xC || d==0xD)vertex(at+w*8,false);
                else if(d!=0xE && d!=0xF)setRegister(d,read(at+w*8));
            }
            at+=((words+1)/2)*16;
        } else { // IMAGE.
            const std::size_t take=std::min<std::size_t>(std::size_t(nloop)*16,data.size()-at);
            names_.image(data.subspan(at,take));at+=take;
        }
    }
    if(vertices.empty())return false;
    // Each GIF tag's element: wholly 2D into the shown frame, its outline and its visible part (by its quads' textures; a
    // run of sprites, as text is drawn, by its outline).
    struct Element {bool flat=true,textured=true;double x0=1e9,y0=1e9,x1=-1e9,y1=-1e9,vx0=1e9,vx1=-1e9,vy0=1e9,vy1=-1e9,opaque=1;unsigned primitives=0,width=0,height=0;};
    std::vector<Element> elements(tag_number+1);
    for(std::size_t first=0;first<vertices.size();) {
        std::size_t last=first;
        while(last<vertices.size() && vertices[last].group==vertices[first].group)++last;
        ++elements[vertices[first].tag].primitives;first=last;
    }
    for(std::size_t first=0;first<vertices.size();) {
        std::size_t last=first;
        while(last<vertices.size() && vertices[last].group==vertices[first].group)++last;
        auto& e=elements[vertices[first].tag];e.width=vertices[first].width;e.height=vertices[first].height;
        double x0=1e9,x1=-1e9,u0=1e9,u1=-1e9,v0=1e9,v1=-1e9;
        for(std::size_t v=first;v<last;++v) {
            const auto& p=vertices[v];
            e.flat=e.flat && p.flat;e.textured=e.textured && p.textured;
            x0=std::min(x0,p.x);x1=std::max(x1,p.x);u0=std::min(u0,p.u);u1=std::max(u1,p.u);v0=std::min(v0,p.v);v1=std::max(v1,p.v);
            e.y0=std::min(e.y0,p.y);e.y1=std::max(e.y1,p.y);
        }
        e.x0=std::min(e.x0,x0);e.x1=std::max(e.x1,x1);
        double vx0=x0,vx1=x1,vy0=1e9,vy1=-1e9;
        for(std::size_t v=first;v<last;++v) {vy0=std::min(vy0,vertices[v].y);vy1=std::max(vy1,vertices[v].y);}
        const bool large=x1-x0>=vertices[first].width/2 || (x1-x0>=vertices[first].width/8 && e.y1-e.y0>=vertices[first].height/4);
        if(e.textured && e.primitives<=4 && large && last-first>=2 && u1-u0>=1 && x1-x0>=1) {
            // The texture's visible columns, mapped to the frame: x is linear in u across the quad.
            const auto seen=visible(vertices[first].tex0,texa,int(std::floor(u0)),int(std::floor(v0)),int(std::ceil(u1)),std::max(int(std::ceil(v1)),int(std::floor(v0))+1));
            e.opaque=std::min(e.opaque,seen.opaque);
            const auto& a=*std::min_element(vertices.begin()+std::ptrdiff_t(first),vertices.begin()+std::ptrdiff_t(last),[](const Vertex& p,const Vertex& q){return p.x<q.x;});
            const bool flipped=a.u>u0+0.5;
            const auto xAt=[&](double column){const double f=column/(u1-u0);return flipped?x1-f*(x1-x0):x0+f*(x1-x0);};
            if(seen.first>seen.last) {vx0=vy0=1e9;vx1=vy1=-1e9;}
            else {
                vx0=std::min(xAt(seen.first),xAt(seen.last+1));vx1=std::max(xAt(seen.first),xAt(seen.last+1));
                // Rows likewise, y linear in v (its top vertex's v the smaller, or the quad flipped).
                const auto& top=*std::min_element(vertices.begin()+std::ptrdiff_t(first),vertices.begin()+std::ptrdiff_t(last),[](const Vertex& p,const Vertex& q){return p.y<q.y;});
                double y0=1e9,y1=-1e9;for(std::size_t v=first;v<last;++v) {y0=std::min(y0,vertices[v].y);y1=std::max(y1,vertices[v].y);}
                const bool upside=top.v>v0+0.5;
                const auto yAt=[&](double row){const double f=row/std::max(v1-v0,1.0);return upside?y1-f*(y1-y0):y0+f*(y1-y0);};
                vy0=std::min(yAt(seen.top),yAt(seen.bottom+1));vy1=std::max(yAt(seen.top),yAt(seen.bottom+1));
            }
        } else e.opaque=0;
        e.vx0=std::min(e.vx0,vx0);e.vx1=std::max(e.vx1,vx1);e.vy0=std::min(e.vy0,vy0);e.vy1=std::max(e.vy1,vy1);
        first=last;
    }
    bool changed=false;
    std::vector<double> anchors(tag_number+1,-1);
    for(unsigned t=0;t<=tag_number;++t) {
        auto& e=elements[t];
        if(!e.primitives || !e.flat || e.vx0>e.vx1)continue;
        const double width=e.width,height=e.height;
        if(width<=0)continue;
        // Backgrounds stay: visible across 90% of the width, or a large texture opaque all over (a picture's tiles).
        if(std::min(e.vx1,width)-std::max(e.vx0,0.0)>=0.9*width)continue;
        if(e.textured && e.opaque>=0.95 && e.x1-e.x0>=width/8 && e.y1-e.y0>=height/4)continue;
        double anchor;
        const double area=(e.vx1-e.vx0)*(e.vy1-e.vy0);
        const auto inside=std::find_if(placed_.rbegin(),placed_.rend(),[&](const Placed& p) {
            const double w=std::min(e.vx1,p.x1)-std::max(e.vx0,p.x0),h=std::min(e.vy1,p.y1)-std::max(e.vy0,p.y0);
            const bool bar=p.x1-p.x0>=3*(p.y1-p.y0);
            return bar && w>=0.5*(e.vx1-e.vx0) && h>=0.5*(e.vy1-e.vy0) && (p.x1-p.x0)*(p.y1-p.y0)>=4*area;
        });
        if(inside!=placed_.rend())anchor=inside->anchor;
        else if(e.vx0>=width/8 && std::abs(e.vx0-(width-e.vx1))<=width/16)anchor=width/2; // Centred: the title's logo, a question.
        else if(e.vx0<width/4)anchor=0;
        else if(e.vx1>width*3/4)anchor=width;
        else anchor=(e.vx0+e.vx1)/2<width/2?0.0:width;
        anchors[t]=anchor;
        placed_.push_back({e.vx0,e.vy0,e.vx1,e.vy1,anchor});++moved;
    }
    for(const auto& v:vertices) {
        const double anchor=anchors[v.tag];
        if(anchor<0)continue;
        if(!changed) {copy.assign(data.begin(),data.end());changed=true;}
        const double x=anchor+(v.x-anchor)/stretch;
        const auto fixed=std::uint16_t(std::clamp(std::lround(x*16)+long(v.ofx),0L,65535L));
        std::memcpy(copy.data()+v.at,&fixed,2);
    }
    return changed;
}
