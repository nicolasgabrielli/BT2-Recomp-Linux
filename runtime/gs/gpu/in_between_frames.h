// 60 fps battles (docs/plans/graphics/HIGH_FRAME_RATE_PLAN.md, way 4): a picture between each two fight
// frames, drawn from the game's own commands with the camera and the bones halfway. The game keeps
// stepping 30 times a second exactly as before; this only draws and never touches guest state.
//
// Each frame's GS input is recorded in order: VIF1 transfers (with the GS data their run produced) and
// all other GIF data. A second renderer on the main one's GPU device draws the in-between picture of the
// last two frames: the newer frame's input with its VIF1 lists blended against the older frame's, run on
// a copy of the VIF1/VU1 state at the newer frame's start, from the main renderer's GS state on the GPU as
// it was then (copied at each flip), and scans it out at the newer frame's flip. A frame without an
// in-between picture (not a fight, or lists that do not align) is replayed instead, so the second
// renderer still takes every register the game writes. The frame recorded up to flip F is on screen at
// flip F + 1 (checked pixel for pixel), so the picture between F - 1 and F can be shown a field after flip
// F, before F's own: no delay is added.
// A fight frame's VIF1 list (one transfer of about 600,000 words) comes right after the flip before it,
// about 33 ms before its own flip, and nothing follows it. So when the older frame was a fight frame, the
// newer one is drawn as it comes: each VIF1 transfer is handed, with the input before it, to a thread of
// its own that blends and runs it while the game goes on, and the second renderer's GS thread names and
// draws the result meanwhile (gs/gpu/gpu_gs_mirror.h); the second renderer submits after each, so the
// device's frame changes never wait for it. At the flip only the check that the lists paired and the
// scanout are left. The game's thread waits for the thread only where it needs the result (wait, for
// checks and snapshots); otherwise the thread may run up to a frame behind (keepPace): a picture it
// finishes after its field is left out, and the game's thread waits only when the thread is more than a
// frame behind, so a slower processor costs in-between pictures, not the game's pace.
// More pictures a second (`pictures` up to 7: 240, docs/plans/launcher/LINUX_RELEASE_PLAN.md, 2b): the first picture
// between two frames is drawn as the frame comes, at t = 1/(pictures+1); after the flip the same recorded frame is drawn
// again, from the main renderer's state at its start and the pairings the first one found, as many times as the GPU has
// room for (docs/plans/graphics/SMOOTH_EVERYWHERE_PLAN.md, the user's request of 2026-12-06: "it runs at the frame rate
// it gets"): each when the GPU has finished the last, at the t when it can be shown (drawn in about the time the last
// took), never closer than 1/(pictures+1) to the one before, and handed over (on_picture) as soon as it is drawn.
// Display lists read a frame early (ee/display_list_prediction.h, docs/plans/ee/RESPONSIVENESS_PLAN.md step 7): while
// the game's fight frames follow the pattern, each frame is drawn from its list read at the end of the field that sent the
// list before it, about 25 ms before the game sends it, together with the GS input that came before the list two frames
// back (it alternates with the two buffers). Such a frame starts from the state the last flip kept (its VIF1/VU1 and the
// main renderer's GS memory: the GS receives nothing from the flip to the list's field), and this renderer draws its
// in-between pictures, each handed over for its time (host/early_list_timing.h). With own_pictures (the setting "Lowest
// input lag", with as many samples per pixel as the main renderer) it also draws the frame's own picture, right after the
// first in-between picture, and hands it over a step after the last in-between one: about 25 ms sooner than the main
// renderer's, for a picture more a frame on the GPU. Otherwise the frame's own picture is the main renderer's, scanned out
// when the game has sent the list and handed over for its time by the caller (predictedOwnAt). When the game sends the
// list it is checked against the prediction (matchesPrediction); the flips then only start the next recording.
#pragma once
#include "ee/hud_packets.h"
#include "host/early_list_timing.h"
#include "gs/cpu/gs_command_sink.h"
#include "gs/gpu/gpu_gs_mirror.h"
#include "gs/textures/gs_texture_names.h"
#include "vu/vif1.h"
#include "vu/vif1_blend.h"
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <fstream>
#include <functional>
#include <mutex>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class InBetweenFrames {
public:
    // `vif1` is the VIF1 state now (the first frame's start). With HD textures the second renderer names
    // textures itself and draws with the primary's pack. `replay_only` (for checks): the frames are only
    // replayed (no in-between pictures) and each replay is scanned out, so the second renderer's picture
    // can be compared with the main one's.
    // `graphics_queue`: the second renderer on the graphics queue (for 120 and 240 a second; GpuGsBackend::initShared).
    InBetweenFrames(GpuGsMirror& primary,const Vif1& vif1,unsigned super_sampling,bool hd_textures,bool replay_only=false,bool graphics_queue=false);
    ~InBetweenFrames();

    // Recording, from the runtime's hooks: a VIF1 transfer before it runs (its vector taken, a spare buffer given
    // back; the transfer then runs from the recorded words), and each GS input (`from_vif1`: produced by the VIF1
    // transfer that runs now).
    // `hud`: the list's words that are the fight HUD's DIRECT blocks (ee/hud_packets.h), sent on its route again.
    std::span<const std::uint32_t> takeVif1Transfer(std::vector<std::uint32_t>& words,const std::vector<std::pair<std::size_t,std::size_t>>& hud);
    void gsInput(std::span<const std::uint8_t> data,bool from_vif1);

    // After a display flip's own work (the main renderer's flip and picture): the frame recorded since
    // the last flip is complete; `fight` says it was a fight frame (it waited for the fight's 30 fps step).
    // `vif1` is the VIF1 state as the next frame starts, and the main renderer's state then is in its
    // keepState slot `next_slot`. The thread finishes the in-between picture of the last two frames when
    // both were fight frames whose lists pair, scanning it out with `privileged` (display registers that
    // show the newer frame's buffer); otherwise it replays the newer frame.
    void start(bool fight,const Vif1& vif1,const std::array<std::uint64_t,15>& privileged,unsigned crt_mode,unsigned field,unsigned next_slot);
    // Waits for the frame (rethrowing its failure); returns whether an in-between picture is
    // ready. Called before the main renderer's flip, before showing or reading the second renderer's
    // picture, and harmless when nothing is running.
    bool wait();
    // At a flip, instead of wait: returns when the thread is at most one frame behind (rethrowing a failure).
    // A heavy stretch (3 of the last 8 flips waited for, as in a super attack that destroys the stage) rests the
    // in-between pictures for `rest_flips`: those frames are replayed (no VIF1/VU1 run; a steady 30 shown), so the
    // game stops waiting, and the pictures resume after it. Once it rested on over half of the last 1,024 flips the
    // processor is too slow for them: it throws, and the caller turns them off. (Before 2026-11-10 17 waits in 64 flips
    // turned them off for the rest of the session: the user's online fight lost 60 fps after one such super attack.)
    // While running ahead (frames predicted two lists before the game sends them) two frames behind is the thread's pace.
    void keepPace();
    // The game's thread's: keepPace and predict allow the thread two frames; and a predicted frame's own picture is drawn
    // after its in-between pictures (it goes out last, and the main renderer's frame then holds the GPU over the middle of
    // the frame's pictures, which a picture with more time absorbs).
    std::atomic<bool> running_ahead{false};
    // The next frame without an in-between picture (the game's thread, before start): it is only replayed, which draws
    // nothing (GpuGsMirror::skipDrawing). The battle frame rate's governor uses it at one picture a frame when the GPU is
    // behind, so the rate falls between 60 and 30 frame by frame instead of turning the pictures off.
    void skipNextPicture() {skip_next_=true;}
    bool skippedLast() const {return skipped_last_;} // Whether the frame started last had its picture skipped.
    static constexpr unsigned rest_flips=90;
    unsigned rests=0; // Heavy stretches rested.
    // A frame drawn from its display list read a frame early (see the top): the list as it will be sent, its HUD blocks,
    // the field that will send it (a tag for the presenter's timing log), the display registers that will show it, and the
    // deadline of the field in which it was read (its pictures' anchor, EarlyListTiming).
    // `further`: run ahead (probe/run_ahead.h), the list after the next one, read by a copy of the game run a frame ahead.
    // `own_only`: a frame placed earlier than it could be read (the game's own read while running ahead keeps the times of
    // the frames run ahead): only its own picture is drawn, as soon as it can be (its in-between pictures would come too
    // late), and when it is ready does not teach the pictures' times (EarlyListTiming).
    struct Predicted {
        std::vector<std::uint32_t> words;hud_packets::Words hud;std::uint64_t tag=0;
        std::array<std::uint64_t,15> privileged{};unsigned crt_mode=0,shown_flip=0;
        std::chrono::steady_clock::time_point anchor{};
        bool further=false,own_only=false;
    };
    // The game's thread, after the field that sent the last list (after its flip): the next frame (or with `further` the
    // one after it) drawn from `predicted` with the GS input that preceded the list two frames before it, from the state
    // the last flip kept. Sets `predicting`; returns false (nothing drawn) when no such GS input is known yet.
    bool predict(Predicted predicted);
    // The game's thread, as the game sends a list in field `field` while predicting: whether the frame recorded so far with
    // that list is the one predicted for that field (its GS input before the list, the list's words and its HUD blocks).
    // Predictions for that field and earlier ones are then forgotten.
    bool matchesPrediction(std::span<const std::uint32_t> words,const hud_packets::Words& hud,std::uint64_t field);
    // While predicting, a flip (start) hands no frame to the thread: its frame was drawn from the prediction. Cleared by
    // the caller when a frame did not match, so the next flip replays the frame as the game sent it.
    bool predicting=false;
    // Called on the thread for each in-between picture of a predicted frame, to hand it over for its time: the job, the
    // time, how late the presenter may show it (else it is left out), and the frame's tag. Returns whether it was handed over.
    // `held`: the renderer's held picture to show (GpuGsBackend::holdPicture), -1 for its last one.
    std::function<bool(std::uint64_t job,std::chrono::steady_clock::time_point at,std::chrono::steady_clock::duration late,bool own,std::uint64_t tag,int held)> on_predicted_picture;
    // Predicted frames' own pictures drawn here too (the top): set by the caller while this renderer has the main one's
    // samples per pixel. Each is held (GpuGsBackend::holdPicture) in slot ownSlot(job) until handed over.
    std::atomic<bool> own_pictures{false};
    // Four: the flip that shows a frame comes two frames after it was drawn, and BT2_EARLY_LIST_SNAPSHOT reads it there.
    static unsigned ownSlot(std::uint64_t job) {return unsigned(job%GpuGsBackend::held_slots);}
    // Any thread: when predicted frame `job`'s own picture goes out (a step after its last in-between picture's time), and
    // when it was ready (done on the GPU), which places later frames' pictures so that it is ready by its time too.
    std::chrono::steady_clock::time_point predictedOwnAt(std::uint64_t job);
    void predictedOwnReady(std::uint64_t job,std::chrono::steady_clock::time_point ready);
    unsigned predicted_frames=0; // Frames drawn from predictions.
    // Whether the last frame started has its (first) in-between picture ready, without waiting; the others may still
    // be drawn.
    bool ready();
    // When the last picture became ready (meaningful while ready()).
    std::chrono::steady_clock::time_point readyAt() {std::lock_guard<std::mutex> hold(lock_);return ready_at_;}
    bool busy(); // Whether the frame is still to be drawn (without waiting).
    // Whether the in-between pictures keep up, called once per frame with whether its picture was `late` (still
    // being drawn at its field's deadline): at least 29 of the last 32 frames were not. Shown now and then they
    // would make an uneven cadence that looks worse than a steady 30 (Tenkaichi3Decomp likewise shows only as many
    // as fit). A frame without an in-between picture by design (unpaired lists, a camera cut, a scene change) is not
    // late: counted as one, a few of them in a row turned 60 fps off for about 30 frames at a time (the user's
    // session of 2026-11-03: 28 such runs in a fight, up to 45 frames long).
    bool keepsUp(bool late);
    std::pair<unsigned,unsigned> pictureSize() const {return first_picture_;} // The first in-between picture's.
    // The jobs by number (the n-th start is job n - 1). For pictures shown a field later than drawn (the
    // delayed fights): whether job `job` is done with its in-between picture, held in the renderer's slot
    // job % held_slots (GpuGsMirror::showHeld), and its size; the last job started.
    bool readyFor(std::uint64_t job);
    std::pair<unsigned,unsigned> pictureSizeFor(std::uint64_t job);
    std::uint64_t lastJob() const {return started_-1;} // The game's thread's, after a start.
    // Whether the first pictures are held for readyFor/showHeld (delayed fights only): each held picture keeps its scanout
    // image (up to 35 MB at 8x) alive.
    bool hold_pictures=false;
    GpuGsMirror& renderer() {return mirror_;}
    const bool replay_only,graphics_queue;
    // For checks: the "in-between" picture is drawn all the way to the newer frame (blend 1), so it must
    // equal the main renderer's picture of that frame.
    bool scan_replay=false;
    // Online battles: the other player's view left out here as in the main renderer (GsCommandSink::hidden_view).
    void hideView(unsigned mark) {sink_.hidden_view=mark;}
    unsigned drawn=0,unpaired=0,not_fights=0,camera_cuts=0,scene_changes=0,late=0; // late: counted by the caller.
    unsigned skipped=0; // Fight frames whose picture was skipped (skipNextPicture).
    std::atomic<unsigned> shown{0}; // Counted by whoever shows them (the caller, or on_picture on the thread).
    // The in-between pictures due (with on_picture): the first as it is drawn, then the frame's others as they are started,
    // for the battle frame rate's governor to compare with those shown.
    std::atomic<unsigned> due{0};
    // Called on the thread as soon as a fight's in-between picture is drawn, to show it from there: its job id, its place
    // t between the job's two frames (0 the older frame's picture, 1 the newer's) and the closest step between two.
    std::function<void(std::uint64_t job,double t,double step)> on_picture;
    // The most in-between pictures per frame: 1 (60 pictures a second) to 7 (240); read as a frame starts being drawn.
    std::atomic<unsigned> pictures{1};
    // The main sink's hud_stretch (gs/cpu/hud_layout.h), taken as a frame starts being drawn.
    std::atomic<float> hud_stretch{1};
    static constexpr double frame_seconds=2*1001.0/60000; // A fight frame: two NTSC fields.
    unsigned others_drawn=0,others_left_out=0; // The pictures after the first: drawn, or left out as they would be late.
    unsigned others_gpu_busy=0; // Of those left out: as the GPU was still busy with earlier work (drawOthers).
    // Of those: with the main renderer's last frame still on the GPU; and the frames that ended as the next picture would
    // have come within half a step of the next frame's own (no room).
    unsigned others_main_busy=0,others_no_room=0;
    std::array<unsigned,8> others_per_frame{}; // How many frames had 0, 1 ... 7 pictures after the first.
    std::uint64_t refused_pairs=0,blended_words=0; // Changed unpack pairs left as they are, words blended (vu/vif1_blend.h).
    double waited_seconds=0; // The game's thread waiting for the frame.
    unsigned paced_waits=0; // Flips at which keepPace waited (more than 2 ms).
    double drawing_seconds=0,slowest_seconds=0; // The thread's time on the in-between pictures drawn, and the longest.
    // That time in parts, summed over the pictures drawn: taking the main renderer's state, pairing and blending the
    // lists, running VIF1/VU1 with the GS data handed to the renderer's GS thread, the waits for that thread (its
    // submissions and the scanout); and the thread's processor time in all of it.
    struct Split {double take=0,blend=0,run=0,finish=0,processor=0;};
    Split split;

private:
    // An event's GS data: the transfers one after another, `ends` where each ends.
    struct Event {
        bool vif1=false;std::vector<std::uint32_t> words;std::vector<std::uint8_t> output;std::vector<std::size_t> ends;
        std::vector<std::pair<std::size_t,std::size_t>> hud; // The HUD's DIRECT blocks, as ranges of `words`.
        // The list's unpacks and DIRECT blocks, walked when first needed (as the newer frame, then kept for its turn
        // as the older).
        mutable bool walked=false;mutable std::optional<Vif1Walk> blocks;
        const Vif1Walk* walk() const {if(!walked) {blocks=walkVif1(words);walked=true;}return blocks?&*blocks:nullptr;}
        template<class Each> void eachOutput(Each each) const {
            std::size_t from=0;
            for(const auto end:ends) {each(std::span<const std::uint8_t>(output.data()+from,end-from));from=end;}
        }
    };
    // Frames are reused, so their buffers keep their size from frame to frame: `used` events are this
    // frame's. A deque: the thread reads the events handed to it while the game's thread adds more.
    // `handed`: the events already handed to the thread (drawn as they came); `slot`: the keepState slot
    // holding the main renderer's state as the frame started.
    struct Frame {std::deque<Event> events;std::size_t used=0,handed=0;std::unique_ptr<Vif1> start;bool fight=false,streamed=false;unsigned slot=0;Event& next(bool vif1);};
    Frame recording_,previous_; // recording_ is the game's thread's; previous_ (the older frame) the thread's.
    std::vector<Frame> free_; // Frames the thread is done with, to record into again (under lock_).
    bool previous_fight_=false; // The game's thread's copy of the last finished frame's `fight`.
    // The thread's job at a flip: the finished frame and how to scan it out.
    struct Job {Frame frame;std::array<std::uint64_t,15> privileged{};unsigned crt_mode=0,field=0;std::uint64_t id=0;std::chrono::steady_clock::time_point at{};
               bool predicted=false;std::chrono::steady_clock::time_point anchor{};std::uint64_t tag=0;unsigned count=0;bool learn=true;};
    struct Held {std::uint64_t job=~0ull;bool ready=false;std::pair<unsigned,unsigned> size{};};
    std::array<Held,GpuGsBackend::held_slots> held_; // By job % held_slots (under lock_).
    // Jobs in order (the thread takes the front one with its task); `started` and `finished` count them.
    // `ready_job_`: the last job whose first in-between picture is ready.
    std::deque<Job> jobs_;std::uint64_t started_=0,finished_=0,ready_job_=~0ull;std::chrono::steady_clock::time_point ready_at_{};std::exception_ptr failure_;
    void markReady(std::uint64_t job); // The thread: the job's first in-between picture is ready.
    std::uint64_t recent_waits_=0; // keepPace: whether each of the last 64 flips waited (newest in bit 0).
    unsigned resting_=0;           // keepPace: flips the in-between pictures still rest; read by start (the same thread).
    bool skip_next_=false,skipped_last_=false; // skipNextPicture (the game's thread).
    std::bitset<1024> rested_;std::size_t rested_at_=0; // keepPace: whether each of the last 1,024 flips rested.
    std::mutex lock_;std::condition_variable done_;
    void run(); // The task: finishes job_.
    bool draw(Frame finished,const Job& job);
    bool drawPredicted(Frame finished,const Job& job); // A predicted frame's pictures (the top); whether any came out.
    bool drawOwn(const Frame& frame,const Job& job);   // The frame replayed as it is and scanned out.
    // The GS input before the list of the last two frames (the older first), each event's output; and the prediction last
    // handed over, to check against what the game sends (the game's thread).
    std::array<std::vector<std::vector<std::uint8_t>>,2> pre_list_;unsigned pre_lists_seen_=0;
    struct Expected {std::uint64_t field=0;std::vector<std::vector<std::uint8_t>> pre;std::vector<std::uint32_t> words;hud_packets::Words hud;};
    std::deque<Expected> expected_; // The predictions not yet checked, by the field that will send them (at most two).
    EarlyListTiming early_timing_;std::mutex timing_lock_; // Predicted frames' pictures (the thread's and the caller's).
    struct JobTiming {std::uint64_t job=~0ull;std::chrono::steady_clock::time_point anchor{};unsigned count=0;};
    std::array<JobTiming,16> job_timing_{}; // The predicted jobs' anchors and in-between pictures (written by predict).
    // The frame being drawn as it comes (the thread's): the VIF1/VU1 copy it runs on, the older frame's VIF1
    // events in order and how many were used, whether the lists paired so far, the time spent.
    // `count`: the in-between pictures of this frame (pictures as it started); `pairings`: each VIF1 list's pairing with
    // the older frame's (in order), for the pictures after the first.
    struct Stream {std::optional<Vif1> vif1;std::vector<const Event*> older;std::size_t next=0;bool paired=true;double seconds=0;Split split;
                   unsigned count=1;std::vector<std::optional<Vif1Pairing>> pairings;};
    Stream stream_;
    std::vector<std::uint32_t> blended_; // The VIF1 list being run, blended (the thread's; its storage reused).
    void hand(); // The game's thread: the recorded events not yet handed go to the thread.
    // The thread: blends and runs them. `count`: the frame's in-between pictures (0: `pictures` as the frame starts).
    void drawEvents(const std::vector<const Event*>& events,bool first,const Vif1* start,unsigned slot,unsigned count=0);
    // The thread, after the first picture: the others between the two frames, each handed over when drawn or left out.
    void drawOthers(const Frame& frame,const Job& job,double first_seconds);
    bool drawAt(const Frame& frame,const Job& job,float t); // The whole frame again at t; whether a picture came out.
    double other_seconds_=0; // About how long one of the other pictures takes (the thread's).
    // BT2_IN_BETWEEN_TIMES=<file> (diagnostics): each picture after the first, in milliseconds from its job's start: when it
    // began waiting for the GPU, when it began, when it was drawn; its t; and each job's end (why no more were drawn: 1 the
    // GPU busy until too late, 2 no room before the next frame's own picture, 3 lists unpaired).
    struct Timing {std::uint64_t job=0;double wait=0,begin=0,done=0;float t=0;int end=0;};
    std::vector<Timing> timings_;bool timing_=false;
    double main_offset_=0; // About how long after a job starts its main picture is presented (the thread's; drawOthers).
    double stream_estimate_=0; // About how long a frame's first picture takes this thread as its commands come (drawOthers).
    GpuGsMirror& primary_;
    GsCommandSink sink_;
    GsTextureNames names_;
    GsRenderThread thread_; // Tasks only (thread index 1, as the renderer's GS thread); destroyed after the renderer.
    GpuGsMirror mirror_;
    std::pair<unsigned,unsigned> picture_{0,0},first_picture_{0,0}; // The last scanout's size, and the job's first picture's.
    std::uint32_t recent_=~0u; // Whether each of the last 32 pictures was ready at its field (newest in bit 0).
    void send(std::span<const std::uint8_t> data,GsCommandSink::Route route=GsCommandSink::Route::other);
    // A VIF1 list's DIRECT block sent on the HUD's route when the event marks it so (`list`: the list being run, the
    // event's words or a blend laid out as they are).
    void sendDirect(std::span<const std::uint8_t> data,const Event& event,std::span<const std::uint32_t> list);
    // BT2_IN_BETWEEN_GIF_DUMP=<first flip>:<flips>:<file>: the GS data of the in-between pictures of the frames started
    // at those flips (the flips BT2_SIXTY_FPS_SNAPSHOT counts), in BT2_GIF_DUMP's form (tools/graphics/gpu/gif_dump_draws.py
    // lists the draws), to compare them draw by draw with the main pictures around them. The thread's.
    std::ofstream gif_dump_;unsigned gif_dump_from_=0,gif_dump_to_=0;
    std::vector<char> gif_dump_frame_; // The picture being drawn, written at its flip when in range.
    void dumpFrame(unsigned flip);
};
