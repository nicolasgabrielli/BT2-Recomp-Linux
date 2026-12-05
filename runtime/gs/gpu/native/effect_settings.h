// The player's effect settings that the native passes follow while the game runs (docs/plans/graphics/
// QUALITY_BEYOND_4X_PLAN.md, item 7; the Tenkaichi 3 port's Effects tab): the outline, the distance blur's strength and
// the glare and the tint by depth. Read from the environment when first asked (BT2_OUTLINE, BT2_DOF_STRENGTH, BT2_GLARE,
// BT2_DEPTH_TINT), changed by the in-game
// menu (probe/entry_probe.cpp); every renderer reads them at each render pass, so a change shows from the next picture.
#pragma once
#include <atomic>
#include <cstdint>
#include <string_view>

// Fine: a thin line along every boundary, its edges smoothed (native passes ink-edges and ink-band). Thick: the game's
// band a game pixel wide, on every boundary. AsGame: the game's band, across boundaries only. Original: the game's own,
// in game pixels. Off: none. Above 1x; at 1x every choice but Off is the game's own.
enum class Outline : std::uint32_t {Fine,Thick,AsGame,Original,Off};
inline constexpr std::string_view outline_names[]{"fine","thick","game","original","off"};

struct EffectSettings {
    std::atomic<Outline> outline{Outline::Fine};
    std::atomic<std::uint32_t> dof_strength{256}; // The distance blur's weights in 256ths of the game's (256: the game's).
    std::atomic<bool> glare{true};                // The glare added over the frame (native pass glare-off when false).
    std::atomic<bool> depth_tint{true};           // The tint by depth added over the frame (native pass depth-tint-off when false).
};

// The settings, from BT2_OUTLINE=<fine|thick|game|original|off>, BT2_DOF_STRENGTH=<0..100> (percent), BT2_GLARE=0 and
// BT2_DEPTH_TINT=0 at the first call; an unknown outline name stops the run.
EffectSettings& effectSettings();
// The strength in 256ths from a percentage (clamped to 0..100).
std::uint32_t dofStrengthOf(long percent);
