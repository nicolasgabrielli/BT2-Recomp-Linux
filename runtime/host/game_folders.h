// The game's folders next to its programs (docs/plans/launcher/LAUNCHER_PLAN.md): `data` holds the
// disc image, `saves` the memory cards. They are made when missing (the first start) and never
// replaced or emptied: what the player put there stays. The launcher lists what it finds in them each
// time a screen is opened, so a disc image or a card moved in while it runs shows up.
#pragma once
#include "host/settings.h"
#include "host/utf8.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

struct GameFolders {
    std::filesystem::path data,saves,assets; // assets: the launcher's pictures, copied there by the build.
    std::filesystem::path textures;          // HD texture packs, in data (docs/plans/graphics/HD_TEXTURES_PLAN.md).
    explicit GameFolders(const std::filesystem::path& program_folder)
        :data(program_folder/"data"),saves(program_folder/"saves"),assets(program_folder/"assets"),textures(data/"textures") {}
    std::filesystem::path logo() const {return assets/"logo.png";}
    // A player's copy of the game. On Linux every copy (installed, unpacked elsewhere, built in the repository) keeps its
    // memory cards in one place, $XDG_DATA_HOME/bt2-recomp/saves (~/.local/share/bt2-recomp/saves, where the installed
    // game is), so a save made in one is there in the others (the user's report of 2026-12-05: a save "lost" when they
    // started another copy, which had its own card). BT2_SAVES_FOLDER names another folder. On Windows a copy keeps its
    // cards next to its programs, as before.
    static GameFolders forPlayer(const std::filesystem::path& program_folder) {
        GameFolders folders(program_folder);
        if(const char* chosen=std::getenv("BT2_SAVES_FOLDER"))folders.saves=pathFromUtf8(chosen);
#ifndef _WIN32
        else if(const char* data_home=std::getenv("XDG_DATA_HOME");data_home && *data_home)folders.saves=std::filesystem::path(data_home)/"bt2-recomp"/"saves";
        else if(const char* home=std::getenv("HOME");home && *home)folders.saves=std::filesystem::path(home)/".local"/"share"/"bt2-recomp"/"saves";
#endif
        return folders;
    }

    // Makes the folders that are missing; returns whether any was made. Existing folders and their
    // files are left as they are.
    bool create() const {
        bool made=false;
        for(const auto& folder:{data,saves,textures}) {
            std::error_code error;
            if(std::filesystem::is_directory(folder,error))continue;
            if(std::filesystem::exists(folder,error))throw std::runtime_error("Not a folder: "+utf8(folder)+" (the game keeps its files there)");
            std::filesystem::create_directories(folder,error); // The shared saves folder's parents too (forPlayer).
            if(error)throw std::runtime_error("Cannot make the folder "+utf8(folder));
            made=true;
        }
        return made;
    }

    // The disc images in `data` (file names of .iso files), sorted.
    std::vector<std::string> discImages() const {return names(data,false,{".iso"});}
    // The memory cards in `saves`: each folder is a card (one folder per save in it), sorted.
    std::vector<std::string> cards() const {return names(saves,true,{});}
    // Card image files in `saves` that the game cannot use yet (8 MB raw images of other programs).
    std::vector<std::string> cardImages() const {return names(saves,false,{".ps2",".mcd",".mcr",".mc2",".bin",".vmc"});}

    // The disc image the settings name, when it is a file in `data`; empty otherwise.
    std::filesystem::path disc(const Settings& settings) const {
        if(settings.disc.empty() || !plainName(settings.disc))return {};
        const auto path=data/pathFromUtf8(settings.disc);
        std::error_code error;
        return std::filesystem::is_regular_file(path,error)?path:std::filesystem::path{};
    }
    // The card the settings name, when it is a folder in `saves`; empty otherwise.
    std::filesystem::path card(const Settings& settings) const {
        if(settings.memory_card.empty() || !plainName(settings.memory_card))return {};
        const auto path=saves/pathFromUtf8(settings.memory_card);
        std::error_code error;
        return std::filesystem::is_directory(path,error)?path:std::filesystem::path{};
    }
    // The HD texture pack: the first folder in `textures` (in name order) that holds a `replacements`
    // folder, as PCSX2's packs do, or `textures` itself when it holds one; empty when there is none.
    // A pack unpacked into a folder of its own name one or two levels deeper (an archive extracted into a folder named
    // after it: textures/<pack>/<pack>/replacements) is found too; the shallowest wins, then name order. Without this
    // such a pack was passed over silently and the game ran with no HD textures (the user's fresh release folder,
    // 2026-11-12).
    std::filesystem::path texturePack() const {
        std::error_code error;
        std::vector<std::filesystem::path> level{textures};
        for(unsigned depth=0;depth<=3 && !level.empty();++depth) {
            std::vector<std::filesystem::path> next;
            for(const auto& folder:level) {
                if(std::filesystem::is_directory(folder/"replacements",error))return folder;
                for(const auto& name:names(folder,true,{}))next.push_back(folder/pathFromUtf8(name));
            }
            level=std::move(next);
        }
        return {};
    }
    // Ready to play without the launcher: the settings name a disc image that is in `data`.
    bool configured(const Settings& settings) const {return !disc(settings).empty();}

    // Makes a new, empty card ("Card N" with the lowest number not taken) and returns its name.
    std::string newCard() const {
        std::error_code error;
        for(unsigned n=1;;++n) {
            const std::string name="Card "+std::to_string(n);
            if(std::filesystem::exists(saves/name,error))continue;
            std::filesystem::create_directories(saves/name,error);
            if(error)throw std::runtime_error("Cannot make the card folder "+utf8(saves/name));
            return name;
        }
    }

    // On the first start (the saves folder was just made): the cards of the older card folder
    // (user/memcards) are copied in, so the card in use stays; nothing there is moved or changed, and
    // nothing in saves is replaced. Returns how many cards were copied.
    unsigned copyCardsFrom(const std::filesystem::path& older) const {
        unsigned copied=0;std::error_code error;
        for(std::filesystem::directory_iterator it(older,error),end;!error && it!=end;it.increment(error)) {
            std::error_code kind;
            if(!it->is_directory(kind) || std::filesystem::exists(saves/it->path().filename(),kind))continue;
            std::error_code failed;
            std::filesystem::copy(it->path(),saves/it->path().filename(),std::filesystem::copy_options::recursive,failed);
            if(!failed)++copied;
        }
        return copied;
    }

    // The cards of another copy's saves folder (`other`, its own before forPlayer) brought into this one, once: a card
    // whose name is free is copied under it; one whose name is taken by a card with other contents is copied as
    // "<name> (copy)" (or "(copy 2)"...), so no save is hidden; an identical one is left. Nothing in `other` is changed but a
    // note saying where its cards went, which also keeps them from being brought in again. Returns how many were copied.
    unsigned gatherCardsFrom(const std::filesystem::path& other) const {
        std::error_code error;
        const auto note=other/"Cards moved.txt";
        if(std::filesystem::equivalent(other,saves,error) || !std::filesystem::is_directory(other,error) || std::filesystem::exists(note,error))return 0;
        unsigned copied=0,cards=0;
        for(std::filesystem::directory_iterator it(other,error),end;!error && it!=end;it.increment(error)) {
            std::error_code kind;
            if(!it->is_directory(kind))continue;
            ++cards;
            const auto name=it->path().filename();
            auto target=saves/name;
            if(std::filesystem::exists(target,kind)) {
                if(sameFiles(it->path(),target))continue;
                for(unsigned n=1;;++n) {
                    target=saves/pathFromUtf8(utf8(name)+(n==1?std::string(" (copy)"):" (copy "+std::to_string(n)+")"));
                    if(!std::filesystem::exists(target,kind))break;
                    if(sameFiles(it->path(),target)) {target.clear();break;}
                }
                if(target.empty())continue;
            }
            std::error_code failed;
            std::filesystem::copy(it->path(),target,std::filesystem::copy_options::recursive,failed);
            if(!failed)++copied;
        }
        if(cards)std::ofstream(note)<<"The memory cards are now kept in "<<utf8(saves)<<"\n(this folder's cards were copied there; these copies are no longer used).\n";
        return copied;
    }
    // Whether two folders hold the same files with the same contents.
    static bool sameFiles(const std::filesystem::path& a,const std::filesystem::path& b) {
        auto list=[](const std::filesystem::path& root) {
            std::vector<std::pair<std::string,std::string>> files;std::error_code error;
            for(std::filesystem::recursive_directory_iterator it(root,error),end;!error && it!=end;it.increment(error)) {
                std::error_code kind;
                if(!it->is_regular_file(kind))continue;
                std::ifstream in(it->path(),std::ios::binary);
                files.emplace_back(utf8(std::filesystem::relative(it->path(),root,kind)),std::string(std::istreambuf_iterator<char>(in),{}));
            }
            std::sort(files.begin(),files.end());
            return files;
        };
        return list(a)==list(b);
    }

    // A file or folder name without a folder part.
    static bool plainName(const std::string& name) {
        return name!="." && name!=".." && name.find_first_of("/\\:")==std::string::npos;
    }

private:
    static std::vector<std::string> names(const std::filesystem::path& folder,bool folders,std::initializer_list<const char*> extensions) {
        std::vector<std::string> found;std::error_code error;
        for(std::filesystem::directory_iterator it(folder,error),end;!error && it!=end;it.increment(error)) {
            std::error_code kind;
            if(folders) {if(it->is_directory(kind))found.push_back(utf8(it->path().filename()));continue;}
            if(!it->is_regular_file(kind))continue;
            auto extension=utf8(it->path().extension());
            for(auto& c:extension)c=char(std::tolower(static_cast<unsigned char>(c)));
            if(std::any_of(extensions.begin(),extensions.end(),[&](const char* e){return extension==e;}))found.push_back(utf8(it->path().filename()));
        }
        std::sort(found.begin(),found.end());
        return found;
    }
};
