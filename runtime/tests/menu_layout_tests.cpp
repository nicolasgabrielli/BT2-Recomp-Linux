// The menus laid out across a wider picture (gs/cpu/menu_layout.h): which draws move, where to, and what stays.
#include "gs/cpu/menu_layout.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool ok,const char* what) {if(!ok)throw std::runtime_error(std::string("Menu layout check failed: ")+what);}

constexpr std::uint64_t ofx=1792*16,ofy=1824*16; // XYOFFSET: the 512 x 448 frame in the middle of GS space.
constexpr std::uint32_t shown=0x70;              // The frame the display shows (FBP).
constexpr double stretch=1.75;                   // 21:9 over 4:3.

std::array<std::uint64_t,0x64> registers() {
    std::array<std::uint64_t,0x64> r{};
    r[0x4C]=shown|(8ull<<16);                     // FRAME_1: the shown frame, 512 wide.
    r[0x47]=(1ull<<16)|(1ull<<17);                // TEST_1: depth test ALWAYS.
    r[0x18]=ofx|(ofy<<32);                        // XYOFFSET_1.
    r[0x40]=0|(511ull<<16)|(0ull<<32)|(447ull<<48); // SCISSOR_1: 512 x 448.
    r[0x1A]=1;                                    // PRMODECONT: PRIM's attributes.
    return r;
}

struct Gif {
    std::vector<std::uint8_t> bytes;
    void qword(std::uint64_t lo,std::uint64_t hi) {for(auto v:{lo,hi})for(int b=0;b<8;++b)bytes.push_back(std::uint8_t(v>>(8*b)));}
    void packedTag(unsigned loops,unsigned nreg,std::uint64_t descriptors,int prim=-1) {
        std::uint64_t tag=loops|(std::uint64_t(nreg)<<60);
        if(prim>=0)tag|=(1ull<<46)|(std::uint64_t(prim)<<47);
        qword(tag,descriptors);
    }
    void xyz2(double x,double y) {qword((std::uint64_t(std::lround(x*16))+ofx)|((std::uint64_t(std::lround(y*16))+ofy)<<32),0);}
    void uv(double u,double v) {qword(std::uint64_t(std::lround(u*16))|(std::uint64_t(std::lround(v*16))<<32),0);}
    void ad(unsigned reg,std::uint64_t value) {qword(value,reg);}
    // A 64 x 64 PSMCT32 texture at block `tbp`, its columns from `opaque_from` to `opaque_to` opaque, the rest transparent.
    void upload(unsigned tbp,unsigned opaque_from,unsigned opaque_to) {
        packedTag(4,1,0xE);
        ad(0x50,(std::uint64_t(tbp)<<32)|(1ull<<48)); // BITBLTBUF: to tbp, 64 wide, PSMCT32.
        ad(0x51,0);ad(0x52,64|(64ull<<32));ad(0x53,0); // TRXPOS, TRXREG 64 x 64, TRXDIR host->local.
        qword(1024|(2ull<<58),0);                      // IMAGE, 1,024 quadwords.
        for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;x+=4) {
            std::uint32_t p[4];
            for(unsigned k=0;k<4;++k)p[k]=x+k>=opaque_from && x+k<opaque_to?0x80FFFFFFu:0;
            qword(p[0]|(std::uint64_t(p[1])<<32),p[2]|(std::uint64_t(p[3])<<32));
        }
    }
    // TEX0_1 for that texture (64 x 64, its alpha used).
    void texture(unsigned tbp) {packedTag(1,1,0xE);ad(0x06,tbp|(1ull<<14)|(6ull<<26)|(6ull<<30)|(1ull<<34));}
};
// A sprite at x0..x1, y0..y1 in its own tag; textured: with UV over the whole 64 x 64 texture.
void sprite(Gif& g,double x0,double y0,double x1,double y1) {g.packedTag(2,1,0x5,6);g.xyz2(x0,y0);g.xyz2(x1,y1);}
void texturedSprite(Gif& g,double x0,double y0,double x1,double y1) {
    g.packedTag(2,2,0x53,6|(1<<4)|(1<<8));g.uv(0,0);g.xyz2(x0,y0);g.uv(64,64);g.xyz2(x1,y1);
}
double xAt(const std::vector<std::uint8_t>& data,std::size_t at) {std::uint16_t x;std::memcpy(&x,data.data()+at,2);return (double(x)-double(ofx))/16;}
bool near(double a,double b) {return std::abs(a-b)<=1.0/16;}
// Where the n-th sprite's two vertices are in a transfer of untextured sprites, each in its own tag (tag, two XYZ2).
std::size_t vertexAt(unsigned sprite,unsigned vertex) {return std::size_t(sprite)*48+16+std::size_t(vertex)*16;}
}

int main() {
    try {
        const auto regs=registers();
        const std::uint32_t frames[]{shown};
        std::vector<std::uint8_t> copy;
        {
            MenuLayout menu;menu.newFrame(frames);
            Gif g;sprite(g,16,8,80,72);sprite(g,440,300,504,360);sprite(g,192,100,320,140);sprite(g,0,320,512,448);
            check(!menu.layout(g.bytes,regs,0,copy),"nothing moves at the game's shape");
            menu.stretch=float(stretch);
            check(menu.layout(g.bytes,regs,0,copy),"a menu's draws move");
            check(near(xAt(copy,vertexAt(0,0)),16/stretch) && near(xAt(copy,vertexAt(0,1)),80/stretch),"the title toward the left edge");
            check(near(xAt(copy,vertexAt(1,0)),512-(512-440)/stretch) && near(xAt(copy,vertexAt(1,1)),512-(512-504)/stretch),"the buttons toward the right edge");
            check(near(xAt(copy,vertexAt(2,0)),256-64/stretch) && near(xAt(copy,vertexAt(2,1)),256+64/stretch),"a centred question about the middle");
            check(xAt(copy,vertexAt(3,0))==0 && xAt(copy,vertexAt(3,1))==512,"the dialogue box across the width stays");
            check(xAt(g.bytes,vertexAt(0,0))==16,"the game's own data is not changed");
            check(menu.moved==3,"three elements moved");
        }
        {
            // A bar ending in the right quarter, then an icon on it that would by itself go left: it stays on its bar.
            MenuLayout menu;menu.newFrame(frames);menu.stretch=float(stretch);
            Gif g;sprite(g,200,80,500,120);sprite(g,210,84,240,116);
            check(menu.layout(g.bytes,regs,0,copy),"the bar and its icon move");
            check(near(xAt(copy,vertexAt(1,0)),512-(512-210)/stretch),"the icon with its bar, toward the right edge");
            // A next frame forgets the bar: alone, the icon goes left.
            menu.newFrame(frames);
            Gif icon;sprite(icon,210,84,240,116);
            check(menu.layout(icon.bytes,regs,0,copy) && near(xAt(copy,vertexAt(0,0)),210/stretch),"alone, toward the left edge");
            check(menu.moved_last_frame==2,"the last frame's count kept");
        }
        {
            // A quad across the width whose texture is visible only in its left half (as the game's titles are): it is the
            // visible half that decides, so it goes left instead of staying as a background.
            MenuLayout menu;menu.newFrame(frames);menu.stretch=float(stretch);
            Gif g;g.upload(0x3000,0,32);g.texture(0x3000);
            const std::size_t quad=g.bytes.size();
            texturedSprite(g,0,24,512,64);
            check(menu.layout(g.bytes,regs,0,copy),"the title quad moves");
            check(near(xAt(copy,quad+32),0) && near(xAt(copy,quad+64),512/stretch),"its visible half toward the left edge");
            // The same quad with a texture visible across it is a background: it stays.
            Gif wide;wide.upload(0x3400,0,64);wide.texture(0x3400);texturedSprite(wide,0,24,512,64);
            check(!menu.layout(wide.bytes,regs,0,copy),"visible across the width: stays");
            // A large opaque piece of a picture drawn in tiles: stays.
            Gif tile;tile.texture(0x3400);texturedSprite(tile,128,0,256,256);
            check(!menu.layout(tile.bytes,regs,0,copy),"an opaque tile of the background stays");
        }
        {
            // Into another frame (a texture drawn off screen), or depth tested: stays.
            MenuLayout menu;menu.newFrame(frames);menu.stretch=float(stretch);
            Gif other;other.packedTag(1,1,0xE);other.ad(0x4C,0x1C|(8ull<<16));sprite(other,16,8,80,72);
            check(!menu.layout(other.bytes,regs,0,copy),"a draw into a frame not shown stays");
            Gif tested;tested.packedTag(1,1,0xE);tested.ad(0x47,(1ull<<16)|(2ull<<17));sprite(tested,16,8,80,72);
            check(!menu.layout(tested.bytes,regs,0,copy),"a depth-tested draw stays");
        }
        std::cout<<"Menu layout tests passed"<<std::endl;
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
}
