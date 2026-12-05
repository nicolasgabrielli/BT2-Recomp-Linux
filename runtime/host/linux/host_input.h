// Host input on Linux, with the interface of the Windows one (host/host_input.h): the keyboard by Windows' virtual-key
// codes (host/linux/virtual_keys.h) and every gamepad SDL3 knows (Xbox pads, DualSense, DualShock 4, 8BitDo and the
// generic ones of its controller database), each in the neutral form of host/gamepad.h. Gamepads are listed in the
// order they were connected.
// Presses between fields (press_latch.h) are seen by an event watch: SDL turns each change of a key or button into an
// event as the window's events are pumped, so a press shorter than a field still leaves its "down" event, which the
// watch records until takeSeen collects it. Windows reads the pads every millisecond on a thread instead.
#pragma once
#include "host/gamepad.h"
#include "host/linux/sdl_host.h"
#include "host/linux/virtual_keys.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

class HostInput {
public:
    HostInput() {
        sdlStart(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD);
        SDL_AddEventWatch(&HostInput::watch,this);
    }
    HostInput(const HostInput&)=delete;
    HostInput& operator=(const HostInput&)=delete;
    ~HostInput() {
        SDL_RemoveEventWatch(&HostInput::watch,this);
        for(const auto& [id,pad]:open_)if(pad)SDL_CloseGamepad(pad);
    }
    // The first connected gamepad, otherwise a disconnected state.
    GamepadState gamepad() {
        const auto pads=gamepads();
        return pads.empty()?GamepadState{}:pads.front();
    }
    // Every connected gamepad, in the order they were connected.
    std::vector<GamepadState> gamepads() {
        SDL_UpdateGamepads();
        int count=0;
        SDL_JoystickID* ids=SDL_GetGamepads(&count);
        std::vector<GamepadState> pads;std::vector<SDL_JoystickID> listed;
        for(int n=0;n<count;++n) {
            SDL_Gamepad*& pad=open_[ids[n]];
            if(!pad)pad=SDL_OpenGamepad(ids[n]);
            if(!pad || !SDL_GamepadConnected(pad))continue;
            pads.push_back(state(pad));listed.push_back(ids[n]);
        }
        SDL_free(ids);
        for(auto it=open_.begin();it!=open_.end();) { // Gone since the last look.
            if(std::find(listed.begin(),listed.end(),it->first)!=listed.end()) {++it;continue;}
            if(it->second)SDL_CloseGamepad(it->second);
            it=open_.erase(it);
        }
        std::lock_guard lock(seen_mutex_);
        listed_=std::move(listed);
        return pads;
    }
    // Sampling between fields: from the first call on, presses of `keys` (virtual-key codes) and of every gamepad's
    // buttons are kept until takeSeen, in gamepads()' order (the pads connected at its last call).
    void sampleBetweenFields(std::vector<std::uint8_t> keys) {
        std::lock_guard lock(seen_mutex_);
        watched_keys_={};
        for(const auto key:keys)watched_keys_[key]=true;
        sampling_=true;
    }
    struct Seen {std::vector<std::uint32_t> pads;std::array<bool,256> keys{};};
    Seen takeSeen() {
        Seen out;
        std::lock_guard lock(seen_mutex_);
        for(const SDL_JoystickID id:listed_) {auto& seen=seen_pads_[id];out.pads.push_back(seen);seen=0;}
        out.keys=seen_keys_;seen_keys_={};
        return out;
    }
    // Whether a key (virtual-key code) is down right now.
    static bool keyDown(std::uint8_t key) {return virtual_keys::down(key);}

private:
    // XInput's trigger threshold (30 of 255) on SDL's trigger range (0 to 32767).
    static constexpr int trigger_threshold=30*32767/255;
    static GamepadState state(SDL_Gamepad* pad) {
        GamepadState s;s.connected=true;
        for(unsigned b=0;b<GamepadState::Count;++b)
            if(const auto button=sdlButton(GamepadState::Button(b));button!=SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(pad,button))s.buttons|=1u<<b;
        if(SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_LEFT_TRIGGER)>trigger_threshold)s.buttons|=1u<<GamepadState::LeftTrigger;
        if(SDL_GetGamepadAxis(pad,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)>trigger_threshold)s.buttons|=1u<<GamepadState::RightTrigger;
        // SDL's axes are signed with down positive; the neutral form is 0..255 with up at 0.
        const auto axis=[&](SDL_GamepadAxis a){return std::uint8_t((int(SDL_GetGamepadAxis(pad,a))+32768)>>8);};
        s.lx=axis(SDL_GAMEPAD_AXIS_LEFTX);s.ly=axis(SDL_GAMEPAD_AXIS_LEFTY);
        s.rx=axis(SDL_GAMEPAD_AXIS_RIGHTX);s.ry=axis(SDL_GAMEPAD_AXIS_RIGHTY);
        return s;
    }
    // The neutral buttons by SDL's names, which name the face buttons by position as well (South is Cross and A).
    static SDL_GamepadButton sdlButton(GamepadState::Button b) {
        switch(b) {
        case GamepadState::South:return SDL_GAMEPAD_BUTTON_SOUTH;
        case GamepadState::East:return SDL_GAMEPAD_BUTTON_EAST;
        case GamepadState::West:return SDL_GAMEPAD_BUTTON_WEST;
        case GamepadState::North:return SDL_GAMEPAD_BUTTON_NORTH;
        case GamepadState::LeftShoulder:return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
        case GamepadState::RightShoulder:return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
        case GamepadState::Back:return SDL_GAMEPAD_BUTTON_BACK;
        case GamepadState::Start:return SDL_GAMEPAD_BUTTON_START;
        case GamepadState::LeftStick:return SDL_GAMEPAD_BUTTON_LEFT_STICK;
        case GamepadState::RightStick:return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
        case GamepadState::Up:return SDL_GAMEPAD_BUTTON_DPAD_UP;
        case GamepadState::Down:return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
        case GamepadState::Left:return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
        case GamepadState::Right:return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
        case GamepadState::Guide:return SDL_GAMEPAD_BUTTON_GUIDE;
        default:return SDL_GAMEPAD_BUTTON_INVALID; // The triggers are axes.
        }
    }
    // Called by SDL as each event is made (on the thread pumping the events).
    static bool SDLCALL watch(void* data,SDL_Event* event) {
        auto& self=*static_cast<HostInput*>(data);
        std::lock_guard lock(self.seen_mutex_);
        if(!self.sampling_)return true;
        switch(event->type) {
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            for(unsigned b=0;b<GamepadState::Count;++b)
                if(sdlButton(GamepadState::Button(b))==SDL_GamepadButton(event->gbutton.button))self.seen_pads_[event->gbutton.which]|=1u<<b;
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if(event->gaxis.value>trigger_threshold) {
                if(event->gaxis.axis==SDL_GAMEPAD_AXIS_LEFT_TRIGGER)self.seen_pads_[event->gaxis.which]|=1u<<GamepadState::LeftTrigger;
                if(event->gaxis.axis==SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)self.seen_pads_[event->gaxis.which]|=1u<<GamepadState::RightTrigger;
            }
            break;
        case SDL_EVENT_KEY_DOWN:
            if(const unsigned key=virtual_keys::fromScancode(event->key.scancode);key && key<256 && self.watched_keys_[key])self.seen_keys_[key]=true;
            break;
        default:break;
        }
        return true;
    }
    std::map<SDL_JoystickID,SDL_Gamepad*> open_;
    std::mutex seen_mutex_;
    bool sampling_=false;
    std::vector<SDL_JoystickID> listed_; // The pads at gamepads()' last call.
    std::map<SDL_JoystickID,std::uint32_t> seen_pads_;
    std::array<bool,256> watched_keys_{},seen_keys_{};
};
