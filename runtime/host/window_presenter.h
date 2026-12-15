// Showing pictures in the viewer window on the GPU (gs/gpu/gpu_gs_backend.h) instead of with GDI:
// the renderer's picture goes to the window without being read back to the processor, and a stretch
// is filtered on the GPU (docs/plans/ee/PERFORMANCE_PLAN.md, presenting without readback).
#pragma once
#include "host/display_frame.h"
#include <chrono>

class WindowPresenter {
public:
    struct Rect {int x=0,y=0,width=0,height=0;};
    virtual ~WindowPresenter()=default;
    // Shows a picture in the window's client area (client_width x client_height), black around it:
    // `frame` (a picture drawn by the processor, such as a menu), or with nullptr the renderer's last
    // scanout. `smooth`: filtered scaling, else each pixel a block. `status` (may be empty) is drawn
    // one pixel for one at `status_at`'s corner.
    virtual void show(void* window,const DisplayFrame* frame,Rect at,unsigned client_width,unsigned client_height,bool smooth,
                      const DisplayFrame& status,Rect status_at)=0;
    // The next picture shown is presented no earlier than `at` (a picture scheduled a field ahead, while the
    // game goes on). Presenters that show at once ignore it.
    virtual void presentAt(std::chrono::steady_clock::time_point) {}
    // The pictures shown from now on come from a run not held at the game's pace (fast forward, fast loading):
    // presented as soon as they are ready, with nothing about their timing kept for the paced ones.
    virtual void freeRun(bool) {}
    // The setting "VSync" (0 the port's choice, 1 wait for the display's refresh, 2 do not): from the next picture.
    virtual void setVsync(unsigned,bool) {}
    // The in-game menu over the running game (host/live_overlay.h): a picture with alpha, its colour premultiplied, laid
    // over every picture shown from now on, stretched over the window; an empty one takes it away. Presenters that cannot
    // lay one over ignore it.
    virtual void setPanel(DisplayFrame /*panel*/) {}
    // The bars beside a picture narrower than the window filled with the picture itself, widened, blurred and darkened
    // (gs/gpu/present_sides.h), instead of black.
    virtual void setSideFill(bool /*on*/) {}
    // The setting "Upscaling" (Settings::upscaling): 0 Lanczos-2, 1 FSR 1 where the picture is enlarged.
    virtual void setUpscaler(unsigned /*upscaler*/) {}
    // The last picture presented again with another status line (the game stands still and the line says why).
    // False when there is none or a newer picture is on its way.
    virtual bool showAgain(const DisplayFrame& /*status*/) {return false;}
};
