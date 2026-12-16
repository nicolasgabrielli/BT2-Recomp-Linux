// The samples of a pixel where paraLLEl-GS places them (with the project's patches; the native passes' shaders/sample_grid.h
// in C++): an ordered grid of side x side for 1, 4, 16 or 64 samples (y from bits 0, 2 and 4 of the index, x from bits 1, 3
// and 5), or for 32 a checkerboard on the 8 x 8 grid (x = 2 x (bits 1 and 3) + bit 0). A grid's places lie at whole
// fractions of the pixel (k / side from its corner), so the 4 x 4 grid's are the 8 x 8 grid's even places, all of them in
// the checkerboard.
// For a renderer that takes GS memory drawn with more samples (the in-between pictures drawn with fewer samples than the
// main ones, GpuGsBackend::takeState): each of its samples is the other's at the same place.
#pragma once
#include <optional>
#include <utility>
#include <vector>

namespace sample_planes {

inline unsigned side(unsigned samples) {return samples>=32?8u:samples==16?4u:samples==4?2u:1u;}

// Sample s's place in eighths of a pixel.
inline std::pair<unsigned,unsigned> place(unsigned s,unsigned samples) {
    unsigned x=((s>>1)&1u)|((s>>2)&2u)|((s>>3)&4u),y=(s&1u)|((s>>1)&2u)|((s>>2)&4u);
    if(samples==32)return {x*2+(s&1u),y};
    const unsigned step=8/side(samples);
    return {x*step,y*step};
}

// The sample at a place given in eighths of a pixel, if there is one.
inline std::optional<unsigned> at(std::pair<unsigned,unsigned> eighths,unsigned samples) {
    auto [x,y]=eighths;
    if(samples==32) {
        if((x^y)&1u)return std::nullopt; // Not on the checkerboard.
        x>>=1;
    } else {
        const unsigned step=8/side(samples);
        if(x%step || y%step)return std::nullopt;
        x/=step;y/=step;
    }
    return (y&1u)|((x&1u)<<1)|((y&2u)<<1)|((x&2u)<<2)|((y&4u)<<2)|((x&4u)<<3);
}

// For each of `to`'s samples, `from`'s sample at its place; empty when one has none there.
inline std::vector<unsigned> taken(unsigned from,unsigned to) {
    std::vector<unsigned> samples;
    for(unsigned s=0;s<to;++s) {
        const auto same=at(place(s,to),from);
        if(!same)return {};
        samples.push_back(*same);
    }
    return samples;
}

} // namespace sample_planes
