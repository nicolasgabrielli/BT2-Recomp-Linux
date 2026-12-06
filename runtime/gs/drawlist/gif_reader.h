// The GIF tag walk (docs/plans/graphics/NATIVE_RENDERER_PLAN.md, stage 2): PACKED, REGLIST and IMAGE transfers taken
// apart into their items, for the GS front end (gs_front_end.h); the GS command sink keeps its own walk until it moves
// onto this one. A tag's PRE hands its PRIM over first. IMAGE data a tag announces past the end of a transfer continues
// in the next one (`image_left`), as the GIF keeps its tag across DMA transfers.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>

// What a reader hands on, item by item. `read` is a template over the receiver, so a final receiver (the front end)
// takes every quadword by a direct call.
class GifEvents {
public:
    virtual ~GifEvents()=default;
    virtual void prim(std::uint64_t value)=0;                                   // PRE: PRIM from the tag.
    virtual void packed(unsigned descriptor,std::uint64_t lo,std::uint64_t hi)=0; // One PACKED quadword.
    virtual void reglist(unsigned descriptor,std::uint64_t value)=0;             // One REGLIST 64-bit value.
    virtual void image(std::span<const std::uint8_t> data)=0;                    // IMAGE quadwords (host->local data).
};

class GifReader {
public:
    // One transfer (a multiple of 16 bytes); throws on a size that is not, or on PACKED data past its end.
    template<class Events> void read(std::span<const std::uint8_t> data,Events& events);
    unsigned image_left=0; // IMAGE quadwords of the last tag still to come.
};

template<class Events> void GifReader::read(std::span<const std::uint8_t> data,Events& events) {
    if(data.size()%16)throw std::runtime_error("GIF reader: a transfer that is not whole quadwords");
    auto read64=[&](std::size_t offset) {std::uint64_t v;std::memcpy(&v,data.data()+offset,8);return v;};
    std::size_t at=0;
    if(image_left) {
        const std::size_t take=std::min<std::size_t>(image_left,data.size()/16);
        events.image(data.subspan(0,take*16));at=take*16;image_left-=unsigned(take);
    }
    while(at<data.size()) {
        const auto tag=read64(at),regs=read64(at+8);at+=16;
        const unsigned nloop=unsigned(tag&0x7FFF),flg=unsigned((tag>>58)&3);
        const unsigned nreg=unsigned((tag>>60)&15)?unsigned((tag>>60)&15):16;
        if((tag>>46)&1)events.prim((tag>>47)&0x7FF);
        if(flg==0) {
            if(at+std::size_t(nloop)*nreg*16>data.size())throw std::runtime_error("GIF reader: PACKED data past its transfer");
            for(unsigned l=0;l<nloop;++l)for(unsigned r=0;r<nreg;++r,at+=16)events.packed(unsigned((regs>>(4*r))&15),read64(at),read64(at+8));
        } else if(flg==1) {
            const std::size_t words=std::size_t(nloop)*nreg;
            if(at+((words+1)/2)*16>data.size())throw std::runtime_error("GIF reader: REGLIST data past its transfer");
            for(std::size_t w=0;w<words;++w)events.reglist(unsigned((regs>>(4*(w%nreg)))&15),read64(at+w*8));
            at+=((words+1)/2)*16;
        } else {
            const std::size_t take=std::min<std::size_t>(nloop,(data.size()-at)/16);
            if(take)events.image(data.subspan(at,take*16)); // An IMAGE tag of no quadwords hands nothing on.
            at+=take*16;image_left=nloop-unsigned(take);
        }
    }
}
