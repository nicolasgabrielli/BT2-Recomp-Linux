// The player's settings (docs/plans/launcher/LAUNCHER_PLAN.md): a typed record and its text form,
// one "key = value" per line. A file with an unknown key or a value out of range is refused by name;
// a missing key keeps its default, so older files stay readable.
#pragma once
#include "host/connection_code.h"
#include "host/input_mapping.h"
#include <algorithm>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// The picture's shapes the player chooses (Settings::aspect): 4:3 is the game's own; the others are game patches
// (ee/game_patches.h) that widen the game's view.
struct AspectChoice {const char* name;unsigned width,height;const char* patch;};
// "Screen" is the shape of the display the game is on (3440 x 1440, say): resolved by the runtime (probe/entry_probe.cpp).
inline constexpr AspectChoice aspect_choices[]{{"4:3",4,3,nullptr},{"16:9",16,9,"widescreen"},{"16:10",16,10,"aspect-16:10"},
                                               {"21:9",21,9,"aspect-21:9"},{"32:9",32,9,"aspect-32:9"},{"Screen",0,0,"aspect-screen"}};
// Pictures shown at most per second (Settings::frame_limit; 0: as many as the game draws) and the display's refresh
// (Settings::vsync: as the port chooses, waiting for it, or not waiting, which may tear).
inline constexpr unsigned frame_limits[]{0,30,60,120,144,240};
inline constexpr const char* vsync_modes[]{"auto","on","off"};
// How the picture is fitted to a screen of another size (Settings::upscaling): Lanczos-2 (gs/gpu/present_scale.h), or
// AMD FidelityFX FSR 1 where it is enlarged (gs/gpu/present_fsr.h).
inline constexpr const char* upscalers[]{"sharp","fsr"};
// Pictures a second in fights (Settings::battle_fps): the game's own 30, or 1, 3 or 7 pictures drawn between each two of
// its frames (gs/gpu/in_between_frames.h).
inline constexpr unsigned battle_frame_rates[]{30,60,120,240};
// The effects (the Tenkaichi 3 port's Effects tab), in the order of gs/gpu/native/effect_settings.h's: the fighters' ink
// outline (Settings::outline) and the fights' distance blur (Settings::distance_blur) with its strength in percent.
inline constexpr const char* outline_choices[]{"fine","thick","game","original","off"};
inline constexpr const char* distance_blurs[]{"original","light","off"};
// How menus are shown at a wider aspect ratio: their elements at their own proportions across the picture (gs/cpu/
// menu_layout.h), the game's 4:3 shape with black side bars or with the picture blurred beside it (gs/gpu/present_sides.h),
// or stretched with the picture.
inline constexpr const char* menu_shapes[]{"in_proportion","four_three","four_three_blurred","stretched"};
inline constexpr unsigned distance_blur_percent[]{100,25,0};

struct Settings {
    std::string disc;               // The game's disc image: a file name in the data folder (host/game_folders.h).
    bool integer_scaling=true;      // Off: the picture is stretched to the window.
    bool fullscreen=false;
    unsigned window_scale=2;        // Window size as a multiple of the game's picture; the launcher offers what fits the screen.
    bool show_frame_rate=false;
    bool variable_refresh=false;    // Pictures presented without waiting for the display's refresh, for VRR displays (gs/gpu/gpu_window_presenter.cpp).
    bool low_input_lag=true;        // Each picture shown as soon as the game has drawn it, a frame before its flip (host/early_picture.h), from the next start.
    // With Low input lag and 60, 120 or 240 fps fights: each fight frame's own picture drawn from its display list read a frame
    // early by the second renderer too (gs/gpu/in_between_frames.h), about 25 ms sooner after a button, for a picture more a
    // frame on the graphics card. At once.
    bool lowest_input_lag=false;
    // With Low input lag and 60, 120 or 240 fps fights (Linux): each fight frame drawn from a copy of the game run a frame
    // ahead with the input then (probe/run_ahead.h), its own picture too, about 20 ms sooner after a button than Lowest input
    // lag; a processor core busy with the copy. From the next start.
    bool run_ahead=false;
    unsigned master_volume=100,music_volume=100,voice_volume=100,effects_volume=100; // Percent.
    bool hd_textures=false;         // The texture pack in data/textures (host/game_folders.h), from the next start.
    unsigned super_sampling=1;      // Samples per pixel (1, 2, 4, 8, 16, 32, 64); 4 and more draw at twice the resolution, 16 at four times, 32 and 64 at eight.
    unsigned aspect=0;              // The picture's shape, an index into aspect_choices (above), from the next start.
    unsigned frame_limit=0;         // Pictures shown at most per second (frame_limits; 0: no limit), from the next start.
    unsigned vsync=0;               // vsync_modes: 0 the port's choice, 1 wait for the refresh, 2 do not (may tear). From the next start.
    unsigned upscaling=1;           // upscalers: the picture fitted to the screen by Lanczos-2 or FSR 1 (the default, the user's choice of 2026-12-15). At once.
    unsigned outline=0;             // outline_choices: fine, thick, game, original, off (gs/gpu/native/effect_settings.h). At once.
    bool smooth_2d=true;            // Super-sampled: the game's 2D art from textures upscaled four times (gs/gpu/texture_upscale.h), from the next start.
    unsigned distance_blur=0;       // distance_blurs: the game's, a quarter of it, none (the native pass dof-weight). At once.
    bool glare=true;                // The glare added over the fights' picture (the native pass glare-off when off). At once.
    bool depth_tint=true;           // The fights' tint by distance (the native pass depth-tint-off when off). At once.
    bool hud_in_proportion=true;    // At a wider aspect ratio the fight's HUD keeps its shape at the screen's edges (ee/hud_packets.h, gs/cpu/hud_layout.h).
    unsigned menus=0;               // menu_shapes: at a wider aspect ratio, pictures without a 3D scene (menus, films). At once.
    unsigned battle_fps=30;         // Pictures a second in fights (battle_frame_rates): above 30, pictures between the fight's frames.
    // Above 4x, the pictures between the fight's frames drawn at 4x (16 samples), the frames themselves as chosen: about
    // twice as many fit at 8x, their edges less smooth (gs/gpu/in_between_frames.h, GpuGsBackend::takeState). At once.
    bool lighter_in_between=false;
    bool playstation_buttons=true;  // HD textures: the pack's PlayStation button art (pack 2's "Original Buttons"), else its Xbox art. From the next start.
    InputMapping mapping;           // Keys and gamepad buttons of the PS2 buttons.
    // Fast forward: a key (virtual-key code, 0 for none) and a gamepad button (Count for none), held
    // or pressed once to switch.
    unsigned fast_forward_key=0x09; // Tab.
    unsigned fast_forward_button=GamepadState::Count;
    bool fast_forward_toggle=false;
    bool fast_loading=true; // Silent loading waits run as fast as the machine allows (host/loading_skip.h), from the next start.
    bool check_updates=true; // A release asks GitHub for a newer one at the launcher's start (host/updater.h).
    bool quick_start=false; // The game starts at its main menu with the save loaded, logos, films and title passed unseen (probe/quick_start.h).
    bool struggle_buttons=true; // Beam struggles pushed by Square or Cross as well as the sticks (ee/struggle_buttons.h), from the next start.
    // What opens the in-game menu on a gamepad besides the DualSense's PS button and Escape:
    // the two stick buttons together, or Start with Select.
    bool overlay_start_select=false;
    // Port 2 connected: a second gamepad, or the keyboard when there is one gamepad, plays as player 2
    // (host/input_mapping.h, assignPlayers). From the next start (the game finds its controllers as it boots).
    bool second_controller=false;
    // The card in slot 1: a folder name in the saves folder; empty: none (the game program then makes one).
    std::string memory_card;
    // Online battles (docs/plans/online/ONLINE_BATTLE_PLAN.md): the UDP port hosted or joined, the host's code or address
    // last joined (host/connection_code.h; digits, letters, '.' and '-'), the input delay in fields the host plays with (0: chosen from the round
    // trip), and whether the host opens its port on the router by UPnP.
    unsigned online_port=connection_code::usual_port;
    std::string online_address;
    unsigned online_delay=0;
    bool online_upnp=true;
    static constexpr unsigned max_window_scale=16;
    static constexpr const char* online_address_characters="0123456789abcdefghijklmnopqrstuvwxyz.-";
    bool operator==(const Settings&) const=default;

    std::string text() const {
        std::ostringstream out;
        out<<"disc = "<<disc<<"\nstick_sensitivity = "<<mapping.stick_sensitivity<<"\ninteger_scaling = "<<integer_scaling<<"\nfullscreen = "<<fullscreen<<"\nwindow_scale = "<<window_scale
           <<"\nshow_frame_rate = "<<show_frame_rate<<"\nvariable_refresh = "<<variable_refresh<<"\nlow_input_lag = "<<low_input_lag<<"\nlowest_input_lag = "<<lowest_input_lag<<"\nrun_ahead = "<<run_ahead<<"\nmaster_volume = "<<master_volume<<"\nmusic_volume = "<<music_volume
           <<"\nvoice_volume = "<<voice_volume<<"\neffects_volume = "<<effects_volume<<"\nhd_textures = "<<hd_textures<<"\nsuper_sampling = "<<super_sampling<<"\naspect_ratio = "<<aspect_choices[aspect].name<<"\nframe_limit = "<<frame_limit<<"\nvsync = "<<vsync_modes[vsync]<<"\nupscaling = "<<upscalers[upscaling]<<"\noutline = "<<outline_choices[outline]<<"\nsmooth_2d = "<<smooth_2d<<"\ndistance_blur = "<<distance_blurs[distance_blur]<<"\nglare = "<<glare<<"\ndepth_tint = "<<depth_tint<<"\nbattle_fps = "<<battle_fps<<"\nlighter_in_between = "<<lighter_in_between<<"\nhud_proportional = "<<hud_in_proportion<<"\nmenus = "<<menu_shapes[menus]<<"\nplaystation_buttons = "<<playstation_buttons<<"\nfast_forward_key = "<<fast_forward_key
           <<"\nfast_forward_button = "<<buttonName(fast_forward_button)<<"\nfast_forward_toggle = "<<fast_forward_toggle<<"\nfast_loading = "<<fast_loading<<"\nquick_start = "<<quick_start<<"\ncheck_updates = "<<check_updates<<"\nstruggle_buttons = "<<struggle_buttons
           <<"\noverlay_start_select = "<<overlay_start_select<<"\nsecond_controller = "<<second_controller<<"\nmemory_card = "<<memory_card
           <<"\nonline_port = "<<online_port<<"\nonline_address = "<<online_address<<"\nonline_delay = "<<online_delay<<"\nonline_upnp = "<<online_upnp<<"\n";
        for(unsigned n=0;n<16;++n)out<<"key_"<<PadScript::names[n]<<" = "<<unsigned(mapping.keys[n])<<"\n";
        for(unsigned n=0;n<16;++n)out<<"button_"<<PadScript::names[n]<<" = "<<buttonName(mapping.buttons[n])<<"\n";
        return out.str();
    }
    static Settings parse(const std::string& text) {
        Settings s;
        std::istringstream in(text);std::string line;
        while(std::getline(in,line)) {
            if(!line.empty() && line.back()=='\r')line.pop_back();
            if(line.empty())continue;
            if(line.size()>2 && line.ends_with(" ="))line+=' '; // "key =" with nothing after it is an empty value.
            const auto at=line.find(" = ");
            if(at==std::string::npos)throw std::runtime_error("Settings line is not \"key = value\": "+line);
            const std::string key=line.substr(0,at),value=line.substr(at+3);
            const auto number=[&](unsigned low,unsigned high) {
                if(value.empty() || value.size()>5 || value.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("Setting "+key+" is not a number: "+value);
                const unsigned v=unsigned(std::stoul(value));
                if(v<low || v>high)throw std::runtime_error("Setting "+key+" is out of range: "+value);
                return v;
            };
            // The index of the value among `names`, refused with the names allowed.
            const auto choice=[&](const auto& names,const char* allowed) {
                for(unsigned n=0;n<std::size(names);++n)if(value==names[n])return n;
                throw std::runtime_error("Setting "+key+" is not "+allowed+": "+value);
            };
            const auto button=[&](bool none_allowed) {
                for(unsigned b=0;b<GamepadState::Count;++b)if(value==GamepadState::names[b])return b;
                if(none_allowed && value=="none")return unsigned(GamepadState::Count);
                throw std::runtime_error("Setting "+key+" names no gamepad button: "+value);
            };
            if(key=="disc")s.disc=value;
            // Keys of older files (folders chosen in a dialog, cards taken off the list): no longer used.
            else if(key=="disc_folder" || key=="card_folder" || key=="hidden_card") {}
            else if(key=="stick_sensitivity")s.mapping.stick_sensitivity=number(50,200);
            else if(key=="integer_scaling")s.integer_scaling=number(0,1);
            else if(key=="fullscreen")s.fullscreen=number(0,1);
            else if(key=="window_scale")s.window_scale=number(1,max_window_scale);
            else if(key=="show_frame_rate")s.show_frame_rate=number(0,1);
            else if(key=="variable_refresh")s.variable_refresh=number(0,1);
            else if(key=="low_input_lag")s.low_input_lag=number(0,1);
            else if(key=="lowest_input_lag")s.lowest_input_lag=number(0,1);
            else if(key=="run_ahead")s.run_ahead=number(0,1);
            else if(key=="master_volume")s.master_volume=number(0,100);
            else if(key=="music_volume")s.music_volume=number(0,100);
            else if(key=="voice_volume")s.voice_volume=number(0,100);
            else if(key=="effects_volume")s.effects_volume=number(0,100);
            else if(key=="hd_textures")s.hd_textures=number(0,1);
            else if(key=="widescreen")s.aspect=number(0,1); // Older files: 16:9 or not.
            else if(key=="aspect_ratio") {
                s.aspect=std::size(aspect_choices);
                for(unsigned n=0;n<std::size(aspect_choices);++n)if(value==aspect_choices[n].name)s.aspect=n;
                if(s.aspect==std::size(aspect_choices))throw std::runtime_error("Setting aspect_ratio is not 4:3, 16:9, 16:10, 21:9, 32:9 or Screen: "+value);
            }
            else if(key=="frame_limit") {
                s.frame_limit=number(0,1000);
                if(std::find(std::begin(frame_limits),std::end(frame_limits),s.frame_limit)==std::end(frame_limits))
                    throw std::runtime_error("Setting frame_limit is not 0, 30, 60, 120, 144 or 240: "+value);
            }
            else if(key=="vsync") {
                s.vsync=std::size(vsync_modes);
                for(unsigned n=0;n<std::size(vsync_modes);++n)if(value==vsync_modes[n])s.vsync=n;
                if(s.vsync==std::size(vsync_modes))throw std::runtime_error("Setting vsync is not auto, on or off: "+value);
            }
            else if(key=="upscaling")s.upscaling=choice(upscalers,"sharp or fsr");
            // Older files' outline keys are left: the outline "Fine" came after them, and is the look to start from.
            else if(key=="hd_outline" || key=="outline_as_game")number(0,1);
            else if(key=="outline")s.outline=choice(outline_choices,"fine, thick, game, original or off");
            else if(key=="smooth_2d")s.smooth_2d=number(0,1);
            else if(key=="light_depth_of_field")s.distance_blur=number(0,1); // Older files: the game's or a quarter.
            else if(key=="distance_blur")s.distance_blur=choice(distance_blurs,"original, light or off");
            else if(key=="glare")s.glare=number(0,1);
            else if(key=="depth_tint")s.depth_tint=number(0,1);
            else if(key=="sixty_fps")s.battle_fps=number(0,1)?60:30; // Older files: 60 fps battles on or off.
            // The first try's key (on by default, 2026-12-05) is left: it moved story text and map labels; the beta is off
            // until chosen.
            // The earlier keys (the HUD told apart by its draws: a beta that moved story text) start the setting as now.
            else if(key=="hud_in_proportion" || key=="hud_in_proportion_beta")number(0,1);
            else if(key=="hud_proportional")s.hud_in_proportion=number(0,1);
            // The earlier switch (4:3 or stretched) is left: menus in proportion came after it, at the user's choice.
            else if(key=="menus_four_three")number(0,1);
            else if(key=="menus")s.menus=choice(menu_shapes,"in_proportion, four_three, four_three_blurred or stretched");
            else if(key=="battle_fps") {
                s.battle_fps=number(30,240);
                if(std::find(std::begin(battle_frame_rates),std::end(battle_frame_rates),s.battle_fps)==std::end(battle_frame_rates))
                    throw std::runtime_error("Setting battle_fps is not 30, 60, 120 or 240: "+value);
            }
            else if(key=="lighter_in_between")s.lighter_in_between=number(0,1);
            else if(key=="playstation_buttons")s.playstation_buttons=number(0,1);
            else if(key=="super_sampling") {
                s.super_sampling=number(1,64);
                if(s.super_sampling&(s.super_sampling-1))
                    throw std::runtime_error("Setting super_sampling is not 1, 2, 4, 8, 16, 32 or 64: "+value);
            }
            else if(key=="fast_forward_key")s.fast_forward_key=number(0,255);
            else if(key=="fast_forward_button")s.fast_forward_button=button(true);
            else if(key=="fast_forward_toggle")s.fast_forward_toggle=number(0,1);
            else if(key=="fast_loading")s.fast_loading=number(0,1);
            else if(key=="quick_start")s.quick_start=number(0,1);
            else if(key=="check_updates")s.check_updates=number(0,1);
            else if(key=="struggle_buttons")s.struggle_buttons=number(0,1);
            else if(key=="overlay_start_select")s.overlay_start_select=number(0,1);
            else if(key=="second_controller")s.second_controller=number(0,1);
            else if(key=="online_port")s.online_port=number(1,65535);
            else if(key=="online_delay")s.online_delay=number(0,8);
            else if(key=="online_upnp")s.online_upnp=number(0,1);
            else if(key=="online_address") {
                if(value.size()>253 || value.find_first_not_of(online_address_characters)!=std::string::npos)throw std::runtime_error("Setting online_address is not an address: "+value);
                s.online_address=value;
            }
            else if(key=="memory_card") {
                // One folder name. A full path (a card elsewhere, from an older file) is dropped; the
                // launcher or the game program then uses a card of the saves folder.
                const bool full=(value.size()>2 && value[1]==':' && (value[2]=='\\' || value[2]=='/')) || value.starts_with("\\\\");
                if(full)continue;
                if(value.find_first_of("/\\:*?\"<>|")!=std::string::npos || value==".." || value==".")throw std::runtime_error("Setting memory_card is not a folder name: "+value);
                s.memory_card=value;
            }
            else {
                const bool is_key=key.starts_with("key_"),is_button=key.starts_with("button_");
                unsigned index=16;
                if(is_key || is_button)for(unsigned n=0;n<16;++n)if(key.substr(is_key?4:7)==PadScript::names[n])index=n;
                if(index==16)throw std::runtime_error("Unknown setting: "+key);
                if(is_key)s.mapping.keys[index]=std::uint8_t(number(0,255));
                else s.mapping.buttons[index]=GamepadState::Button(button(false));
            }
        }
        return s;
    }
    // The settings in `path`, or nothing when the file does not exist.
    static std::optional<Settings> load(const std::string& path) {
        std::ifstream in(path,std::ios::binary);
        if(!in)return std::nullopt;
        std::ostringstream all;all<<in.rdbuf();
        return parse(all.str());
    }
    void save(const std::string& path) const {
        std::ofstream out(path,std::ios::binary);
        out<<text();
        if(!out)throw std::runtime_error("Cannot write the settings to "+path);
    }
    static std::string buttonName(unsigned button) {return button<GamepadState::Count?std::string(GamepadState::names[button]):"none";}
};
