#include "gs/drawlist/gs_front_end.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
const char* psmName(unsigned psm) {
    switch(psm) {
    case 0x00:return "CT32";case 0x01:return "CT24";case 0x02:return "CT16";case 0x0A:return "CT16S";
    case 0x13:return "T8";case 0x14:return "T4";case 0x1B:return "T8H";case 0x24:return "T4HL";case 0x2C:return "T4HH";
    case 0x30:return "Z32";case 0x31:return "Z24";case 0x32:return "Z16";case 0x3A:return "Z16S";default:return "PSM?";
    }
}
// Bits per pixel of a transfer format, 0 for one the GS has not (as the sink's transferBits).
unsigned transferBits(unsigned psm) {
    switch(psm) {
    case 0x00:case 0x30:return 32;case 0x01:case 0x31:return 24;case 0x02:case 0x0A:case 0x32:case 0x3A:return 16;
    case 0x13:case 0x1B:return 8;case 0x14:case 0x24:case 0x2C:return 4;default:return 0;
    }
}
std::string hex(std::uint64_t v) {char b[24];std::snprintf(b,sizeof b,"%llx",static_cast<unsigned long long>(v));return b;}
// The census's keys for a draw state: what a hardware rasterizer has to reproduce for it.
std::vector<std::string> featureKeys(const GsDrawState& s) {
    std::vector<std::string> keys;
    const auto a=s.attributes;
    keys.push_back((a>>3)&1?"shade gouraud":"shade flat");
    if((a>>4)&1) {
        const unsigned psm=unsigned((s.tex0>>20)&63);
        keys.push_back(std::string("texture ")+psmName(psm)+" tfx"+std::to_string((s.tex0>>35)&3)+" tcc"+std::to_string((s.tex0>>34)&1));
        if(psm==0x13 || psm==0x14 || psm==0x1B || psm==0x24 || psm==0x2C)
            keys.push_back(std::string("clut ")+psmName(unsigned((s.tex0>>51)&15))+" csm"+std::to_string((s.tex0>>55)&1));
        keys.push_back((a>>8)&1?"texcoords uv":"texcoords stq");
        keys.push_back("filter mag"+std::to_string((s.tex1>>5)&1)+" min"+std::to_string((s.tex1>>6)&7)+(((s.tex1>>2)&7)?" mip":""));
        keys.push_back("clamp wms"+std::to_string(s.clamp&3)+" wmt"+std::to_string((s.clamp>>2)&3));
    }
    if((a>>5)&1)keys.push_back("fog");
    if((a>>6)&1) {
        const unsigned A=unsigned(s.alpha&3),B=unsigned((s.alpha>>2)&3),C=unsigned((s.alpha>>4)&3),D=unsigned((s.alpha>>6)&3);
        keys.push_back("blend "+std::to_string(A)+std::to_string(B)+std::to_string(C)+std::to_string(D)+(C==2?" fix"+hex((s.alpha>>32)&0xFF):""));
    }
    if((a>>7)&1)keys.push_back("aa1");
    if(s.test&1)keys.push_back("alpha test atst"+std::to_string((s.test>>1)&7)+" afail"+std::to_string((s.test>>12)&3));
    if((s.test>>14)&1)keys.push_back("destination alpha test datm"+std::to_string((s.test>>15)&1));
    if((s.test>>16)&1)keys.push_back("depth test ztst"+std::to_string((s.test>>17)&3));
    keys.push_back(std::string("frame ")+psmName(unsigned((s.frame>>24)&63))+(((s.frame>>32)&0xFFFFFFFFull)?" fbmsk "+hex((s.frame>>32)&0xFFFFFFFFull):""));
    keys.push_back((s.zbuf>>32)&1?"depth write off":std::string("depth write ")+psmName(unsigned(((s.zbuf>>24)&15)|0x30)));
    if(s.fba&1)keys.push_back("fba");
    if(s.pabe&1)keys.push_back("pabe");
    if(!(s.colclamp&1))keys.push_back("colclamp off");
    if(s.dthe&1)keys.push_back("dither");
    return keys;
}
}

std::uint32_t GsCensus::featureId(const std::string& name) {
    auto [it,added]=feature_index.try_emplace(name,std::uint32_t(features.size()));
    if(added)features.push_back({name,0});
    return it->second;
}

std::uint64_t GsCensus::feature(const std::string& name) const {
    const auto it=feature_index.find(name);
    return it==feature_index.end()?0:features[it->second].second;
}

std::string GsCensus::text(std::size_t most_features) const {
    std::string out;
    char line[512];
    std::snprintf(line,sizeof line,"GS draw list census: %llu frames, %llu transfers, %llu kicks, %llu primitives (points %llu, lines %llu, line strips %llu, "
                  "triangles %llu, strips %llu, fans %llu, sprites %llu), %llu draws (at most %llu a frame), %llu draw states (at most %llu a frame), "
                  "%llu uploads (%llu bytes), %llu local copies, %llu readbacks, %llu CLUT loads",
                  (unsigned long long)frames,(unsigned long long)transfers,(unsigned long long)kicks,(unsigned long long)primitives,
                  (unsigned long long)by_type[0],(unsigned long long)by_type[1],(unsigned long long)by_type[2],(unsigned long long)by_type[3],
                  (unsigned long long)by_type[4],(unsigned long long)by_type[5],(unsigned long long)by_type[6],(unsigned long long)draws,
                  (unsigned long long)most_draws,(unsigned long long)states,(unsigned long long)most_states,(unsigned long long)uploads,
                  (unsigned long long)upload_bytes,(unsigned long long)copies,(unsigned long long)readbacks,(unsigned long long)clut_loads);
    out+=line;
    auto sorted=features;
    std::sort(sorted.begin(),sorted.end(),[](const auto& a,const auto& b){return a.second!=b.second?a.second>b.second:a.first<b.first;});
    out+="\nGS draw list features (primitives drawn with each):";
    for(std::size_t n=0;n<sorted.size() && n<most_features;++n)out+="\n  "+std::to_string(sorted[n].second)+"  "+sorted[n].first;
    if(sorted.size()>most_features)out+="\n  ... "+std::to_string(sorted.size()-most_features)+" more";
    return out;
}

// Here, with the handlers beside it, so the walk calls them inline.
void GsFrontEnd::transfer(std::span<const std::uint8_t> data) {++census.transfers;reader_.read(data,*this);}

void GsFrontEnd::packed(unsigned d,std::uint64_t lo,std::uint64_t hi) {
    switch(d) {
    case 0x0:write(0x00,lo&0x7FF);break;
    // Vertex data: none of it is draw state, so it skips write()'s checks.
    case 0x1:regs[0x01]=(lo&0xFF)|((lo>>24)&0xFF00)|((hi&0xFF)<<16)|(((hi>>32)&0xFF)<<24)|(std::uint64_t(q)<<32);break;
    case 0x2:q=std::uint32_t(hi);regs[0x02]=lo;break;
    case 0x3:regs[0x03]=(lo&0x3FFF)|(((lo>>32)&0x3FFF)<<16);break;
    case 0x4: {
        const unsigned reg=(hi>>47)&1?0x0C:0x04;
        vertex(reg,regs[reg]=(lo&0xFFFF)|(((lo>>32)&0xFFFF)<<16)|(((hi>>4)&0xFFFFFF)<<32)|(((hi>>36)&0xFF)<<56),reg==0x04);
        break;
    }
    case 0x5: {
        const unsigned reg=(hi>>47)&1?0x0D:0x05;
        vertex(reg,regs[reg]=(lo&0xFFFF)|(((lo>>32)&0xFFFF)<<16)|((hi&0xFFFFFFFF)<<32),reg==0x05);
        break;
    }
    case 0xA:regs[0x0A]=((hi>>36)&0xFF)<<56;break;
    case 0xE:write(unsigned(hi&0xFF),lo);break;
    case 0xF:break;
    default:write(d,lo);break; // TEX0_1/2, CLAMP_1/2, XYZF3, XYZ3: register-valued.
    }
}

void GsFrontEnd::reglist(unsigned d,std::uint64_t value) {
    if(d==0xE || d==0xF)return; // A+D has no REGLIST meaning; NOP.
    write(d,value);
}

void GsFrontEnd::write(unsigned reg,std::uint64_t value) {
    if(reg>=regs.size() || (reg>0x0F && reg<0x14) || reg==0x54) {++refused;++refused_registers[reg];return;}
    // A register the draw state is made of, changed: the state is built again at the next primitive.
    if(regs[reg]!=value && reg<0x50 && reg!=0x01 && reg!=0x02 && reg!=0x03 && reg!=0x04 && reg!=0x05 && reg!=0x0A && reg!=0x0C && reg!=0x0D)
        state_dirty_=run_key_dirty_=true;
    if(reg==0x00 || reg==0x53)run_open_=false;
    regs[reg]=value;
    switch(reg) {
    case 0x00:queued_=0;break;
    case 0x04:case 0x05:vertex(reg,value,true);break;
    case 0x0C:case 0x0D:vertex(reg,value,false);break;
    case 0x06:case 0x07:
        if((value>>61)&7) {record.clut_loads.push_back({value,regs[0x1C]});record.events.push_back({GsEvent::Kind::clut_load,std::uint32_t(record.clut_loads.size()-1)});++census.clut_loads;}
        break;
    case 0x53:startTransfer(value);break;
    case 0x61:record.events.push_back({GsEvent::Kind::finish,0});break;
    default:break;
    }
}

GsDrawState GsFrontEnd::state() const {
    const std::uint64_t source=(regs[0x1A]&1)?regs[0x00]:regs[0x1B];
    const unsigned c=unsigned((source>>9)&1);
    GsDrawState s;
    s.attributes=source&0x7F8;
    s.tex0=regs[0x06+c];s.clamp=regs[0x08+c];s.tex1=regs[0x14+c];s.xyoffset=regs[0x18+c];s.scissor=regs[0x40+c];s.alpha=regs[0x42+c];
    s.test=regs[0x47+c];s.fba=regs[0x4A+c];s.frame=regs[0x4C+c];s.zbuf=regs[0x4E + c];
    s.texa=regs[0x3B];s.fogcol=regs[0x3D];s.dimx=regs[0x44];s.dthe=regs[0x45];s.colclamp=regs[0x46];s.pabe=regs[0x49];s.texclut=regs[0x1C];
    // CLD (bits 61-63) loads the CLUT; it does not change how a primitive is drawn.
    s.tex0&=~(7ull<<61);
    return s;
}

std::uint32_t GsFrontEnd::internState() {
    if(last_state_!=~0u && !state_dirty_)return last_state_;
    state_dirty_=false;
    const auto s=state();
    if(last_state_!=~0u && s==last_state_value_)return last_state_;
    auto [it,added]=state_index_.try_emplace(s,std::uint32_t(record.states.size()));
    if(added)record.states.push_back(s);
    last_state_=it->second;last_state_value_=s;
    return last_state_;
}

void GsFrontEnd::emit(std::uint32_t a,std::uint32_t b,std::uint32_t c,unsigned count,GsPrimitive primitive,unsigned type) {
    ++census.primitives;++census.by_type[type&7];
    const auto s=internState();
    const bool extend=!record.draws.empty() && !record.events.empty() && record.events.back().kind==GsEvent::Kind::draw
                      && record.draws.back().state==s && record.draws.back().primitive==primitive;
    if(!extend) {
        record.draws.push_back({s,primitive,std::uint32_t(record.indices.size()),0});
        record.events.push_back({GsEvent::Kind::draw,std::uint32_t(record.draws.size()-1)});
    }
    record.indices.push_back(a);if(count>1)record.indices.push_back(b);if(count>2)record.indices.push_back(c);
    record.draws.back().index_count+=count;
}

void GsFrontEnd::countRun() {
    if(run_key_dirty_) {
        run_key_dirty_=false;
        const std::uint64_t prim=(regs[0x1A]&1)?regs[0x00]:((regs[0x00]&7)|(regs[0x1B]&~7ull));
        const unsigned c=unsigned((prim>>9)&1);
        const std::array<std::uint64_t,20> key{prim,regs[0x06+c],regs[0x08+c],regs[0x14+c],regs[0x18+c],regs[0x40+c],regs[0x42+c],regs[0x47+c],
                                               regs[0x4A+c],regs[0x4C+c],regs[0x4E + c],regs[0x3B],regs[0x1C],regs[0x45],regs[0x46],regs[0x49],regs[0x3D],regs[0x22],regs[0x44],0};
        if(key!=run_key_) {run_key_=key;run_open_=false;}
    }
    if(!run_open_) {run_open_=true;++record.runs;++census.runs;}
}

void GsFrontEnd::vertex(unsigned reg,std::uint64_t xyz,bool draw) {
    countRun();
    const auto v=std::uint32_t(record.vertices.size());
    record.vertices.push_back({xyz,regs[0x01],regs[0x02],std::uint32_t(regs[0x03]),std::uint8_t(regs[0x0A]>>56),reg==0x04 || reg==0x0C});
    if(draw) {++record.kicks;++census.kicks;}
    const unsigned type=unsigned(regs[0x00]&7); // The type is PRIM's whatever PRMODECONT says (it picks the attributes).
    switch(type) {
    case 0:if(draw)emit(v,0,0,1,GsPrimitive::point,0);break;
    case 1:queue_[queued_++]=v;if(queued_==2) {if(draw)emit(queue_[0],queue_[1],0,2,GsPrimitive::line,1);queued_=0;}break;
    case 2:
        if(queued_==0) {queue_[0]=v;queued_=1;}
        else {if(draw)emit(queue_[0],v,0,2,GsPrimitive::line,2);queue_[0]=v;}
        break;
    case 3:queue_[queued_++]=v;if(queued_==3) {if(draw)emit(queue_[0],queue_[1],queue_[2],3,GsPrimitive::triangle,3);queued_=0;}break;
    case 4:
        if(queued_<2)queue_[queued_++]=v;
        else {if(draw)emit(queue_[0],queue_[1],v,3,GsPrimitive::triangle,4);queue_[0]=queue_[1];queue_[1]=v;}
        break;
    case 5:
        if(queued_==0) {fan_first_=v;queued_=1;}
        else if(queued_==1) {queue_[1]=v;queued_=2;}
        else {if(draw)emit(fan_first_,queue_[1],v,3,GsPrimitive::triangle,5);queue_[1]=v;}
        break;
    case 6:queue_[queued_++]=v;if(queued_==2) {if(draw)emit(queue_[0],queue_[1],0,2,GsPrimitive::sprite,6);queued_=0;}break;
    default:++refused;++refused_registers[0x100];break; // PRIM type 7 is reserved.
    }
}

void GsFrontEnd::startTransfer(std::uint64_t trxdir) {
    const unsigned direction=unsigned(trxdir&3);
    if(direction==3)return;
    GsTransfer t{regs[0x50],regs[0x51],regs[0x52],direction,0xCBF29CE484222325ull,0};
    if(direction==0) {
        const unsigned bits=transferBits(unsigned((t.bitbltbuf>>56)&63));
        if(!bits) {++refused;++refused_registers[0x153];}
        upload_left_=(std::uint64_t(t.trxreg&0xFFF)*((t.trxreg>>32)&0xFFF)*bits+7)/8;
        ++census.uploads;
    } else if(direction==1)++census.readbacks;
    else ++census.copies;
    record.transfers.push_back(t);
    record.events.push_back({GsEvent::Kind::transfer,std::uint32_t(record.transfers.size()-1)});
    upload_lanes_.fill(0xCBF29CE484222325ull);upload_taken_=0;
}

void GsFrontEnd::image(std::span<const std::uint8_t> data) {
    census.upload_bytes+=data.size();
    if(!upload_left_ || record.transfers.empty() || record.transfers.back().direction!=0) {++refused;++refused_registers[0x200];return;} // IMAGE without an upload.
    auto& t=record.transfers.back();
    const std::size_t take=std::size_t(std::min<std::uint64_t>(upload_left_,data.size()));
    constexpr std::uint64_t prime=0x100000001B3ull;
    auto& l=upload_lanes_;
    std::size_t n=0;
    auto word=[&](std::size_t at) {std::uint64_t w;std::memcpy(&w,data.data()+at,8);return w;};
    // Pieces come in whole quadwords, so a piece starts on lane 0 or 2; the lanes are taken in that order into locals
    // (four independent multiply chains), four words a step, then what is left one word at a time.
    const unsigned b=unsigned(upload_taken_/8)&3;
    std::uint64_t l0=l[b],l1=l[(b+1)&3],l2=l[(b+2)&3],l3=l[(b+3)&3];
    for(;n+32<=take;n+=32) {l0=(l0^word(n))*prime;l1=(l1^word(n+8))*prime;l2=(l2^word(n+16))*prime;l3=(l3^word(n+24))*prime;}
    l[b]=l0;l[(b+1)&3]=l1;l[(b+2)&3]=l2;l[(b+3)&3]=l3;
    for(;n+8<=take;n+=8) {const unsigned w=unsigned((upload_taken_+n)/8)&3;l[w]=(l[w]^word(n))*prime;}
    for(;n<take;++n)l[0]=(l[0]^data[n])*prime; // An upload's last bytes short of a word (T4 of an odd pixel count).
    upload_taken_+=take;t.bytes+=take;upload_left_-=take;
    t.hash=0xCBF29CE484222325ull;
    for(const auto v:l)t.hash=(t.hash^v)*prime;
}

void GsFrontEnd::flip() {
    ++census.frames;
    census.draws+=record.draws.size();census.states+=record.states.size();census.vertices+=record.vertices.size();
    census.most_states=std::max<std::uint64_t>(census.most_states,record.states.size());
    census.most_draws=std::max<std::uint64_t>(census.most_draws,record.draws.size());
    per_state_.assign(record.states.size(),0);
    for(const auto& d:record.draws)per_state_[d.state]+=d.index_count/(d.primitive==GsPrimitive::triangle?3:d.primitive==GsPrimitive::point?1:2);
    if(state_features_.size()>65536)state_features_.clear(); // Bounded: a run of ever new states names its features again.
    for(std::size_t n=0;n<record.states.size();++n) {
        if(!per_state_[n])continue;
        auto [it,added]=state_features_.try_emplace(record.states[n]);
        if(added)for(const auto& k:featureKeys(record.states[n]))it->second.push_back(census.featureId(k));
        for(const auto id:it->second)census.features[id].second+=per_state_[n];
    }
    record.clear();state_index_.clear();last_state_=~0u;state_dirty_=true;run_open_=false;
}
