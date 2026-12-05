#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <vector>

// The fight's HUD at its own proportions on a wider picture (docs/plans/launcher/LINUX_RELEASE_PLAN.md, 2c;
// docs/plans/graphics/QUALITY_BEYOND_4X_PLAN.md, item 5). An aspect ratio patch widens the game's 3D view, and the window
// shows the 4:3 frame `stretch` times wider; the game's 2D over the scene is stretched with it. The HUD's DIRECT blocks
// are told apart by the code that writes them (ee/hud_packets.h: GsCommandSink::Route::hud); within them, the draws
// into the frame the 3D scene is drawn into without a depth test (ALWAYS, or off) are the HUD's 2D (the radar's scratch
// buffer and full-frame passes stay as they are).
//
// hudLayout rewrites such draws in a copy of a HUD transfer: each primitive narrower than 90% of the frame is drawn
// `stretch` times narrower, anchored to the frame's left edge, right edge or middle by where its centre lies (within
// 1/40 of the width of the middle: the timer; else the nearer edge: each fighter's gauges and portrait, the radar), so on
// the wider picture it has its 4:3 shape at the same place against the screen's edges. A GIF tag whose 2D is narrower
// than three quarters of the frame (an attack's name, a number) is anchored by its own middle as one piece.
struct HudLayoutState {
    // The GS registers it follows (index: register address), as the sink holds them before the transfer.
    const std::array<std::uint64_t,0x64>* regs=nullptr;
    std::uint32_t scene_frame=~0u; // FBP of the frame the 3D scene is drawn into (none: nothing moves).
    float stretch=1;
    unsigned image_left=0; // IMAGE quadwords the transfer starts with (left from the last).
};
// Whether `data` (one DIRECT transfer) draws such 2D; then `copy` holds it with those vertices moved.
bool hudLayout(std::span<const std::uint8_t> data,const HudLayoutState& state,std::vector<std::uint8_t>& copy);
// Whether a draw of the HUD's packets with these registers of its context is its 2D over the scene: into the scene's
// frame, without a depth test. Depth writes do not matter (the attacks' names come with TEST 0; their packets are the
// HUD's, ee/hud_packets.h).
inline bool hudDraw(std::uint64_t frame,std::uint64_t test,std::uint32_t scene_frame) {
    const bool depth_tested=((test>>16)&1) && ((test>>17)&3)!=1; // ZTE with ZTST other than ALWAYS.
    return std::uint32_t(frame&0x1FF)==scene_frame && !depth_tested;
}
// Whether a draw with these registers draws the 3D scene (depth tested GEQUAL or GREATER, depth written): its frame is
// the scene's.
inline bool sceneDraw(std::uint64_t test,std::uint64_t zbuf) {return ((test>>16)&1) && ((test>>17)&3)>=2 && !((zbuf>>32)&1);}
// The context (0 or 1) a primitive draws with: PRIM's CTXT, or PRMODE's when PRMODECONT.AC is 0.
inline unsigned drawContext(std::uint64_t prim,std::uint64_t prmodecont,std::uint64_t prmode) {return unsigned((((prmodecont&1)?prim:prmode)>>9)&1);}
