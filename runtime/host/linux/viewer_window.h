// The viewer window on Linux (host/viewer_window.h), an SDL3 window with the Windows window's behaviour: the latest
// picture in the client area at the largest integer scale that fits (pixel-exact; windows only) or at the largest size
// of the picture's proportions that fits (the whole screen always), centred on black; 16:9 in widescreen; a size that
// is a multiple of 640 x 448 or the whole screen without a border; a status text in the corner. Events are pumped by
// the caller at each presentation; closing the window sets closed().
// With a presenter (host/window_presenter.h) the GPU draws the window through a Vulkan surface; without one (the
// launcher, BT2_VIEWER_GDI) the processor's pictures are copied into the window's own surface. A window made for one
// way is made again when a presenter comes or goes.
// BT2_WINDOW_SHOWN_FD=<descriptor> (set by the launcher, runtime/game/game_main.cpp): a byte is written there when the
// window first shows, so the launcher hides its own window as the game's appears (Windows' launcher looks for the
// game's window among the desktop's instead).
#pragma once
#include "host/display_frame.h"
#include "host/window_presenter.h"
#include "host/linux/font_rasterizer.h"
#include "host/linux/sdl_host.h"
#include "host/program_path.h"
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

class ViewerWindow {
public:
    enum class Scaling {Integer,Stretch};
    struct Point {int x=0,y=0;};
    explicit ViewerWindow(Scaling scaling=Scaling::Integer):scaling_(scaling) {}
    ViewerWindow(const ViewerWindow&)=delete;
    ViewerWindow& operator=(const ViewerWindow&)=delete;
    ~ViewerWindow() {destroy();}
    void present(const DisplayFrame& frame,unsigned flip) {
        present(covered_?cover_:frame,"BT2 Recomp - frame "+std::to_string(flip)+(frame.unwritten?" (unwritten pixels)":""));
    }
    // While covered the game's pictures are shown as black (the status line stays): quick start passes the logos, the
    // films and the title unseen (probe/quick_start.h). Menus drawn by the port are not covered.
    void setCovered(bool covered) {
        covered_=covered;
        if(covered && cover_.bgra.empty()) {cover_.width=640;cover_.height=448;cover_.bgra.assign(std::size_t(640)*448,0xFF000000u);}
    }
    bool covered() const {return covered_;}
    void present(const DisplayFrame& frame,const std::string& title) {
        if(closed_)return;
        if(!window_)create();
        setTitle(title);
        if(presenter_) {showOnGpu(&frame,frame.width,frame.height);pump();return;}
        frame_=frame;
        paint();
        pump();
    }
    // The renderer's picture, presented no earlier than `at` (WindowPresenter::presentAt).
    void presentRendererAt(unsigned width,unsigned height,unsigned flip,std::chrono::steady_clock::time_point at) {
        if(presenter_)presenter_->presentAt(at);
        presentRenderer(width,height,flip);
    }
    // The renderer's last scanout (width x height), shown by the presenter.
    void presentRenderer(unsigned width,unsigned height,unsigned flip) {
        if(closed_)return;
        if(picture_limit_) { // The frame rate limit: a picture sooner than its share of a second after the last is not shown.
            const auto now=std::chrono::steady_clock::now();
            if(now-last_picture_<std::chrono::duration<double>(0.97/picture_limit_)) {pump();return;}
            last_picture_=now;
        }
        if(!presenter_)throw std::runtime_error("Viewer: the renderer's picture needs a GPU presenter");
        if(!window_)create();
        setTitle("BT2 Recomp - frame "+std::to_string(flip));
        if(covered_)showOnGpu(&cover_,cover_.width,cover_.height);else showOnGpu(nullptr,width,height);
        pump();
    }
    // The renderer's pictures (width x height) shown from other threads: their window, placement and status line as
    // presentRenderer would give them, without presenting one (WindowPresenter::setLayout).
    void refreshLayout(unsigned width,unsigned height) {
        if(closed_ || !presenter_ || !window_)return;
        const auto [client_width,client_height]=clientSize();
        if((SDL_GetWindowFlags(window_)&SDL_WINDOW_MINIMIZED) || !width || !height)return;
        const auto at=placement(int(client_width),int(client_height),width,height);
        if(status_!=status_drawn_) {status_drawn_=status_;status_image_=drawStatus(status_);}
        presenter_->setLayout(window_,at,client_width,client_height,at.width%int(width) || at.height%int(height),status_image_,
            {at.x+6,at.y+4,int(status_image_.width),int(status_image_.height)});
        pump();
    }
    // Fast forward or fast loading (WindowPresenter::freeRun).
    void setFreeRun(bool free_run) {if(presenter_)presenter_->freeRun(free_run);}
    void setPresenter(WindowPresenter* presenter) {
        if(window_ && bool(presenter)!=vulkan_)destroy(); // Made again for the other way at the next picture.
        presenter_=presenter;
    }
    bool gpuPresented() const {return presenter_!=nullptr;}
    void setScaling(Scaling scaling) {scaling_=scaling;}
    // The picture's shape on the screen (the aspect ratio game patches give the game, ee/game_patches.h); 0 x 0: the
    // picture's own.
    void setAspect(unsigned width,unsigned height) {
        if(width==aspect_width_ && height==aspect_height_)return;
        aspect_width_=width;aspect_height_=height;
        if(window_)applyLayout();
    }
    // The pictures shown at the game's own shape within the wider window, with bars at the sides (the setting "Menus":
    // 4:3 for menus, films and loading screens; In proportion for films and loading pictures); the window keeps its size.
    void setGameShape(bool on) {game_shape_=on;}
    // Pictures of the game shown at most per second (the setting "Frame rate limit"; 0: every one).
    void setPictureLimit(unsigned per_second) {picture_limit_=per_second;}
    // The settings "VSync" and "Variable refresh rate" for the pictures shown on the GPU (WindowPresenter::setVsync).
    void setVsync(unsigned mode,bool variable_refresh) {if(presenter_)presenter_->setVsync(mode,variable_refresh);}
    // The bars beside a narrower picture filled with it, blurred (the setting "Menus: 4:3, blurred sides").
    void setSideFill(bool on) {if(presenter_)presenter_->setSideFill(on);}
    // The setting "Upscaling" (WindowPresenter::setUpscaler).
    void setUpscaler(unsigned upscaler) {if(presenter_)presenter_->setUpscaler(upscaler);}
    void setStatus(std::string text) {status_=std::move(text);} // Drawn in the top left corner; empty for none.
    // The status line changed while no picture comes (the game waits): shown at once over the last picture.
    void showStatusNow(std::string text) {
        status_=std::move(text);
        if(presenter_ && window_) {status_drawn_=status_;status_image_=drawStatus(status_);presenter_->showAgain(status_image_);}
        else if(window_)paint();
        pump();
    }
    // The multiple of 640 x 448 nearest to the screen the window is on (the main screen before it exists): the largest
    // that fits, or one more when that is closer, which cuts a little off the picture's edges.
    unsigned largestScale() const {
        const auto [width,height]=screenSize();
        return nearestScale(int(width),int(height),int(pictureWidth(640,448)),448);
    }
    // The size in pixels of the screen the window is on (the main screen before it exists): the aspect ratio "Screen".
    std::pair<unsigned,unsigned> screenSize() const {
        sdlStart(SDL_INIT_VIDEO);
        const SDL_DisplayID display=window_?SDL_GetDisplayForWindow(window_):SDL_GetPrimaryDisplay();
        unsigned width=1920,height=1080;
        if(const SDL_DisplayMode* mode=display?SDL_GetDesktopDisplayMode(display):nullptr) {
            width=unsigned(float(mode->w)*std::max(mode->pixel_density,1.0f));height=unsigned(float(mode->h)*std::max(mode->pixel_density,1.0f));
        }
        return {width,height};
    }
    // The refresh rate of the screen the window is on, in whole hertz (rounded down; 0 when unknown).
    unsigned screenRefresh() const {
        sdlStart(SDL_INIT_VIDEO);
        const SDL_DisplayID display=window_?SDL_GetDisplayForWindow(window_):SDL_GetPrimaryDisplay();
        const SDL_DisplayMode* mode=display?SDL_GetDesktopDisplayMode(display):nullptr;
        return mode && mode->refresh_rate>0?unsigned(mode->refresh_rate):0;
    }
    // The window's size as a multiple of 640 x 448, or the whole screen without a border.
    void setLayout(unsigned scale,bool fullscreen) {
        if(scale==scale_ && fullscreen==fullscreen_)return;
        scale_=scale;fullscreen_=fullscreen;
        if(window_)applyLayout();
    }
    // The height the picture takes in the window when it fills it at its proportions (the renderer picks its scanout's
    // resolution by it).
    unsigned fittedHeight() const {
        const auto [width,height]=clientSize();
        return std::min<unsigned>(height,unsigned(std::uint64_t(width)*448/pictureWidth(640,448)));
    }
    // Its width so (the renderer's scanout magnifies the game's 640 columns by it).
    unsigned fittedWidth() const {
        const auto [width,height]=clientSize();
        return std::min<unsigned>(width,unsigned(std::uint64_t(height)*pictureWidth(640,448)/448));
    }
    // The client area in pixels (640 x 448 times the scale before the window exists).
    std::pair<unsigned,unsigned> clientSize() const {
        int width=int(pictureWidth(640*scale_,448*scale_)),height=int(448*scale_);
        if(window_)SDL_GetWindowSizeInPixels(window_,&width,&height);
        return {unsigned(std::max(width,1)),unsigned(std::max(height,1))};
    }
    void pump() {
        SDL_Event event;
        while(SDL_PollEvent(&event))handle(event);
    }
    void waitUntilClosed() {
        SDL_Event event;
        while(window_ && !closed_)if(SDL_WaitEventTimeout(&event,100))handle(event);
    }
    bool closed() const {return closed_;}
    bool focused() const {return window_ && (SDL_GetWindowFlags(window_)&SDL_WINDOW_INPUT_FOCUS);} // Input is taken only then.
    // Brings the window forward where the desktop allows it, and asks for attention until it has the focus (an online
    // battle connected while the player was in a chat).
    void attention() {
        if(!window_ || focused())return;
        SDL_RaiseWindow(window_);
        SDL_FlashWindow(window_,SDL_FLASH_UNTIL_FOCUSED);
    }
    bool opened() const {return window_!=nullptr;}
    SDL_Window* handle() const {return window_;} // For the clipboard (host/clipboard.h).
    // The launcher's window while the game runs (runtime/game/game_main.cpp): hidden once the game's window is up,
    // shown again when the player comes back to the launcher.
    void setVisible(bool visible) {
        if(!window_)return;
        if(visible) {SDL_ShowWindow(window_);SDL_RaiseWindow(window_);} else SDL_HideWindow(window_);
    }
    // The window's top left corner on the screen, for the next window to open in the same place.
    std::optional<Point> position() const {
        Point at;
        if(!window_ || !SDL_GetWindowPosition(window_,&at.x,&at.y))return std::nullopt;
        return at;
    }

private:
    Scaling scaling_;SDL_Window* window_=nullptr;bool vulkan_=false,closed_=false;DisplayFrame frame_;
    unsigned scale_=2;bool fullscreen_=false,game_shape_=false;unsigned aspect_width_=0,aspect_height_=0;std::string title_,status_;
    WindowPresenter* presenter_=nullptr;
    unsigned picture_limit_=0;std::chrono::steady_clock::time_point last_picture_{};
    std::string status_drawn_;DisplayFrame status_image_; // The status text as a picture, for the presenter.
    bool covered_=false;DisplayFrame cover_; // setCovered: black at the game's size.

    void setTitle(const std::string& title) {if(title!=title_) {title_=title;SDL_SetWindowTitle(window_,title.c_str());}}
    // Where a picture of width x height goes in a client area: in a window with integer scaling, whole multiples of its
    // shown size; otherwise (the whole screen, scaling off, or a picture larger than the window) the largest size of its
    // shown proportions that fits; centred.
    WindowPresenter::Rect placement(int client_width,int client_height,unsigned width,unsigned height) const {
        const int shown_width=int(shownWidth(width,height)),shown_height=int(height);
        // In widescreen the width of a multiple is 16:9 of its height, so a super-sampled picture (1280 x 896) fills the
        // same window as the game's (640 x 448) at half the multiple.
        const int scale=client_height/shown_height;
        int w,h;
        if(scaling_==Scaling::Integer && !fullscreen_ && scale>=1 && int(shownWidth(width,height))<=client_width) {
            int fitting=scale;
            while(fitting>1 && int(shownWidth(width*fitting,height*fitting))>client_width)--fitting;
            w=int(shownWidth(width*fitting,height*fitting));h=shown_height*fitting;
        } else if(std::int64_t(client_width)*shown_height<=std::int64_t(client_height)*shown_width) {
            w=std::max(1,client_width);h=std::max(1,int(std::int64_t(client_width)*shown_height/shown_width));
        } else {
            h=std::max(1,client_height);w=std::max(1,int(std::int64_t(client_height)*shown_width/shown_height));
        }
        return {(client_width-w)/2,(client_height-h)/2,w,h};
    }
    void showOnGpu(const DisplayFrame* frame,unsigned width,unsigned height) {
        const auto [client_width,client_height]=clientSize();
        if((SDL_GetWindowFlags(window_)&SDL_WINDOW_MINIMIZED) || !width || !height)return;
        const auto at=placement(int(client_width),int(client_height),width,height);
        if(status_!=status_drawn_) {status_drawn_=status_;status_image_=drawStatus(status_);}
        // Whole multiples keep pixels as blocks; any other stretch (widescreen, scaling off) is filtered.
        const bool smooth=at.width%int(width) || at.height%int(height);
        presenter_->show(window_,frame,at,client_width,client_height,smooth,status_image_,
            {at.x+6,at.y+4,int(status_image_.width),int(status_image_.height)});
    }
    // The status text (yellow on black), as a picture.
    static DisplayFrame drawStatus(const std::string& text) {
        DisplayFrame image;
        if(text.empty())return image;
        static font_rasterizer::Font font(13); // About the size of the Windows window's default type.
        const auto characters=font_rasterizer::decodeUtf8(text);
        image.width=unsigned(std::max(font.width(characters),1));image.height=unsigned(std::max(font.height(),1));
        image.bgra.assign(std::size_t(image.width)*image.height,0xFF000000u);
        font.draw(image.bgra.data(),image.width,image.height,0,0,characters,0x00FFFF00u);
        return image;
    }
    // The shown width of a picture: its own (one pixel for one pixel at scale 1), or 16:9 of its height.
    unsigned pictureWidth(unsigned width,unsigned height) const {return aspect_height_?(height*aspect_width_+aspect_height_/2)/aspect_height_:width;}
    // Where it is placed: the game's own shape while setGameShape is on (the window keeps its size, bars at the sides).
    unsigned shownWidth(unsigned width,unsigned height) const {return game_shape_?width:pictureWidth(width,height);}
    static unsigned nearestScale(int width,int height,int picture_width,int picture_height) {
        // The tighter of the two directions, rounded to the nearest whole number.
        const bool by_width=std::int64_t(width)*picture_height<=std::int64_t(height)*picture_width;
        const int have=by_width?width:height,unit=by_width?picture_width:picture_height;
        return unsigned(std::max(1,(have+unit/2)/unit));
    }
    // A size in pixels as the window's size in the desktop's units (a scaled desktop counts larger pixels).
    int units(int pixels) const {
        const float density=window_?SDL_GetWindowPixelDensity(window_):1.0f;
        return std::max(1,int(pixels/(density>0?density:1.0f)+0.5f));
    }
    void applyLayout() {
        if(fullscreen_) {SDL_SetWindowFullscreen(window_,true);return;} // The desktop's mode: the whole screen, no border.
        SDL_SetWindowFullscreen(window_,false);
        SDL_SetWindowSize(window_,units(int(pictureWidth(640*scale_,448*scale_))),units(int(448*scale_)));
    }
    void create() {
        sdlStart(SDL_INIT_VIDEO);
        vulkan_=presenter_!=nullptr;
        const SDL_PropertiesID properties=SDL_CreateProperties();
        SDL_SetStringProperty(properties,SDL_PROP_WINDOW_CREATE_TITLE_STRING,"BT2 Recomp");
        SDL_SetNumberProperty(properties,SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER,int(pictureWidth(640*scale_,448*scale_)));
        SDL_SetNumberProperty(properties,SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER,int(448*scale_));
        SDL_SetBooleanProperty(properties,SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN,true);
        SDL_SetBooleanProperty(properties,SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN,true);
        SDL_SetBooleanProperty(properties,SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN,vulkan_);
        // BT2_WINDOW_AT=<x>,<y>: where the launcher's window was, so the game's opens in its place (and on its screen, which
        // a fullscreen window then fills). Desktops that place windows themselves (Wayland's) leave it to them.
        if(const char* at=std::getenv("BT2_WINDOW_AT")) {
            int ax=0,ay=0;
            if(std::sscanf(at,"%d,%d",&ax,&ay)==2) {
                SDL_SetNumberProperty(properties,SDL_PROP_WINDOW_CREATE_X_NUMBER,ax);
                SDL_SetNumberProperty(properties,SDL_PROP_WINDOW_CREATE_Y_NUMBER,ay);
            }
        }
        window_=SDL_CreateWindowWithProperties(properties);
        SDL_DestroyProperties(properties);
        if(!window_)throw std::runtime_error(std::string("Viewer window creation failed: ")+SDL_GetError());
        title_="BT2 Recomp";
        setIcon();
        // On a scaled desktop the window is made the size in pixels the picture needs.
        if(SDL_GetWindowPixelDensity(window_)!=1.0f)applyLayout();
        else if(fullscreen_)applyLayout();
        SDL_ShowWindow(window_);
        if(const char* shown=std::getenv("BT2_WINDOW_SHOWN_FD")) {
            const int descriptor=std::atoi(shown);
            if(descriptor>2) {const char byte=1;(void)!::write(descriptor,&byte,1);::close(descriptor);}
            unsetenv("BT2_WINDOW_SHOWN_FD"); // Once.
        }
    }
    // The program's icon (assets next to it, copied by the build from assets/icons/): the launcher's for bt2-launcher,
    // the game's for the others. Desktops that take icons from the desktop entry (Wayland's) use that one instead.
    void setIcon() {
        try {
            const auto program=programPath();
            const auto icon=program.parent_path()/"assets"/(program.filename()=="bt2-launcher"?"bt2-launcher.png":"bt2-game.png");
            if(SDL_Surface* picture=SDL_LoadPNG(icon.string().c_str())) {SDL_SetWindowIcon(window_,picture);SDL_DestroySurface(picture);}
        } catch(const std::exception&) {} // No icon.
    }
    void destroy() {
        if(window_)SDL_DestroyWindow(window_);
        window_=nullptr;
    }
    void handle(const SDL_Event& event) {
        if(event.type==SDL_EVENT_QUIT) {closed_=true;destroy();return;}
        if(!window_ || event.window.windowID!=SDL_GetWindowID(window_))return;
        switch(event.type) {
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:closed_=true;destroy();break;
        case SDL_EVENT_WINDOW_EXPOSED:case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:if(!presenter_)paint();break;
        default:break;
        }
    }
    // The processor's picture into the window's surface: black borders around it, then the status text.
    void paint() {
        if(!window_ || vulkan_)return;
        SDL_Surface* surface=SDL_GetWindowSurface(window_);
        if(!surface)return;
        if(frame_.bgra.empty()) {SDL_FillSurfaceRect(surface,nullptr,0);SDL_UpdateWindowSurface(window_);return;}
        const auto at=placement(surface->w,surface->h,frame_.width,frame_.height);
        // Black only the borders around the frame: clearing the whole client area first makes a picture flicker.
        const SDL_Rect borders[4]={{0,0,surface->w,at.y},{0,at.y+at.height,surface->w,surface->h-at.y-at.height},
                                   {0,at.y,at.x,at.height},{at.x+at.width,at.y,surface->w-at.x-at.width,at.height}};
        for(const auto& border:borders)if(border.w>0 && border.h>0)SDL_FillSurfaceRect(surface,&border,0);
        // Pixels are copied, also where the stretch is not a whole multiple (widescreen, scaling off), as Windows does.
        if(SDL_Surface* picture=SDL_CreateSurfaceFrom(int(frame_.width),int(frame_.height),SDL_PIXELFORMAT_XRGB8888,frame_.bgra.data(),int(frame_.width*4))) {
            const SDL_Rect to{at.x,at.y,at.width,at.height};
            SDL_BlitSurfaceScaled(picture,nullptr,surface,&to,SDL_SCALEMODE_NEAREST);
            SDL_DestroySurface(picture);
        }
        if(!status_.empty()) {
            DisplayFrame status=drawStatus(status_);
            if(SDL_Surface* text=SDL_CreateSurfaceFrom(int(status.width),int(status.height),SDL_PIXELFORMAT_XRGB8888,status.bgra.data(),int(status.width*4))) {
                SDL_Rect to{at.x+6,at.y+4,int(status.width),int(status.height)};
                SDL_BlitSurface(text,nullptr,surface,&to);
                SDL_DestroySurface(text);
            }
        }
        SDL_UpdateWindowSurface(window_);
    }
};
