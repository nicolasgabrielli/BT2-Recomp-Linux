#include "ee/vif1_list.h"

std::size_t vif1ListWords(const DmaChain& chain) {
    std::size_t words=0;
    for(const auto& c:chain.segments)words+=2+c.data.size()/4;
    return words;
}

void readVif1List(const DmaChain& chain,const std::uint8_t* ram,std::uint32_t* out,hud_packets::Words& hud,std::vector<std::pair<std::size_t,std::uint32_t>>* tags) {
    hud.clear();
    if(tags)tags->clear();
    std::size_t at=0;
    for(const auto& c:chain.segments) {
        if(tags)tags->emplace_back(at,c.tag);
        std::memcpy(out+at,c.tag_words,8);at+=2;
        if(!c.data.empty())std::memcpy(out+at,c.data.data(),c.data.size());
        // A tag the HUD's code wrote that refers to data elsewhere (REF: packets built once, as the combo counter's) makes
        // that data the HUD's too.
        if(!c.data.empty()) {
            const std::uint32_t from=std::uint32_t(c.data.data()-ram),to=from+std::uint32_t(c.data.size());
            if(!hud_packets::within(c.tag&0x1FFFFFF,(c.tag&0x1FFFFFF)+16).empty())hud.emplace_back(at,at+c.data.size()/4);
            else for(const auto& [a,b]:hud_packets::within(from,to))hud.emplace_back(at+(a-from)/4,at+(b-from+3)/4);
        }
        at+=c.data.size()/4;
    }
}

void readVif1List(const DmaChain& chain,const std::uint8_t* ram,Vif1List& list) {
    list.words.resize(vif1ListWords(chain));
    readVif1List(chain,ram,list.words.data(),list.hud,&list.tags);
}
