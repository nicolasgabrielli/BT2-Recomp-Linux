// The in-game menu over the running game, as the Tenkaichi 3 port's settings window over its game (the user, 2026-12-05:
// "a menu like Tenkaichi 3's, inside the game, with the game seen behind it"). The game goes on behind it without the
// player's input; the menu is drawn with alpha (MenuRenderer::drawOverGame) and laid over every picture the window shows
// (WindowPresenter::setPanel), so a change of the picture or the effects shows behind it at once. A fight goes on too: the
// game's own pause (Start) stops it first. Used where the window shows the renderer's pictures on the GPU; otherwise, and in
// an online battle, the menu stops the game as before (host/overlay.h).
#pragma once
#include "host/overlay.h"
#include <algorithm>
#include <chrono>
#include <functional>
#include <string>

class LiveOverlay {
public:
    // How much the game is darkened under the whole menu, so its rows stay readable over a bright picture.
    static constexpr double dim=0.45;
    // `show` lays a picture over the game's (an empty one takes it away).
    LiveOverlay(Settings& settings,const std::string& settings_path,ViewerWindow& window,HostInput& input,std::function<void()> applied,
                std::function<void(DisplayFrame)> show)
        :window_(window),host_(window,input),show_(std::move(show)) {
        openGameMenu(host_,settings,settings_path,std::move(applied),result_,"Menu","Back to the game",
                     "The game goes on behind this menu without your input: in a fight, pause it first with Start.");
        host_.begin();
    }
    LiveOverlay(const LiveOverlay&)=delete;
    LiveOverlay& operator=(const LiveOverlay&)=delete;
    ~LiveOverlay() {if(show_)show_({});}

    // Once a field: the menu's keys and buttons, and its picture again after a press or every 100 ms (its highlight
    // pulses). False once the menu closed (result()).
    bool field() {
        const bool pressed=host_.step();
        if(close_after_ms && std::chrono::steady_clock::now()-opened_>=std::chrono::milliseconds(close_after_ms))host_.finished=true;
        if(host_.finished || host_.menu.empty()) {show_({});return false;}
        const auto now=std::chrono::steady_clock::now();
        if(pressed || !drawn_ || now-drawn_at_>=std::chrono::milliseconds(100)) {
            // At the window's size, halved while that is larger than a screen needs (the presenter stretches it).
            auto [width,height]=window_.clientSize();
            while(height>1200) {width/=2;height/=2;}
            if(width && height) {
                DisplayFrame panel=host_.overGame(width,height,dim);
                if(close_after_ms)last_panel=panel;
                show_(std::move(panel));
            }
            drawn_=true;drawn_at_=now;
        }
        return true;
    }
    OverlayResult result() const {return result_;}
    // For the pause test (BT2_PAUSE_TEST): the menu closes by itself after this many milliseconds, and keeps the last
    // picture it laid over the game.
    unsigned close_after_ms=0;DisplayFrame last_panel;
    // `panel` laid over `picture` (both stretched to the picture's size) as the presenter lays it: for the pause test's picture.
    static DisplayFrame over(const DisplayFrame& picture,const DisplayFrame& panel) {
        DisplayFrame out=picture;
        if(!panel.width || !panel.height)return out;
        for(unsigned y=0;y<out.height;++y)for(unsigned x=0;x<out.width;++x) {
            const std::uint32_t p=panel.bgra[std::size_t(y*panel.height/out.height)*panel.width+x*panel.width/out.width];
            const std::uint32_t a=p>>24,g=out.bgra[std::size_t(y)*out.width+x];
            std::uint32_t c=0xFF000000u;
            for(int shift=0;shift<24;shift+=8)c|=std::min(255u,((p>>shift)&255u)+((g>>shift)&255u)*(255u-a)/255u)<<shift;
            out.bgra[std::size_t(y)*out.width+x]=c;
        }
        return out;
    }
    MenuHost& host() {return host_;}

private:
    ViewerWindow& window_;
    MenuHost host_;
    std::function<void(DisplayFrame)> show_;
    OverlayResult result_=OverlayResult::Resume;
    bool drawn_=false;std::chrono::steady_clock::time_point drawn_at_{},opened_=std::chrono::steady_clock::now();
};
