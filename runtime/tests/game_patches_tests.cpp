// Optional game patches (runtime/ee/game_patches.h) on a synthetic memory image (no game data).
#include "ee/game_patches.h"
#include <bit>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool value,const char* what) {if(!value){std::cerr<<"Game patch check failed: "<<what<<'\n';std::exit(1);}}
template<class F> bool throws(F f) {try{f();}catch(const std::runtime_error&){return true;}return false;}
std::uint32_t word(const std::vector<std::uint8_t>& ram,std::uint32_t at) {std::uint32_t v;std::memcpy(&v,ram.data()+at,4);return v;}
void put(std::vector<std::uint8_t>& ram,std::uint32_t at,std::uint32_t v) {std::memcpy(ram.data()+at,&v,4);}
}

int main() {
    const auto& wide=gamePatch("widescreen");
    check(wide.words.size()==9,"widescreen has its nine words");
    std::vector<std::uint8_t> ram(32u<<20);
    for(const auto& w:wide.words)put(ram,w.address,w.original);
    applyGamePatch(ram,wide);
    bool all=true;for(const auto& w:wide.words)all=all && word(ram,w.address)==w.patched;
    check(all,"every word patched");
    applyGamePatch(ram,wide); // Applied again: already patched words stay.
    check(word(ram,wide.words[0].address)==wide.words[0].patched,"applying twice keeps the patch");
    // A word that is neither the original nor the patched one is another build: refused, nothing guessed.
    put(ram,wide.words[3].address,0x12345678u);
    check(throws([&]{applyGamePatch(ram,wide);}),"a foreign word is refused");
    check(throws([&]{gamePatch("sixty");}),"an unknown name is refused");
    check(parseGamePatches("").empty(),"an empty list applies none");
    check(parseGamePatches("widescreen,widescreen").size()==1,"a name given twice applies once");
    check(throws([&]{parseGamePatches("widescreen,");}),"an empty name is refused");
    // Other shapes: the same nine words, scaled from 4:3; 16:9's exact words would be within a unit or two of PCSX2's.
    const auto& ultra=gamePatch("aspect-21:9");
    check(ultra.words.size()==9 && ultra.aspect_width==21 && ultra.aspect_height==9 && wide.aspect_width==16,"21:9: nine words and its shape");
    check(ultra.words[0].patched==0x3C013EDBu && ultra.words[1].patched==0x3C013F12u,"21:9: the loaded factors 0.75 and 1.0 over 1.75, as a LUI can hold them");
    check(ultra.words[2].patched==0x443D7000u,"21:9: the story map's width 433 times 1.75");
    check(gamePatch("aspect-16:10").words[0].patched==0x3C013F20u && gamePatch("aspect-32:9").words[0].patched==0x3C013E90u,"16:10 and 32:9: 0.625 and 0.28125");
    std::vector<std::uint8_t> other(32u<<20);
    for(const auto& w:ultra.words)put(other,w.address,w.original);
    applyGamePatch(other,ultra);
    check(word(other,ultra.words[8].address)==ultra.words[8].patched,"21:9 applies");
    // Changed while the game runs: 21:9 taken off, 16:9 put on; then back to the original.
    for(const auto& patch:gamePatches())revertGamePatch(other,patch);
    bool originals=true;for(const auto& w:ultra.words)originals=originals && word(other,w.address)==w.original;
    check(originals,"every aspect patch taken off leaves the original words");
    applyGamePatch(other,wide);
    check(word(other,wide.words[0].address)==wide.words[0].patched,"another shape applies after it");
    check(aspectPatch(21,9)==&ultra && aspectPatch(16,9)==&wide && !aspectPatch(4,3),"each shape's patch by its shape");
    // Any other shape (the setting "Screen"): made from the reduced ratio and kept; sizes in pixels reduce to it.
    const GamePatch* screen=aspectPatch(3440,1440);
    check(screen && screen->name=="aspect-43:18" && screen->aspect_width==43 && screen->aspect_height==18,"3440 x 1440 is 43:18");
    check(aspectPatch(43,18)==screen && &gamePatch("aspect-43:18")==screen,"the same patch again, also by its name");
    check(aspectPatch(1920,1080)==&wide && !aspectPatch(1024,768),"a 16:9 or 4:3 screen takes the table's patch or none");
    check(screen->words[2].patched==std::bit_cast<std::uint32_t>(float(double(std::bit_cast<float>(screen->words[2].original))*(43.0*3/(18.0*4)))),
          "the story map's width scaled by the screen's shape over 4:3");
    check(throws([&]{aspectPatch(9,16);}) && throws([&]{aspectPatch(5,1);}),"shapes taller than square or wider than 4:1 are refused");
    std::vector<std::uint8_t> small(16);
    check(throws([&]{applyGamePatch(small,wide);}),"an address outside the memory is refused");
    std::cout<<"Game patch tests passed\n";
    return 0;
}
