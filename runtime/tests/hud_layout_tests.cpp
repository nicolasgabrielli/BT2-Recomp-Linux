// The fight's HUD at its own proportions on a wider picture (gs/cpu/hud_layout.h): which DIRECT draws move, where to.
#include "gs/cpu/hud_layout.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool ok,const char* what) {if(!ok)throw std::runtime_error(std::string("HUD layout check failed: ")+what);}

constexpr std::uint64_t ofx=1792*16,ofy=1824*16; // XYOFFSET: the 512 x 448 frame in the middle of GS space.
constexpr std::uint32_t scene=0x70;              // The scene's frame (FBP).
constexpr double stretch=1.75;                   // 21:9 over 4:3.

std::array<std::uint64_t,0x64> registers() {
    std::array<std::uint64_t,0x64> r{};
    r[0x4C]=scene|(8ull<<16);                     // FRAME_1: the scene's, 512 wide.
    r[0x47]=(1ull<<16)|(1ull<<17);                // TEST_1: depth test ALWAYS.
    r[0x4E]=1ull<<32;                             // ZBUF_1: no depth writes.
    r[0x18]=ofx|(ofy<<32);                        // XYOFFSET_1.
    r[0x40]=0|(511ull<<16)|(0ull<<32)|(447ull<<48); // SCISSOR_1: 512 x 448.
    r[0x1A]=1;                                    // PRMODECONT: PRIM's attributes.
    return r;
}

struct Gif {
    std::vector<std::uint8_t> bytes;
    void qword(std::uint64_t lo,std::uint64_t hi) {for(auto v:{lo,hi})for(int b=0;b<8;++b)bytes.push_back(std::uint8_t(v>>(8*b)));}
    // A PACKED tag: PRE with PRIM `prim`, NLOOP `loops`, its registers' descriptors.
    void packedTag(unsigned loops,unsigned nreg,std::uint64_t descriptors,int prim=-1) {
        std::uint64_t tag=loops|(std::uint64_t(nreg)<<60);
        if(prim>=0)tag|=(1ull<<46)|(std::uint64_t(prim)<<47);
        qword(tag,descriptors);
    }
    void xyz2(double x,double y) {qword((std::uint64_t(std::lround(x*16))+ofx)|((std::uint64_t(std::lround(y*16))+ofy)<<32),0);}
    void ad(unsigned reg,std::uint64_t value) {qword(value,reg);}
};
// A sprite at x0..x1, y0..y1 (screen pixels) in its own tag.
void sprite(Gif& g,double x0,double y0,double x1,double y1) {g.packedTag(2,1,0x5,6);g.xyz2(x0,y0);g.xyz2(x1,y1);}
double xAt(const std::vector<std::uint8_t>& data,std::size_t at) {std::uint16_t x;std::memcpy(&x,data.data()+at,2);return (double(x)-double(ofx))/16;}
bool near(double a,double b) {return std::abs(a-b)<=1.0/16;}
}

int main() {
    try {
        const auto regs=registers();
        const HudLayoutState state{&regs,scene,float(stretch),0};
        std::vector<std::uint8_t> copy;
        {
            // A gauge at the left, one at the right and the timer in the middle: each narrowed toward its edge or the middle.
            Gif g;sprite(g,16,8,80,72);sprite(g,440,8,504,72);sprite(g,232,8,280,40);
            check(hudLayout(g.bytes,state,copy),"the HUD's draws move");
            check(near(xAt(copy,16),16/stretch) && near(xAt(copy,32),80/stretch),"the left one toward the left edge");
            check(near(xAt(copy,64),512-(512-440)/stretch) && near(xAt(copy,80),512-(512-504)/stretch),"the right one toward the right edge");
            check(near(xAt(copy,112),256-(256-232)/stretch) && near(xAt(copy,128),256+(280-256)/stretch),"the middle one about the middle");
            check(xAt(g.bytes,16)==16,"the game's own data is not changed");
        }
        {
            // A full-frame pass in 32 strips 16 pixels wide, as the fight's blur draws it: left alone.
            Gif g;g.packedTag(64,1,0x5,6);
            for(int s=0;s<32;++s) {g.xyz2(16*s,0);g.xyz2(16*s+16,448);}
            check(!hudLayout(g.bytes,state,copy),"a full-frame pass in strips stays");
        }
        {
            // A sprite as tall as the frame (a strip of a pass split over tags): left alone.
            Gif g;sprite(g,0,0,16,448);
            check(!hudLayout(g.bytes,state,copy),"a primitive taller than half the frame stays");
        }
        {
            // Depth tested (an effect placed in the scene), or into another frame (the radar's scratch buffer): left alone.
            Gif tested;tested.packedTag(1,1,0xE);tested.ad(0x47,(1ull<<16)|(2ull<<17));sprite(tested,16,8,80,72);
            check(!hudLayout(tested.bytes,state,copy),"a depth-tested draw stays");
            Gif other;other.packedTag(1,1,0xE);other.ad(0x4C,0x1C|(2ull<<16));sprite(other,16,8,80,72);
            check(!hudLayout(other.bytes,state,copy),"a draw into another frame stays");
        }
        {
            // The attacks' names: no depth test (TEST 0) and depth writes on, still the HUD's 2D.
            Gif names;names.packedTag(2,1,0xE);names.ad(0x47,0);names.ad(0x4E,0);sprite(names,16,8,80,72);
            check(hudLayout(names.bytes,state,copy),"a HUD draw writing depth without a depth test moves");
        }
        {
            // A name of sprites from x 8 past the middle (one GIF tag, narrower than three quarters of the frame) moves as one
            // piece to the left edge; the same sprites in tags of their own would each go to their nearer edge.
            Gif name;name.packedTag(8,1,0x5,6);
            for(int n=0;n<4;++n) {name.xyz2(8+n*70,93);name.xyz2(8+n*70+66,115);}
            check(hudLayout(name.bytes,state,copy) && near(xAt(copy,16),8/stretch) && near(xAt(copy,16+7*16),(8+3*70+66)/stretch),
                  "a name across the middle stays in one piece");
        }
        {
            // Not wider (stretch 1), or no scene drawn yet: nothing moves.
            Gif g;sprite(g,16,8,80,72);
            HudLayoutState same=state;same.stretch=1;
            check(!hudLayout(g.bytes,same,copy),"at 4:3 nothing moves");
            HudLayoutState none=state;none.scene_frame=~0u;
            check(!hudLayout(g.bytes,none,copy),"before a scene nothing moves");
        }
        {
            // REGLIST: XYZ2 in the register's form (X then Y in the low 32 bits).
            Gif g;g.qword(1|(1ull<<46)|(6ull<<47)|(1ull<<58)|(2ull<<60),0x55);
            const auto raw=[](double x,double y){return (std::uint64_t(std::lround(x*16))+ofx)|((std::uint64_t(std::lround(y*16))+ofy)<<16);};
            g.qword(raw(16,8),raw(80,72));
            check(hudLayout(g.bytes,state,copy) && near(xAt(copy,16),16/stretch) && near(xAt(copy,24),80/stretch),"REGLIST vertices move");
        }
        std::cout<<"HUD layout tests passed\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
