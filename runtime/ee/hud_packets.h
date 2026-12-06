// The fight's HUD packets, told apart from the rest of the game's 2D by the code that writes them
// (docs/plans/graphics/QUALITY_BEYOND_4X_PLAN.md, item 5). The game builds each frame's DIRECT packets one after
// another in a buffer: 0x28B1A8 starts a packet at the pointer gp - 0x3F44, 0x28B1C0 closes it there (a DMA tag, VIF
// DIRECT) and moves the pointer past it; some HUD parts are packets built once (the combo counter's) that a DMA tag
// written there refers to. The fight's HUD is drawn by 0x111138 once a fight frame, in four parts: 0x110D20 (the combo
// counter, damage, attack names, "Lock on!", "First Attack!"), 0x111008 (the gauges, portraits, ki, stock and timer),
// 0x11A5F8 (the beam struggle's button prompts, through 0x119E90) and 0x117488 (the radars). The attacks' names are
// drawn apart, by 0x109A20 (called from 0x111690 with the name's x: 8, or 504 right-aligned) through the game's text
// drawer 0x2A0818, which other text (story mode's) goes through from other callers. The combo counter ("8 HITS!",
// "COUNTER!") and the damage are drawn before 0x111138, by 0x111D00 and 0x111FE8 (found 2026-12-05 after the user saw them
// stretched at 21:9: their DIRECT blocks went on the plain route; a call trace of the quad packet builder 0x113430 in that
// frame named its callers 0x111FAC and 0x1122A0, ahead of the four parts). Found 2026-12-05: a word watch on a gauge's packet named its writer, 0x113430,
// call traces its callers (0x10CFE0, 0x10D3A0, 0x10DD40, 0x10EA90, 0x10FAC0, 0x10FF18, all called from 0x111008) and
// theirs; BT2_DIRECT_SOURCES named the combo counter's tags. So the packets and tags written while one of the four runs,
// between the pointer at its start and at its end, are the HUD's; story text, the story map's labels, "FIGHT!", menus
// and other 2D are written by other code. EeRuntime::frameVif1Start sends those DIRECT blocks (the data in such a range,
// or all the data of a tag in one) on the HUD's route (GsCommandSink::Route::hud), which the HUD's layout narrows at
// wider shapes (gs/cpu/hud_layout.h).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

class EeRuntime;

namespace hud_packets {
// Wraps the HUD's drawers when the game's code is as expected (their bytes' hashes); false otherwise (nothing is changed).
bool install(EeRuntime& runtime);

// The ranges of HUD packets written and not yet sent by a VIF1 list (a frame or two's), shared by the game's thread
// and the renderers'.
struct Ranges {
    static constexpr std::size_t kept=8;
    std::mutex lock;std::deque<std::pair<std::uint32_t,std::uint32_t>> ranges;
};
inline Ranges& ranges() {static Ranges r;return r;}
// A range of packets the HUD's drawer wrote.
inline void record(std::uint32_t from,std::uint32_t to) {
    auto& r=ranges();std::lock_guard hold(r.lock);
    r.ranges.emplace_back(from,to);
    while(r.ranges.size()>Ranges::kept)r.ranges.pop_front();
}
// The parts of [from, to) that are HUD packets not yet sent.
inline std::vector<std::pair<std::uint32_t,std::uint32_t>> within(std::uint32_t from,std::uint32_t to) {
    auto& r=ranges();std::lock_guard hold(r.lock);
    std::vector<std::pair<std::uint32_t,std::uint32_t>> parts;
    for(const auto& [a,b]:r.ranges)if(a<to && b>from)parts.emplace_back(std::max(a,from),std::min(b,to));
    return parts;
}
// A VIF1 list sent the packets in [from, to): the ranges within it are forgotten (the buffer is written again later).
inline void sent(std::uint32_t from,std::uint32_t to) {
    auto& r=ranges();std::lock_guard hold(r.lock);
    std::erase_if(r.ranges,[from,to](const auto& range){return range.first<to && range.second>from;});
}
inline void clear() {auto& r=ranges();std::lock_guard hold(r.lock);r.ranges.clear();}

// A VIF1 list's HUD blocks, as ranges of its word indices (frameVif1Start): whether the block at word `index` is one.
using Words=std::vector<std::pair<std::size_t,std::size_t>>;
inline bool inWords(const Words& words,std::size_t index) {
    return std::any_of(words.begin(),words.end(),[index](const auto& w){return index>=w.first && index<w.second;});
}
}
