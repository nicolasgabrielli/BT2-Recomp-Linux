#include "ee/hud_packets.h"
#include <iostream>
#include <stdexcept>

// The fight HUD's packets (ee/hud_packets.h): the ranges its drawer wrote, found within a VIF1 list's data and
// forgotten once a list sent them, and a list's HUD blocks by their word index.
namespace {
void check(bool value,const char* what) {if(!value)throw std::runtime_error(what);}
}

int main() {
    try {
        using namespace hud_packets;
        clear();
        record(0x459670,0x4606a0);
        const auto parts=within(0x459000,0x45a000);
        check(parts.size()==1 && parts[0].first==0x459670 && parts[0].second==0x45a000,"the part within a list's data");
        check(within(0x430000,0x459670).empty(),"packets before the HUD's are not the HUD's");
        record(0x1270000,0x1271000);
        sent(0x459000,0x461000);
        check(within(0x459000,0x461000).empty() && within(0x1270000,0x1272000).size()==1,"a sent range is forgotten, others kept");
        for(std::uint32_t n=0;n<Ranges::kept+3;++n)record(0x100000+n*0x100,0x100000+n*0x100+0x80);
        check(within(0x1270000,0x1272000).empty() && within(0x100000,0x200000).size()==Ranges::kept,"only the latest ranges are kept");
        const Words words{{6,40},{100,104}};
        check(inWords(words,6) && inWords(words,39) && !inWords(words,40) && inWords(words,103) && !inWords(words,5),"blocks by word index");
        clear();
        check(within(0,0x2000000).empty(),"cleared");
        std::cout<<"HUD packet checks passed.\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
