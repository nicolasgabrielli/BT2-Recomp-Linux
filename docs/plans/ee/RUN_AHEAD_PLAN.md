# Run-ahead

Opened 2026-12-17 at the user's word ("y bien optimizado", yes to the [responsiveness plan](RESPONSIVENESS_PLAN.md)'s
step 8 after step 7). The fight's pictures already go out as soon as the game has built each frame's display list (step
7). What remains of a button's delay is the game's own: it reads the pad at the start of a fight frame's flip field, its
state changes in that field, and the motion first shows in the list it builds a frame later. Run-ahead shows that later
frame now: the game is run a frame ahead with the current input, the picture of that frame is shown, and the game itself
goes on unchanged.

## Requirements

- **The game is never changed.** Its state per field stays the one it has today (the gate's battle run); only which
  picture is shown changes. A frame run ahead is thrown away.
- **Every picture shown is one the game draws** with the input it had when it was run ahead: checked byte for byte
  against the main renderer's picture of the same frame when the input does not change.
- **Cheap on the game's thread:** its work per field must stay well inside a field (16.7 ms) in the heaviest fights.
- **The player's choice:** a setting, off until the user has played with it (a picture computed with input that then
  changes is shown, and the sound stays with the game itself, a frame behind the picture).

## What was measured (2026-12-17, Release, the scripted CPU fight, 8x, battles 120, fullscreen)

**Why not save states.** The main guest thread runs on the program's own stack (`ee_execution_owner.h`: "main remains
live on the parent host stack"); only the workers have stacks of their own (`retained_ee_stack.cpp`). A field ends deep in
that stack (the game's VBlank wait: `deliverVblank` from `intcStatusPoll` or `timer1Load`, under the game's main loop
`0x100008`, `0x100388`, `0x103000`, `0x102E80`, `0x2711E8`). Measured over 200 fight fields with a temporary backtrace: the
stack has exactly two shapes there, one per field parity, the same stack pointer and return addresses every frame; but 25
to 63 of its 8-byte words change from frame to frame (spilled values of the recompiled functions among them), so the
game's memory and the runtime's state alone cannot rewind it, and rewinding the stack itself would need every frame on
it free of heap-owning locals. And the runtime's state (`EeRuntime`, 49 members with containers or owners, the services,
the GS sink, the workers' stacks) has no save of its own.

**A forked process instead.** At the end of the field that sent a fight frame's list, `fork()` copies the whole program;
the child goes on running the game for two fields as fast as it can, with nothing shown, sounded or written, reads the
next list with the step-7 rule and hands it over, and ends. The game itself never rewinds. A temporary experiment
(`BT2_FORK_TEST`), 2,394 forks over a whole fight:
- the child's list equals the list the game then built, at 2,386 of 2,392 frames; the 6 others are the frames where the
  game read GS memory back twice (the child, without the GPU, answered zeros);
- `fork()` takes 2.9 to 3.0 ms on the game's thread (the longest 5.7); the child's two fields 15 to 16.6 ms;
- one or two children of a run stopped on a lock another thread held when it forked (single-threaded, in a futex wait;
  which lock is not known yet);
- **the game's thread's work rose from 4.4 to 10.8 ms a field**, its minor page faults from 0.6 to 2,282 a field (the
  whole program from 14 to 4,397). `fork()` write-protects every private page, so every page written after it faults
  once, copied or not; with a fork every frame the parent pays a fault for each page it writes in a frame, however short
  the child's life. The child copying the most written mappings for itself (`mremap` over them) did not lower it (2,878
  and 2,978 a field: the faults stay, only the copies go).

Written in one fight field (soft-dirty bits, all threads): 18,386 pages; the game's 32 MB of memory 4,609 of them, the
program's heap 2,508, the other threads' malloc arenas and a few large buffers the rest.

**The fork measured as a design (2026-12-17, a prototype kept out of the repository in `work/run-ahead-prototype/`).** A
module of its own (fork at the end of the list's field, the child's hooks cut, a watchdog, the list handed over in shared
memory, every child ended with `_exit`), the CPU fight at 8x and 120, 1,000 to 1,400 frames:
- every list a child delivered equals the game's (985 of 985, 1,384 of 1,384); the GS readbacks as before;
- **the game's thread's work rose from 9.2 to 9.7 ms a frame to 29 to 35 ms**, and the game fell behind its pace (34 to
  37 ms a frame instead of 33.4). Besides `fork()` (3.4 to 4 ms) and the page faults, the children outlive their lists:
  tearing down a copy of a program of several GB takes longer than the frame, so at the next frame the last child was still
  there at a third of the frames (324 of 994) and had to be ended and waited for (2.8 ms on average), with its teardown
  contending with the parent's page faults.
- Guest RAM in a shared in-memory file, copied by the child at its start, was worse: the parent waited 5.9 ms a frame
  for the copy, and such a mapping loses the transparent huge pages the game's memory has as private memory (enabled
  "always" for private memory, "advise" for shared), which the game's code needs. Not kept.
- The soft-dirty scan's 18 MB of guest RAM a field are 2 MB huge pages marked whole: the game writes in nine of them.

So a fork of the whole program each frame cannot be cheap: its cost grows with the program (GPU renderers, their buffers,
the other threads' memory), not with the game.

## Design (built 2026-12-17)

**A follower: a small second instance of the game, in step with the real one, that forks.**
1. **The follower** (`probe/run_ahead.*`, `host/linux/follower_feed.h`) is the runtime program started a second time by the
   game just before the game's first instruction, with the game's own switches that change what it does (how it starts,
   patches, rules: a list in `run_ahead.cpp`) and none of the others: no renderer, window, audio device, logs or reports. The
   game feeds it, on a stream socket, what it read from outside its memory, in the order it read it: each field's input as
   the game reads it (`EeRuntime::on_pad_field`: both ports and quick start's presses, with the aspect ratio's patch then in
   memory and the service requests' hash so far), the GS memory it read back (`gs_download_source`) and the memory card's
   time stamps (`card_clock`). The follower plays it in place of controllers, scripts, read-backs and the clock
   (`pad_field_source`); its memory card is a copy of the game's folder made at its start, which it writes as the game
   writes its own. A request hash that differs, or a record of the wrong kind, ends it. A thread of the game's sends the
   records, so the game never waits for the follower; one that falls 256 MB behind or has gone is let go. Changes the host
   makes to the game's memory while it runs come at a field's input: the in-game menu makes them there, and a tool run's
   `BT2_SETTINGS_CHANGE` now too (`EeRuntime::on_field_input`).
2. **Its run-ahead children** (`probe/run_ahead_children.*`): at the end of each field in which the follower's game sent a
   fight frame's list (the step-7 rule), the follower forks. The child plays the follower's last input for two fields as fast
   as it can, neither reading nor running the display lists it sends (`EeRuntime::run_display_lists`: only the next one is
   wanted), and writes the list the game will send two fields later straight into memory shared with the game (an in-memory
   file the game made; `readVif1List` into the caller's memory), then ends with `_exit`. A GS read-back (the game's GPU holds
   that memory), a watchdog after 100 ms or a fault ends it without a list; a child still running at the next fork is ended.
3. **The game draws the child's list** as a predicted frame one frame further (`InBetweenFrames::Predicted::further`: the GS
   input before the list two frames back is the last one sent), waiting for it at the end of the field that sent the last list
   and at the next field's end, each until shortly before that field's deadline (the game's thread waits then anyway). Its
   pictures are placed from the deadline of the field that sent the last list, as the game's own early read places its own,
   so they come a frame (33 ms) sooner. The second renderer draws its in-between pictures and then its own picture (the
   predictions' expectations are kept per field, two at a time; the thread may be two frames behind, `running_ahead`). A
   frame whose list the game then sends differently (the input changed after the fork) stays as it was shown and is counted;
   the next frame run ahead has the new input. A frame without a child's list is read by the game itself as before, keeping
   the run-ahead frames' times: only its own picture is drawn, as soon as it can be.
4. **The setting "Run-ahead"** (Video, Linux, with Low input lag; off by default, from the next start; `BT2_RUN_AHEAD=1`):
   the frames' own pictures are then drawn by the second renderer, as with "Lowest input lag". Not in an online session.

## Steps

1. The follower. **Done:** in step over the gate's path (the state hash of EE memory, scratchpad and VU memories equal on all
   6,499 fields written, boot, menus, select screens and the fight) and over a played fight with presses (3,185 fields).
2. The run-ahead child forked by the follower. **Done:** below.
3. The lock that stopped a child now and then: not seen again in the follower (0 to 1 child a run ended early, by the
   watchdog or a fault); left to the watchdog.
4. The display. **Done:** below.
5. The setting, the latency measured, the pictures checked. **Done:** below. Not yet seen by the user in play.

## Results

**Measured 2026-12-17** (Release, the scripted CPU fight, 1,400 flips, fullscreen at 3,440 x 1,440, 8x with 32 samples,
battles at 120, frame limit 120, VSync off, FSR, glare off; `tools/perf/list_latency.py` over the middle 1,050 lists).

The children, from the follower:

| | fork | a child | its copied memory | list ready before the game's own early read (median, 10% to 90%) |
| --- | --- | --- | --- | --- |
| First version | 0.9 ms | 14.6 to 20.1 ms | 17.8 MB, 4,100 faults | 14.7 to 20.1 ms |
| The lists the child sends not run (VU1, GS) | 0.6 ms | 12.7 ms | 4,100 faults | 22.5 ms |
| Nor read, and the handed list written straight to the shared memory | 0.5 ms | 7.3 ms (first field 1.1, second 6.1) | 2.5 MB, 1,700 faults | 27.7 ms (25.6 to 30.0) |

Every list a child handed over equaled the one the game then sent (1,385 of 1,385 in the CPU fight; with a played script of
presses, 1,369 equal and 17 different where the input changed after the fork). The follower ended its fields 0.0 ms after
the game (median; 90% 0.2 to 0.5); the game's pace unchanged (a list every 33.3 ms). Processor time: the follower 12.3 s and
its children 10.1 s over a 53-second run, about 42% of one core.

The display, three modes one after the other in one session (a second run of the last two in brackets):

| | List sent to the first picture showing it (median) | to its own picture | Pictures a second |
| --- | --- | --- | --- |
| Step 7, the default | 1.1 ms | 21.1 ms | 82.0 |
| "Lowest input lag" | -10.6 ms (-11.3) | 6.4 ms (1.4) | 82.7 (68.7) |
| "Run-ahead" | -33.5 ms (-27.5) | -10.8 ms (-5.5) | 92.2 (88.4) |

1,384 of 1,392 fight frames were drawn from a child's list (8 by the game's own read). Run to run, the in-between pictures
that fit vary with how the second renderer's work meets the main renderer's (the battle frame rate's governor between 60 and
120): runs before the last changes gave 64 to 77 a second.

Checked: the run-ahead frames' own pictures equal the main renderer's pictures of the flips that show them, byte for byte,
at flips 600 to 602 and 900 to 902 (`BT2_EARLY_LIST_SNAPSHOT` beside `BT2_GPU_GS_SNAPSHOT`), and differ from one flip to the
next.

**What was in the way, found on the way:**
- The children's time was mostly copies of the follower's buffers: the list each kicked was read into the runtime's buffer
  (4.4 MB) and the handed list built in a vector before being copied (4.4 MB). Neither is needed in a child.
- The game's own read of a frame and the next frame run ahead in the same field made the game's thread wait for the in-between
  thread; frames run ahead arriving after the end of the field that sent the last list were missed by under a millisecond in
  heavy stretches (the game's field work there 13 ms); the in-between thread two frames behind (normal when running ahead)
  read as a heavy stretch at every flip, which rested the in-between pictures for 90 flips at a time; and a frame's own picture
  drawn right after its first in-between picture met the main renderer's frame on the GPU. Each is changed as described in
  the design.

**Left:** the time the second renderer's pictures and the main renderer's frame share the GPU (the main renderer draws every
frame, though its pictures are not shown in fights, because the second renderer takes its GS memory at each flip); the lock
that stopped a child in the first experiment.
