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

## Design

**A follower: a small second instance of the game, in step with the real one, that forks.**
1. **The follower** is the game's runtime alone in a process of its own (no renderer, window, audio device or HD pack),
   started with the game and fed, field by field, what the real game read that is not in its memory: both ports' pad input,
   the quick start's presses, the GS readbacks' data (rare in fights), and the game patches the in-game menu applies or
   takes off at their fields. The game is deterministic given those (measured for online battles: two machines agree on
   every field), so the follower keeps the real game's state, about a field behind it. It writes nothing (memory cards
   read only, their writes answered as the real game's were). A state hash compared now and then finds a divergence; the
   follower is then started anew.
2. **The follower forks a run-ahead child** at the end of each field that sent a fight frame's list (the prototype's
   module, unchanged). A program of the runtime and the game's 32 MB should fork and end far faster than the whole
   program (to be measured: the target is well under a millisecond), and its page faults fall on the follower's thread, on
   a core of its own, which has the time (the game's work is about 5 ms a field). The real game pays only for sending a few
   bytes a field.
3. **The parent draws the child's list.** It becomes a predicted frame one frame further (`InBetweenFrames::predict`); the
   second renderer draws it from the state it kept after drawing the frame before it, so a frame costs no more drawing
   than "Lowest input lag" does today. The in-between pictures go between the frames run ahead. Each is checked a frame
   later against the list the game built; a different one (the input changed) is followed by one from the game's state.
   The child answers its pad reads with the newest input the real game has sent.
4. **The setting "Run-ahead"** (Video, off by default; Linux, which has `fork()`): a core more is busy while it is on.

## Steps

1. The follower: started with the game (a probe mode without renderer, its runtime fed from the real game through a pipe),
   in step field by field (state hashes equal over whole sessions: the gate's path, a fight, menus with patches changed).
2. The run-ahead child forked by the follower (the prototype's module), with its check: every list equals the game's when
   no readback came; the real game's thread's work unchanged; the follower within its field.
3. The lock that stopped a child now and then found and made safe (the watchdog writes where it stands).
4. The display: the predicted frame one further, the second renderer's kept state, the in-between pictures between frames
   run ahead, the check a frame later.
5. The setting, the latency measured (`tools/perf/list_latency.py`), the pictures checked against the main renderer's.

## Results

(none yet)
