#pragma once
#include "gs/textures/gs_texture_names.h"
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// The game's menus laid out across a wider picture with every element at its own proportions (the setting "Menus: In
// proportion"; the user's choice of 2026-12-05 over 4:3 with side bars: "the menu spread across the width, like the
// fight's HUD"). At a wider aspect ratio the window shows the game's 4:3 frame `stretch` times wider. In a frame without
// a 3D scene (a menu, docs/plans/launcher/LINUX_RELEASE_PLAN.md, 2c) the game draws its 2D as a few dozen textured quads
// and sprites, each in its own GIF tag, with its texture uploaded just before; layout() rewrites such draws in a copy of
// a transfer, each element (a GIF tag's primitives, into the frame the display shows, without a depth test):
// - a background stays as it is (stretched with the picture): an element whose visible part covers 90% of the frame's
//   width (the sky, the dialogue box, a fade), or a large texture that is opaque all over (the pieces of a picture drawn
//   in tiles);
// - an element at least half across and half down on a bar already placed this frame (at least three times as wide as
//   tall) of four times its size or more (a menu item's icon or name on its bar, a roster's portraits on its frame) moves
//   with that bar (text over a character's picture behind it, as the main menu's over the dragon, keeps its own place);
// - any other is drawn `stretch` times narrower, about the frame's middle when its visible part has margins alike on
//   both sides (within 1/16 of the width) and keeps an eighth from the left edge (the title screen's logo, a centred
//   question; text that starts at the edge never moves there as it grows), else anchored to the left edge when it
//   starts in the left quarter (the menu's title, the items, the dialogue text), to the right edge when it ends in the
//   right quarter (the character at the side, the buttons), else to the nearer edge by its middle.
// The visible part of a large textured element is where its texture is not transparent (the game draws 512-wide quads of
// which only the left half has text): its texels are read from a copy of GS memory and the CLUT that follows the uploads
// (GsTextureNames), once per texture, palette and region: a new place at most four a frame, a changed texture in a known
// place (an animated palette) one a frame; small ones go by their outline. The game's own data is never changed.
class MenuLayout {
public:
    // The picture's width over 4:3's; at 1 nothing moves (layout returns false), and nothing is followed.
    float stretch=1;
    // At each flip: the frame buffers (FBP, as DISPFB and FRAME hold them) the display showed lately, whose draws are the
    // picture's; the elements placed so far are forgotten.
    void newFrame(std::span<const std::uint32_t> display_frames);
    // Whether `data` (one GIF transfer) draws such 2D; then `copy` holds it with those vertices moved. `regs`: the GS
    // registers as the sink holds them before the transfer; `image_left`: IMAGE quadwords it starts with.
    bool layout(std::span<const std::uint8_t> data,const std::array<std::uint64_t,0x64>& regs,unsigned image_left,std::vector<std::uint8_t>& copy);
    // Elements moved since the last newFrame, and in the frame before it (none: a film or a loading picture).
    unsigned moved=0,moved_last_frame=0;

private:
    GsTextureNames names_;
    std::vector<std::uint32_t> display_frames_;
    struct Placed {double x0,y0,x1,y1,anchor;};
    std::vector<Placed> placed_; // This frame's moved elements, by their visible part.
    // A texture region's columns and rows that are not transparent (in texels from the region's left and top; first > last:
    // none) and the share of its texels that are opaque.
    struct Visible {int first=1,last=0,top=0,bottom=-1;double opaque=0;};
    // By the texture's and palette's hashes and the region (visible_), and by the texture's place and region (last_at_: the
    // last result there, which serves when the texture changed; one of those is read again a frame, refreshed_).
    bool refreshed_=false;
    struct Key {
        std::uint64_t a,b,region;
        bool operator==(const Key&) const=default;
    };
    struct KeyHash {std::size_t operator()(const Key& k) const {return std::size_t(k.a*0x9E3779B97F4A7C15ull^k.b*0xC2B2AE3D27D4EB4Full^k.region);}};
    std::unordered_map<Key,Visible,KeyHash> visible_,last_at_;
    static constexpr unsigned reads_per_frame=4;
    unsigned reads_=0;
    Visible visible(std::uint64_t tex0,std::uint64_t texa,int u0,int v0,int u1,int v1);
};
