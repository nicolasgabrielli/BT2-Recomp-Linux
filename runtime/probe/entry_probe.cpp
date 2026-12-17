#ifdef BT2_GPU_GS
#include "gs/gpu/gpu_gs_mirror.h"
#include "gs/gpu/in_between_frames.h"
#include "gs/gpu/native/effect_settings.h"
#endif
#include "host/viewer_window.h"
#include "gs/textures/gs_texture_names.h"
#include "gs/cpu/menu_layout.h"
#include "ee/display_list_prediction.h"
#include "ee/hud_packets.h"
#include "probe_state.h"
#include "game_starter.h"
#include "online_session.h"
#include "quick_start.h"
#include "run_ahead.h"
#include "host/audio_device.h"
#include "host/early_picture.h"
#include "host/frame_pacer.h"
#include "host/host_input.h"
#include "host/input_mapping.h"
#include "host/loading_skip.h"
#include "host/player_session.h"
#include "host/power_throttling.h"
#include "host/sample_profiler.h"
#include "host/wav_writer.h"
#include "vu/vu1_program.h"
#include "ee/ee_runtime.h"
#include "ee/game_patches.h"
#include "ee/guest_image.h"
#include "ee/struggle_buttons.h"
#include "ee/native_functions.h"
#include "ee/online_view.h"
#include "ee/online_menus.h"
#include "ee/online_lock_on.h"
#include "ee/ps2_runtime_macros.h"
#include "ee/state_hash.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <tuple>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <thread>
#include <immintrin.h>
#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {
// A busy wait's turn given to the other threads ready to run (Windows: Sleep(0)).
void yieldThread() {
#ifdef _WIN32
    Sleep(0);
#else
    std::this_thread::yield();
#endif
}
// One step of a spinning wait, keeping the core (Windows' YieldProcessor, x64's PAUSE).
void spinPause() {
#ifdef _WIN32
    YieldProcessor();
#else
    _mm_pause();
#endif
}
}

// Entry probe: runs the generated BT2 entry on a prepared guest image with the startup evidence (every
// input; tools/ps2recomp/run_startup_probe.py passes them), classifies the checked boundary where it
// stops, validates the reached state and writes the private report. Stages live in probe_inputs.cpp,
// startup_bindings.cpp, checkpoint_checks.cpp and probe_reports.cpp.

// 60 fps battles (gs/gpu/in_between_frames.h): the picture shown in the field between two fight flips,
// and the fight's 30 fps waits counted per frame (a frame that waited is a fight frame).
namespace sixty_fps {
std::function<void()> field_picture; // Called at each field's end before its deadline is waited for.
unsigned main_flip = 0; // The last flip whose own picture was handed to the window (its in-between picture goes a field later).
// The in-between picture shown from its own thread the moment it is drawn (on_picture), a field after its flip's picture:
// the game's thread is busy with the next field's work then and handed it over 7 ms late. `direct`: that way is on;
// `shown_main_flip`: the flip whose own picture went out last; `job_flip`: the flip each recent job belongs to;
// `keeping_up`: the in-between pictures keep up (InBetweenFrames::keepsUp); `direct_shown`: how many went out since the
// game's thread last looked.
std::atomic<bool> direct{false}, keeping_up{true};
std::atomic<unsigned> direct_shown{0};
// In-between pictures per fight frame (InBetweenFrames::pictures): 1, 3 or 7 for 60, 120 or 240 a second
// (BT2_BATTLE_FPS, the setting "Battle frame rate"); 1 where the pictures go out by the game's thread (delayed fights,
// pictures at the deadline).
unsigned pictures = 1;
// For a battle frame rate and the frame rate limit (0: none): the in-between pictures that fit under the limit (a 144 limit
// allows 3 between two of the fight's 30 frames a second, a 60 limit 1); 0 when none do.
inline unsigned picturesFor(unsigned rate, unsigned limit) {
    if (rate != 60 && rate != 120 && rate != 240) throw std::runtime_error("BT2_BATTLE_FPS is 60, 120 or 240");
    const unsigned within = limit ? (limit >= 60 ? limit / 30 - 1 : 0) : rate / 30 - 1;
    return std::min(rate / 30 - 1, within);
}
// Lighter in-between pictures (the setting, BT2_IN_BETWEEN_SAMPLES=<n>; the user's trial of 2026-12-16): the in-between
// pictures drawn with that many samples per pixel where the main ones have more (16 beside 8x's 32: each of theirs the
// main picture's at its place, GpuGsBackend::takeState); 0: as many as the main ones.
unsigned fewer_samples = std::getenv("BT2_IN_BETWEEN_SAMPLES") ? static_cast<unsigned>(std::stoul(std::getenv("BT2_IN_BETWEEN_SAMPLES"))) : 0u;
inline unsigned samplesBetween(unsigned main_samples) {return fewer_samples ? std::min(main_samples, fewer_samples) : main_samples;}
std::atomic<unsigned> shown_main_flip{0};
std::array<std::atomic<unsigned>, 16> job_flip{};
// How long after its flip each recent in-between picture was ready: it is drawn from the next frame's commands, which the
// game sends during the field after the flip, so the flip's own picture waits until its partner can follow a field later.
std::chrono::steady_clock::time_point main_flipped{};
std::array<std::chrono::steady_clock::duration, 120> partner_ready{};
std::size_t partner_count = 0, partner_next = 0;
inline void notePartnerReady(std::chrono::steady_clock::time_point ready_at) {
    partner_ready[partner_next++ % partner_ready.size()] = ready_at - main_flipped;
    partner_count = std::min(partner_count + 1, partner_ready.size());
}
// When 99% of recent in-between pictures were ready after their flip, plus a millisecond (zero before any).
inline std::chrono::steady_clock::duration partnerReadyAfterFlip() {
    if (!partner_count) return std::chrono::steady_clock::duration::zero();
    auto recent = partner_ready;
    std::sort(recent.begin(), recent.begin() + partner_count);
    return recent[std::min(partner_count - 1, partner_count * 99 / 100)] + std::chrono::milliseconds(1);
}
unsigned fight_waits = 0;
bool counting = false;
// A 3D scene's frame stepped at 30 a second (its flip two fields after the last, with VU1's scene drawn): the story map,
// cut-scenes and story scenes, which do not wait in the fight's 0x28C790, get pictures between frames as fights do
// (docs/plans/graphics/SMOOTH_EVERYWHERE_PLAN.md, step 1). Set at each flip. BT2_SMOOTH_FIGHTS_ONLY=1: fights only.
bool scene_frame = false;
inline bool paced() {
    static const bool fights_only = std::getenv("BT2_SMOOTH_FIGHTS_ONLY") != nullptr;
    return fight_waits > 0 || (scene_frame && !fights_only);
}
// The graphics card's pace in fights (see the flip): the last 32 fight flips, a bit set where the GPU had not finished the
// last frame. Cleared when the in-between pictures start or a picture setting changes.
std::uint32_t gpu_behind = 0;
unsigned gpu_counted = 0;
unsigned gpu_clean = 0; // Fight flips in a row at which the GPU had finished the last frame: the rate steps back up after 256.
unsigned gpu_rest = 256; // How long the next rest for the graphics card lasts, in flips (doubles each time, up to 4,096).
unsigned restart_at = 0; // The flip at which the in-between pictures start again after such a rest (0: none waiting).
// The in-between pictures that did not reach the screen, by fight flip: those due (InBetweenFrames::due) less those the
// window presented (shown, less the window's left out as late and replaced), over the last 32 flips. A GPU without room
// for them leaves pictures out instead of falling behind (InBetweenFrames::drawOthers), so the frame rate can sit far
// below its step unnoticed: at 8x and 120 a fight's heavy stretch showed 60 a second where 90 would have held (2026-12-16).
struct Missed {
    std::array<int, 32> by_flip{};unsigned at = 0;int sum = 0;
    unsigned due = 0, shown = 0, window = 0; // The counters as last seen.
    void restart(unsigned window_left_out) {*this = Missed{};window = window_left_out;}
    void add(int missed) {sum += missed - by_flip[at];by_flip[at] = missed;at = (at + 1) % by_flip.size();}
};
Missed missed;
}

// The aspect ratio patch in the game's memory (the start's BT2_GAME_PATCHES, then the in-game menu's), taken off again when
// the shape changes.
const GamePatch* applied_aspect = nullptr;
// The HUD's narrowing in fights (gs/cpu/hud_layout.h), as chosen; the sink takes it at each flip after a fight frame (a
// frame that waited for the fight's step) and 1 after any other, so menus keep their 2D as the game draws it.
float hud_stretch = 1;
// The setting "Menus" (Settings::menus; BT2_MENUS=in_proportion|four_three|stretched for tool runs): with a wider aspect
// ratio, frames without a 3D scene (menus, films, loading screens) have their elements laid out across the picture at their
// own proportions (gs/cpu/menu_layout.h; a picture with none, a film or a loading picture, at the game's shape), or are
// shown at the game's own shape with black bars or the picture blurred beside it, or stretched.
unsigned menus_shape = [] {
    const char* text = std::getenv("BT2_MENUS");
    if (!text) return 0u;
    for (unsigned n = 0; n < std::size(menu_shapes); ++n) if (std::string_view(text) == menu_shapes[n]) return n;
    throw std::runtime_error("BT2_MENUS is in_proportion, four_three, four_three_blurred or stretched");
}();
MenuLayout menu_layout;
// The HUD's narrowing for that shape (its width over 4:3's), or 1 for none or a stretched HUD.
inline float hudStretch(const GamePatch* aspect, bool in_proportion) {
    return aspect && in_proportion ? float(double(aspect->aspect_width) * 3 / (double(aspect->aspect_height) * 4)) : 1.0f;
}

// "Low input lag" (BT2_LOW_INPUT_LAG=1, the setting; host/early_picture.h): the picture after a flip goes out at the end
// of the flip's field instead of at the next flip.
namespace low_lag {
std::function<void()> field_picture; // Called at each field's end, after sixty_fps::field_picture, before the deadline.
EarlyPicture early;
std::chrono::steady_clock::time_point shown_at{}; // When the last early picture was handed to the window.
}

// Display lists read a frame early (ee/display_list_prediction.h, docs/plans/ee/RESPONSIVENESS_PLAN.md step 7; with Low
// input lag in a fight with 60 fps battles' second renderer, BT2_EARLY_LISTS=0 turns it off): at the end of the field that
// sent a fight frame's list, the next frame's list is read, about 25 ms before the game sends it, and the second renderer
// draws that frame's in-between pictures from it (gs/gpu/in_between_frames.h). The frame's own picture is the main
// renderer's, scanned out at the end of the field that sends the list, or with "Lowest input lag" the second renderer's,
// drawn from the prediction too. Every picture is handed over for its time, and the flip that would show the frame presents
// nothing. When the game sends the list it is checked (the GS input before it, its words and HUD blocks, VIF1/VU1 as it
// starts); a frame that does not match ends the predictions, its pictures not yet shown are left out, and the main
// renderer's pictures are shown again from its flip on.
namespace early_lists {
bool enabled = false;
std::function<void()> field_end; // Called at each field's end, before sixty_fps::field_picture.
std::function<void(std::uint64_t field)> sent; // A list sent in that field (tags and the latency log).
std::function<void()> governor_restart; // The battle frame rate's count of pictures left out starts again (sixty_fps::missed).
DisplayListPrediction rule;
// The predicted frames waiting for their lists, the earliest first (two while running ahead): the field expected to send
// each, its job, VIF1/VU1 as it starts (checked when it is sent; unknown for a frame run ahead) and whether a run-ahead
// child read it (probe/run_ahead.h).
struct Pending {std::uint64_t field = 0, job = 0;std::unique_ptr<Vif1> start;bool ahead = false;};
std::deque<Pending> pendings;
inline bool pendingFor(std::uint64_t field) {
    return std::any_of(pendings.begin(), pendings.end(), [field](const Pending& p) {return p.field == field;});
}
// Predicted frames that did not match, from the first to the last: their pictures not yet shown are left out.
std::atomic<std::uint64_t> refused_first{~0ull}, refused_last{0};
// The last field that sent a list, and its deadline: a frame run ahead is placed from there, as the game's own early read is.
std::uint64_t list_field = 0;std::chrono::steady_clock::time_point list_anchor{};
unsigned ahead_matched = 0, ahead_unmatched = 0; // Frames run ahead whose list the game then sent alike, or not.
// Run-ahead's frames: taken at the end of the field that sent the last list, at the next field's end, or not there by then;
// and the game's own reads made while running ahead (a frame without one run ahead).
unsigned ahead_at_list = 0, ahead_after = 0, ahead_missing = 0, own_while_ahead = 0;
bool sent_matching = false;        // The list sent since the last flip went out from its prediction.
bool shown_matching = false;       // So did the one the next flip shows (sent before the last flip).
bool frame_fight = false;          // The frame started at the last flip is a fight frame (InBetweenFrames::start's `fight`).
std::array<std::array<std::uint64_t, 15>, 3> displays{}; // The last three flips' display registers, the newest last.
unsigned matched = 0, unmatched = 0, flips_shown = 0;
std::atomic<unsigned> shown_count{0}; // Pictures handed over from the in-between thread, for the player's frame rate (at the flips).
// The predicted frame whose list was just sent and matched: its own picture, the main renderer's, goes out at the end of the
// field (field_end); the last frame whose own picture went out (its in-between pictures not yet handed over are left out);
// and the last own picture handed over, to learn when it was ready.
bool own_pending = false;std::uint64_t own_job = 0, own_field = 0;
std::atomic<std::int64_t> own_handed{-1};
std::uint64_t learning_job = ~0ull, learning_tag = 0;
std::map<unsigned, std::string> shots; // BT2_EARLY_LIST_SNAPSHOT.
// "Lowest input lag" (the setting, BT2_LOWEST_INPUT_LAG=1): the predicted frames' own pictures drawn by the second renderer
// (InBetweenFrames::own_pictures). The job of the list sent since the last flip, and of the one the next flip shows.
bool own_second = false;
std::uint64_t sent_job = ~0ull, shown_job = ~0ull;
// The tags of the pictures (the field that sent the list each shows) for BT2_PRESENT_TIMES: by job for the live in-between
// pictures; the list sent since the last flip, and the one the next flip shows.
std::array<std::uint64_t, 16> job_tag{};
std::uint64_t sent_field = 0, shown_tag = 0;
inline bool sameStart(const Vif1& x, const Vif1& y) {
    const auto& a = x.vu;const auto& b = y.vu;const auto& p = x.r;const auto& q = y.r;
    return a.data == b.data && a.program == b.program && a.vf == b.vf && a.vi == b.vi && a.acc == b.acc && a.q == b.q && a.i == b.i && a.clip == b.clip
        && a.pc == b.pc && a.top == b.top && a.itop == b.itop && p.cycle == q.cycle && p.mode == q.mode && p.mask == q.mask && p.base == q.base
        && p.ofst == q.ofst && p.tops == q.tops && p.top == q.top && p.itops == q.itops && p.itop == q.itop && p.mark == q.mark && p.row == q.row
        && p.col == q.col && p.dbf == q.dbf && p.mskpath3 == q.mskpath3;
}
}

int main(int argc, char** argv) {
#if defined(_WIN32) && defined(_DEBUG)
    // Automated runs: the debug library's assertions and heap reports go to the error output, not a dialog.
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {_CrtSetReportMode(kind, _CRTDBG_MODE_FILE);_CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);}
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    stopPowerThrottling();
    try {
        const bool following = run_ahead::prepare(); // BT2_FOLLOWER: a run-ahead follower, started by the game.
        prepareOnlineSession(); // BT2_NET: before anything reads the switches a session sets.
        if (argc != probe_argument_count) throw std::runtime_error("Usage: bt2-entry-probe STOP_REPORT DISC_IMAGE");
        // The game's memory at its start, made from the player's disc image (ee/guest_image.h).
        const std::vector<std::uint8_t> image = guestImage(gameExecutableFromDisc(argv[2]));
        EeRuntime runtime;
        runtime.ee_sound_dispatch_probe = std::getenv("BT2_EE_SOUND_DISPATCH_PROBE") != nullptr;
        runtime.ee_queued_sound_rpc = !runtime.ee_sound_dispatch_probe;
        // Frame budget: stop after this many display flips (default 1000, none in viewer mode;
        // BT2_FRAME_LIMIT overrides, 0 disables).
        const bool viewer_mode = std::getenv("BT2_VIEWER") != nullptr;
        runtime.frame_limit = viewer_mode ? 0 : 1000;
        if (const char* limit = std::getenv("BT2_FRAME_LIMIT")) runtime.frame_limit = static_cast<unsigned>(std::stoul(limit));
        if (const char* watch = std::getenv("BT2_EE_WATCH_FLOAT")) {
            runtime.float_watch_address = static_cast<std::uint32_t>(std::stoul(watch, nullptr, 16));
            runtime.float_watch_limit = std::strchr(watch, ':') ? std::stof(std::strchr(watch, ':') + 1) : 1e9f;
        }
        // BT2_STALL_FIELDS: fields without a display flip before the run stops (default 3600).
        if (const char* limit = std::getenv("BT2_STALL_FIELDS")) runtime.flipless_field_limit = static_cast<unsigned>(std::stoul(limit));
        // BT2_STATE_HASH=<path>: a hash of the guest memories at the end of every field; with
        // BT2_STATE_HASH_PAGES=<field> also each 4 KB page's hash at that field (compare_state_hash.py).
        std::unique_ptr<StateHashLog> state_hash;
        if (const char* path = std::getenv("BT2_STATE_HASH")) {
            const char* pages = std::getenv("BT2_STATE_HASH_PAGES");
            state_hash = std::make_unique<StateHashLog>(path, pages ? static_cast<unsigned>(std::stoul(pages)) : 0u);
            runtime.on_field_end = [&runtime, &state_hash] {
                const StateHashLog::Region regions[] = {{"ee", runtime.memory()}, {"sp", runtime.scratchpad()},
                    {"vu0", runtime.vu0_memory_}, {"vu1data", runtime.vif1.vu.data}, {"vu1code", runtime.vif1.vu.program}};
                state_hash->field(static_cast<unsigned>(runtime.vblank_deliveries + 1), static_cast<unsigned>(runtime.gs_display_flips), regions);
            };
        }
        // BT2_FIELD_LOG=<path>: one line per field (where loading time goes): the field, flips, the disc's
        // sector reads, file and CRI stream requests, the load-wait idle points so far, the peak of the
        // field's mixed audio (0: silent), and the IPU's decoded macroblocks so far (the films).
        static std::ofstream field_log;
        static int field_audio_peak = -1;
        if (const char* path = std::getenv("BT2_FIELD_LOG")) {
            field_log.open(path);
            if (!field_log) throw std::runtime_error(std::string("Cannot write the field log ") + path);
            field_log << "field,microseconds,calls,flips,sector_reads,file_requests,stream_transfers,load_idles,audio_peak,ipu_macroblocks\n";
            auto previous = std::move(runtime.on_field_end);
            runtime.on_field_end = [&runtime, previous] {
                if (previous) previous();
                // The field's time on the game's thread (with the pacer's wait, when there is one).
                static auto last = std::chrono::steady_clock::now();
                const auto now = std::chrono::steady_clock::now();
                const auto microseconds = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();last = now;
                field_log << runtime.vblank_deliveries + 1 << ',' << microseconds << ',' << runtime.guest_calls << ',' << runtime.gs_display_flips << ',' << runtime.ncmd_read_calls << ','
                    << runtime.fileio_calls << ',' << runtime.cri_stream_transfers << ','
                    << runtime.load_poll_idles + runtime.file_load_idles + runtime.asset_poll_idles << ',' << field_audio_peak << ',' << runtime.ipu.macroblocks << '\n';
                field_audio_peak = -1;
            };
        }
        // BT2_NO_INTERIOR_ENTRIES: dispatch knows function starts only (compare with the default).
        if (std::getenv("BT2_NO_INTERIOR_ENTRIES")) runtime.interior_entries_disabled = true;
        // BT2_AUDIO_WAV=<path>: the mixed audio of the run as a 48 kHz stereo WAV file.
        std::unique_ptr<WavWriter> wav;
        if (const char* path = std::getenv("BT2_AUDIO_WAV")) {
            wav = std::make_unique<WavWriter>(path, AudioMixer::rate, 2);
        }
        // BT2_AUDIO_DEVICE: play the mixed audio on the default audio device.
        // Pacing: with the viewer or the audio device the run is held at the game's field rate by the
        // clock (host/frame_pacer.h). Each field waits once for its deadline, when its picture is shown
        // or at its end. With the device, the period follows the device's queue (kept near 50 ms).
        struct Speaker {
            std::unique_ptr<AudioDevice> device;
            ~Speaker() {
                if (device) std::cerr << std::dec << "Audio device: " << device->fields << " fields played, ran dry before " << device->dry
                    << ", waited " << device->waits << " times for the device." << std::endl;
            }
        };
        static Speaker speaker; // Static, so the summary is also printed when the viewer's closing ends the run.
        static std::unique_ptr<FramePacer> pacer;
        static bool quick_title = false; // BT2_QUICK_TITLE: the startup still in fast forward.
        // Without a playback device (none set as default, disabled or unplugged) the run goes on in
        // silence, paced by the clock alone as with the viewer; the log names the reason.
        if (std::getenv("BT2_AUDIO_DEVICE")) {
            try {
                speaker.device = std::make_unique<AudioDevice>(AudioMixer::rate, 2, AudioMixer::rate / 4);
                speaker.device->fillTo(AudioMixer::rate / 20); // The queue starts at its target level.
            } catch (const std::exception& error) {
                speaker.device.reset();
                std::cerr << "Sound off: " << error.what() << ". The game runs without sound." << std::endl;
            }
        }
        // BT2_MASTER_VOLUME=<percent> (tool runs): the mix's volume, as the setting (0: the device paces the run in silence).
        if (const char* volume = std::getenv("BT2_MASTER_VOLUME")) runtime.audio_mixer.master_percent = static_cast<unsigned>(std::stoul(volume));
        if (viewer_mode || speaker.device) pacer = std::make_unique<FramePacer>();
        // BT2_FAST_FORWARD: the whole run in fast forward, as when its key is held (to measure it).
        if (pacer && std::getenv("BT2_FAST_FORWARD")) pacer->free_run = true;
        // BT2_FAST_LOADING=1 (the setting "Fast loading"): silent loading waits run free (host/loading_skip.h).
        static struct FastLoading {
            bool on = false;LoadingSkip skip;
            ~FastLoading() {if (on) std::cerr << std::dec << "Fast loading: " << skip.fields << " fields run free." << std::endl;}
        } fast_loading;
        fast_loading.on = pacer && std::getenv("BT2_FAST_LOADING") && std::string_view(std::getenv("BT2_FAST_LOADING")) == "1";
        if (wav || pacer || field_log.is_open())
            runtime.on_audio_field = [&wav, &runtime](std::span<const std::int16_t> pcm) {
                if (field_log.is_open() || fast_loading.on) {
                    int peak = 0;for (const auto sample : pcm) peak = std::max(peak, std::abs(int(sample)));
                    field_audio_peak = std::max(field_audio_peak, peak);
                    // This field's wait too: it loaded in silence.
                    if (fast_loading.on)
                        pacer->loading_run = fast_loading.skip.update({std::uint64_t(runtime.ncmd_read_calls) + runtime.fileio_calls + runtime.load_poll_idles
                            + runtime.file_load_idles + runtime.asset_poll_idles, peak == 0, runtime.padButtonsHeld()});
                }
                if (wav) wav->write(pcm);
                if (pacer) {
                    if (quick_title && runtime.padButtonsHeld()) quick_title = pacer->free_run = false; // The player takes over.
                    if (early_lists::field_end) early_lists::field_end(); // The next fight frame's list read and drawn.
                    if (sixty_fps::field_picture) sixty_fps::field_picture(); // An in-between picture, at this field's deadline.
                    if (low_lag::field_picture) low_lag::field_picture(); // The next picture, when this field flipped.
                    pacer->wait(); // The field that ends here (with low input lag also a field that flipped).
                    // A queue above its target means the fields come faster than the device plays them: lengthen the period a little.
                    const double excess = speaker.device ? (double(speaker.device->queuedFrames()) - AudioMixer::rate / 20) / AudioMixer::rate : 0;
                    pacer->fieldStarted(1.0 + excess * 0.1);
                }
                // Fast forward is silent; when it ends the device's queue, run empty meanwhile, is filled
                // to its target with silence at once instead of running dry for seconds.
                static bool was_fast = false;
                const bool fast = pacer && pacer->freeRun();
                if (speaker.device && !fast) {
                    try {
                        if (was_fast) speaker.device->fillTo(AudioMixer::rate / 20);
                        speaker.device->write(pcm);
                    } catch (const std::exception& error) { // The device went away during the run: on in silence.
                        std::cerr << "Sound off: " << error.what() << " after " << speaker.device->fields << " fields. The game runs on without sound." << std::endl;
                        speaker.device.reset();
                    }
                }
                was_fast = fast;
            };
        // BT2_SOUND_LOG=<folder>: the sound effects requests as text (requests.txt: field, kind, function,
        // command words) and each loaded bank's two blocks as files. Local evidence, not committed.
        std::ofstream sound_log;
        if (const char* folder = std::getenv("BT2_SOUND_LOG")) {
            const std::string base = folder;
            sound_log.open(base + "/requests.txt");
            if (!sound_log) throw std::runtime_error("Cannot write the sound log in " + base);
            runtime.on_sound_evidence = [&runtime, &sound_log, base](std::string_view kind, std::uint32_t number, std::span<const std::uint8_t> data) {
                static unsigned banks = 0;
                if (kind == "bank-head" || kind == "bank-body" || kind == "samples") {
                    if (kind == "samples") ++banks; // The sample transfer precedes its bank load.
                    std::ofstream(base + "/bank-" + std::to_string(banks) + (kind == "bank-head" ? "-head.bin" : kind == "samples" ? "-samples.bin" : "-body.bin"), std::ios::binary)
                        .write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
                    sound_log << runtime.vblank_deliveries << ' ' << kind << ' ' << std::hex << number << ' ' << data.size() << std::dec << '\n';
                    return;
                }
                sound_log << runtime.vblank_deliveries << ' ' << kind << ' ' << std::hex << number;
                for (std::size_t n = 0; n + 4 <= data.size(); n += 4) { std::uint32_t word; std::memcpy(&word, data.data() + n, 4); sound_log << ' ' << word; }
                sound_log << std::dec << '\n';
            };
        }
        // BT2_VU1_CENSUS=<existing folder>: every distinct VU1 microprogram the run starts (the pairs
        // reachable from each start address), one file per program named by its key: the start address,
        // the pair count and the pairs as address, lower word, upper word. Local evidence, not committed.
        struct Vu1Census {
            struct Cost {std::uint64_t runs=0,pairs=0,nanoseconds=0;};
            std::string folder;std::map<std::uint64_t,std::size_t> programs;unsigned entries=0,indirect=0;
            std::array<std::uint64_t,Vu1::program_mask+1> key_at{};std::map<std::uint64_t,Cost> cost;
            ~Vu1Census() {
                if(folder.empty())return;
                std::size_t pairs=0;for(const auto& [key,count]:programs)pairs+=count;
                std::cerr<<std::dec<<"VU1 census: "<<entries<<" new entries, "<<programs.size()<<" distinct programs ("<<indirect<<" with register jumps), "<<pairs<<" pairs in all."<<std::endl;
                // What each program cost over the run: `key size runs pairs milliseconds`.
                std::ofstream out(folder+"/cost.txt");
                for(const auto& [key,c]:cost)out<<std::hex<<std::setw(16)<<std::setfill('0')<<key<<std::dec<<' '<<programs[key]<<' '<<c.runs<<' '<<c.pairs<<' '<<c.nanoseconds/1'000'000<<'\n';
            }
        };
        static Vu1Census census;
        if (const char* folder = std::getenv("BT2_VU1_CENSUS")) {
            census.folder = folder;
            runtime.vif1.vu.on_entry = [&runtime](std::uint32_t start) {
                const auto program = Vu1Program::reachable(runtime.vif1.vu.program, start);
                ++census.entries;census.key_at[start & Vu1::program_mask] = program.key;
                if (!census.programs.emplace(program.key, program.pairs.size()).second) return;
                if (program.indirect) ++census.indirect;
                char name[32];std::snprintf(name, sizeof name, "/%016llx.vu1", static_cast<unsigned long long>(program.key));
                std::ofstream out(census.folder + name, std::ios::binary);
                const std::uint32_t head[2] = {program.start, static_cast<std::uint32_t>(program.pairs.size())};
                out.write(reinterpret_cast<const char*>(head), 8);
                out.write(reinterpret_cast<const char*>(program.pairs.data()), std::streamsize(program.pairs.size() * sizeof(Vu1Program::Pair)));
                if (!out) throw std::runtime_error("Cannot write the VU1 census in " + census.folder);
            };
            runtime.vif1.vu.on_ran = [](std::uint32_t start, std::uint64_t pairs, std::uint64_t nanoseconds) {
                auto& c = census.cost[census.key_at[start]];++c.runs;c.pairs += pairs;c.nanoseconds += nanoseconds;
            };
        }
        // BT2_FIELD_CALLS=<file>:<field>: how often each function and call site was called in that field (the
        // functions behind a field's work), written when the field ends: target, calls, the busiest caller.
        if (const char* spec = std::getenv("BT2_FIELD_CALLS")) {
            const std::string text = spec;const auto colon = text.rfind(':');
            if (colon == std::string::npos) throw std::runtime_error("BT2_FIELD_CALLS needs <file>:<field>");
            static const std::string path = text.substr(0, colon);
            static const unsigned field = static_cast<unsigned>(std::stoul(text.substr(colon + 1)));
            static std::map<std::uint32_t, std::map<std::uint32_t, unsigned>> calls; // target -> caller -> calls
            runtime.on_guest_call = [&runtime](const R5900Context&, std::uint32_t source, std::uint32_t target) {
                if (runtime.vblank_deliveries + 1 == field) ++calls[target][source];
            };
            auto previous = std::move(runtime.on_field_end);
            runtime.on_field_end = [&runtime, previous] {
                if (previous) previous();
                if (runtime.vblank_deliveries + 1 != field) return;
                std::vector<std::tuple<unsigned, std::uint32_t, std::uint32_t, unsigned>> rows;
                for (const auto& [target, sources] : calls) {
                    unsigned total = 0, top = 0;std::uint32_t top_source = 0;
                    for (const auto& [source, count] : sources) {total += count;if (count > top) {top = count;top_source = source;}}
                    rows.emplace_back(total, target, top_source, top);
                }
                std::sort(rows.rbegin(), rows.rend());
                std::ofstream out(path);
                for (const auto& [total, target, source, top] : rows) out << std::hex << target << std::dec << ' ' << total << ' ' << std::hex << source << std::dec << ' ' << top << '\n';
            };
        }
        // BT2_EE_WATCH_WORD=<file>:<hex address>[,<hex address>...]: one line each time a word there is found changed at
        // a guest call: the flip, the call (source and target) it changed before, the old and new words in hex, and with
        // several addresses the address first. Finds which function wrote a scalar (the store watch below sees 128-bit
        // stores only). Not with BT2_EE_CALL_TRACE.
        static std::ofstream word_watch;
        if (const char* watch = std::getenv("BT2_EE_WATCH_WORD")) {
            const std::string text = watch;
            const auto colon = text.rfind(':');
            if (colon == std::string::npos || colon < 2) throw std::runtime_error("BT2_EE_WATCH_WORD needs <file>:<address>[,<address>...]");
            word_watch.open(text.substr(0, colon));
            if (!word_watch) throw std::runtime_error("Cannot write the word watch " + text.substr(0, colon));
            std::vector<std::uint32_t> addresses;
            for (std::size_t at = colon + 1; at < text.size();) {
                const auto end = std::min(text.find(',', at), text.size());
                addresses.push_back(static_cast<std::uint32_t>(std::stoul(text.substr(at, end - at), nullptr, 16)));
                at = end + 1;
            }
            if (addresses.empty()) throw std::runtime_error("BT2_EE_WATCH_WORD needs an address");
            runtime.on_guest_call = [&runtime, addresses, last = std::vector<std::optional<std::uint32_t>>(addresses.size())](const R5900Context&, std::uint32_t source, std::uint32_t target) mutable {
                for (std::size_t n = 0; n < addresses.size(); ++n) {
                    std::uint32_t now;std::memcpy(&now, runtime.memory().data() + addresses[n], 4);
                    if (last[n] && *last[n] != now) {
                        if (addresses.size() > 1) word_watch << std::hex << addresses[n] << ' ';
                        word_watch << std::dec << runtime.gs_display_flips << std::hex << " before " << source << "->" << target << ' ' << *last[n] << ' ' << now << std::endl;
                    }
                    last[n] = now;
                }
            };
        }
        // BT2_EE_CALL_TRACE=<file>:<from flip>:<hex address>[,<hex address>...]: one line per call of those
        // functions from that display flip on: the flip, the calling address, the target, a0 to a3,
        // f12, f13 and f0 (the previous call's result), v0 (the previous call's integer result, if nothing changed it since),
        // and the four floats at each of a0 to a2 that points into RAM. Local evidence, not committed.
        static std::ofstream call_trace;
        if (const char* trace = std::getenv("BT2_EE_CALL_TRACE")) {
            const std::string text = trace;
            const auto list = text.rfind(':'), from = text.rfind(':', list - 1);
            if (list == std::string::npos || from == std::string::npos) throw std::runtime_error("BT2_EE_CALL_TRACE needs <file>:<from flip>:<addresses>");
            call_trace.open(text.substr(0, from));
            if (!call_trace) throw std::runtime_error("Cannot write the call trace " + text.substr(0, from));
            const unsigned first = static_cast<unsigned>(std::stoul(text.substr(from + 1, list - from - 1)));
            // "a0=<hex>" in place of the addresses: every call whose a0 holds that value (a structure's users).
            std::vector<std::uint32_t> targets;std::optional<std::uint32_t> a0_filter;
            if (text.compare(list + 1, 3, "a0=") == 0) a0_filter = static_cast<std::uint32_t>(std::stoul(text.substr(list + 4), nullptr, 16));
            else for (std::size_t at = list + 1; at < text.size();) {
                const auto end = std::min(text.find(',', at), text.size());
                targets.push_back(static_cast<std::uint32_t>(std::stoul(text.substr(at, end - at), nullptr, 16)));at = end + 1;
            }
            runtime.on_guest_call = [&runtime, targets, a0_filter, first](const R5900Context& context, std::uint32_t source, std::uint32_t target) {
                if (runtime.gs_display_flips < first) return;
                if (a0_filter ? context.r[4].low != *a0_filter : std::find(targets.begin(), targets.end(), target) == targets.end()) return;
                call_trace << std::dec << runtime.gs_display_flips << std::hex << ' ' << source << ' ' << target;
                for (unsigned reg = 4; reg < 8; ++reg) call_trace << ' ' << context.r[reg].low;
                call_trace << std::dec << ' ' << context.f[12] << ' ' << context.f[13] << ' ' << context.f[0] << std::hex << " v0 " << context.r[2].low << std::dec;
                for (unsigned reg = 4; reg < 7; ++reg) {
                    const std::uint32_t address = context.r[reg].low;
                    if (address < 0x80000 || address > runtime.memory().size() - 16) continue;
                    float values[4];std::memcpy(values, runtime.memory().data() + address, 16);
                    call_trace << " | a" << reg - 4 << ':';
                    for (const float value : values) call_trace << ' ' << value;
                }
                call_trace << '\n';
            };
        }
        // BT2_EE_CALL_SUMS=<file>:<hex call address>[,...]:<hex word>[:<start>-<end>...]: the field, flips, a word and
        // checksums at every call from that address, as the PCSX2 comparison's logging sites write them (call_sums.cpp).
        if (const char* sums = std::getenv("BT2_EE_CALL_SUMS")) installCallSums(runtime, sums);
        // BT2_EE_CALL_RAM=<file>:<hex call address>:<n>: EE RAM before the n-th call from that address (call_ram.cpp).
        if (const char* ram = std::getenv("BT2_EE_CALL_RAM")) installCallRam(runtime, ram);
        // BT2_EE_CALL_SET=%<hex function>:<n>:<reg>=<value>,...[;...]: a comparison session's --set (call_set.cpp).
        if (const char* set = std::getenv("BT2_EE_CALL_SET")) installCallSet(runtime, set);
        // BT2_RPC_LOG=<file>: every SIF RPC request and synchronous reply with its buffer's checksum (rpc_log.cpp).
        if (const char* rpc = std::getenv("BT2_RPC_LOG")) installRpcLog(runtime, rpc);
        // BT2_EE_WATCH_QUADWORD=<file>:<from flip>:<hex address>: one line per 128-bit store to that EE
        // address from that display flip on: the flip, main's program counter and return address, the
        // last call (source and target) and the four floats stored. Local evidence, not committed.
        static std::ofstream store_trace;
        if (const char* watch = std::getenv("BT2_EE_WATCH_QUADWORD")) {
            const std::string text = watch;
            const auto address = text.rfind(':'), from = text.rfind(':', address - 1);
            if (address == std::string::npos || from == std::string::npos) throw std::runtime_error("BT2_EE_WATCH_QUADWORD needs <file>:<from flip>:<address>");
            ps2GuestRamChecked = true; // RAM stores through the runtime, which watches them.
            store_trace.open(text.substr(0, from));
            if (!store_trace) throw std::runtime_error("Cannot write the store trace " + text.substr(0, from));
            const unsigned first = static_cast<unsigned>(std::stoul(text.substr(from + 1, address - from - 1)));
            runtime.quadword_watch_address = static_cast<std::uint32_t>(std::stoul(text.substr(address + 1), nullptr, 16));
            runtime.on_watched_quadword = [&runtime, first](const ProbeGpr& value) {
                if (runtime.gs_display_flips < first) return;
                float lanes[4];std::memcpy(lanes, &value, 16);
                const auto* context = runtime.mainContext();
                store_trace << std::dec << runtime.gs_display_flips << std::hex << " pc " << (context ? context->pc : 0) << " ra " << (context ? context->r[31].low : 0)
                            << " call " << runtime.lastCallSource() << "->" << runtime.lastCallTarget() << std::dec;
                for (const float lane : lanes) store_trace << ' ' << lane;
                store_trace << '\n';
            };
        }
        // BT2_CARD_FOLDER=<folder>: a memory card folder in slot 1 (the player's run takes it from the settings later).
        {
#ifdef _WIN32
            // The folder may have a name outside the system's code page: read it as wide characters.
            wchar_t card[1024];
            const DWORD length = GetEnvironmentVariableW(L"BT2_CARD_FOLDER", card, DWORD(std::size(card)));
            if (length && length < std::size(card)) runtime.memory_card_folder = std::filesystem::path(card);
#else
            if (const char* card = std::getenv("BT2_CARD_FOLDER"); card && *card) runtime.memory_card_folder = std::filesystem::path(card);
#endif
            // Named in the run's log: the card the game loads from and saves to (in a player's run, the launcher's).
            if (!runtime.memory_card_folder.empty())
                std::cerr << "Memory card in slot 1: " << reinterpret_cast<const char*>(runtime.memory_card_folder.u8string().c_str()) << std::endl;
        }
        // BT2_VU1_INTERPRET: run every VU1 microprogram in the interpreter, also where the build has a native translation.
        if (std::getenv("BT2_VU1_INTERPRET")) runtime.vif1.vu.use_native = false;
        // BT2_VU1_NO_HAND_WRITTEN: leave the hand-written VU1 programs out (translations and the interpreter only).
        if (std::getenv("BT2_VU1_NO_HAND_WRITTEN")) runtime.vif1.vu.use_hand_written = false;
        // BT2_VU1_VERIFY: run every start that has a native program in the interpreter as well and stop at the first difference.
        if (std::getenv("BT2_VU1_VERIFY")) runtime.vif1.vu.verify_native = true;
        // BT2_VU1_KICK_HASH: hash every packet VU1 sends (the report's vu1_kick_hash; the gate's battle run).
        if (std::getenv("BT2_VU1_KICK_HASH")) runtime.vif1.vu.hash_kicks = true;
        // BT2_PROFILE_TOTALS: the frame profile's sums over the whole run, printed at exit (headless runs).
        if (std::getenv("BT2_PROFILE_TOTALS")) {
            frame_profile.enabled = true;
            static const struct Totals {
                ~Totals() {
                    std::cerr << "Profile totals: VIF1 without VU1 " << frame_profile.vif1 - frame_profile.vu1 << " s, VU1 without its GS packets "
                              << frame_profile.vu1 - frame_profile.vu1_gs << " s, GS packet handling " << frame_profile.gs
                              << " s (of VU1's packets " << frame_profile.vu1_gs << " s), the GS threads' work " << frame_profile.renderer
                              << " s, waited for them " << frame_profile.gs_wait << " s, GPU flush " << frame_profile.flush << " s" << std::endl;
                }
            } totals;
        }
        // BT2_EE_LOOP_LIMIT: loop iterations one thread may run within a field before the runaway guard stops it.
        if (const char* limit = std::getenv("BT2_EE_LOOP_LIMIT")) runtime.checkpoint_limit = static_cast<unsigned>(std::stoul(limit));
        // Viewer mode: present the displayed framebuffer at each flip; keep the last frame visible after
        // the run stops until the window is closed. Closing the window during a run ends the process.
        const char* scale = std::getenv("BT2_VIEWER_SCALE");
        static ViewerWindow viewer(scale && std::string_view(scale) == "stretch" ? ViewerWindow::Scaling::Stretch : ViewerWindow::Scaling::Integer);
        // BT2_GAME_PATCHES, its "aspect-screen" (the aspect ratio "Screen") made the patch of the screen's own shape.
        static const std::string game_patches = [] {
            const char* list = std::getenv("BT2_GAME_PATCHES");
            std::string text = list ? list : "";
            if (const auto at = text.find("aspect-screen"); at != std::string::npos) {
                const auto [width, height] = viewer.screenSize();
                text.replace(at, std::string_view("aspect-screen").size(), "aspect-" + std::to_string(width) + ":" + std::to_string(height));
            }
            return text;
        }();
        {   // An aspect ratio patch (16:9, 21:9...) draws the game wider; the window shows it so.
            for (const GamePatch* patch : parseGamePatches(game_patches)) if (patch->aspect_width) {
                viewer.setAspect(patch->aspect_width, patch->aspect_height);
                // BT2_HUD_IN_PROPORTION=1 (the setting "HUD in proportion"): the fight's HUD narrowed to its shape.
                hud_stretch = hudStretch(patch, std::getenv("BT2_HUD_IN_PROPORTION") && std::string_view(std::getenv("BT2_HUD_IN_PROPORTION")) == "1");
            }
            // BT2_PICTURE_LIMIT=<pictures a second> (the setting "Frame rate limit"): pictures beyond it are not shown.
            if (const char* limit = std::getenv("BT2_PICTURE_LIMIT")) viewer.setPictureLimit(static_cast<unsigned>(std::stoul(limit)));
        }
        if (std::getenv("BT2_VIEWER_FULLSCREEN")) viewer.setLayout(2, true); // Tool runs: the player's fullscreen layout.
        struct ViewerHold {bool active;~ViewerHold(){if(active && viewer.opened())viewer.waitUntilClosed();}} viewer_hold{viewer_mode && !std::getenv("BT2_VIEWER_CLOSE")}; // BT2_VIEWER_CLOSE: the window closes with the run (automated runs with a window).
#ifndef BT2_GPU_GS
        if (viewer_mode) throw std::runtime_error("The viewer needs a probe built with -DBT2_GPU_GS=ON (the GPU renderer draws every picture)");
#endif
        // BT2_HOST_INPUT: the keyboard and a gamepad play the game while the viewer window has the focus
        // (default mapping, host/input_mapping.h); a pad script is then ignored.
        // BT2_PAD_RECORD=<path>: the buttons and sticks played, written as a pad script that replays the session.
        static std::unique_ptr<HostInput> host_input;
        static std::unique_ptr<PlayerSession> player;
        static std::ofstream pad_record;
        if (std::getenv("BT2_HOST_INPUT")) {
            if (!viewer_mode) throw std::runtime_error("BT2_HOST_INPUT needs the viewer");
            host_input = std::make_unique<HostInput>();
            runtime.on_pad_input = [] {
                if (!viewer.focused()) return PadInput{};
                return mapInput(InputMapping{}, host_input->gamepad(), &HostInput::keyDown);
            };
            // BT2_PAD2_LIVE (tool runs): a controller in port 2 too. "gamepad": the same input as port 1, so both
            // sides do what the player does; "keyboard": the gamepad in port 1 and the keyboard in port 2.
            if (const char* live = std::getenv("BT2_PAD2_LIVE")) {
                const std::string_view source(live);
                if (source == "gamepad") runtime.on_pad2_input = runtime.on_pad_input;
                else if (source == "keyboard") {
                    runtime.on_pad_input = [] {
                        if (!viewer.focused()) return PadInput{};
                        return mapInput(InputMapping{}, host_input->gamepad(), [](std::uint8_t) { return false; });
                    };
                    runtime.on_pad2_input = [] {
                        if (!viewer.focused()) return PadInput{};
                        return mapInput(InputMapping{}, GamepadState{}, &HostInput::keyDown);
                    };
                } else throw std::runtime_error("BT2_PAD2_LIVE is gamepad or keyboard");
            }
            // BT2_PLAYER_SETTINGS=<settings file>: a player's run (host/player_session.h). Set by the game program only.
            if (const char* settings_path = std::getenv("BT2_PLAYER_SETTINGS")) {
                player = std::make_unique<PlayerSession>(settings_path, viewer, *host_input, runtime.audio_mixer, pacer.get());
                player->online = std::getenv("BT2_NET") != nullptr;
                runtime.on_pad_input = [] { return player->padInput(); };
                if (player->settings.second_controller) runtime.on_pad2_input = [] { return player->pad2Input(); }; // Port 2 connected.
            }
            if (const char* path = std::getenv("BT2_PAD_RECORD")) {
                pad_record.open(path);
                if (!pad_record) throw std::runtime_error(std::string("Cannot write ") + path);
                runtime.on_pad_change = [](unsigned field, const PadInput& input) {
                    static bool first = true;
                    pad_record << (first ? "" : ",") << PadScript::step(field, input);first = false;
                    pad_record.flush();
                };
                // Live input in port 2: its steps in "<path>.pad2.txt", a script for BT2_PAD2_SCRIPT.
                if (runtime.on_pad2_input) {
                    static std::ofstream pad2_record;
                    pad2_record.open(std::string(path) + ".pad2.txt");
                    if (!pad2_record) throw std::runtime_error(std::string("Cannot write ") + path + ".pad2.txt");
                    runtime.on_pad2_change = [](unsigned field, const PadInput& input) {
                        static bool first = true;
                        pad2_record << (first ? "" : ",") << PadScript::step(field, input);first = false;
                        pad2_record.flush();
                    };
                }
            }
        }
        // BT2_KERNEL_READS=<path> (docs/plans/launcher/RELEASE_PLAN.md): each kernel word the run read from the snapshot,
        // "offset value" in hex, written at the end.
        static struct KernelReads {
            std::map<std::uint32_t, std::uint32_t> words;std::string path;
            ~KernelReads() {if (path.empty()) return;std::ofstream out(path);for (const auto& [offset, value] : words) out << std::hex << offset << ' ' << value << '\n';}
        } kernel_reads;
        if (const char* path = std::getenv("BT2_KERNEL_READS")) {kernel_reads.path = path;runtime.kernel_word_reads = &kernel_reads.words;}
        startOnlineSession(runtime, player ? &viewer : nullptr, host_input.get(), player.get(), pacer.get()); // BT2_NET: connects; both ports then play the session's input (online_session.h).
        // BT2_TEXTURE_NAMES=<path>: name each texture drawn as PCSX2's texture replacement does and write
        // the names with how often each was named, and what the names' copy of GS memory did not follow,
        // when the run ends (docs/plans/graphics/HD_TEXTURES_PLAN.md, step 1).
        static struct TextureNameLog {
            GsTextureNames names;std::string path;
            ~TextureNameLog() {
                if (names.uploaded_pixels) std::cerr << "Texture names: " << names.uploads << " uploads (" << names.uploaded_pixels << " pixels), " << names.clut_loads << " CLUT loads; "
                    << names.repeated_uploads << " uploads and " << names.repeated_cluts << " CLUT loads repeated into unchanged memory" << std::endl;
                if (path.empty()) return;
                std::ofstream out(path);
                out << "# uploaded_pixels " << names.uploaded_pixels << " unsupported_uploads " << names.unsupported_uploads
                    << " local_copies " << names.local_copies << " unsupported_cluts " << names.unsupported_cluts
                    << " unsupported_textures " << names.unsupported_textures;
                for (const auto& [psm, count] : names.unsupported_formats) out << " psm_" << std::hex << psm << std::dec << ' ' << count;
                out << '\n';
                for (const auto& [name, count] : names.drawn) out << name << ' ' << count << '\n';
            }
        } texture_name_log;
        if (const char* path = std::getenv("BT2_TEXTURE_NAMES")) {
            texture_name_log.path = path;
            runtime.gs_sink.texture_names = &texture_name_log.names;
        }
#ifdef BT2_GPU_GS
        // A run-ahead follower (probe/run_ahead.h) draws nothing: no renderer, window or pictures.
        if (!following) {
        // paraLLEl-GS draws every picture; the GS command sink checks the packets and follows the registers.
        // BT2_GPU_GS, when set, must be "on" (the GPU renderer is the only one).
        static GpuGsMirror gpu_mirror;
        if (const char* gpu_mode = std::getenv("BT2_GPU_GS"); gpu_mode && std::string_view(gpu_mode) != "on")
            throw std::runtime_error("BT2_GPU_GS must be on: the GPU renderer is the only renderer");
        {
            // BT2_SUPER_SAMPLING=<1|2|4|8|16|64>: samples per pixel; 4 or more scan out at twice the resolution (16 and 64
            // more, by the window: the scanout below).
            // Changed while the game runs by the in-game menu (apply_picture_settings below).
            static unsigned super_sampling = std::getenv("BT2_SUPER_SAMPLING") ? static_cast<unsigned>(std::stoul(std::getenv("BT2_SUPER_SAMPLING"))) : 1u;
            gpu_mirror.attach(runtime.gs_sink, super_sampling);
            probe_gs_memory = [] {return gpu_mirror.readVram();}; // BT2_REPLAY_CALL's GS memory (call_replay.cpp).
            // The names follow the renderer on the GS thread (gs/gpu/gpu_gs_mirror.h), not the game's sink.
            if (runtime.gs_sink.texture_names) {gpu_mirror.nameTextures(*runtime.gs_sink.texture_names);runtime.gs_sink.texture_names = nullptr;}
            if (std::getenv("BT2_GPU_TIMESTAMPS")) gpu_mirror.enableTimestamps(); // GPU time by stage, printed at the end.
            // BT2_HD_TEXTURES=<pack folder>[:<budget in MB; default: half the card's free video memory>]: draw with a
            // PCSX2 texture pack's replacements (docs/plans/graphics/HD_TEXTURES_PLAN.md). BT2_HD_BUTTONS=xbox: the
            // pack's Xbox button art instead of its PlayStation art. BT2_TEXTURE_OVERRIDES=<folder>: the port's own
            // replacements for a setting (the beam struggle prompt, ee/struggle_buttons.h), over the pack's; without a
            // pack they are the only replacements.
            const char* overrides = std::getenv("BT2_TEXTURE_OVERRIDES");
            if (overrides && !std::getenv("BT2_HD_TEXTURES")) {
                texture_name_log.names.count_drawn = !texture_name_log.path.empty();
                gpu_mirror.enableHdTextures(overrides, 0, texture_name_log.names, true, overrides);
            }
            if (const char* hd = std::getenv("BT2_HD_TEXTURES")) {
                std::string folder = hd;std::uint64_t budget_mb = 0;
                if (const auto colon = folder.rfind(':'); colon != std::string::npos && colon > 1) {budget_mb = std::stoull(folder.substr(colon + 1));folder.resize(colon);}
                texture_name_log.names.count_drawn = !texture_name_log.path.empty(); // Only the naming log counts draws.
                const char* buttons = std::getenv("BT2_HD_BUTTONS");
                if (buttons && std::string_view(buttons) != "xbox" && std::string_view(buttons) != "playstation")
                    throw std::runtime_error("BT2_HD_BUTTONS must be xbox or playstation");
                gpu_mirror.enableHdTextures(folder, budget_mb << 20, texture_name_log.names, !buttons || std::string_view(buttons) == "playstation",
                                            overrides ? std::filesystem::path(overrides) : std::filesystem::path());
            }
            // BT2_SIXTY_FPS=1 (the setting "60 fps battles"): a picture between each two fight frames, drawn
            // from the game's commands by a second renderer (gs/gpu/in_between_frames.h); the game is unchanged.
            // BT2_SIXTY_FPS=replay (a check): the second renderer only replays the frames, and
            // BT2_SIXTY_FPS_SNAPSHOT="<flip>:<path>;..." writes its pictures, to compare with the main ones.
            // BT2_SIXTY_FPS_DISPLAY=<n>: the display registers of the flip n flips back scan it out (default 1).
            static std::unique_ptr<InBetweenFrames> in_between;
            // The worker's frame started at the field `in_between_vblank` (after flip `in_between_flip`).
            static bool in_between_started = false;static std::uint64_t in_between_vblank = 0;static unsigned in_between_flip = 0;
            // Delayed fights (BT2_SIXTY_FPS_DELAY=1; off by default since 2026-11-02, when in-between pictures became cheap
            // enough to be ready in the flip's own field: 26.5 against 49.2 ms flip to screen, the same pictures shown):
            // in a fight every picture is shown a field later, the flip's own at the next field and, at the flip's
            // deadline, the in-between picture of the job started at the flip before; so an in-between picture has a
            // field more to be drawn (16.7 ms later input in fights).
            static const bool delay_fights = std::getenv("BT2_SIXTY_FPS_DELAY") && std::string_view(std::getenv("BT2_SIXTY_FPS_DELAY")) == "1";
            static struct DelayedMain {bool pending = false;unsigned slot = 0, width = 0, height = 0, flip = 0;std::uint64_t vblank = 0;bool presented = false;} delayed_main;
            // A failure ends the in-between pictures, not the game.
            static const auto stop_in_between = [&runtime](const std::exception& e) {
                std::cerr << "60 fps battles stopped at flip " << runtime.gs_display_flips << ": " << e.what() << std::endl;
                runtime.take_vif1_transfer = nullptr;runtime.gs_sink.on_input = nullptr; // field_picture checks in_between.
                in_between_started = false;in_between.reset();early_lists::pendings.clear();
            };
            // The second renderer's queue (GpuGsBackend::initShared): beside the main one on the compute queue, or after it on
            // the graphics queue with several pictures a frame below 4x, where the window's copies waited behind the compute
            // queue's work (4x at 240, 2026-12-05). At 8x (32 or 64 samples) the GPU is the limit and the two renderers'
            // work side by side gave 112 pictures a second against 96 at the setting 120, the window's copies waiting 2.9 ms
            // against 8.2 (2026-12-15). At 4x too since 2026-12-16 (the setting 240, fullscreen: 159 a second against 137, the
            // gaps between pictures 6.7 ms at the 90th percentile against 8.4); at 1x the graphics queue still did better
            // (173 against 165).
            static const auto graphics_queue_for = [](unsigned pictures) {return pictures > 1 && gpu_mirror.superSampling() < 16;};
            // Switched on at the start (BT2_SIXTY_FPS) or from the in-game menu while the game runs (player_session.h): the
            // second renderer starts from the main one's state at the next fight frame.
            static std::function<void(std::string_view)> start_sixty_fps;
            start_sixty_fps = [&runtime, viewer_mode](std::string_view sixty) {
                if (std::getenv("BT2_VIF1_DUMP") || std::getenv("BT2_VIF1_REPLACE")) throw std::runtime_error("BT2_SIXTY_FPS excludes BT2_VIF1_DUMP and BT2_VIF1_REPLACE");
                // Several pictures a frame (120, 240) only where they go out from the in-between thread (on_picture).
                const bool by_game_thread = delay_fights || std::getenv("BT2_PICTURE_AT_DEADLINE") != nullptr || sixty != "1";
                const unsigned pictures = by_game_thread ? 1 : sixty_fps::pictures;
                // Checks and replays draw with the main pictures' samples (in_between_samples, below).
                const unsigned in_between_samples = sixty == "1" ? sixty_fps::samplesBetween(gpu_mirror.superSampling()) : gpu_mirror.superSampling();
                in_between = std::make_unique<InBetweenFrames>(gpu_mirror, runtime.vif1, in_between_samples,
                                                               std::getenv("BT2_HD_TEXTURES") != nullptr || std::getenv("BT2_TEXTURE_OVERRIDES") != nullptr,
                                                               sixty == "replay", graphics_queue_for(pictures));
                in_between->scan_replay = sixty == "check"; // "In-between" pictures drawn all the way to the newer frame.
                in_between->hold_pictures = delay_fights; // Shown from the held slots a field later (showHeld).
                if (const char* view = std::getenv("BT2_ONLINE_VIEW")) in_between->hideView(3 - unsigned(std::atoi(view))); // As the main renderer (below).
                runtime.take_vif1_transfer = [](std::vector<std::uint32_t>& words, const std::vector<std::pair<std::size_t, std::size_t>>& hud) { return in_between->takeVif1Transfer(words, hud); };
                runtime.gs_sink.on_input = [&runtime](std::span<const std::uint8_t> data) { in_between->gsInput(data, runtime.vif1_running); };
                sixty_fps::counting = true;
                sixty_fps::field_picture = [&runtime, viewer_mode] {
                    if (pacer && pacer->freeRun()) sixty_fps::direct = false; // Fast forward: only the flips' pictures, when due.
                    if (delayed_main.pending) {
                        // A delayed fight: the flip's own picture, held at the flip, a field after it.
                        // The field after the flip's (the call counted vblank + 1 is the flip's own field's end, where its
                        // deadline showed the in-between picture).
                        if (runtime.vblank_deliveries < delayed_main.vblank + 2) return;
                        delayed_main.pending = false;in_between_started = false;
                        if (runtime.vblank_deliveries > delayed_main.vblank + 2) return; // Its field has passed.
                        if (delayed_main.presented) return; // Scheduled at its flip (ahead of the deadline).
                        if (pacer) pacer->wait();
                        gpu_mirror.showHeld(nullptr, int(delayed_main.slot));
                        viewer.presentRenderer(delayed_main.width, delayed_main.height, delayed_main.flip);
                        gpu_mirror.showPictureOf(nullptr);
                        if (player) player->shown();
                        return;
                    }
                    if (!in_between || !in_between_started || in_between->predicting) return;
                    // The in-between picture goes out exactly a field after the flip's own: with a variable refresh display
                    // each picture then stays a field, with a fixed one the two stay a field apart. It is drawn from the next
                    // frame's commands, about 17 ms after the flip, while the game's thread works on the next field: so it is
                    // shown from its own thread as soon as it is drawn (sixty_fps::direct, on_picture), timed on the
                    // presenter's thread a field after the flip's picture was presented. Here, at the next field's end (its
                    // deadline), the game's thread only does the bookkeeping. Without that way (delayed fights, checks,
                    // pictures at the deadline) the picture is handed over here, at the moment the flips' pictures go out.
                    static const bool at_deadline = std::getenv("BT2_PICTURE_AT_DEADLINE") != nullptr;
                    if (runtime.vblank_deliveries != in_between_vblank + 2) {
                        if (runtime.vblank_deliveries > in_between_vblank + 2) in_between_started = false; // A flip came first.
                        return;
                    }
                    in_between_started = false;
                    if (!viewer_mode || !viewer.gpuPresented() || (pacer && pacer->freeRun()) || in_between->replay_only || in_between->scan_replay) return;
                    const bool direct = sixty_fps::direct && sixty_fps::main_flip == in_between_flip;
                    if (pacer) while (!in_between->ready() && in_between->busy() && std::chrono::steady_clock::now() < pacer->deadline()) yieldThread();
                    if (pacer && !direct) {if (at_deadline) pacer->wait(); else pacer->waitToShow();}
                    const bool ready = in_between->ready(), late = !ready && in_between->busy();
                    if (late) ++in_between->late;
                    sixty_fps::keeping_up = in_between->keepsUp(late);
                    if (!ready || !sixty_fps::keeping_up) return; // None, or they have not been keeping up: a steady 30.
                    if (direct) {
                        sixty_fps::notePartnerReady(in_between->readyAt());
                        if (player) for (unsigned n = sixty_fps::direct_shown.exchange(0); n; --n) player->shown();
                        return;
                    }
                    gpu_mirror.showPictureOf(&in_between->renderer());
                    const auto size = in_between->pictureSize();
                    viewer.presentRenderer(size.first, size.second, runtime.gs_display_flips);
                    gpu_mirror.showPictureOf(nullptr);
                    ++in_between->shown;
                    if (player) player->shown();
                };
                // On the in-between thread: a picture at t between its job's two frames to the presenter t of a frame after
                // its flip's own (a field with one), unless a later flip's picture went out first (never out of order) or they
                // do not keep up. With more than one a frame, a picture that would go out more than half a step late is left
                // out by the presenter.
                // It holds its own object: the global is null already while the object, turned off, finishes its thread.
                in_between->on_picture = [self = in_between.get()](std::uint64_t job, double t, double step) {
                    if (!sixty_fps::direct || !sixty_fps::keeping_up) return;
                    if (sixty_fps::shown_main_flip != sixty_fps::job_flip[job % sixty_fps::job_flip.size()]) return;
                    using Duration = std::chrono::steady_clock::duration;
                    const double frame = 2 * FramePacer::field_seconds;
                    const auto after = std::chrono::duration_cast<Duration>(std::chrono::duration<double>(frame * t));
                    const auto late = step < 0.5 ? std::chrono::duration_cast<Duration>(std::chrono::duration<double>(frame * step / 2)) : Duration::max();
                    if (gpu_mirror.presentPictureOf(self->renderer(), after, late, early_lists::job_tag[job % early_lists::job_tag.size()])) {++self->shown;++sixty_fps::direct_shown;}
                };
                // With 64 samples ("8x, smoother edges") a picture costs about 18 ms of GPU: one a frame (60) at most, as two
                // more never fit beside the main picture (2026-12-06). With 32 ("8x") as many as the setting asks: about 6 ms
                // each, 120 holds in a fight's lighter stretches and the governor below steps down in its heavier ones
                // (2026-12-15).
                // A frame drawn from its display list read a frame early (early_lists): each of its pictures handed over for its
                // time from the in-between thread, unless the frame did not match the list the game then sent.
                in_between->on_predicted_picture = [self = in_between.get()](std::uint64_t job, std::chrono::steady_clock::time_point at,
                                                                             std::chrono::steady_clock::duration late, bool own, std::uint64_t tag, int held) {
                    if ((job >= early_lists::refused_first.load() && job <= early_lists::refused_last.load())
                        || (!own && std::int64_t(job) <= early_lists::own_handed.load())) return false;
                    const bool handed = gpu_mirror.presentPictureAt(self->renderer(), at, late, own, tag, held);
                    if (handed) ++early_lists::shown_count;
                    return handed;
                };
                in_between->pictures = gpu_mirror.superSampling() >= 64 ? std::min(pictures, 1u) : pictures;
                // "Lowest input lag" with the main renderer's samples: the predicted frames' own pictures drawn there too (early_lists).
                in_between->own_pictures = early_lists::own_second && in_between->renderer().superSampling() == gpu_mirror.superSampling();
                in_between->hud_stretch = hud_stretch;
                sixty_fps::gpu_behind = 0;sixty_fps::gpu_counted = 0;sixty_fps::gpu_clean = 0;
                sixty_fps::missed.restart(gpu_mirror.picturesDroppedLate() + gpu_mirror.picturesReplaced());
                std::cerr << "60 fps battles: in-between pictures on, " << in_between->pictures << " a frame" << (in_between->replay_only ? " (replay check)" : "") << std::endl;
            };
            // Switched off from the in-game menu: as a failure ends them, without the failure.
            static const auto stop_sixty_fps = [&runtime] {
                if (!in_between) return;
                runtime.take_vif1_transfer = nullptr;runtime.gs_sink.on_input = nullptr;
                gpu_mirror.showPictureOf(nullptr); // The window no longer shows its pictures before they go.
                in_between_started = false;delayed_main = {};in_between.reset();early_lists::pendings.clear();
                gpu_mirror.dropKeptStates(); // No second renderer takes them now; the next start keeps states again.
                std::cerr << "60 fps battles: off at flip " << runtime.gs_display_flips << std::endl;
            };
            if (const char* rate = std::getenv("BT2_BATTLE_FPS")) {
                const char* limit = std::getenv("BT2_PICTURE_LIMIT");
                sixty_fps::pictures = std::max(1u, sixty_fps::picturesFor(static_cast<unsigned>(std::stoul(rate)), limit ? static_cast<unsigned>(std::stoul(limit)) : 0u));
            }
            if (const char* sixty = std::getenv("BT2_SIXTY_FPS")) start_sixty_fps(sixty);
            // The window shows the renderer's picture on the GPU, without reading it back (host/window_presenter.h);
            // BT2_VIEWER_GDI=1 reads each picture back and draws it with GDI as before.
            if (viewer_mode && !std::getenv("BT2_VIEWER_GDI")) {
                viewer.setPresenter(&gpu_mirror.windowPresenter());
                if (player) player->picture_source = [] { return gpu_mirror.readback(); };
                // The in-game menu over the running game (host/live_overlay.h); not in an online battle, where both games stop.
                if (player && !std::getenv("BT2_NET")) player->show_over_game = [](DisplayFrame panel) { gpu_mirror.windowPresenter().setPanel(std::move(panel)); };
            }
            // The picture settings the in-game menu changes while the game runs (host/player_session.h): the resolution
            // (samples per pixel), the aspect ratio's patch put into the game's memory (or taken off) and the window's shape,
            // the frame rate limit, VSync and variable refresh, and the 60 fps battles' second renderer. Not in an online
            // battle, where both games must stay the same.
            static std::function<void(const Settings&)> apply_picture_settings;
            apply_picture_settings = [&runtime](const Settings& s) {
                if (s.super_sampling != super_sampling) {
                    try {
                        stop_sixty_fps(); // Its renderer is made again below, at the new resolution.
                        gpu_mirror.setSuperSampling(s.super_sampling);super_sampling = s.super_sampling; // Fewer drawn when the card draws fewer (in the log).
                    } catch (const std::exception& e) {std::cerr << "Resolution: " << e.what() << std::endl;}
                }
                const AspectChoice& aspect = aspect_choices[s.aspect];
                // "Screen": the shape of the display the window is on.
                const auto [aspect_width, aspect_height] = aspect.width ? std::pair{aspect.width, aspect.height} : viewer.screenSize();
                try {
                    if (applied_aspect) revertGamePatch(runtime.memory(), *applied_aspect);
                    applied_aspect = aspectPatch(aspect_width, aspect_height);
                    if (applied_aspect) applyGamePatch(runtime.memory(), *applied_aspect);
                    viewer.setAspect(s.aspect ? aspect_width : 0, s.aspect ? aspect_height : 0);
                    hud_stretch = hudStretch(applied_aspect, s.hud_in_proportion);
                    menus_shape = s.menus;
                    if (in_between) in_between->hud_stretch = hud_stretch;
                } catch (const std::exception& e) {std::cerr << "Aspect ratio: " << e.what() << std::endl;}
                viewer.setPictureLimit(s.frame_limit);
                viewer.setVsync(s.vsync, s.variable_refresh);
                viewer.setUpscaler(s.upscaling);
                // The effects, read by every renderer at each render pass: from the next picture.
                static_assert(std::size(outline_choices) == std::size(outline_names) && std::string_view(outline_choices[0]) == outline_names[0]
                              && std::string_view(outline_choices[4]) == outline_names[4], "the outline choices in the order of effect_settings.h");
                effectSettings().outline = Outline(s.outline);
                effectSettings().dof_strength = dofStrengthOf(long(distance_blur_percent[s.distance_blur]));
                effectSettings().glare = s.glare;
                effectSettings().depth_tint = s.depth_tint;
                try {
                    unsigned fitting = s.battle_fps > 30 ? sixty_fps::picturesFor(s.battle_fps, s.frame_limit) : 0;
                    // Unless VSync is off, the window shows no more pictures a second than the display refreshes: the rest
                    // would be drawn for nothing (a 175 Hz display shows 4 a frame, 150 a second, of the 240 setting's 7).
                    if (fitting > 1 && s.vsync != 2 && std::getenv("BT2_VIEWER"))
                        if (const unsigned hz = viewer.screenRefresh(); hz >= 60) fitting = std::min(fitting, hz / 30 - 1);
                    const bool smooth = fitting > 0;
                    if (smooth) sixty_fps::pictures = fitting;
                    // Lighter in-between pictures switched: the second renderer is made again with its samples.
                    sixty_fps::fewer_samples = s.lighter_in_between ? 16u : 0u;
                    if (in_between && !in_between->replay_only && !in_between->scan_replay
                        && in_between->renderer().superSampling() != sixty_fps::samplesBetween(gpu_mirror.superSampling())) stop_sixty_fps();
                    // Between 60 and 120 or 240 the second renderer changes queue: it is made again.
                    if (smooth && in_between && in_between->graphics_queue != graphics_queue_for(sixty_fps::pictures) && !in_between->replay_only
                        && !in_between->scan_replay && !delay_fights && !std::getenv("BT2_PICTURE_AT_DEADLINE")) stop_sixty_fps();
                    if (smooth && !in_between) start_sixty_fps("1");
                    else if (!smooth && in_between) stop_sixty_fps();
                    else if (in_between && !in_between->replay_only && !in_between->scan_replay && !delay_fights && !std::getenv("BT2_PICTURE_AT_DEADLINE"))
                        in_between->pictures = gpu_mirror.superSampling() >= 64 ? std::min(sixty_fps::pictures, 1u) : sixty_fps::pictures; // From the next frame (64 samples: from one, as at the start).
                    // "Lowest input lag": the predicted frames' own pictures from the second renderer, from the next frame.
                    early_lists::own_second = s.lowest_input_lag || run_ahead::running(); // Run-ahead draws them there too.
                    if (in_between) in_between->own_pictures = early_lists::own_second && in_between->renderer().superSampling() == gpu_mirror.superSampling();
                    sixty_fps::gpu_behind = 0;sixty_fps::gpu_counted = 0;sixty_fps::gpu_clean = 0;sixty_fps::gpu_rest = 256;sixty_fps::restart_at = 0;
                    sixty_fps::missed.restart(gpu_mirror.picturesDroppedLate() + gpu_mirror.picturesReplaced());
                    if (in_between) {sixty_fps::missed.due = in_between->due;sixty_fps::missed.shown = in_between->shown;} // Counted from here on.
                } catch (const std::exception& e) {std::cerr << "Battle frame rate: " << e.what() << std::endl;}
                std::cerr << "Picture settings at flip " << runtime.gs_display_flips << ": " << gpu_mirror.superSampling() << " samples per pixel, aspect "
                          << aspect.name << " (" << aspect_width << ":" << aspect_height << "), frame rate limit " << s.frame_limit << ", VSync " << vsync_modes[s.vsync]
                          << (s.variable_refresh ? " with variable refresh" : "") << ", upscaling " << upscalers[s.upscaling] << ", battles at " << (in_between ? 30u * (in_between->pictures + 1) : 30u) << " fps"
                          << ", outline " << outline_choices[s.outline] << ", distance blur " << distance_blurs[s.distance_blur] << ", glare " << (s.glare ? "on" : "off")
                          << ", depth tint " << (s.depth_tint ? "on" : "off")
                          << (in_between ? ", in-between pictures at " + std::to_string(in_between->renderer().superSampling()) + " samples" : std::string())
                          << (early_lists::own_second ? ", lowest input lag" : "") << std::endl;
            };
            if (player && !std::getenv("BT2_NET")) player->on_picture_settings = apply_picture_settings;
            // BT2_SETTINGS_CHANGE=<flip>:<key = value>[;<key = value>...][|<flip>:...] (tests): after those flips (at the
            // next field's input) the picture settings change as the in-game menu changes them, each change over the one before (from the player's settings,
            // or the defaults in a tool run).
            static std::map<unsigned, std::string> settings_changes;
            static std::string settings_change_due; // A change whose flip came, made at the next field's input.
            if (const char* changes = std::getenv("BT2_SETTINGS_CHANGE")) {
                const std::string all(changes);
                for (std::size_t from = 0; from < all.size();) {
                    const auto to = std::min(all.find('|', from), all.size());
                    const std::string text = all.substr(from, to - from);const auto colon = text.find(':');
                    if (colon == std::string::npos) throw std::runtime_error("BT2_SETTINGS_CHANGE is <flip>:<key = value>[;...][|<flip>:...]");
                    std::string lines;
                    for (std::size_t at = colon + 1; at <= text.size();) {const auto end = std::min(text.find(';', at), text.size());lines += text.substr(at, end - at) + "\n";at = end + 1;}
                    settings_changes[static_cast<unsigned>(std::stoul(text.substr(0, colon)))] = lines;
                    from = to + 1;
                }
                // Made at the next field's input, as the in-game menu makes its changes (a follower takes the patch there).
                runtime.on_field_input = [] {
                    if (settings_change_due.empty()) return;
                    static std::string changed = (player ? player->settings : Settings{}).text();
                    changed += settings_change_due;settings_change_due.clear();apply_picture_settings(Settings::parse(changed));
                };
            }
            // BT2_LOW_INPUT_LAG=1 (the setting "Low input lag"; host/early_picture.h): at the end of a field that flipped,
            // the next picture (drawn by then) goes out, at the moment such pictures are usually ready, before the field's
            // deadline is waited for. Not with BT2_PICTURE_AT_DEADLINE or in an online session.
            if (viewer_mode && pacer && std::getenv("BT2_LOW_INPUT_LAG") && std::string_view(std::getenv("BT2_LOW_INPUT_LAG")) == "1"
                && !std::getenv("BT2_PICTURE_AT_DEADLINE") && !std::getenv("BT2_NET")) {
                low_lag::field_picture = [&runtime] {
                    const auto registers = low_lag::early.fieldEnded(runtime.gs_sink.transfers);
                    if (!registers) return;
                    if (pacer->freeRun() || !viewer.gpuPresented()) {low_lag::early.cancel();return;}
                    const unsigned next = runtime.gs_display_flips + 1;
                    // The frame's work so far goes to the GPU first, as the flip's frame change does before its scanout: a
                    // scanout over work not yet submitted spoiled later pictures where the light depth of field rewrites the
                    // frame's alpha (a green outline around a fighter in Frieza's Death Ball; the user, 2026-11-11).
                    gpu_mirror.submit();
                    const auto [width, height] = gpu_mirror.vsync(*registers, runtime.gs_crt_request[1], next);
                    if (!width) {low_lag::early.cancel();return;}
                    pacer->waitToShow();
                    low_lag::shown_at = std::chrono::steady_clock::now();
                    if (player) player->shown();
                    viewer.presentRenderer(width, height, next);
                };
                static struct LowLagSummary {
                    ~LowLagSummary() {std::cerr << std::dec << "Low input lag: " << low_lag::early.shown_early << " pictures shown at the end of the field before their flip, "
                                                << low_lag::early.shown_at_flip << " at their flip." << std::endl;}
                } low_lag_summary;
                std::cerr << "Low input lag: on" << std::endl;
                early_lists::enabled = !(std::getenv("BT2_EARLY_LISTS") && std::string_view(std::getenv("BT2_EARLY_LISTS")) == "0");
                early_lists::own_second = (std::getenv("BT2_LOWEST_INPUT_LAG") && std::string_view(std::getenv("BT2_LOWEST_INPUT_LAG")) == "1")
                                          || (std::getenv("BT2_RUN_AHEAD") && std::string_view(std::getenv("BT2_RUN_AHEAD")) == "1");
            }
            early_lists::governor_restart = [] {
                sixty_fps::missed.restart(gpu_mirror.picturesDroppedLate() + gpu_mirror.picturesReplaced());
                if (in_between) {sixty_fps::missed.due = in_between->due;sixty_fps::missed.shown = in_between->shown;}
                sixty_fps::gpu_behind = 0;sixty_fps::gpu_counted = 0;
            };
            // Each list sent: the tags of the pictures that show it, and with BT2_LATENCY_LOG=<path> its field and time in
            // <path>.lists (work out the time from a list sent to the pictures showing it with BT2_PRESENT_TIMES' tags).
            early_lists::sent = [&runtime](std::uint64_t field) {
                early_lists::sent_field = field;
                if (in_between && !in_between->predicting) early_lists::job_tag[(in_between->lastJob() + 1) % early_lists::job_tag.size()] = field;
                static std::ofstream latency_log = [] {const char* p = std::getenv("BT2_LATENCY_LOG");return p ? std::ofstream(std::string(p) + ".lists") : std::ofstream();}();
                if (latency_log.is_open())
                    latency_log << field << ' ' << std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() << '\n';
            };
            if (viewer_mode && !early_lists::enabled) runtime.on_vif1_list = [&runtime](const DmaChain&, const Vif1List&) {early_lists::sent(runtime.vblank_deliveries);};
            // Display lists read a frame early (early_lists). The field hook runs after the field's counter has advanced: the
            // field that ended is the one before.
            if (early_lists::enabled) {
                static const bool at_deadline = std::getenv("BT2_PICTURE_AT_DEADLINE") != nullptr;
                static const bool delayed = std::getenv("BT2_SIXTY_FPS_DELAY") && std::string_view(std::getenv("BT2_SIXTY_FPS_DELAY")) == "1";
                // A predicted frame that did not match, or no list where one was due: the frame as the game sent it is replayed
                // at the next flip (InBetweenFrames::start), and the main renderer's pictures are shown again.
                static const auto stop_predicting = [&runtime](const char* why) {
                    if (!early_lists::pendings.empty()) {
                        early_lists::refused_last = early_lists::pendings.back().job;early_lists::refused_first = early_lists::pendings.front().job;
                        early_lists::sent_matching = false;
                    }
                    early_lists::pendings.clear();early_lists::own_pending = false;
                    if (in_between && in_between->predicting) {
                        in_between->predicting = false;++early_lists::unmatched;early_lists::governor_restart();
                        std::cerr << "Display lists read early: stopped at flip " << runtime.gs_display_flips << ": " << why << std::endl;
                    }
                };
                runtime.on_vif1_list = [&runtime](const DmaChain& chain, const Vif1List& list) {
                    const auto field = runtime.vblank_deliveries;
                    early_lists::sent(field);
                    early_lists::rule.sent({chain.segments.front().tag, chain.segments.back().tag}, field);
                    if (early_lists::pendings.empty()) return;
                    const auto& pending = early_lists::pendings.front();
                    if (!in_between || field != pending.field) {stop_predicting("the list sent was not the one read");return;}
                    const bool matches = in_between->matchesPrediction(list.words, list.hud, field) && (pending.ahead || early_lists::sameStart(runtime.vif1, *pending.start));
                    // A frame run ahead stays as it was shown when the game's differs: its input changed meanwhile, as run-ahead
                    // allows (the next frame run ahead has the new input).
                    if (!matches && !pending.ahead) {stop_predicting("the list sent was not the one read");return;}
                    const std::uint64_t job = pending.job;
                    if (pending.ahead) ++(matches ? early_lists::ahead_matched : early_lists::ahead_unmatched);
                    else ++early_lists::matched;
                    early_lists::pendings.pop_front();
                    // Its own picture: from the in-between thread ("Lowest input lag"), or the main renderer's at the end of
                    // this field (field_end).
                    if (in_between->own_pictures) {early_lists::sent_matching = true;early_lists::sent_job = job;}
                    else {early_lists::own_pending = true;early_lists::own_job = job;early_lists::own_field = field;}
                };
                // BT2_EARLY_LIST_SNAPSHOT="<flip>:<path>;...": a matched frame's own picture as handed over, by the flip that
                // shows it (to compare with BT2_GPU_GS_SNAPSHOT's of that flip).
                if (const char* list = std::getenv("BT2_EARLY_LIST_SNAPSHOT")) {
                    const std::string text = list;
                    for (std::size_t at = 0; at < text.size();) {
                        const auto end = std::min(text.find(';', at), text.size());const auto entry = text.substr(at, end - at);
                        const auto colon = entry.find(':');
                        if (colon != std::string::npos) early_lists::shots[static_cast<unsigned>(std::stoul(entry))] = entry.substr(colon + 1);
                        at = end + 1;
                    }
                }
                early_lists::field_end = [&runtime] {
                    const std::uint64_t ended = runtime.vblank_deliveries - 1;
                    // When the last own picture handed over was ready: later frames' pictures are placed so that it is ready by
                    // its time.
                    if (in_between && early_lists::learning_job != ~0ull) {
                        if (const auto done = gpu_mirror.windowPresenter().scheduledMainDone(early_lists::learning_tag)) {
                            in_between->predictedOwnReady(early_lists::learning_job, *done);early_lists::learning_job = ~0ull;
                        }
                    }
                    // A matched frame's own picture: the main renderer has drawn the list, and nothing reaches the GS until the
                    // flip that shows it (host/early_picture.h). The game writes the next display registers right after its flip,
                    // so the list's buffer shows with the ones the flip before it had (as the in-between pictures' scanout:
                    // InBetweenFrames::start's `privileged`), and the picture equals that flip's (checked with
                    // BT2_EARLY_LIST_SNAPSHOT). Handed over for its time.
                    if (early_lists::own_pending && ended == early_lists::own_field && in_between) {
                        early_lists::own_pending = false;
                        const unsigned shown_flip = runtime.gs_display_flips + 2;
                        gpu_mirror.submit();
                        const auto [width, height] = gpu_mirror.vsync(early_lists::displays[2], runtime.gs_crt_request[1], shown_flip);
                        if (width) {
                            if (const auto shot = early_lists::shots.find(shown_flip); shot != early_lists::shots.end()) writePpm(shot->second, gpu_mirror.readback());
                            early_lists::own_handed = std::int64_t(early_lists::own_job);
                            if (gpu_mirror.presentPictureAt(gpu_mirror, in_between->predictedOwnAt(early_lists::own_job), std::chrono::steady_clock::duration::max(), true, ended)) {
                                early_lists::sent_matching = true;early_lists::learning_job = early_lists::own_job;early_lists::learning_tag = ended;
                                ++early_lists::shown_count;
                            }
                        }
                    }
                    std::uint32_t pointer;std::memcpy(&pointer, runtime.memory().data() + DisplayListPrediction::write_pointer, 4);
                    const auto next = early_lists::rule.fieldEnded(ended, pointer);
                    if (!early_lists::pendings.empty() && ended >= early_lists::pendings.front().field) stop_predicting("no list in the field that was to send it");
                    if (next && pacer) {early_lists::list_field = ended;early_lists::list_anchor = pacer->deadline();}
                    const auto& d = early_lists::displays;
                    // While the display alternates between two sets of registers (host/early_picture.h), the next frame shows
                    // with the ones the game wrote after its last flip, in use now.
                    const bool alternating = d[2] != d[1] && d[2] == d[0];
                    const bool allowed = in_between && !in_between->replay_only && !in_between->scan_replay && !delayed && !at_deadline
                                         && early_lists::frame_fight && pacer && !pacer->freeRun() && viewer.gpuPresented() && alternating;
                    if (!allowed) {
                        if (in_between && in_between->predicting && early_lists::pendings.empty()) stop_predicting("the next list could not be read early");
                        return;
                    }
                    // Run-ahead (probe/run_ahead.h, with "Lowest input lag": the frames' own pictures are drawn here): the list
                    // after the next, as a child of the follower read it, waited for at the end of the field that sent the last
                    // list and at the next field's end, each until shortly before that field's deadline (the game's thread waits
                    // for it then anyway). It needs the frame before it predicted too.
                    const bool running_ahead = run_ahead::running() && in_between->own_pictures;
                    in_between->running_ahead = running_ahead;
                    const auto predict_ahead = [&runtime, running_ahead] {
                        if (!running_ahead || !early_lists::list_field) return;
                        const std::uint64_t ended = runtime.vblank_deliveries - 1, target = early_lists::list_field + 4;
                        if (ended > early_lists::list_field + 1 || early_lists::pendingFor(target) || !early_lists::pendingFor(target - 2)) return;
                        const auto field = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(FramePacer::field_seconds));
                        const auto until = early_lists::list_anchor + field * int(ended - early_lists::list_field) - std::chrono::milliseconds(1);
                        const auto child = run_ahead::listFor(target, until);
                        if (!child) {if (ended > early_lists::list_field) ++early_lists::ahead_missing;return;}
                        ++(ended == early_lists::list_field ? early_lists::ahead_at_list : early_lists::ahead_after);
                        InBetweenFrames::Predicted ahead;
                        ahead.words = child->words;ahead.hud = child->hud;ahead.tag = target;ahead.further = true;
                        // The display alternates between two sets of registers: this frame shows with those the last flip had.
                        ahead.privileged = early_lists::displays[2];ahead.crt_mode = runtime.gs_crt_request[1];
                        ahead.shown_flip = runtime.gs_display_flips + 3;ahead.anchor = early_lists::list_anchor;
                        try {
                            if (!in_between->predict(std::move(ahead))) return;
                        } catch (const std::exception& e) {std::cerr << "Run-ahead: " << e.what() << std::endl;return;}
                        early_lists::pendings.push_back({target, in_between->lastJob(), nullptr, true});
                    };
                    // The game's own early read (step 7), unless a frame run ahead already has that list.
                    if (!next || early_lists::pendingFor(ended + 2)) {
                        predict_ahead();
                        if (!next && in_between->predicting && early_lists::pendings.empty()) stop_predicting("the next list could not be read early");
                        return;
                    }
                    InBetweenFrames::Predicted predicted;
                    try {
                        const auto chain = walkDmaSourceChain(std::span<const std::uint8_t>(runtime.memory().data(), EeRuntime::ram_size), next->start, "VIF1 (read early)", next->last_tag);
                        static Vif1List list;
                        readVif1List(chain, runtime.memory().data(), list);
                        predicted.words = list.words;predicted.hud = list.hud;
                    } catch (const std::exception& e) {
                        if (in_between->predicting) stop_predicting(e.what());
                        return;
                    }
                    predicted.tag = ended + 2;predicted.privileged = runtime.gs_privileged;predicted.crt_mode = runtime.gs_crt_request[1];
                    predicted.shown_flip = runtime.gs_display_flips + 2;predicted.anchor = pacer->deadline();
                    // While running ahead this frame keeps the times a frame run ahead would have had (a frame sooner): only its
                    // own picture is drawn, which goes out as soon as it is, and the frames run ahead after it keep their place
                    // (none is shown before the one before it).
                    if (running_ahead) {
                        ++early_lists::own_while_ahead;predicted.own_only = true;
                        predicted.anchor -= std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(2 * FramePacer::field_seconds));
                    }
                    auto start_state = std::make_unique<Vif1>(runtime.vif1);
                    const bool starting = !in_between->predicting;
                    try {
                        if (!in_between->predict(std::move(predicted))) return;
                    } catch (const std::exception& e) {std::cerr << "Display lists read early: " << e.what() << std::endl;return;}
                    // Pictures left out where the two ways of showing them meet are not the graphics card's lack of room: the
                    // battle frame rate's governor counts from here.
                    if (starting) early_lists::governor_restart();
                    early_lists::pendings.push_back({ended + 2, in_between->lastJob(), std::move(start_state), false});
                    predict_ahead();
                };
                static struct Summary {
                    ~Summary() {
                        if (early_lists::matched + early_lists::unmatched + early_lists::ahead_matched + early_lists::ahead_unmatched)
                            std::cerr << std::dec << "Display lists read early: " << early_lists::matched << " fight frames drawn a frame early and matched, "
                                      << early_lists::unmatched << " that did not match; " << early_lists::ahead_matched << " drawn two frames early from a run-ahead child and matched, "
                                      << early_lists::ahead_unmatched << " that did not (the input changed); " << early_lists::flips_shown << " flips left to them" << std::endl;
                        if (early_lists::ahead_at_list + early_lists::ahead_after + early_lists::ahead_missing)
                            std::cerr << "Run-ahead's frames: " << early_lists::ahead_at_list << " taken at the end of the field that sent the last list, " << early_lists::ahead_after
                                      << " at the next field's end, " << early_lists::ahead_missing << " not there by then; " << early_lists::own_while_ahead << " frames read by the game itself meanwhile" << std::endl;
                    }
                } summary;
            }
            // GPU-only: VRAM lives in the renderer, which also answers local->host transfers.
            runtime.gs_download_source = [](std::span<std::uint8_t> out) { gpu_mirror.readFifo(out); };
            // With the viewer, the window shows the GPU scanout instead of the CPU framebuffer.
            // BT2_GPU_GS_SNAPSHOT=<flip>:<path> writes that flip's GPU scanout as a binary PPM.
            // Several flips: <flip>:<path> entries separated by ';'.
            static std::map<unsigned, std::string> snapshots;
            if (const char* snapshot = std::getenv("BT2_GPU_GS_SNAPSHOT")) {
                std::string list = snapshot;
                for (std::size_t at = 0; at < list.size();) {
                    const auto end = std::min(list.find(';', at), list.size());
                    const auto entry = list.substr(at, end - at);
                    const auto colon = entry.find(':');
                    if (colon != std::string::npos) {
                        const auto path = entry.substr(colon + 1);
                        // The file is a PPM whatever its name: another extension makes a file that viewers refuse.
                        if (path.size() < 4 || path.compare(path.size() - 4, 4, ".ppm") != 0)
                            throw std::runtime_error("BT2_GPU_GS_SNAPSHOT: the pictures are PPM files; name them .ppm: " + path);
                        snapshots[static_cast<unsigned>(std::stoul(entry))] = path;
                    }
                    at = end + 1;
                }
            }
            runtime.on_display_flip = [&runtime, viewer_mode] {
                const auto flip = runtime.gs_display_flips;
                // Display lists read early (early_lists): a fight frame's flip comes first in its field and the list follows, and
                // the main renderer shows a list at the flip after next (the in-between pictures' check: the frame started at a
                // flip equals the main picture of the next). So this flip shows the list sent before the last flip, which may
                // have gone out from its prediction already; and the display registers, for the predictions' alternation.
                const bool left_to_prediction = early_lists::shown_matching;
                const std::uint64_t main_tag = early_lists::shown_tag, main_job = early_lists::shown_job;
                early_lists::shown_matching = early_lists::sent_matching;early_lists::shown_tag = early_lists::sent_field;early_lists::shown_job = early_lists::sent_job;
                early_lists::sent_matching = false;early_lists::sent_job = ~0ull;
                early_lists::displays = {early_lists::displays[1], early_lists::displays[2], runtime.gs_privileged};
                if (player) for (unsigned n = early_lists::shown_count.exchange(0); n; --n) player->shown();
                // Menus: after three frames in a row without VU1's 3D scene a frame is a menu's. In proportion, its elements
                // are laid out across the picture from the next frame on (menu_layout, in the sink); three such frames in a
                // row with no element to move (a film, a loading picture) take the game's shape. At 4:3 a menu's pictures
                // take the game's shape. The first frame with a 3D scene takes the wide shape back.
                {
                    static unsigned without_scene = 0, without_elements = 0;
                    static unsigned last_flip_field = 0;
                    sixty_fps::scene_frame = runtime.gs_sink.scene_draws && runtime.vblank_deliveries - last_flip_field == 2;
                    last_flip_field = runtime.vblank_deliveries;
                    without_scene = runtime.gs_sink.scene_draws ? 0 : without_scene + 1;runtime.gs_sink.scene_draws = 0;
                    const bool menu = applied_aspect && without_scene >= 3;
                    if (menu_layout.stretch > 1.001f) without_elements = menu_layout.moved ? 0 : without_elements + 1;
                    else without_elements = 0;
                    const std::uint32_t shown[2]{std::uint32_t(runtime.gs_privileged[7] & 0x1FF), std::uint32_t(runtime.gs_privileged[9] & 0x1FF)}; // DISPFB1, DISPFB2.
                    menu_layout.newFrame(shown);
                    menu_layout.stretch = menu && menus_shape == 0
                        ? float(double(applied_aspect->aspect_width) * 3 / (double(applied_aspect->aspect_height) * 4)) : 1.0f;
                    runtime.gs_sink.menu_layout = &menu_layout;
                    const bool game_shape = menu && (menus_shape == 1 || menus_shape == 2 || (menus_shape == 0 && without_elements >= 3));
                    viewer.setSideFill(menus_shape == 2); // gs/gpu/present_sides.h
                    static bool shown_game_shape = false;
                    if (game_shape != shown_game_shape) {
                        viewer.setGameShape(game_shape);shown_game_shape = game_shape;
                        std::cerr << "Picture shape at flip " << flip << ": " << (game_shape ? "the game's (no 3D scene)" : "wide") << std::endl;
                    }
                }
                if (const auto change = settings_changes.find(flip); change != settings_changes.end()) settings_change_due = change->second;
                // Low input lag: whether the picture after this flip may go out at the end of its field (not in fast
                // forward, not in a fight with 60 fps, whose in-between picture needs that time), and whether this
                // flip's own picture already went out so (host/early_picture.h).
                const bool low_lag_allowed = low_lag::field_picture && pacer && !pacer->freeRun() && !(in_between && sixty_fps::paced());
                const bool early_shown = low_lag::field_picture && low_lag::early.flipped(runtime.gs_privileged, runtime.gs_sink.transfers, low_lag_allowed);
                // BT2_SAMPLE_PROFILE=<path>: sample where this thread executes, from flip
                // BT2_SAMPLE_FROM (default 1) to the end of the run or to flip BT2_SAMPLE_TO (host/sample_profiler.h).
                static std::unique_ptr<SampleProfiler> profiler;
                static const char* profile_path = std::getenv("BT2_SAMPLE_PROFILE");
                static const unsigned profile_from = std::getenv("BT2_SAMPLE_FROM") ? static_cast<unsigned>(std::stoul(std::getenv("BT2_SAMPLE_FROM"))) : 1;
                static const unsigned profile_to = std::getenv("BT2_SAMPLE_TO") ? static_cast<unsigned>(std::stoul(std::getenv("BT2_SAMPLE_TO"))) : UINT32_MAX;
                static bool profiled = false;
                if (profile_path && !profiler && !profiled && flip >= profile_from) {profiler = std::make_unique<SampleProfiler>(profile_path);profiled = true;}
                if (profiler && flip >= profile_to) profiler.reset(); // Written when it ends.
                // The worker's last frame ends before the main renderer's flip (they share the device and the HD pack).
                bool in_between_ready = false;
                // Checks and snapshots wait for the frame; play only keeps the in-between thread within a frame of the game.
                static const bool exact_in_between = in_between && (in_between->replay_only || in_between->scan_replay || std::getenv("BT2_SIXTY_FPS_SNAPSHOT"));
                // The graphics card's pace in a fight with in-between pictures: at a flip whose last frame the GPU has not
                // finished yet (GpuGsMirror::gpuPassedPoint) pictures are queuing up on it, and the game itself soon waits
                // for them (a fight at 8x and 240 ran at half speed and filled the video memory, 2026-12-05). A flip also
                // counts as behind when over 90% of the video memory budget is used (at 8x it filled and the GPU slowed down,
                // 2026-12-06). 8 such flips in the last 32 lower the most in-between pictures a frame a step (to 4, then one
                // less each time: 150, 120, 90, 60 a second), and below one turn them off (30, the second renderer and its
                // memory freed) for 256 flips, then 512, then 1,024, said in the log; they then start again at 60. After a
                // third such try they stay off until a picture setting changes. 256 fight flips in a row with
                // the GPU on time and under 80% of the memory raise it a step again, up to the setting's (before 2026-12-06
                // a heavy moment lowered it, or turned the pictures off, for the rest of the session). A picture setting
                // changed starts again from the setting.
                if (!in_between && sixty_fps::restart_at && flip >= sixty_fps::restart_at) {
                    sixty_fps::restart_at = 0;
                    start_sixty_fps("1");
                    if (in_between) {in_between->pictures = 1;std::cerr << "Battle frame rate back to 60 fps at flip " << flip << std::endl;}
                }
                // BT2_MEMORY_REPORT=<flips> (diagnostics): every that many flips, where the video memory goes (GpuGsBackend::memoryReport).
                static const unsigned memory_report = std::getenv("BT2_MEMORY_REPORT") ? static_cast<unsigned>(std::stoul(std::getenv("BT2_MEMORY_REPORT"))) : 0u;
                if (memory_report && flip % memory_report == 0) {
                    std::cerr << "Memory at flip " << flip << ": " << gpu_mirror.memoryReport();
                    if (in_between) std::cerr << "; in-between renderer: " << in_between->renderer().memoryReport();
                    std::cerr << std::endl;
                }
                if (in_between && !exact_in_between && sixty_fps::paced() && !(pacer && pacer->freeRun())) {
                    const double memory = gpu_mirror.videoMemoryUse();
                    const bool late = !gpu_mirror.gpuPassedPoint();
                    // At one picture a frame, a late GPU skips the next frame's picture (it is only followed, not drawn: 8x
                    // then runs between 60 and 30 frame by frame, 2026-12-15); the flip counts as behind only when the
                    // frame before had no picture either, the main pictures alone being late.
                    if (in_between->pictures == 1 && late && memory <= 0.9) in_between->skipNextPicture();
                    const bool behind = (late && (in_between->pictures > 1 || in_between->skippedLast())) || memory > 0.9;
                    sixty_fps::gpu_behind = (sixty_fps::gpu_behind << 1) | (behind ? 1u : 0u);
                    // Several a frame: 8 pictures in the last 32 flips that did not reach the screen (a quarter of one a
                    // frame) lower the rate a step as well, the step below holding as many evenly; two or fewer allow a
                    // step up.
                    auto& missed = sixty_fps::missed;
                    {
                        const unsigned due = in_between->due, shown = in_between->shown;
                        const unsigned window = gpu_mirror.picturesDroppedLate() + gpu_mirror.picturesReplaced();
                        missed.add(int(due - missed.due) - int(shown - missed.shown) + int(window - missed.window));
                        missed.due = due;missed.shown = shown;missed.window = window;
                    }
                    const bool pictures_missed = in_between->pictures > 1 && missed.sum >= 8;
                    sixty_fps::gpu_clean = behind || missed.sum > 2 ? 0 : sixty_fps::gpu_clean + 1;
                    if (sixty_fps::gpu_clean >= 2048) sixty_fps::gpu_rest = 256; // A long good stretch: the next rest short again.
                    const bool gpu_late = std::popcount(sixty_fps::gpu_behind) >= 8;
                    if (++sixty_fps::gpu_counted >= 32 && (gpu_late || pictures_missed)) {
                        sixty_fps::gpu_behind = 0;sixty_fps::gpu_counted = 0;sixty_fps::gpu_clean = 0;
                        const int missing = missed.sum;
                        missed.restart(missed.window);missed.due = in_between->due;missed.shown = in_between->shown;
                        // Above 4 a frame, missing pictures lower it by as many a frame as were missing, to 4 at most: at 240
                        // with room for six, to 210 (before 2026-12-16 always to 150). A GPU late with the main frames, or
                        // memory nearly full, lowers it to 4 as before. At 4 or fewer each lowering is a step: a GPU with more
                        // queued than it holds shows fewer than it has room for once caught up (8x went from 210 to 90
                        // where 120 held).
                        const unsigned from = in_between->pictures;
                        const unsigned short_by = std::max(1u, unsigned(std::max(missing, 0) + 16) / 32);
                        const unsigned to = from <= 4 ? from - 1 : gpu_late || memory > 0.9 ? 4 : std::max(4u, from - std::min(from, short_by));
                        const char* why = memory > 0.9 ? "the video memory is nearly full"
                                        : gpu_late ? "the graphics card did not finish the fight's frames in time"
                                        : "the graphics card had no room for every in-between picture";
                        if (to) {
                            in_between->pictures = to;
                            std::cerr << "Battle frame rate lowered at flip " << flip << " from " << 30 * (from + 1) << " to " << 30 * (to + 1) << " fps: " << why << std::endl;
                        } else if (sixty_fps::gpu_rest <= 1024 && gpu_mirror.superSampling() < 64) {
                            std::cerr << "Battle frame rate at 30 fps from flip " << flip << " for " << sixty_fps::gpu_rest << " flips: " << why << std::endl;
                            stop_sixty_fps();
                            sixty_fps::restart_at = flip + sixty_fps::gpu_rest;
                            sixty_fps::gpu_rest *= 2;
                        } else {
                            // A third try that failed, or the first with 64 samples: starting the pictures again costs a hitch each
                            // time, and with 64 and the stage super-sampled the second renderer's memory filled the card's 16 GB on
                            // every try (2026-12-15), so they stay off until a picture setting changes.
                            std::cerr << "Battle frame rate at 30 fps from flip " << flip << " until a picture setting changes: " << why << std::endl;
                            stop_sixty_fps();
                        }
                    } else if (sixty_fps::gpu_clean >= 256 && in_between->pictures < (gpu_mirror.superSampling() >= 64 ? std::min(sixty_fps::pictures, 1u) : sixty_fps::pictures)
                               && memory < 0.8) { // With 64 samples two a frame never fit (about 18 ms of GPU each): no more than one.
                        sixty_fps::gpu_clean = 0;
                        const unsigned from = in_between->pictures;
                        in_between->pictures = from + 1;
                        std::cerr << "Battle frame rate raised at flip " << flip << " from " << 30 * (from + 1) << " to " << 30 * (from + 2)
                                  << " fps: the graphics card kept up" << std::endl;
                    }
                }
                if (in_between) try {if (exact_in_between) in_between_ready = in_between->wait();else in_between->keepPace();} catch (const std::exception& e) {stop_in_between(e);}
                gpu_mirror.flip();
                // The state the next frame starts from, for its in-between picture, as the second renderer holds GS memory.
                if (in_between) gpu_mirror.keepState(flip % GpuGsBackend::kept_slots, in_between->renderer().superSampling());
                // The next frame goes to the worker when this flip's own work is done (its picture shown):
                // the presenter's frame context would otherwise wait for the worker.
                struct StartInBetween {
                    EeRuntime& runtime;unsigned flip;
                    ~StartInBetween() {
                        // The HUD's layout for the next frame (only the fight HUD's packets are narrowed: ee/hud_packets.h).
                        runtime.gs_sink.hud_stretch = hud_stretch;
                        if (!in_between) {sixty_fps::fight_waits = 0;early_lists::frame_fight = false;return;}
                        static std::deque<std::array<std::uint64_t, 15>> shown;
                        shown.push_back(runtime.gs_privileged);if (shown.size() > 4) shown.pop_front();
                        static const std::size_t back = std::getenv("BT2_SIXTY_FPS_DISPLAY") ? std::stoul(std::getenv("BT2_SIXTY_FPS_DISPLAY")) : 1;
                        const auto& display = shown[shown.size() - 1 - std::min(back, shown.size() - 1)];
                        try {
                            // A free run (fast forward, fast loading) shows no in-between pictures: its frames are handed on as
                            // other frames, replayed for the renderer's state without a picture drawn.
                            in_between->start(sixty_fps::paced() && !(pacer && pacer->freeRun()), runtime.vif1, display, runtime.gs_crt_request[1], flip, flip % GpuGsBackend::kept_slots);
                            in_between_started = !in_between->predicting;in_between_vblank = runtime.vblank_deliveries;in_between_flip = flip;
                            early_lists::frame_fight = sixty_fps::paced() && !(pacer && pacer->freeRun());
                            sixty_fps::job_flip[in_between->lastJob() % sixty_fps::job_flip.size()] = flip;
                        } catch (const std::exception& e) {stop_in_between(e);}
                        sixty_fps::fight_waits = 0;
                    }
                } start_in_between{runtime, flip};
                if (in_between) {
                    static std::map<unsigned, std::string> shots;
                    static const bool parsed = [] {
                        if (const char* list = std::getenv("BT2_SIXTY_FPS_SNAPSHOT")) {
                            const std::string text = list;
                            for (std::size_t at = 0; at < text.size();) {
                                const auto end = std::min(text.find(';', at), text.size());const auto entry = text.substr(at, end - at);
                                const auto colon = entry.find(':');
                                if (colon != std::string::npos) shots[static_cast<unsigned>(std::stoul(entry))] = entry.substr(colon + 1);
                                at = end + 1;
                            }
                        }
                        return true;
                    }();
                    (void)parsed;
                    // The picture of the frame started at the last flip (BT2_SIXTY_FPS_SNAPSHOT counts that flip).
                    if (in_between && in_between_ready) if (const auto shot = shots.find(in_between_flip); shot != shots.end()) writePpm(shot->second, in_between->renderer().readback());
                }
                // The scanout's resolution follows the window: with 16 samples, four times the game's once the
                // picture is shown taller than twice it; with 32 or 64, eight times once it is shown wider or taller than
                // four times it (an ultrawide or 4K screen), and with 32 four times down while it is shown at most four
                // times as tall (the 3,440 x 1,440 screen: half the picture, one sample per pixel, for the window to make
                // smaller; 2026-12-15). BT2_SCANOUT_SCALE=4, 8 or 8x4 sets it also without a window, for pictures. Set at
                // every flip, for both renderers alike (the in-between pictures are scanned out on their own thread).
                static const std::pair<unsigned, unsigned> scale_always = [] {
                    const char* scale = std::getenv("BT2_SCANOUT_SCALE");
                    if (!scale) return std::pair{0u, 0u};
                    const std::string_view text(scale);
                    if (text == "8x4") return std::pair{8u, 4u};
                    if (text != "4" && text != "8") throw std::runtime_error("BT2_SCANOUT_SCALE: 4, 8 or 8x4");
                    return std::pair{unsigned(std::stoul(scale)), unsigned(std::stoul(scale))};
                }();
                if ((viewer_mode && viewer.gpuPresented()) || scale_always.first) {
                    const unsigned scale = scale_always.first ? scale_always.first
                                         : (viewer.fittedWidth() > 4 * 640 || viewer.fittedHeight() > 4 * 448) ? 8u
                                         : viewer.fittedHeight() > 2 * 448 ? 4u : 2u;
                    const unsigned down = scale_always.first ? scale_always.second : scale == 8 && viewer.fittedHeight() <= 4 * 448 ? 4u : scale;
                    gpu_mirror.setScanoutScale(scale, down);
                    if (in_between) in_between->renderer().setScanoutScale(scale, down);
                }
                const auto snapshot = snapshots.find(flip);
                // In fast forward a picture is read back and shown only once per field period of the clock.
                const bool show = viewer_mode && (!pacer || pacer->pictureDue());
                if (!show && snapshot == snapshots.end()) return;
                // Display lists read early (early_lists): this flip's picture went out from its prediction. The window's layout
                // for the next ones, without a scanout.
                const auto leave_to_prediction = [&] {
                    const auto [width, height] = in_between->pictureSize();
                    viewer.refreshLayout(width, height);
                    ++early_lists::flips_shown;
                    sixty_fps::main_flip = flip;sixty_fps::shown_main_flip = flip;
                };
                const bool predicted_flip = left_to_prediction && in_between && show && viewer.gpuPresented();
                if (predicted_flip && snapshot == snapshots.end()) {leave_to_prediction();return;}
                // BT2_VIEWER_STATS: every 120 flips, the wall-clock rate of flips and fields and the time
                // per flip spent on the renderer's flush, on reading the picture back and on showing it.
                using Clock = std::chrono::steady_clock;
                static const bool stats = std::getenv("BT2_VIEWER_STATS") != nullptr;
                if (stats) frame_profile.enabled = true; // Never off here: BT2_PROFILE_TOTALS may have switched it on.
                static Clock::time_point window_start = Clock::now();
                static double scanout_s = 0, present_s = 0, slowest_s = 0, waited_at_window = 0;static unsigned window_fields = 0, late = 0;
                static Clock::time_point last_flip = Clock::now();
                const auto t0 = Clock::now();
                // On the GPU path the picture stays in the renderer; it is read back only for a snapshot.
                const bool on_gpu = viewer.gpuPresented();
                DisplayFrame frame;unsigned width = 0, height = 0;
                if (on_gpu) std::tie(width, height) = gpu_mirror.vsync(runtime.gs_privileged, runtime.gs_crt_request[1], flip);
                else {frame = gpu_mirror.scanout(runtime.gs_privileged, runtime.gs_crt_request[1], flip);width = frame.width;height = frame.height;}
                const auto t1 = Clock::now();
                if (snapshot != snapshots.end()) {
                    // The field is what a pad script counts in; flips are what snapshots count in.
                    writePpm(snapshot->second, on_gpu ? gpu_mirror.readback() : frame);
                    std::cerr << "Snapshot: flip " << flip << " at field " << runtime.vblank_deliveries << std::endl;
                }
                if (predicted_flip) {
                    // BT2_EARLY_LIST_SNAPSHOT: with "Lowest input lag" the second renderer's own picture of the frame this flip
                    // shows, beside BT2_GPU_GS_SNAPSHOT's main picture of it.
                    if (const auto shot = early_lists::shots.find(flip); shot != early_lists::shots.end() && main_job != ~0ull) {
                        in_between->wait();
                        writePpm(shot->second, in_between->renderer().readback(int(InBetweenFrames::ownSlot(main_job))));
                    }
                    leave_to_prediction();return;
                }
                if (!show || !width) return;
                viewer.setFreeRun(pacer && pacer->freeRun());
                const double waited_before = pacer ? pacer->waited_seconds : 0;
                const bool delayed = on_gpu && in_between && delay_fights && sixty_fps::paced() && !(pacer && pacer->freeRun())
                                     && !in_between->replay_only && !in_between->scan_replay;
                // The picture goes out ahead of its field's deadline, at the same moment in every field (FramePacer::
                // waitToShow), and the deadline is waited for after it: the game's pace and input are unchanged, the
                // screen is a field closer to the button. A delayed 60 fps fight does the same with its two pictures:
                // the in-between picture (usually drawn before the flip: the frame's commands come a frame ahead)
                // goes out when such pictures are usually ready, and the flip's own exactly a field after it,
                // scheduled on the presenter's thread (presentRendererAt). Otherwise with 60 fps the in-between picture goes out
                // a field after the flip's, at the same moment in its field (sixty_fps::field_picture), so the two stay a
                // field apart. BT2_PICTURE_AT_DEADLINE=1 keeps the deadline for every picture.
                static const bool at_deadline = std::getenv("BT2_PICTURE_AT_DEADLINE") != nullptr;
                const bool ahead_sixty = pacer && delayed && on_gpu && !at_deadline;
                const bool ahead = pacer && !at_deadline && (ahead_sixty || !delayed);
                // Low input lag: a picture that already went out presents nothing; one that did not goes out now, ahead of
                // the deadline; either way the field's deadline is waited for at its end, after the next picture is drawn.
                const bool skip_present = early_shown && !delayed;
                const bool low_lag_flip = !delayed && on_gpu && (early_shown || low_lag_allowed);
                Clock::time_point shown_at{};
                std::optional<Clock::time_point> scheduled_main; // Shown by the presenter at this time (a fight at 120 or 240).
                if (low_lag_flip) {
                    if (!skip_present) pacer->waitToShow();
                } else if (ahead_sixty) {
                    // The game's thread waits for this field's deadline anyway: meanwhile, for the in-between picture.
                    if (in_between_flip + 1 == flip) {
                        const auto job = in_between->lastJob();
                        while (!in_between->readyFor(job) && in_between->busy() && Clock::now() < pacer->deadline()) yieldThread();
                    }
                    shown_at = pacer->waitToShow(Clock::now());
                } else if (ahead && in_between && sixty_fps::paced() && !pacer->freeRun()) {
                    // A 60 fps fight: the flip's picture no earlier than its in-between partner can follow a field later.
                    sixty_fps::main_flipped = t0;
                    // With 120 or 240 the first in-between picture follows a quarter or an eighth of a frame later.
                    const auto partner = t0 + sixty_fps::partnerReadyAfterFlip() - 2 * pacer->period() / (in_between->pictures + 1);
                    // Past the field's deadline the presenter shows it at its time and the game goes on: waited for here, the
                    // game lost that time (at 240 the first in-between picture comes about 17 ms after the flip: a fight ran
                    // at 46 fields a second, 2026-12-05). Before the deadline the wait costs the game nothing.
                    if (partner > pacer->deadline() && on_gpu) scheduled_main = partner;
                    else {
                        pacer->waitToShow(std::max(Clock::now(), partner));
                        while (Clock::now() < partner) spinPause(); // A millisecond or two at most.
                    }
                } else if (ahead) pacer->waitToShow(); else if (pacer) pacer->wait();
                const auto t_shown = Clock::now();
                // The flip's own picture with 60 fps ahead: a field after the in-between picture.
                const auto main_at = skip_present ? low_lag::shown_at : ahead_sixty ? shown_at + pacer->period() : t_shown;
                // BT2_LATENCY_LOG=<path>: each shown flip: when the game flipped it and when it was handed to the
                // window after the pacer's wait (steady clock, microseconds), and whether 60 fps holds it a field;
                // the presenter writes <path>.presents (gpu_window_presenter.h). tools/perf/latency_report.py.
                static std::ofstream latency_log = [] {const char* p = std::getenv("BT2_LATENCY_LOG");return p ? std::ofstream(p) : std::ofstream();}();
                if (latency_log.is_open()) {
                    const auto us = [](Clock::time_point t) {return std::chrono::duration_cast<std::chrono::microseconds>(t.time_since_epoch()).count();};
                    latency_log << "flip," << flip << ',' << us(t0) << ',' << us(main_at) << ',' << (delayed && !ahead_sixty ? 1 : 0) << '\n';
                }
                if (delayed) {
                    // This flip's picture is held for the next field; its deadline shows the in-between picture of the
                    // job started at the last flip (between the picture shown a field ago and this one), when ready.
                    gpu_mirror.holdPicture(flip % GpuGsBackend::held_slots);
                    delayed_main = {true, flip % GpuGsBackend::held_slots, width, height, flip, runtime.vblank_deliveries};
                    if (in_between_flip + 1 == flip) {
                        const auto job = in_between->lastJob();
                        const bool ready = in_between->readyFor(job), late = !ready && in_between->busy();
                        if (late) ++in_between->late;
                        if (in_between->keepsUp(late) && ready) {
                            const auto size = in_between->pictureSizeFor(job);
                            gpu_mirror.showHeld(&in_between->renderer(), int(job % GpuGsBackend::held_slots));
                            viewer.presentRenderer(size.first, size.second, flip);
                            gpu_mirror.showPictureOf(nullptr);
                            ++in_between->shown;
                            if (player) player->shown();
                        }
                    }
                    if (ahead_sixty) {
                        gpu_mirror.showHeld(nullptr, int(delayed_main.slot));
                        viewer.presentRendererAt(width, height, flip, main_at);
                        gpu_mirror.showPictureOf(nullptr);
                        if (player) player->shown();
                        delayed_main.presented = true;
                    }
                } else {
                    delayed_main.pending = false;
                    if (!skip_present) {
                        if (player) player->shown(on_gpu ? nullptr : &frame);
                        if (on_gpu) gpu_mirror.windowPresenter().tagNext(main_tag);
                        if (scheduled_main) {
                            // Held, as the renderer's next scanouts come before it is shown.
                            gpu_mirror.holdPicture(flip % GpuGsBackend::held_slots);
                            gpu_mirror.showHeld(nullptr, int(flip % GpuGsBackend::held_slots));
                            viewer.presentRendererAt(width, height, flip, *scheduled_main);
                            gpu_mirror.showPictureOf(nullptr);
                        } else if (on_gpu) viewer.presentRenderer(width, height, flip); else viewer.present(frame, flip);
                    }
                    sixty_fps::main_flip = flip;sixty_fps::shown_main_flip = flip;
                    static const bool at_deadline_direct = std::getenv("BT2_PICTURE_AT_DEADLINE") != nullptr;
                    sixty_fps::direct = in_between && viewer_mode && viewer.gpuPresented() && pacer && !pacer->freeRun() && !delay_fights && !at_deadline_direct
                                        && !in_between->replay_only && !in_between->scan_replay;
                }
                if (stats) {
                    const auto t2 = Clock::now();
                    scanout_s += std::chrono::duration<double>(t1 - t0).count();present_s += std::chrono::duration<double>(t2 - t_shown).count();
                    // The slowest single flip of the window, and how many took more than 1.25 fields (20.9 ms):
                    // at 60 flips per second each of those is a visible dip.
                    const double this_flip = std::chrono::duration<double>(t2 - last_flip).count();last_flip = t2;
                    // BT2_FLIP_TIMES=<file> (with the stats): each flip's time, the game's wait for the GS threads
                    // in it and their work, in milliseconds.
                    static std::ofstream flip_times = [] {const char* p = std::getenv("BT2_FLIP_TIMES");return p ? std::ofstream(p) : std::ofstream();}();
                    static double last_wait = 0, last_work = 0;
                    if (flip_times.is_open()) flip_times << flip << ' ' << this_flip * 1000 << ' ' << (frame_profile.gs_wait - last_wait) * 1000 << ' ' << (frame_profile.renderer - last_work) * 1000 << '\n';
                    last_wait = frame_profile.gs_wait;last_work = frame_profile.renderer;
                    if (flip % 120 == 0) last_wait = last_work = 0;
                    slowest_s = std::max(slowest_s, this_flip);if (this_flip > 0.0209) ++late;
                    if (flip % 120 == 0) {
                        const double wall = std::chrono::duration<double>(t2 - window_start).count();
                        std::cerr << std::dec << "Viewer stats at flip " << flip << ": " << 120 / wall << " flips/s, " << (runtime.vblank_deliveries - window_fields) / wall
                            << " fields/s; per flip " << wall / 120 * 1000 << " ms (slowest " << slowest_s * 1000 << " ms, " << late << " over 20.9 ms), work " << (wall - ((pacer ? pacer->waited_seconds : 0) - waited_at_window)) / 120 * 1000 << " ms, of it scanout " << scanout_s / 120 * 1000 << " ms, show " << present_s / 120 * 1000
                            << " ms, VIF1 " << (frame_profile.vif1 - frame_profile.vu1) / 120 * 1000 << " ms, VU1 with its GS packets " << frame_profile.vu1 / 120 * 1000 << " ms, GS packets (all) " << frame_profile.gs / 120 * 1000 << " ms, the GS threads' work " << frame_profile.renderer / 120 * 1000 << " ms, waited for them " << frame_profile.gs_wait / 120 * 1000
                            << " ms, GPU flush " << frame_profile.flush / 120 * 1000 << " ms, video memory in use " << int(gpu_mirror.videoMemoryUse() * 100) << "% of the budget" << std::endl;
                        window_start = t2;scanout_s = present_s = slowest_s = 0;late = 0;waited_at_window = pacer ? pacer->waited_seconds : 0;(void)waited_before;window_fields = runtime.vblank_deliveries;frame_profile = {};frame_profile.enabled = true;
                    }
                }
                if (ahead && !low_lag_flip) pacer->wait(); // The field's deadline, before the game goes on (it reads its input after it).
                if (viewer.closed()) {std::cerr << "Viewer closed; ending the run." << std::endl; std::exit(0);}
            };
        }
        } // Not in a follower.
#else
        if (std::getenv("BT2_GPU_GS")) throw std::runtime_error("BT2_GPU_GS needs a probe built with -DBT2_GPU_GS=ON");
        // Without the GPU renderer the run is headless: nothing draws its pictures.
#endif
        if (const char* phase = std::getenv("BT2_PHASE_STOP")) runtime.phase_stop = static_cast<std::uint32_t>(std::stoul(phase, nullptr, 16));
        runtime.loadMemory(image);
        // BT2_VIF1_DUMP=<first flip>,<flips>:<folder>: every VIF1 transfer of those flips, one file per flip
        // (vif1-<flip>.bin: each transfer as its word count and its words), for the 60 fps plan's study of a
        // frame's commands (docs/plans/graphics/HIGH_FRAME_RATE_PLAN.md). The game's data: stays in work/.
        if (const char* dump = std::getenv("BT2_VIF1_DUMP")) {
            const std::string text = dump;const auto comma = text.find(','), colon = text.find(':', comma == std::string::npos ? 0 : comma);
            if (comma == std::string::npos || colon == std::string::npos) throw std::runtime_error("BT2_VIF1_DUMP is <first flip>,<flips>:<folder>");
            const unsigned first = static_cast<unsigned>(std::stoul(text.substr(0, comma))), count = static_cast<unsigned>(std::stoul(text.substr(comma + 1, colon - comma - 1)));
            const std::string folder = text.substr(colon + 1);
            runtime.on_vif1_transfer = [&runtime, first, count, folder](std::span<std::uint32_t> words) {
                const unsigned flip = runtime.gs_display_flips;
                if (flip < first || flip >= first + count) return;
                static unsigned open_flip = ~0u;static std::ofstream out;
                if (open_flip != flip) {out.close();out.open(folder + "/vif1-" + std::to_string(flip) + ".bin", std::ios::binary);open_flip = flip;}
                const auto size = static_cast<std::uint32_t>(words.size());
                out.write(reinterpret_cast<const char*>(&size), 4);out.write(reinterpret_cast<const char*>(words.data()), std::streamsize(words.size() * 4));
            };
        }
        // BT2_VIF1_REPLACE=<flip>:<file>: that flip's VIF1 transfers are replaced, one for one, by those of a
        // file in BT2_VIF1_DUMP's form (the same sizes): what VU1 and the GS receive changes, the game does not
        // (the 60 fps plan's in-between picture drawn offline).
        else if (const char* replace = std::getenv("BT2_VIF1_REPLACE")) {
            const std::string text = replace;const auto colon = text.find(':');
            if (colon == std::string::npos) throw std::runtime_error("BT2_VIF1_REPLACE is <flip>:<file>");
            const unsigned at_flip = static_cast<unsigned>(std::stoul(text.substr(0, colon)));
            std::ifstream in(text.substr(colon + 1), std::ios::binary);
            if (!in) throw std::runtime_error("BT2_VIF1_REPLACE: cannot read " + text.substr(colon + 1));
            static std::vector<std::vector<std::uint32_t>> replacements;
            for (std::uint32_t size; in.read(reinterpret_cast<char*>(&size), 4);) {
                replacements.emplace_back(size);
                in.read(reinterpret_cast<char*>(replacements.back().data()), std::streamsize(size) * 4);
            }
            runtime.on_vif1_transfer = [&runtime, at_flip](std::span<std::uint32_t> words) {
                static std::size_t next = 0;
                if (runtime.gs_display_flips != at_flip) return;
                if (next >= replacements.size() || replacements[next].size() != words.size())
                    throw std::runtime_error("BT2_VIF1_REPLACE: transfer " + std::to_string(next) + " does not match the file");
                std::size_t changed = 0;
                for (std::size_t i = 0; i < words.size(); ++i) changed += words[i] != replacements[next][i];
                std::copy(replacements[next].begin(), replacements[next].end(), words.begin());++next;
                std::cerr << "VIF1 replacement: transfer " << next << " of flip " << at_flip << ", " << changed << " words changed" << std::endl;
            };
            std::cerr << "VIF1 replacement at flip " << at_flip << ": " << replacements.size() << " transfers" << std::endl;
        }
        // BT2_GAME_PATCHES=<name>[,<name>]: the player's optional patches of the executable (ee/game_patches.h).
        for (const GamePatch* patch : parseGamePatches(game_patches)) {
            applyGamePatch(runtime.memory(), *patch);std::cerr << "Game patch: " << patch->name << std::endl;
            if (patch->aspect_width) applied_aspect = patch;
        }
        loadStartupEvidence(runtime,argv);
        constexpr std::uint32_t zero_start=startup_zero_start,zero_end=startup_zero_end;
        runtime.expectStartupZeroRegion(zero_start, zero_end);
        // Poison only the observed startup zero region so zero stores are observable.
        std::fill(runtime.memory().begin() + zero_start, runtime.memory().begin() + zero_end, std::uint8_t{0xA5});
        R5900Context context{};
        for (auto& reg : context.r) reg = {UINT64_MAX, UINT64_MAX};
        context.f.fill(1.0f);
        context.hi = context.lo = context.hi1 = context.lo1 = UINT64_MAX;
        context.fcr31 = context.sa = UINT32_MAX;
        context.f_acc = 1.0f;
        // A user thread runs with IE set (the kernel enters it so; the captured Status at the sound thread's
        // start is 0x70030C11); EI and DI change EIE.
        context.cop0_status = 1;
        registerStartupFunctions(runtime);
        registerKernelPayloads(runtime);
        // Game functions as host code (ee/native_functions.h); BT2_NO_NATIVE_FUNCTIONS keeps the generated ones.
        if (!std::getenv("BT2_NO_NATIVE_FUNCTIONS")) registerNativeFunctions(runtime);
        // BT2_ONLINE_VIEW=1|2 (online battles): the local player, whose view alone is shown full screen (ee/online_view.h).
        if (const char* view = std::getenv("BT2_ONLINE_VIEW")) {
            const unsigned player = unsigned(std::atoi(view));
            if (player != 1 && player != 2) throw std::runtime_error("BT2_ONLINE_VIEW is 1 or 2");
            if (!registerOnlineView(runtime, player)) throw std::runtime_error("BT2_ONLINE_VIEW: the game's view setup is not the expected code");
            if (!registerOnlineMenus(runtime)) throw std::runtime_error("BT2_ONLINE_VIEW: the game's pause menu is not the expected code");
            if (!registerOnlineLockOn(runtime)) throw std::runtime_error("BT2_ONLINE_VIEW: the fighters' frame update is not the expected code");
            runtime.gs_sink.hidden_view = 3 - player;
        }
        // BT2_REPLAY_CALL (docs/plans/validation/PCSX2_COMPARISON_PLAN.md): one function on a state captured from PCSX2, then exit.
        if (const char* replay = std::getenv("BT2_REPLAY_CALL")) {replayCall(runtime, context, replay);std::exit(0);}
        // BT2_QUICK_TITLE=1 (the in-game menu's "Return to the title screen"): the startup (logos, films) runs in fast
        // forward until the title begins or a button is pressed. 0x24BE80 runs once, as the title starts (traced
        // 2026-11-03: flip 1,498 of a boot with a card, called from the overlay at 0x3BC458).
        if (pacer && std::getenv("BT2_QUICK_TITLE") && std::string_view(std::getenv("BT2_QUICK_TITLE")) == "1") {
            static PS2Runtime::RecompiledFunction title_start = nullptr;
            pacer->free_run = quick_title = true;
            title_start = runtime.replaceFunction(0x24BE80, [](std::uint8_t* rdram, R5900Context* ctx, PS2Runtime* base) {
                if (quick_title) {quick_title = pacer->free_run = false;}
                title_start(rdram, ctx, base);
            });
        }
        // The fight HUD's packets told apart from the rest of the game's 2D (ee/hud_packets.h), for "HUD in proportion" (which
        // the in-game menu can turn on while the game runs).
        if (!hud_packets::install(runtime)) std::cerr << "HUD in proportion: the game's code differs; the HUD stays stretched." << std::endl;
        // BT2_STRUGGLE_BUTTONS=1 (the setting "Beam struggles by buttons"): Square and Cross push in a beam struggle.
        if (const char* buttons = std::getenv("BT2_STRUGGLE_BUTTONS"); buttons && std::string_view(buttons) == "1")
            std::cerr << (struggle_buttons::install(runtime) ? "Beam struggles by buttons: on." : "Beam struggles by buttons: the game's code differs; off.") << std::endl;
        // BT2_START_BATTLE / BT2_START_SCREEN / BT2_START_EPISODE: a CPU-against-CPU battle, a screen or a
        // story episode without input, for tool runs (game_starter.h).
        {
            const char* battle = std::getenv("BT2_START_BATTLE");
            const char* screen = std::getenv("BT2_START_SCREEN");
            if ((battle || (screen && !std::getenv("BT2_NET"))) && std::getenv("BT2_PLAYER_SETTINGS")) throw std::runtime_error("BT2_START_BATTLE and BT2_START_SCREEN are for tool runs, not a player's session");
            if ((std::getenv("BT2_PAD2_SCRIPT") || std::getenv("BT2_PAD2_LIVE")) && std::getenv("BT2_PLAYER_SETTINGS")) throw std::runtime_error("BT2_PAD2_SCRIPT and BT2_PAD2_LIVE are for tool runs, not a player's session");
            const char* episode = std::getenv("BT2_START_EPISODE");
            if ((battle != nullptr) + (screen != nullptr) + (episode != nullptr) > 1) throw std::runtime_error("BT2_START_BATTLE, BT2_START_SCREEN and BT2_START_EPISODE exclude each other");
            if (episode && std::getenv("BT2_PLAYER_SETTINGS")) throw std::runtime_error("BT2_START_EPISODE is for tool runs, not a player's session");
            if (battle) {
                auto start = parseBattleStart(battle);
                // BT2_START_BATTLE_PLAYER=1: side 0 is played with the controller in port 1 (to play into a situation and record it);
                // 2: side 1 too, with the controller in port 2 (BT2_PAD2_SCRIPT, BT2_PAD2_LIVE).
                if (const char* players = std::getenv("BT2_START_BATTLE_PLAYER")) {
                    start.players = static_cast<std::uint32_t>(std::stoul(players));
                    if (start.players > 2) throw std::runtime_error("BT2_START_BATTLE_PLAYER is 1 or 2");
                }
                if (const char* level = std::getenv("BT2_START_BATTLE_CPU_LEVEL")) start.cpu_level = static_cast<std::uint32_t>(std::stoul(level));
                start.struggle_cpu = std::getenv("BT2_START_BATTLE_STRUGGLE_CPU") && std::string_view(std::getenv("BT2_START_BATTLE_STRUGGLE_CPU")) == "1";
                installBattleStarter(runtime, start);
            }
            if (screen) installScreenStarter(runtime, parseScreenStart(screen), std::getenv("BT2_START_SCREEN_PLAYERS") && std::string_view(std::getenv("BT2_START_SCREEN_PLAYERS")) == "1");
            if (episode) installEpisodeStarter(runtime, parseEpisodeStart(episode));
        }
        // BT2_QUICK_START=1 (the setting "Quick start"): to the main menu with the card's save loaded, the logos, films and
        // title passed by the game's own skips, unseen and in fast forward (probe/quick_start.h). Not with the starters,
        // an online session or the return to the title (BT2_QUICK_TITLE: the player asked for the title).
        if (const char* quick = std::getenv("BT2_QUICK_START"); quick && std::string_view(quick) == "1" && !std::getenv("BT2_QUICK_TITLE")) {
            for (const char* name : {"BT2_START_BATTLE", "BT2_START_SCREEN", "BT2_START_EPISODE", "BT2_NET", "BT2_REPLAY_CALL"})
                if (std::getenv(name)) throw std::runtime_error(std::string("BT2_QUICK_START cannot be used with ") + name);
            static struct QuickStartEnd {bool on = false;~QuickStartEnd() {if (on && quick_start::running()) std::cerr << quick_start::summary() << std::endl;}} quick_start_end;
            quick_start_end.on = true;
            quick_start::install(runtime, {[](bool on) {if (pacer) pacer->starting_run = on;}, [viewer_mode](bool on) {if (viewer_mode) viewer.setCovered(on);}});
        }
        // BT2_FIGHT_UNCAPPED (tool runs; the 60 fps study, docs/plans/graphics/HIGH_FRAME_RATE_PLAN.md): the fight's
        // frame wait (0x28C790: until Timer 1 has counted 400 lines, which makes a fight frame two fields) finds the
        // count reached and returns at once, so the fight steps once per field. Shows whether the engine steps by
        // a fixed amount (the fight then runs at double speed) or by the time passed.
        // BT2_FIGHT_UNCAPPED=<flip>: from that flip on (0: from the start).
        // The 60 fps pictures count the same wait: a frame that waited is a fight frame. Counted in every player's session
        // too, where the in-game menu can turn them on while the game runs.
        const char* uncapped = std::getenv("BT2_FIGHT_UNCAPPED");
        if (uncapped || sixty_fps::counting || (player && !std::getenv("BT2_NET")) || std::getenv("BT2_SETTINGS_CHANGE")) {
            if (uncapped && std::getenv("BT2_PLAYER_SETTINGS")) throw std::runtime_error("BT2_FIGHT_UNCAPPED is for tool runs, not a player's session");
            static PS2Runtime::RecompiledFunction original_wait = nullptr;
            static unsigned from_flip = UINT32_MAX;if (uncapped) from_flip = static_cast<unsigned>(std::stoul(uncapped));
            original_wait = runtime.replaceFunction(0x28C790, [](std::uint8_t* rdram, R5900Context* context, PS2Runtime* base) {
                auto* ee = static_cast<EeRuntime*>(base);
                ++sixty_fps::fight_waits;
                if (ee->gs_display_flips >= from_flip) ee->timer1.writeCount(0x190);
                original_wait(rdram, context, base);
            });
        }
        // The interpreter bridge for code no generated function holds (ee_interpreter.cpp). BT2_EE_INTERPRET:
        // "off" stops at such code as before; "all" runs every generated function interpreted as well
        // (a diagnostic comparison with the compiled run through BT2_STATE_HASH).
        {
            const char* interpret = std::getenv("BT2_EE_INTERPRET");
            const std::string mode = interpret ? interpret : "";
            if (!mode.empty() && mode != "off" && mode != "all") throw std::runtime_error("BT2_EE_INTERPRET must be off or all");
            if (mode != "off") runtime.setInterpreterHandlers({ee_interpreter_handler_parts, ee_interpreter_handler_part_count});
            runtime.interpret_all = mode == "all";
        }
        // BT2_RUN_AHEAD=1: the follower started and fed from here on; in a follower, the game's feed played (probe/run_ahead.h).
        run_ahead::start(runtime, argv, game_patches, {
            [] {return applied_aspect ? std::pair{applied_aspect->aspect_width, applied_aspect->aspect_height} : std::pair{0u, 0u};},
            [&runtime](unsigned width, unsigned height) {
                if (applied_aspect) revertGamePatch(runtime.memory(), *applied_aspect);
                applied_aspect = width ? aspectPatch(width, height) : nullptr;
                if (applied_aspect) applyGamePatch(runtime.memory(), *applied_aspect);
            }});
        bool stopped = false,execution_budget_exhausted=false;
        std::uint32_t stop_address = 0;
        std::size_t stop_size = 0;
        std::uint32_t stop_selector = 0, stop_handler = 0;
        std::uint32_t stop_target = 0, stop_source = 0, stop_resume = 0;
        try { runtime.callFunction(0x00100008, context); }
        catch (const UnsupportedGuestBranch& stop) {
            if(runtime.ee_sound_probe_attempted) context=runtime.ee_sound_probe_frontier;
            std::cerr << "Branch target/source/resume: " << std::hex << stop.target << "/" << stop.source_pc << "/" << stop.resume_pc << "\n";
            stop_target = stop.target; stop_source = stop.source_pc; stop_resume = stop.resume_pc; stopped = true;
        }
        catch (const UnsupportedGuestMemory& stop) {
            if(runtime.ee_sound_probe_attempted) context=runtime.ee_sound_probe_frontier;
            std::cerr << "Memory address/pc: " << std::hex << stop.address << "/" << context.pc << "\n";
            std::cerr << "Memory sp-offset/ra/main/cri/graph/display: " << std::hex << (runtime.initial_sp-context.r[29].low) << "/" << context.r[31].low << "/" << runtime.main_priority_admissions << "/" << std::dec << runtime.cri_rpc_calls << "/" << runtime.graph_startup_phase << "/" << runtime.display_reset_phase << " stat/polled/mask " << std::hex << runtime.display_intc_stat << "/" << runtime.polled_vblanks << "/" << runtime.intc_mask << "\n";
            // Frame phase (after the first display flip, main thread): a refused access to a hardware
            // register (EE registers or GS privileged registers) is the checked boundary of the next
            // subsystem, named by its address. Refused accesses elsewhere (RAM) remain failures.
            const bool hardware_register=(stop.address>=0x10000000 && stop.address<0x10010000) || (stop.address>=0x12000000 && stop.address<0x12002000);
            const bool frame_register_boundary=runtime.gs_display_flips>=1 && runtime.current_thread_id==1 && (stop.size==4 || stop.size==8 || runtime.frame_budget_reached)
                && hardware_register;
            if(!frame_register_boundary) throw; // Explicit subsystem boundaries only; no unsupported request succeeds.
            stop_address = stop.address;
            stop_size = stop.size;
            stopped = true;
        }
        catch (const UnsupportedSyscall& stop) {
            if(runtime.ee_sound_probe_attempted) context=runtime.ee_sound_probe_frontier;
            std::cerr << "Syscall selector/handler/pc: " << std::hex << stop.selector << "/" << stop.handler << "/" << context.pc << "\n";
            stop_selector = stop.selector;
            stop_handler = stop.handler;
            stopped = true;
        }
        catch (const std::runtime_error& error) {
            if(!std::string_view(error.what()).starts_with("Bootstrap execution budget exceeded;"))throw;
            std::cerr << error.what() << "\n";execution_budget_exhausted=true;stopped=true;
        }
        const ProbeStop stop{stopped,execution_budget_exhausted,stop_address,stop_size,stop_selector,stop_handler,stop_target,stop_source,stop_resume};
        checkRuntimeBoundary(runtime,context,stop);
        writeRuntimeBoundaryReport(runtime,context,stop,argv);
        writeEvidenceDumps(runtime,argv);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Entry probe failed: " << error.what() << '\n';
        return 1;
    }
}
