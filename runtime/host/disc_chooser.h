// The launcher's "Choose disc image" (docs/plans/launcher/LINUX_RELEASE_PLAN.md, Setup): the player picks their disc
// image with the desktop's own file dialog; it is checked to be the game this port was built from (the executable on
// it, by size and hash: runtime/ee/guest_image.h) and put into the data folder, where the launcher finds disc images:
// a hard link when the image is on the same drive (no copy, no space), otherwise a symbolic link to it.
// Linux only (SDL3's dialog, which uses the desktop's portal, zenity or kdialog). Windows keeps the data folder as the
// way in (the launcher plan's choice): available() is false there and the launcher does not offer the entry.
#pragma once
#include "ee/guest_image.h"
#include "host/utf8.h"
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#ifndef _WIN32
#include "host/linux/sdl_host.h"
#include <atomic>
#include <chrono>
#include <thread>
#endif

namespace disc_chooser {
// The image's check: empty when it holds this port's game, else why not.
inline std::string problem(const std::filesystem::path& image) {
    try {gameExecutableFromDisc(image.string());return {};} catch(const std::exception& error) {return error.what();}
}
// Puts a checked image into `data` under its own name (an existing file of that name is kept, the image counts as
// placed when it is the same file); returns the name the data folder lists it by.
inline std::string place(const std::filesystem::path& image,const std::filesystem::path& data) {
    std::error_code error;
    const auto target=data/image.filename();
    if(std::filesystem::exists(target,error)) {
        if(std::filesystem::equivalent(target,image,error))return utf8(image.filename());
        throw std::runtime_error("The data folder already holds another file named "+utf8(image.filename()));
    }
    std::filesystem::create_hard_link(image,target,error);
    if(error) {error.clear();std::filesystem::create_symlink(std::filesystem::absolute(image),target,error);}
    if(error)throw std::runtime_error("Cannot put the disc image into "+utf8(data)+": "+error.message());
    return utf8(image.filename());
}
#ifdef _WIN32
inline bool available() {return false;}
template<class Pump> std::optional<std::filesystem::path> choose(void*,Pump) {return std::nullopt;}
#else
inline bool available() {return true;}
// Opens the desktop's file dialog over `window` and waits for the player's choice, calling `pump` (the window's events)
// meanwhile; nothing when the dialog was cancelled or could not open.
template<class Pump> std::optional<std::filesystem::path> choose(SDL_Window* window,Pump pump) {
    struct Result {std::atomic<bool> done{false};std::optional<std::filesystem::path> path;} result;
    static const SDL_DialogFileFilter filters[]{{"PS2 disc image (.iso)","iso;ISO"}};
    const char* home=std::getenv("HOME");
    SDL_ShowOpenFileDialog([](void* data,const char* const* files,int) {
        auto& r=*static_cast<Result*>(data);
        if(files && files[0])r.path=pathFromUtf8(files[0]);
        r.done=true;
    },&result,window,filters,1,home,false);
    while(!result.done) {pump();std::this_thread::sleep_for(std::chrono::milliseconds(15));}
    return result.path;
}
#endif
}
