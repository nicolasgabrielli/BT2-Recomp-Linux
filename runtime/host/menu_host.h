// Runs a menu in the window: reads the keyboard and the gamepad, feeds the menu model, draws it and
// shows it, until an entry ends it or the window is closed. Also waits for "the next key or button"
// when an entry assigns one. Shared by the launcher and the in-game menu, with the settings screens
// both of them show (docs/plans/launcher/LAUNCHER_PLAN.md).
#pragma once
#include "host/clipboard.h"
#include "host/host_input.h"
#include "host/menu_input.h"
#include "host/menu_model.h"
#include "host/menu_renderer.h"
#include "host/settings.h"
#include "host/viewer_window.h"
#include <array>
#include <chrono>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <thread>

class MenuHost {
public:
    struct Captured {unsigned key=0;unsigned button=GamepadState::Count;}; // One of the two is set.
    Menu menu;
    bool finished=false; // Set by an entry to end `run`.
    // For the pause test (BT2_PAUSE_TEST): `run` ends by itself after this many milliseconds, and the
    // last picture it drew is kept.
    unsigned close_after_ms=0;DisplayFrame last_drawn;

    MenuHost(ViewerWindow& window,HostInput& input):window_(window),input_(input) {}
    ViewerWindow& window() {return window_;}
    // Runs `action` once the press being handled is done: for an entry that replaces its own screen.
    void later(std::function<void()> action) {later_=std::move(action);}
    // Runs what `later` holds now, as `run` does after a press (for tests that press without `run`).
    void settle() {if(later_) {const auto action=std::move(later_);later_=nullptr;action();}}
    // The logo on the first screen (host/logo_image.h).
    void setLogo(const std::filesystem::path& path) {renderer_.setLogo(path);}
    // Whether a disc is in: the first screen shows it spinning (host/menu_renderer.h).
    void setDiscPresent(std::function<bool()> present) {renderer_.setDiscPresent(std::move(present));}
    // The current screen drawn at a size, as `run` would show it (for tests and pictures).
    DisplayFrame picture(unsigned width,unsigned height,double seconds) {return renderer_.draw(menu.screen(),width,height,seconds,menu.depth()==1,prompt_);}
    // Runs `action` every `ms` milliseconds while the menu runs (the launcher reads its folders again).
    void every(unsigned ms,std::function<void()> action) {tick_ms_=ms;tick_=std::move(action);}

    // The next key or gamepad button pressed goes to `done`; Escape cancels.
    void capture(std::string prompt,std::function<void(Captured)> done) {prompt_=std::move(prompt);capture_=std::move(done);snapshot();}
    // Typed text: the keyboard's characters among `allowed` (digits, lower-case letters, '.' and '-' can be), at most
    // `length` of them, starting from `text`; Backspace removes one, Enter gives the text to `done`, Escape cancels.
    bool typing() const {return bool(typing_.done);}
    // Ends the typing as Enter would, with `text` as typed (tests, which press no keys).
    void typed(std::string text) {
        const auto done=std::move(typing_.done);typing_={};prompt_.clear();
        if(done)done(std::move(text));
    }
    void type(std::string prompt,std::string text,std::string allowed,std::size_t length,std::function<void(std::string)> done) {
        typing_={std::move(prompt),std::move(text),std::move(allowed),length,std::move(done)};
        prompt_=typing_.prompt+": "+typing_.text+"_";snapshot();
    }

    // Returns false when the window was closed.
    bool run(const std::string& title,const DisplayFrame* backdrop=nullptr) {
        begin();
        while(!finished && !menu.empty()) {
            if(close_after_ms && elapsed()>=close_after_ms)break;
            window_.pump();
            if(window_.closed())return false;
            step();
            if(finished || menu.empty())break;
            // Drawn at the window's size, halved while that is larger than a screen needs.
            auto [width,height]=window_.clientSize();
            while(height>1200) {width/=2;height/=2;}
            auto drawn=renderer_.draw(menu.screen(),width,height,double(elapsed())/1000.0,menu.depth()==1,prompt_,backdrop);
            if(close_after_ms)last_drawn=drawn;
            window_.present(drawn,title);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        return !window_.closed();
    }
    // The menu a step at a time beside a game that goes on (the in-game menu over the running game, host/live_overlay.h):
    // begin, then step once a field; the window is pumped by the game. step returns whether a key or button was handled.
    void begin() {start_=std::chrono::steady_clock::now();now_=0;steps_.swallow(held(),now_);finished=false;}
    bool step() {
        now_=elapsed();
        bool pressed=false;
        if(window_.focused() || !window_.opened()) {
            if(capture_) {captureStep();pressed=true;}
            else if(typing_.done) {typeStep();pressed=true;}
            else {
                for(const MenuKey key:steps_.step(held(),now_)) {menu.press(key);pressed=true;}
                const bool copy_down=HostInput::keyDown(VK_CONTROL) && HostInput::keyDown('C');
                if(copy_down && !copy_held_ && on_copy)on_copy();
                copy_held_=copy_down;
                const bool paste_down=(HostInput::keyDown(VK_CONTROL) && HostInput::keyDown('V')) || (HostInput::keyDown(VK_SHIFT) && HostInput::keyDown(VK_INSERT));
                if(paste_down && !paste_held_ && on_paste)on_paste();
                paste_held_=paste_down;
            }
            if(later_) {const auto action=std::move(later_);later_=nullptr;action();}
        }
        if(tick_ && now_>=next_tick_) {
            next_tick_=now_+tick_ms_;tick_();
            if(later_) {const auto action=std::move(later_);later_=nullptr;action();}
        }
        return pressed;
    }
    // The current screen over the running game: with alpha, `dim` darkening the game under all of it (MenuRenderer::drawOverGame).
    DisplayFrame overGame(unsigned width,unsigned height,double dim) {
        return renderer_.drawOverGame(menu.screen(),width,height,double(elapsed())/1000.0,menu.depth()==1,prompt_,dim);
    }

    static std::string keyName(unsigned key) {
        if(!key)return "none";
#ifdef _WIN32
        char name[64]{};
        UINT scan=MapVirtualKeyA(key,MAPVK_VK_TO_VSC);
        // The arrow and editing keys share scan codes with the number pad: mark them as the extended ones.
        if(key>=0x21 && key<=0x2E)scan|=0x100;
        if(scan && GetKeyNameTextA(LONG(scan<<16),name,sizeof name)>0)return name;
#else
        if(const std::string name=virtual_keys::name(key);!name.empty())return name;
#endif
        return "key "+std::to_string(key);
    }
    // `text` on the clipboard, owned by the window (host/clipboard.h); false when the clipboard stayed busy or the
    // window is not open yet.
    bool copy(const std::string& text) {return window_.handle() && clipboard::copy(window_.handle(),text);}
    // The clipboard's text; empty without an open window (tests, which must not depend on the user's clipboard).
    std::string clipboardText() {return window_.handle()?clipboard::text(window_.handle()):std::string();}
    // Ctrl+C on a screen (not while typing): the host's waiting screen copies its code again.
    std::function<void()> on_copy;
    // Ctrl+V or Shift+Insert on a screen (not while typing): the host's waiting screen takes the reply code.
    std::function<void()> on_paste;
    // The character a key types: digits (also the number pad's), letters in lower case, '.' and '-'; 0 for others.
    static char typedCharacter(unsigned key) {
        if(key>='0' && key<='9')return char(key);
        if(key>=VK_NUMPAD0 && key<=VK_NUMPAD9)return char('0'+key-VK_NUMPAD0);
        if(key>='A' && key<='Z')return char(key-'A'+'a');
        if(key==VK_OEM_PERIOD || key==VK_DECIMAL)return '.';
        if(key==VK_OEM_MINUS || key==VK_SUBTRACT)return '-';
        return 0;
    }

private:
    ViewerWindow& window_;HostInput& input_;MenuRenderer renderer_;MenuInput steps_;std::function<void()> later_;
    std::function<void(Captured)> capture_;std::string prompt_;
    struct Typing {std::string prompt,text,allowed;std::size_t length=0;std::function<void(std::string)> done;} typing_;
    std::function<void()> tick_;unsigned tick_ms_=0;std::uint64_t next_tick_=0;
    std::array<bool,256> keys_{};std::uint32_t buttons_=0;std::uint64_t now_=0;bool copy_held_=false,paste_held_=false;
    std::chrono::steady_clock::time_point start_=std::chrono::steady_clock::now();
    std::uint64_t elapsed() const {return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start_).count());}

    unsigned held() {
        unsigned mask=menuButtons(input_.gamepad());
        const auto set=[&](MenuKey key,bool on){if(on)mask|=1u<<unsigned(key);};
        set(MenuKey::Up,HostInput::keyDown(VK_UP));set(MenuKey::Down,HostInput::keyDown(VK_DOWN));
        set(MenuKey::Left,HostInput::keyDown(VK_LEFT));set(MenuKey::Right,HostInput::keyDown(VK_RIGHT));
        set(MenuKey::Confirm,HostInput::keyDown(VK_RETURN) || HostInput::keyDown(VK_SPACE));
        set(MenuKey::Back,HostInput::keyDown(VK_BACK) || HostInput::keyDown(VK_ESCAPE));
        set(MenuKey::TabLeft,HostInput::keyDown(VK_PRIOR) || HostInput::keyDown('Q'));
        set(MenuKey::TabRight,HostInput::keyDown(VK_NEXT) || HostInput::keyDown('E'));
        return mask;
    }
    void snapshot() {
        for(unsigned key=8;key<255;++key)keys_[key]=HostInput::keyDown(std::uint8_t(key));
        buttons_=input_.gamepad().buttons;
    }
    void captureStep() {
        Captured got;bool cancelled=false;
        for(unsigned key=8;key<255 && !got.key;++key) {
            // The generic Shift, Control and Alt codes repeat their left and right forms.
            if(key==VK_SHIFT || key==VK_CONTROL || key==VK_MENU)continue;
            const bool down=HostInput::keyDown(std::uint8_t(key));
            if(down && !keys_[key]) {if(key==VK_ESCAPE)cancelled=true;else got.key=key;}
            keys_[key]=down;
        }
        const auto pad=input_.gamepad();
        for(unsigned b=0;b<GamepadState::Count && !got.key && got.button==GamepadState::Count;++b)
            if((pad.buttons>>b&1) && !(buttons_>>b&1))got.button=b;
        buttons_=pad.buttons;
        if(!cancelled && !got.key && got.button==GamepadState::Count)return;
        const auto done=std::move(capture_);capture_=nullptr;prompt_.clear();
        if(!cancelled)done(got);
        steps_.swallow(~0u,now_); // Whatever is held now is not a menu press.
    }
    void typeStep() {
        bool enter=false,cancel=false;
        for(unsigned key=8;key<255;++key) {
            const bool down=HostInput::keyDown(std::uint8_t(key));
            if(down && !keys_[key]) {
                if(key==VK_RETURN)enter=true;
                else if(key==VK_ESCAPE)cancel=true;
                else if(key==VK_BACK) {if(!typing_.text.empty())typing_.text.pop_back();}
                else if((key=='V' && HostInput::keyDown(VK_CONTROL)) || (key==VK_INSERT && HostInput::keyDown(VK_SHIFT)))
                    typing_.text=clipboard::pastedInto(typing_.text,clipboardText(),typing_.allowed,typing_.length);
                else if(HostInput::keyDown(VK_CONTROL)) {}
                else if(const char c=typedCharacter(key);c && typing_.allowed.find(c)!=std::string::npos && typing_.text.size()<typing_.length)typing_.text+=c;
            }
            keys_[key]=down;
        }
        prompt_=typing_.prompt+": "+typing_.text+"_";
        if(!enter && !cancel)return;
        const auto done=std::move(typing_.done);const auto text=typing_.text;
        typing_={};prompt_.clear();
        if(enter)done(text);
        steps_.swallow(~0u,now_); // Whatever is held now is not a menu press.
    }
};

// The settings screens. `changed` runs after every change (apply it, save it).
namespace menu_screens {
inline MenuEntry toggle(std::string label,bool& value,std::function<void()> changed,std::string note={}) {
    MenuEntry e=menuToggle(std::move(label),value,std::move(note));
    e.adjust=[&value,changed](int){value=!value;changed();};return e;
}
inline MenuEntry number(std::string label,unsigned& value,unsigned low,unsigned high,unsigned step,std::string unit,std::function<void()> changed,std::string note={}) {
    MenuEntry e=menuNumber(std::move(label),value,low,high,step,std::move(unit),std::move(note));
    const auto adjust=e.adjust;e.adjust=[adjust,changed](int direction){adjust(direction);changed();};return e;
}
// One of `count` choices, `value` its index, shown by `label_of`; left and right go round them.
inline MenuEntry cycle(std::string label,unsigned& value,std::size_t count,std::function<std::string(unsigned)> label_of,std::function<void()> changed,std::string note={}) {
    MenuEntry e;e.label=std::move(label);e.note=std::move(note);
    e.value=[&value,label_of]{return label_of(value);};
    e.adjust=[&value,count,changed](int direction) {
        const unsigned n=unsigned(count);value=(value+n+(direction>0?1u:n-1u))%n;changed();
    };
    return e;
}
// The settings as tabs, after Tenkaichi3Decomp's settings window (the user, 2026-12-05: "the port's settings menu like
// Tenkaichi 3's"): Video, Effects, Audio, Controls, UI and Misc, L1 and R1 (Q and E, Page Up and Page Down) between
// them, from the launcher's Settings and the in-game menu alike. What the game takes at its start says "From the next
// start" in its note.
inline MenuScreen video(MenuHost& host,Settings& s,std::function<void()> changed) {
    MenuScreen screen;screen.title="Video";
    screen.entries.push_back(toggle("Fullscreen",s.fullscreen,changed,"Fills the screen at the picture's shape. Off: a window (Window size below)."));
    // The resolution the game is drawn at: paraLLEl-GS's samples per pixel (super-sampling). 4 samples draw at twice the
    // PS2's resolution, 16 at four times it where the picture is shown taller than 896 pixels (fullscreen on most screens;
    // probe/entry_probe.cpp, the scanout), 32 (a checkerboard on the 8 x 8 grid, "8x") and 64 at eight times where it is
    // shown wider than 2560 or taller than 1792 (an ultrawide or 4K screen; graphics cards with subgroups of 64 lanes,
    // AMD's); 2, 8 and 64 smooth the edges of 1x, 2x and 8x.
    // Changed while the game runs (GpuGsBackend::setSuperSampling), but 8x only from a start at 8x (its GS memory).
    MenuEntry samples;samples.label="Resolution";
    samples.value=[&s] {
        switch(s.super_sampling) {
        case 1:return std::string("1x (640 x 448)");
        case 2:return std::string("1x, smoother edges");
        case 4:return std::string("2x (1280 x 896)");
        case 8:return std::string("2x, smoother edges");
        case 16:return std::string("4x (2560 x 1792)");
        case 32:return std::string("8x (5120 x 3584)");
        default:return std::string("8x, smoother edges");
        }
    };
    samples.adjust=[&s,changed](int direction) { // 1, 2, 4, 8, 16, 32, 64, round.
        static constexpr unsigned order[]{1,2,4,8,16,32,64};
        unsigned at=0;while(at<6 && order[at]!=s.super_sampling)++at;
        s.super_sampling=order[(at+(direction<0?6:1))%7];changed();
    };
    samples.note="How sharp the game is drawn: 4x is 2560 x 1792 (in a window or screen taller than 896 pixels; else 2x); "
                 "8x is 5120 x 3584, for ultrawide and 4K screens, on AMD graphics cards (others draw 4x): fights at 60 fps. "
                 "8x with smoother edges takes 2.5 times its work: fights at 30. Applies at once; 8x chosen while playing "
                 "waits for the next start.";
    screen.entries.push_back(samples);
    MenuEntry aspect;aspect.label="Aspect ratio";
    aspect.value=[&s,&host] {
        if(!aspect_choices[s.aspect].width) { // "Screen": the display's own shape.
            const auto [width,height]=host.window().screenSize();
            return "Screen ("+std::to_string(width)+" x "+std::to_string(height)+")";
        }
        return std::string(aspect_choices[s.aspect].name)+(s.aspect==0?" (original)":"");
    };
    aspect.adjust=[&s,changed](int direction) {
        const unsigned count=unsigned(std::size(aspect_choices));
        s.aspect=(s.aspect+count+(direction>0?1u:count-1u))%count;changed();
    };
    aspect.note="Wider screens: the game draws a wider view of the fight and the map, not stretched (menus and the HUD: see UI). Screen: exactly your screen's shape (ultrawide 3440 x 1440 and others). Applies at once.";
    screen.entries.push_back(aspect);
    MenuEntry battle;battle.label="Battle frame rate";
    battle.value=[&s]{return std::to_string(s.battle_fps)+" fps"+(s.battle_fps==30?" (original)":"");};
    battle.adjust=[&s,changed](int direction) {
        const unsigned count=unsigned(std::size(battle_frame_rates));
        unsigned at=0;while(at<count && battle_frame_rates[at]!=s.battle_fps)++at;
        s.battle_fps=battle_frame_rates[(at%count+count+(direction>0?1u:count-1u))%count];changed();
    };
    battle.note="Fights run at 30 frames a second, as on the PS2; 60, 120 and 240 draw pictures between them, the fight itself unchanged. 120 and 240 need a display that fast and a strong PC: pictures not ready in time are left out. At most the frame rate limit. The pictures between need the next frame: with Low input lag it is read as soon as the game has built it, about 25 ms before the game sends it. Applies at once.";
    screen.entries.push_back(battle);
    screen.entries.push_back(toggle("Lighter in-between pictures",s.lighter_in_between,changed,
        "With 8x and a battle frame rate above 60: the pictures between the fight's frames drawn at 4x, the frames themselves "
        "at 8x. About twice as many fit (150 a second instead of about 110 on a Radeon RX 9070 at 3440 x 1440), their edges "
        "less smooth. Applies at once."));
    screen.entries.back().available=[&s]{return s.super_sampling>16 && s.battle_fps>30;};
    MenuEntry limit;limit.label="Frame rate limit";
    limit.value=[&s]{return s.frame_limit?std::to_string(s.frame_limit)+" fps":std::string("None");};
    limit.adjust=[&s,changed](int direction) {
        const unsigned count=unsigned(std::size(frame_limits));
        unsigned at=0;while(at<count && frame_limits[at]!=s.frame_limit)++at;
        s.frame_limit=frame_limits[(at%count+count+(direction>0?1u:count-1u))%count];changed();
    };
    limit.note="Pictures shown at most per second, to save power; the game keeps its own speed. None: every picture it draws. Applies at once.";
    screen.entries.push_back(limit);
    MenuEntry vsync;vsync.label="VSync";
    vsync.value=[&s]{return std::string(s.vsync==0?"Auto":s.vsync==1?"On":"Off");};
    vsync.adjust=[&s,changed](int direction){s.vsync=(s.vsync+3+unsigned(direction>0?1:2))%3;changed();};
    vsync.note="Auto: no tearing without holding the game back. On: wait for the display's refresh. Off: show at once (may tear).";
    screen.entries.push_back(vsync);
    static const char* const upscaling_labels[]{"Sharp","FSR 1"};
    screen.entries.push_back(cycle("Upscaling",s.upscaling,std::size(upscaling_labels),[](unsigned n){return std::string(upscaling_labels[n]);},changed,
        "How the picture is fitted to a screen of another size. Sharp: a Lanczos filter. FSR 1: AMD FidelityFX Super Resolution, edges rebuilt and sharpened where the picture is enlarged (4x on a 21:9 or 4K screen); made smaller, as Sharp. Applies at once."));
    screen.entries.push_back(toggle("Variable refresh rate",s.variable_refresh,changed,"For FreeSync, G-Sync or VRR displays: each picture shown the moment it is ready. Leave off on other displays (they would tear). Applies at once."));
    screen.entries.push_back(toggle("Low input lag",s.low_input_lag,changed,"Each picture shown as soon as the game has drawn it, a frame sooner after a button; in fights above 30 fps drawn from the game's commands read a frame early. From the next start."));
    screen.entries.push_back(toggle("Lowest input lag",s.lowest_input_lag,changed,"With Low input lag in fights above 30 fps: each fight frame's own picture drawn early too, about 25 ms sooner after a button, but the graphics card draws it twice (fewer pictures a second at 8x). Applies at once."));
    screen.entries.back().available=[&s]{return s.low_input_lag;};
#ifndef _WIN32
    screen.entries.push_back(toggle("Run-ahead",s.run_ahead,changed,"With Low input lag in fights above 30 fps: each fight frame drawn from a copy of the game run a frame ahead, its own picture too, about 20 ms sooner after a button than Lowest input lag. Uses a processor core more; at 8x the graphics card fits fewer pictures between frames. From the next start."));
    screen.entries.back().available=[&s]{return s.low_input_lag;};
#endif
    const unsigned largest=std::min(host.window().largestScale(),Settings::max_window_scale);
    if(s.window_scale>largest)s.window_scale=largest;
    // Integer scaling and the window's size apply to a window; the whole screen is always filled.
    const auto windowed=[&s]{return !s.fullscreen;};
    screen.entries.push_back(number("Window size",s.window_scale,1,largest,1,"x",changed,"In a window: a multiple of 640 x 448. "+std::to_string(largest)+"x is the nearest to this screen."));
    screen.entries.back().available=windowed;
    screen.entries.push_back(toggle("Integer scaling",s.integer_scaling,changed,"In a window. On: whole multiples of the picture, sharp. Off: stretched to the window."));
    screen.entries.back().available=windowed;
    screen.entries.push_back(toggle("Frame rate display",s.show_frame_rate,changed,"Pictures per second in the corner: 60 in menus, 30 in fights."));
    return screen;
}
// `pack`: the launcher's look in data/textures, the pack's folder name or empty when there is none; not given (the
// in-game menu), the entry does not say.
inline MenuScreen effects(Settings& s,std::function<void()> changed,std::function<std::optional<std::string>()> pack={}) {
    MenuScreen screen;screen.title="Effects";
    MenuEntry hd=toggle("HD textures",s.hd_textures,changed,"A PCSX2 texture pack in data/textures (its folder holds \"replacements\"). From the next start.");
    if(pack) {
        // A pack that is not found says so where the setting is, not by a game without HD textures.
        const auto found=pack(); // Looked for once, when the screen opens.
        const bool there=found && !found->empty();
        hd.value=[&s,there]{return std::string(!s.hd_textures?"Off":there?"On":"On, no pack found");};
        if(there)hd.note="The pack \""+*found+"\" in data/textures. From the next start.";
        else hd.note="No pack in data/textures: put the pack's folder there (the folder that holds \"replacements\").";
    }
    screen.entries.push_back(hd);
    // The fighters' ink outline (gs/gpu/native/effect_settings.h).
    static const char* const outline_labels[]{"Fine","Thick","As the game","Original","Off"};
    screen.entries.push_back(cycle("Outline",s.outline,std::size(outline_labels),[](unsigned n){return std::string(outline_labels[n]);},changed,
        "The fighters' ink outline. Fine: a thin line along every edge, smoothed. Thick: the game's band, a game pixel wide, on every edge. As the game: that band across edges only. Original: the game's own, in game pixels. Off: none. Above 1x (at 1x all but Off are the game's own). Applies at once."));
    MenuEntry smooth=toggle("Smooth 2D art",s.smooth_2d,changed,"Above 1x: the game's text, HUD, menus and portraits drawn from their pictures made four times as large, with diagonal edges smoothed instead of in pixel steps. Off: the game's own pixels. From the next start.");
    smooth.available=[&s]{return s.super_sampling>1;};
    screen.entries.push_back(smooth);
    static const char* const blur_labels[]{"Original","Light","Off"};
    screen.entries.push_back(cycle("Distance blur",s.distance_blur,std::size(blur_labels),[](unsigned n){return std::string(blur_labels[n]);},changed,
        "The fights' blur of what is far from the camera (depth of field). Original: the game's. Light: a quarter of it, so distant detail shows. Off: none. Applies at once."));
    screen.entries.push_back(toggle("Glare",s.glare,changed,"The glow the game adds over bright parts of a fight's picture (bloom). Off: the picture as the scene was drawn. Applies at once."));
    screen.entries.push_back(toggle("Depth tint",s.depth_tint,changed,"The light haze the game adds over a fight by distance (about 6 levels brighter on average). Off: more contrast, the distance clearer. Applies at once."));
    MenuEntry buttons;buttons.label="Button art";
    buttons.value=[&s]{return std::string(s.playstation_buttons?"PlayStation":"Xbox");};
    buttons.adjust=[&s,changed](int){s.playstation_buttons=!s.playstation_buttons;changed();};
    buttons.note="With HD textures: the pack's PlayStation buttons, or its Xbox ones. From the next start.";
    buttons.available=[&s]{return s.hd_textures;};
    screen.entries.push_back(buttons);
    return screen;
}
// How the game's 2D shows on a wider picture (Tenkaichi3Decomp's UI tab).
inline MenuScreen interfaceTab(Settings& s,std::function<void()> changed) {
    MenuScreen screen;screen.title="UI";
    MenuEntry hud=toggle("HUD in proportion",s.hud_in_proportion,changed,"At a wider aspect ratio: the fight's gauges, portraits, timer and radar keep their shape, at the screen's edges; the rest of the game's 2D (story text, the story map) is drawn as the game draws it. Off: stretched with the picture. Applies at once.");
    hud.available=[&s]{return s.aspect!=0;};
    screen.entries.push_back(hud);
    static const char* const menu_labels[]{"In proportion","4:3","4:3, blurred sides","Stretched"};
    MenuEntry menus=cycle("Menus",s.menus,std::size(menu_labels),[](unsigned n){return std::string(menu_labels[n]);},changed,
        "At a wider aspect ratio. In proportion: the menus' pictures and text keep their shape, spread across the screen toward its sides, the backgrounds widened; films and loading pictures at 4:3. 4:3: menus, films and loading screens at the game's own shape, with black bars at the sides; 4:3, blurred sides: the same with the picture itself blurred and darkened beside it. Stretched: everything widened with the picture. Applies at once.");
    menus.available=[&s]{return s.aspect!=0;};
    screen.entries.push_back(menus);
    return screen;
}
// `files`: the launcher's disc, card and update entries, put first (the in-game menu has none).
inline MenuScreen misc(Settings& s,std::function<void()> changed,std::vector<MenuEntry> files={}) {
    MenuScreen screen;screen.title="Misc";
    screen.entries=std::move(files);
    screen.entries.push_back(toggle("Skip the intro",s.quick_start,changed,"Quick start: the game starts at its main menu with your save loaded; the logos, the opening film and the title pass unseen. Without a save it stops at the title. From the next start."));
    screen.entries.push_back(toggle("Fast loading",s.fast_loading,changed,"Silent loading waits (black screens while the game reads the disc) pass as fast as the machine allows. From the next start."));
    return screen;
}
inline MenuScreen sound(Settings& s,std::function<void()> changed) {
    MenuScreen screen;screen.title="Audio";
    screen.entries.push_back(number("Master volume",s.master_volume,0,100,5,"%",changed));
    screen.entries.push_back(number("Music",s.music_volume,0,100,5,"%",changed,"Music and the films' sound."));
    screen.entries.push_back(number("Voices",s.voice_volume,0,100,5,"%",changed,"Spoken lines: the announcer and the characters' dialogue."));
    screen.entries.push_back(number("Effects",s.effects_volume,0,100,5,"%",changed,"Sound effects."));
    return screen;
}
inline MenuScreen fastForward(MenuHost& host,Settings& s,std::function<void()> changed) {
    MenuScreen screen;screen.title="Fast forward";
    MenuEntry key;key.label="Key";key.value=[&s]{return MenuHost::keyName(s.fast_forward_key);};
    key.confirm=[&host,&s,changed]{host.capture("Press the key for fast forward (Escape cancels)",[&s,changed](MenuHost::Captured c){if(c.key) {s.fast_forward_key=c.key;changed();}});};
    key.note="Confirm, then press the key.";
    MenuEntry button;button.label="Gamepad button";button.value=[&s]{return std::string(GamepadState::labels[s.fast_forward_button]);};
    button.confirm=[&host,&s,changed]{host.capture("Press the gamepad button for fast forward (Escape cancels)",[&s,changed](MenuHost::Captured c){if(c.button!=GamepadState::Count) {s.fast_forward_button=c.button;changed();}});};
    button.note="Confirm, then press the button. The game no longer sees that button.";
    screen.entries.push_back(key);screen.entries.push_back(button);
    screen.entries.push_back(menuAction("Clear the gamepad button",[&s,changed]{s.fast_forward_button=GamepadState::Count;changed();}));
    screen.entries.push_back(toggle("Switch instead of hold",s.fast_forward_toggle,changed,"Off: fast while held. On: each press switches it."));
    return screen;
}
// Which key and which gamepad button each PS2 button is.
inline MenuScreen buttonMapping(MenuHost& host,Settings& s,std::function<void()> changed) {
    static constexpr const char* labels[16]={"Select","L3","R3","Start","Up","Right","Down","Left","L2","R2","L1","R1","Triangle","Circle","Cross","Square"};
    static constexpr unsigned order[16]={14,13,15,12,4,6,7,5,10,11,8,9,3,0,1,2}; // Face buttons first.
    MenuScreen screen;screen.title="Button mapping";
    for(const unsigned n:order) {
        MenuEntry e;e.label=labels[n];
        e.value=[&s,n]{return MenuHost::keyName(s.mapping.keys[n])+"  -  "+std::string(GamepadState::labels[s.mapping.buttons[n]]);};
        e.confirm=[&host,&s,n,changed]{
            host.capture(std::string("Press a key or a gamepad button for ")+labels[n]+" (Escape cancels)",[&s,n,changed](MenuHost::Captured c) {
                if(c.key)s.mapping.keys[n]=std::uint8_t(c.key);else s.mapping.buttons[n]=GamepadState::Button(c.button);
                changed();
            });
        };
        e.note="Keyboard key  -  gamepad button. Confirm, then press the new one.";
        screen.entries.push_back(e);
    }
    screen.entries.push_back(menuAction("Reset to defaults",[&s,changed] {
        const unsigned sensitivity=s.mapping.stick_sensitivity;s.mapping=InputMapping{};s.mapping.stick_sensitivity=sensitivity;changed();
    },"The keys and gamepad buttons as the program came."));
    return screen;
}
inline MenuScreen controls(MenuHost& host,Settings& s,std::function<void()> changed) {
    MenuScreen screen;screen.title="Controls";
    screen.entries.push_back(menuAction("Button mapping",[&host,&s,changed]{host.menu.open(buttonMapping(host,s,changed));},"The key and the gamepad button of each PS2 button."));
    screen.entries.push_back(number("Stick sensitivity",s.mapping.stick_sensitivity,50,200,10,"%",changed,"How far the game sees the sticks pushed. 100%: as they are."));
    screen.entries.push_back(menuAction("Fast forward",[&host,&s,changed]{host.menu.open(fastForward(host,s,changed));}));
    screen.entries.push_back(toggle("Menu on Start + Select",s.overlay_start_select,changed,"Opens the in-game menu. Off: both stick buttons. The PS button and Escape always do."));
    screen.entries.push_back(toggle("Player 2 controller",s.second_controller,changed,"A second controller for 1P vs 2P: the second gamepad, or the keyboard when only one gamepad is connected. From the next start."));
    screen.entries.push_back(toggle("Beam struggles by buttons",s.struggle_buttons,changed,"Mash Square (X on an Xbox pad) to push in a beam struggle; turning the sticks still works. From the next start."));
    return screen;
}
// The settings window: the tab `tab` with the tab bar (MenuScreen::tabs). `pack` and `files` as for effects and misc.
inline MenuScreen settings(MenuHost& host,Settings& s,std::function<void()> changed,std::function<std::optional<std::string>()> pack={},
                           std::function<std::vector<MenuEntry>()> files={},unsigned tab=0) {
    static const std::vector<std::string> names{"Video","Effects","Audio","Controls","UI","Misc"};
    MenuScreen screen;
    switch(tab) {
    case 0:screen=video(host,s,changed);break;
    case 1:screen=effects(s,changed,pack);break;
    case 2:screen=sound(s,changed);break;
    case 3:screen=controls(host,s,changed);break;
    case 4:screen=interfaceTab(s,changed);break;
    default:screen=misc(s,changed,files?files():std::vector<MenuEntry>{});break;
    }
    screen.title="Settings";screen.tabs=names;screen.tab=std::min<unsigned>(tab,unsigned(names.size())-1);
    screen.tab_screen=[&host,&s,changed,pack,files](unsigned next){return settings(host,s,changed,pack,files,next);};
    return screen;
}
}
