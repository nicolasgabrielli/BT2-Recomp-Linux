// Run-ahead's children (docs/plans/ee/RUN_AHEAD_PLAN.md, step 2), Linux. At the end of each field in which the follower's
// game (probe/run_ahead.h) sent a fight frame's display list, the follower forks: the child runs the game on as fast as
// it can for two fields, every pad read answered with the input the follower last had, reads the list the game will send
// two fields after those (the step-7 rule, ee/display_list_prediction.h), hands it over in memory shared with the game,
// and ends. The follower is small (no renderer, window or sound), so its fork is cheap, and its children's page faults
// fall on its own thread. A child that reads GS memory back (which only the game's renderer holds) hands over nothing; one
// still running when the next is due is ended.
#pragma once
#include "ee/hud_packets.h"
#include "services/devices/pad_input.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class EeRuntime;

namespace run_ahead_children {
// The game: makes the shared memory and returns its descriptor, for the follower.
int makeShared();
// The follower: maps the game's shared memory (its descriptor) and forks a child at each list's field end from here on.
// `held`: the input a child plays (the follower's last field's).
void follow(EeRuntime& runtime,int shared,std::function<PadField()> held);
// The follower: at each field's end (EeRuntime::on_field_end), first thing.
void followerFieldEnded(EeRuntime& runtime);

// The game: a list a child handed over since the last call, without waiting. `field`: the field in which the game will send
// it; the times are std::chrono::steady_clock's (CLOCK_MONOTONIC, the same in every process): the fork and the handover.
struct List {
    bool listed=true; // False: the child handed nothing over (it read GS memory back, found no list, or went wrong).
    std::uint64_t field=0;
    std::int64_t forked_ns=0,between_ns=0,listed_ns=0; // The fork, the end of the child's first field, the handover.
    std::uint64_t faults=0;                              // The child's page faults.
    std::vector<std::uint32_t> words;
    hud_packets::Words hud;
};
std::optional<List> take();
// The game: when the follower ended field `field` (none if it has not, or not lately).
std::optional<std::int64_t> followerFieldEnd(std::uint64_t field);
// The follower's counts, for the game's summary.
struct Counts {
    std::uint64_t forks=0,delivered=0,readbacks=0,no_list=0,ended=0;
    double fork_ms_mean=0,fork_ms_longest=0;
};
Counts counts();
}
