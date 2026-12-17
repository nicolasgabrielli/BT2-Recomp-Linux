#include "ee/vif1_list.h"

void readVif1List(const DmaChain& chain,const std::uint8_t* ram,Vif1List& list) {
    auto& words=list.words;auto& tags=list.tags;auto& hud=list.hud;
    words.clear();tags.clear();hud.clear();
    const auto append=[&](const std::uint8_t* bytes,std::size_t count) {
        const auto* from=reinterpret_cast<const std::uint32_t*>(bytes);words.insert(words.end(),from,from+count);
    };
    for(const auto& c:chain.segments) {
        tags.emplace_back(words.size(),c.tag);
        append(c.tag_words,2);append(c.data.data(),c.data.size()/4);
    }
    // A tag the HUD's code wrote that refers to data elsewhere (REF: packets built once, as the combo counter's) makes
    // that data the HUD's too.
    for(std::size_t n=0;n<chain.segments.size();++n) {
        const auto& segment=chain.segments[n];
        if(segment.data.empty())continue;
        const std::uint32_t from=std::uint32_t(segment.data.data()-ram),to=from+std::uint32_t(segment.data.size());
        const std::size_t first=tags[n].first+2;
        if(!hud_packets::within(segment.tag&0x1FFFFFF,(segment.tag&0x1FFFFFF)+16).empty()) {hud.emplace_back(first,first+segment.data.size()/4);continue;}
        for(const auto& [a,b]:hud_packets::within(from,to))hud.emplace_back(first+(a-from)/4,first+(b-from+3)/4);
    }
}
