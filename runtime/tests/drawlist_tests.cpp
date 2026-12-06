// The GS front end and its frame record (gs/drawlist/gs_front_end.h, docs/plans/graphics/NATIVE_RENDERER_PLAN.md stage 2):
// primitive assembly, attributes, ADC, uploads across transfers, CLUT loads, refusals and the census, without a GPU.
#include "gs/drawlist/gs_front_end.h"
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool ok,const char* what) {if(!ok)throw std::runtime_error(std::string("Draw list check failed: ")+what);}

struct Gif {
    std::vector<std::uint8_t> bytes;
    void qword(std::uint64_t lo,std::uint64_t hi) {for(auto v:{lo,hi})for(int b=0;b<8;++b)bytes.push_back(std::uint8_t(v>>(8*b)));}
    void packedTag(unsigned loops,unsigned nreg,std::uint64_t descriptors,int prim=-1) {
        std::uint64_t tag=loops|(std::uint64_t(nreg)<<60);
        if(prim>=0)tag|=(1ull<<46)|(std::uint64_t(prim)<<47);
        qword(tag,descriptors);
    }
    void ad(unsigned reg,std::uint64_t value) {qword(value,reg);}
    void xyz2(unsigned x,unsigned y,unsigned z=0,bool adc=false) {qword(std::uint64_t(x*16)|(std::uint64_t(y*16)<<32),std::uint64_t(z)|(adc?1ull<<47:0));}
    void uv(unsigned u,unsigned v) {qword(std::uint64_t(u*16)|(std::uint64_t(v*16)<<32),0);}
};
// The vertex a primitive's n-th index names.
const GsVertex& at(const GsFrontEnd& fe,std::size_t n) {return fe.record.vertices[fe.record.indices[n]];}
// One tag of `count` XYZ2 vertices with PRIM `prim` set by PRE.
Gif vertices(unsigned prim,unsigned count,int adc_at=-1) {
    Gif g;g.packedTag(count,1,0x5,int(prim));
    for(unsigned n=0;n<count;++n)g.xyz2(10*n,20+n,0,int(n)==adc_at);
    return g;
}
}

int main() {
    try {
        {
            // A strip of 4 vertices: 2 triangles sharing an edge; a fan of 5: 3 triangles around the first.
            GsFrontEnd fe;fe.transfer(vertices(4,4).bytes);
            check(fe.record.draws.size()==1 && fe.record.indices.size()==6 && fe.record.vertices.size()==4 && fe.record.kicks==4,"a strip of 4: two triangles in one draw");
            check(fe.record.indices[3]==fe.record.indices[1] && fe.record.indices[4]==fe.record.indices[2],"the second triangle reuses the strip's last two");
            GsFrontEnd fan;fan.transfer(vertices(5,5).bytes);
            check(fan.record.indices.size()==9 && fan.record.indices[3]==fan.record.indices[0] && fan.record.indices[6]==fan.record.indices[0],"a fan's triangles share its first vertex");
        }
        {
            // ADC: the third vertex of a strip is queued without drawing; the fourth draws with the two before it.
            GsFrontEnd fe;fe.transfer(vertices(4,4,2).bytes);
            check(fe.record.indices.size()==3 && fe.record.kicks==3,"an ADC vertex draws nothing but moves the strip on");
            check(at(fe,0).xyz==(std::uint64_t(10*16)|(std::uint64_t(21*16)<<16)),"the drawn triangle starts at the strip's second vertex");
        }
        {
            // A sprite with UV under PRIM's attributes (TME, FST), then the same with PRMODECONT 0 taking PRMODE's.
            GsFrontEnd fe;Gif g;g.packedTag(2,2,0x53,6|(1<<4)|(1<<8));g.uv(0,0);g.xyz2(0,0);g.uv(64,64);g.xyz2(64,64);
            fe.transfer(g.bytes);
            check(fe.record.draws.size()==1 && fe.record.draws[0].primitive==GsPrimitive::sprite,"one sprite");
            check(fe.record.states[0].attributes==((1u<<4)|(1u<<8)),"PRIM's attributes");
            check(at(fe,1).uv==(std::uint32_t(64*16)|(std::uint32_t(64*16)<<16)),"the second vertex keeps its UV");
            Gif h;h.packedTag(2,1,0xE);h.ad(0x1A,0);h.ad(0x1B,1<<6);
            h.packedTag(2,1,0x5,6);h.xyz2(0,0);h.xyz2(8,8);
            fe.transfer(h.bytes);
            check(fe.record.draws.size()==2 && fe.record.states[fe.record.draws[1].state].attributes==(1u<<6),"PRMODECONT 0: PRMODE's attributes, a new draw");
        }
        {
            // An upload whose IMAGE data runs into the next transfer, a CLUT load, a refused register.
            GsFrontEnd fe;Gif a;a.packedTag(4,1,0xE);
            a.ad(0x50,(0x3000ull<<32)|(1ull<<48));a.ad(0x51,0);a.ad(0x52,8|(8ull<<32));a.ad(0x53,0); // 8 x 8 PSMCT32: 256 bytes.
            a.qword(16|(2ull<<58),0);for(int n=0;n<8;++n)a.qword(n,n);                                   // 8 of its 16 quadwords.
            fe.transfer(a.bytes);
            Gif b;for(int n=8;n<16;++n)b.qword(n,n);
            fe.transfer(b.bytes);
            check(fe.record.transfers.size()==1 && fe.record.transfers[0].bytes==256 && fe.census.uploads==1,"an upload across two transfers");
            Gif c;c.packedTag(2,1,0xE);c.ad(0x06,(1ull<<61)|(0x3020ull<<37));c.ad(0x10,5);
            fe.transfer(c.bytes);
            check(fe.record.clut_loads.size()==1 && fe.record.events.back().kind==GsEvent::Kind::clut_load,"a CLUT load in order");
            check(fe.refused==1 && fe.refused_registers.count(0x10),"an unknown register refused by name");
        }
        {
            // A change of state splits draws; the same state again extends the last one; the census counts after a flip.
            GsFrontEnd fe;Gif g;g.packedTag(1,1,0xE);g.ad(0x00,3);
            g.packedTag(3,1,0x5);g.xyz2(0,0);g.xyz2(4,0);g.xyz2(0,4);
            g.packedTag(1,1,0xE);g.ad(0x42,0x44);
            g.packedTag(3,1,0x5);g.xyz2(0,0);g.xyz2(4,0);g.xyz2(0,4);
            g.packedTag(3,1,0x5);g.xyz2(0,0);g.xyz2(4,0);g.xyz2(0,4);
            fe.transfer(g.bytes);
            check(fe.record.draws.size()==2 && fe.record.draws[1].index_count==6,"state change splits, same state extends");
            fe.flip();
            check(fe.census.frames==1 && fe.census.primitives==3 && fe.census.by_type[3]==3 && fe.census.draws==2 && fe.record.draws.empty(),"census after a flip");
            check(fe.census.feature("shade flat")==3 && fe.census.feature("never")==0,"features counted");
        }
        std::cout<<"Draw list tests passed"<<std::endl;
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
}
