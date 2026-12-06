#include "ee/hud_packets.h"
#include "ee/ee_runtime.h"
#include "ee/native_functions.h"
#include "ee/ps2_runtime_macros.h"
#include <cstring>
#include <iterator>

namespace {
// The HUD's four parts, all called once a fight frame by 0x111138, the attacks' names, and the combo counter and damage
// (hud_packets.h).
struct Drawer {std::uint32_t address,size;std::uint64_t hash;};
constexpr Drawer drawers[]{{0x111008,0x130,0x18C6F0C58866D3DBull},{0x117488,0x30,0xDFC286AF357BCE20ull},{0x110D20,0x2E8,0x7CC7A836666AAB3Dull},
                           {0x11A5F8,0x28,0xA04BE3F027ECB099ull},{0x109A20,0x1A8,0x6A91D3BF103388A2ull},
                           {0x111D00,0x2E8,0x1B42D1194A23633Full},{0x111FE8,0x2F0,0x9DAC5EB475FCEA72ull}};
constexpr std::uint32_t packet_pointer_gp=0x3F44; // The DIRECT packets' write pointer, at gp - 0x3F44.

PS2Runtime::RecompiledFunction generated[std::size(drawers)]{};

std::uint32_t readWord(const std::uint8_t* rdram,std::uint32_t address) {
    std::uint32_t value;std::memcpy(&value,rdram+(address&0x1FFFFFF),4);return value;
}

template<std::size_t n> void hudDrawer(std::uint8_t* rdram,R5900Context* ctx,PS2Runtime* base) {
    const std::uint32_t pointer=GPR_U32(ctx,28)-packet_pointer_gp;
    const std::uint32_t before=readWord(rdram,pointer)&0x1FFFFFF;
    generated[n](rdram,ctx,base);
    const std::uint32_t after=readWord(rdram,pointer)&0x1FFFFFF;
    if(after>before)hud_packets::record(before,after);
}
}

namespace hud_packets {
bool install(EeRuntime& runtime) {
    const auto ram=runtime.memory();
    for(const auto& d:drawers)
        if(ram.size()<d.address+d.size || nativeCodeHash(ram.subspan(d.address,d.size))!=d.hash)return false;
    clear();
    generated[0]=runtime.replaceFunction(drawers[0].address,hudDrawer<0>);
    generated[1]=runtime.replaceFunction(drawers[1].address,hudDrawer<1>);
    generated[2]=runtime.replaceFunction(drawers[2].address,hudDrawer<2>);
    generated[3]=runtime.replaceFunction(drawers[3].address,hudDrawer<3>);
    generated[4]=runtime.replaceFunction(drawers[4].address,hudDrawer<4>);
    generated[5]=runtime.replaceFunction(drawers[5].address,hudDrawer<5>);
    generated[6]=runtime.replaceFunction(drawers[6].address,hudDrawer<6>);
    return true;
}
}
