// Run-ahead (docs/plans/ee/RUN_AHEAD_PLAN.md). BT2_RUN_AHEAD=1 (Linux): the game starts a follower, a second copy of
// the game in a process of its own with no pictures, sound or window, and feeds it, field by field, what it reads from
// outside its memory (host/linux/follower_feed.h): the controllers, the GS memory it reads back, the memory card's time
// and the aspect ratio's patch. The follower stays the same game, a little behind it; a difference in the service
// requests' hash (EeRuntime::service_request_hash) ends it. Not in an online session.
// BT2_FOLLOWER_LOG=<path>: the follower's log (default: none). BT2_FOLLOWER_STATE_HASH=<path>: its state hash each field,
// as BT2_STATE_HASH writes it, to compare with the game's.
#pragma once
#include "run_ahead_children.h"
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>

class EeRuntime;

namespace run_ahead {
// The aspect ratio patch in the game's memory, as its shape (0 x 0: none), and another one put there in its place.
struct Aspect {
    std::function<std::pair<unsigned,unsigned>()> get;
    std::function<void(unsigned width,unsigned height)> set;
};
// First thing in main: whether this process is a follower (BT2_FOLLOWER). A follower keeps only its feed open and ends
// with the game.
bool prepare();
// Just before the game starts. In the game (BT2_RUN_AHEAD=1): the follower started and fed from here on;
// `game_patches`: the patches as the game applied them (the screen's shape resolved). In a follower: the feed played in
// place of the controllers, the read-backs and the clock.
void start(EeRuntime& runtime,char** argv,const std::string& game_patches,Aspect aspect);
// The game: whether its follower runs.
bool running();
// The game: the display list a run-ahead child read for the list the game will send in field `field`
// (probe/run_ahead_children.h), waiting for it until `until` at most; none when no child read it (or not by then).
std::shared_ptr<const run_ahead_children::List> listFor(std::uint64_t field,std::chrono::steady_clock::time_point until);
}
