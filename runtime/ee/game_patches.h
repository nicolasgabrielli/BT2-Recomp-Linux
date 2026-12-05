// Optional patches of the game's executable, chosen by the player (docs/plans/graphics/IMAGE_QUALITY_PLAN.md):
// words written into guest memory after the executable is loaded. An instruction a patch changes is
// read from guest memory by the generated code (tools/ps2recomp/prepare_runtime.py, the words listed in
// config/game_patches.json), so a patch is a memory write for compiled and interpreted code alike.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct GamePatchWord {std::uint32_t address,original,patched;};
// `aspect_width` x `aspect_height`: the picture's shape a patch gives the game (0 for patches that change nothing of it).
struct GamePatch {std::string_view name,description;std::span<const GamePatchWord> words;unsigned aspect_width=0,aspect_height=0;};

std::span<const GamePatch> gamePatches();
// The patch of that name; an unknown name stops with the names there are.
const GamePatch& gamePatch(std::string_view name);
// Writes the patch's words into main RAM after checking each one still holds its original word,
// so a patch never lands on another build of the game. Words already patched are left as they are.
void applyGamePatch(std::span<std::uint8_t> memory,const GamePatch& patch);
// Puts the patch's original words back where its patched ones are (the in-game menu changing the aspect ratio while the
// game runs); words holding something else are left as they are.
void revertGamePatch(std::span<std::uint8_t> memory,const GamePatch& patch);
// The aspect ratio patch for a shape (16:9, 21:9, or any other from 1:1 to 4:1, such as a screen's 3440 x 1440, made
// when first asked for; also by the name "aspect-<width>:<height>"), or null for 4:3. Other shapes stop with the reason.
const GamePatch* aspectPatch(unsigned width,unsigned height);
// A comma-separated list of names (BT2_GAME_PATCHES), each applied once; an empty list applies none.
std::vector<const GamePatch*> parseGamePatches(std::string_view list);
