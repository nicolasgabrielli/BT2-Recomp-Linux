#include "ee/game_patches.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <deque>
#include <mutex>
#include <numeric>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace {
// Widescreen 16:9 from PCSX2's patch database (patches/SLUS-21441_FE961D28.pnach): the projections'
// width (433 to about 577) and the two horizontal scales next to them (7/6 to 14/9), the 0.75 loaded at
// 0x12BA08 (to 0.5625) and the 1.0 loaded at 0x25B694 (to 0.75). The port adds the story map's
// projection at 0x386D94, which the PCSX2 patch leaves at 4:3 (the map then shows stretched). The same
// words are in config/game_patches.json, where the generator takes the two instructions from.
constexpr GamePatchWord widescreen[]{
    {0x0012BA08u,0x3C013F40u,0x3C013F10u},
    {0x0025B694u,0x3C013F80u,0x3C013F40u},
    {0x00386D94u,0x43D88000u,0x4410553Eu},
    {0x00386DA0u,0x43D88000u,0x4410553Eu},
    {0x00386DA4u,0x3F955555u,0x3FC71C55u},
    {0x00386DC8u,0x3F955555u,0x3FC71C55u},
    {0x00386DD8u,0x43D88000u,0x4410553Eu},
    {0x00386DF4u,0x43D88000u,0x4410553Eu},
    {0x00386E00u,0x43D88000u,0x4410553Eu},
};
// Other shapes of picture (docs/plans/launcher/LINUX_RELEASE_PLAN.md, Picture options): the same words, scaled for the
// screen's width against 4:3 (k = the shape's width over its height, divided by 4/3): the projections' widths and the
// horizontal scales next to them multiplied by k, the two factors the code loads divided by it. A factor is loaded by a
// LUI, which sets a float's upper 16 bits: the nearest such float (within 0.3%). 16:9 keeps PCSX2's own words above,
// a few units in the last place from the exact product.
std::vector<GamePatchWord> aspectWords(unsigned width,unsigned height) {
    const double k=double(width)*3.0/(double(height)*4.0);
    std::vector<GamePatchWord> words;
    for(const auto& w:widescreen) {
        GamePatchWord out=w;
        if(w.original>>16==0x3C01u) { // lui $at, imm: the factor's upper half.
            const float factor=float(double(std::bit_cast<float>((w.original&0xFFFFu)<<16))/k);
            out.patched=0x3C010000u|((std::bit_cast<std::uint32_t>(factor)+0x8000u)>>16);
        } else out.patched=std::bit_cast<std::uint32_t>(float(double(std::bit_cast<float>(w.original))*k));
        words.push_back(out);
    }
    return words;
}
const std::vector<GamePatch>& patchTable() {
    static const std::vector<GamePatchWord> sixteen_ten=aspectWords(16,10),twenty_one_nine=aspectWords(21,9),thirty_two_nine=aspectWords(32,9);
    static const std::vector<GamePatch> table{
        {"widescreen","16:9 picture (PCSX2 patch database, SLUS-21441 Widescreen 16:9)",widescreen,16,9},
        {"aspect-16:10","16:10 picture (the 16:9 patch's words scaled)",sixteen_ten,16,10},
        {"aspect-21:9","21:9 picture (the 16:9 patch's words scaled)",twenty_one_nine,21,9},
        {"aspect-32:9","32:9 picture (the 16:9 patch's words scaled)",thirty_two_nine,32,9},
    };
    return table;
}

// Any other shape (the setting "Screen": the display's own, such as 3440 x 1440): its patch made when first asked for, kept
// for the rest of the run (its words and name in storage that does not move).
const GamePatch& madeAspectPatch(unsigned width,unsigned height) {
    static std::mutex lock;static std::deque<std::vector<GamePatchWord>> words;static std::deque<std::string> names;static std::deque<GamePatch> made;
    std::lock_guard hold(lock);
    for(const auto& patch:made)if(patch.aspect_width==width && patch.aspect_height==height)return patch;
    words.push_back(aspectWords(width,height));
    names.push_back("aspect-"+std::to_string(width)+":"+std::to_string(height));
    made.push_back(GamePatch{names.back(),"The screen's shape (the 16:9 patch's words scaled)",words.back(),width,height});
    return made.back();
}
}

std::span<const GamePatch> gamePatches() {return patchTable();}

const GamePatch& gamePatch(std::string_view name) {
    for(const auto& patch:patchTable())if(patch.name==name)return patch;
    // "aspect-<width>:<height>": the patch for that shape.
    if(name.starts_with("aspect-")) {
        unsigned width=0,height=0;
        if(std::sscanf(std::string(name.substr(7)).c_str(),"%u:%u",&width,&height)==2)
            if(const GamePatch* patch=aspectPatch(width,height))return *patch;
    }
    std::string known;
    for(const auto& patch:patchTable())known+=(known.empty()?"":", ")+std::string(patch.name);
    throw std::runtime_error("Unknown game patch \""+std::string(name)+"\" (there are: "+known+")");
}

void applyGamePatch(std::span<std::uint8_t> memory,const GamePatch& patch) {
    for(const auto& word:patch.words) {
        if(word.address%4 || word.address+4>memory.size())throw std::runtime_error("Game patch "+std::string(patch.name)+" names an address outside main RAM");
        std::uint32_t value;std::memcpy(&value,memory.data()+word.address,4);
        if(value==word.patched)continue;
        if(value!=word.original) {
            std::ostringstream message;
            message<<"Game patch "<<patch.name<<": the word at 0x"<<std::hex<<word.address<<" is 0x"<<value<<", not the original 0x"<<word.original;
            throw std::runtime_error(message.str());
        }
        std::memcpy(memory.data()+word.address,&word.patched,4);
    }
}

void revertGamePatch(std::span<std::uint8_t> memory,const GamePatch& patch) {
    for(const auto& word:patch.words) {
        if(word.address%4 || word.address+4>memory.size())throw std::runtime_error("Game patch "+std::string(patch.name)+" names an address outside main RAM");
        std::uint32_t value;std::memcpy(&value,memory.data()+word.address,4);
        if(value==word.patched)std::memcpy(memory.data()+word.address,&word.original,4);
    }
}

const GamePatch* aspectPatch(unsigned width,unsigned height) {
    if(!width || !height)return nullptr;
    const unsigned common=std::gcd(width,height);width/=common;height/=common;
    if(width*3==height*4)return nullptr; // 4:3, the game's own.
    // The table's shapes by their ratio (21:9 is 7:3 reduced).
    for(const auto& patch:patchTable())if(std::uint64_t(patch.aspect_width)*height==std::uint64_t(patch.aspect_height)*width)return &patch;
    if(width<height || width>4*height)
        throw std::runtime_error("No aspect ratio patch for "+std::to_string(width)+":"+std::to_string(height)+" (shapes from 1:1 to 4:1 have one)");
    return &madeAspectPatch(width,height);
}

std::vector<const GamePatch*> parseGamePatches(std::string_view list) {
    std::vector<const GamePatch*> chosen;
    if(list.empty())return chosen;
    for(;;) {
        const auto comma=list.find(',');
        const auto name=list.substr(0,comma);
        if(name.empty())throw std::runtime_error("BT2_GAME_PATCHES has an empty name");
        const GamePatch* patch=&gamePatch(name);
        if(std::find(chosen.begin(),chosen.end(),patch)==chosen.end())chosen.push_back(patch);
        if(comma==std::string_view::npos)return chosen;
        list=list.substr(comma+1);
    }
}
