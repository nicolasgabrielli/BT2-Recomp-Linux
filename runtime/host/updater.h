// The updater (docs/plans/launcher/LINUX_RELEASE_PLAN.md, Phase 3): once per start the launcher asks GitHub for this
// fork's newest release; a newer one is offered on the launcher's first screen. On the player's word it is downloaded
// into the program's folder (update/), its signature checked against the release key compiled in (host/release_key.h),
// unpacked, and on "Restart now" the program's files are swapped for the new ones (the old ones kept as "<name>.old"
// until the next start, and put back when a swap fails) and the launcher starts again. The disc, the saves, the settings
// and texture packs are never touched: they are not among the program's files.
// Only a release (an installed or unpacked package, its version a tag) updates itself; a build in the repository never
// does. Linux only for now (this fork's releases): Windows reports Off. Downloads go through the system's curl and the
// archive is unpacked by its tar, both on every Linux desktop.
#pragma once
#include "host/release_check.h"
#include "host/release_key.h"
#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <fcntl.h>
#include <spawn.h>
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

class Updater {
public:
    enum class State {Off,Checking,UpToDate,Available,Downloading,Ready,Failed};
    // The program's files, as a release package holds them (tools/build/package.py, install.sh).
    static constexpr const char* program_files[]{"bt2-game","bt2-launcher","bt2-entry-probe","lib","assets","README.txt","SAVES.txt",
                                                 "ONLINE-SETUP.txt","LICENSE.txt","THIRD-PARTY-NOTICES.txt","SOURCE.txt","install.sh"};
    static constexpr const char* archive_suffix="-linux-x64.tar.gz";

    // `folder`: the release's folder (the programs'); `version`: this build's (git describe); `repository`: "<owner>/<name>"
    // on GitHub; `key`: the release key (tests give their own). Checks on a thread of its own when it may (Linux, a release
    // build, a key, a repository, `check`). BT2_UPDATE_SOURCE=<address> (tests): GitHub's answer is read from there.
    Updater(std::filesystem::path folder,std::string version,std::string repository,bool check,
            const std::array<std::uint8_t,32>& key=release_public_key)
        :folder_(std::move(folder)),version_(std::move(version)),repository_(std::move(repository)),key_(key) {
#ifndef _WIN32
        tidy();
        if(check && !repository_.empty() && release_check::keySet(key_) && release_check::releaseBuild(version_)) {
            state_=State::Checking;
            worker_=std::thread([this]{checkLatest();});
        }
#else
        (void)check;
#endif
    }
    Updater(const Updater&)=delete;
    Updater& operator=(const Updater&)=delete;
    ~Updater() {if(worker_.joinable())worker_.join();}

    State state() const {return state_;}
    std::string tag() const {std::lock_guard guard(lock_);return latest_.tag;}
    std::string failure() const {std::lock_guard guard(lock_);return failure_;}
    // What the launcher shows beside "Update".
    std::string status() const {
        switch(state_.load()) {
        case State::Available:return "Version "+tag()+" is out";
        case State::Downloading:return "Downloading "+tag()+"...";
        case State::Ready:return "Ready: press to restart into "+tag();
        case State::Failed:return "Not updated: "+failure();
        default:return {};
        }
    }
    // Available: the download, its check and unpacking start on the updater's thread.
    void download() {
        if(state_!=State::Available && state_!=State::Failed)return;
        if(latest_.archive_url.empty())return;
        if(worker_.joinable())worker_.join();
        state_=State::Downloading;
        worker_=std::thread([this]{fetchRelease();});
    }
#ifndef _WIN32
    // Ready: the program's files swapped for the new ones, then the launcher started again in this process's place.
    // Returns only when the swap failed (the old files back, the reason in failure()).
    void restart() {
        if(state_!=State::Ready)return;
        const auto staged=stagedFolder();
        std::vector<std::string> swapped;
        std::error_code error;
        for(const char* name:program_files) {
            if(!std::filesystem::exists(staged/name,error))continue;
            const auto target=folder_/name,old=folder_/(std::string(name)+".old");
            std::filesystem::remove_all(old,error);
            if(std::filesystem::exists(target,error))std::filesystem::rename(target,old,error);
            if(!error)std::filesystem::rename(staged/name,target,error);
            if(error) { // Everything back as it was.
                for(const auto& done:swapped) {
                    std::error_code ignored;
                    std::filesystem::remove_all(folder_/done,ignored);
                    std::filesystem::rename(folder_/(done+".old"),folder_/done,ignored);
                }
                std::error_code ignored;
                if(std::filesystem::exists(old,ignored) && !std::filesystem::exists(target,ignored))std::filesystem::rename(old,target,ignored);
                fail("the files could not be replaced ("+error.message()+")");
                return;
            }
            swapped.push_back(name);
        }
        const std::string launcher=(folder_/"bt2-launcher").string();
        char* arguments[]{const_cast<char*>(launcher.c_str()),nullptr};
        execv(launcher.c_str(),arguments);
        fail("the new launcher did not start");
    }
#else
    void restart() {}
#endif

private:
    std::filesystem::path folder_;std::string version_,repository_;std::array<std::uint8_t,32> key_;
    std::atomic<State> state_{State::Off};
    mutable std::mutex lock_;release_check::Release latest_;std::string failure_;
    std::thread worker_;

    std::filesystem::path updateFolder() const {return folder_/"update";}
    std::filesystem::path stagedFolder() const {return updateFolder()/"unpacked";}
    void fail(std::string why) {{std::lock_guard guard(lock_);failure_=std::move(why);}state_=State::Failed;}
#ifndef _WIN32
    // What an earlier update left: the old files and the downloads.
    void tidy() {
        std::error_code error;
        for(const char* name:program_files)std::filesystem::remove_all(folder_/(std::string(name)+".old"),error);
        std::filesystem::remove_all(updateFolder(),error);
    }
    // Runs a program with its arguments, its output to `output` (or nowhere); true when it ended well.
    static bool run(std::vector<std::string> command,const std::filesystem::path& output={}) {
        std::vector<char*> arguments;
        for(auto& part:command)arguments.push_back(part.data());
        arguments.push_back(nullptr);
        posix_spawn_file_actions_t actions;posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions,STDOUT_FILENO,output.empty()?"/dev/null":output.c_str(),O_WRONLY|O_CREAT|O_TRUNC,0644);
        posix_spawn_file_actions_addopen(&actions,STDERR_FILENO,"/dev/null",O_WRONLY,0);
        pid_t process=0;
        const int failed=posix_spawnp(&process,arguments[0],&actions,nullptr,arguments.data(),environ);
        posix_spawn_file_actions_destroy(&actions);
        if(failed)return false;
        int status=0;
        while(waitpid(process,&status,0)<0)if(errno!=EINTR)return false;
        return WIFEXITED(status) && WEXITSTATUS(status)==0;
    }
    static std::vector<std::uint8_t> read(const std::filesystem::path& path) {
        std::ifstream in(path,std::ios::binary);
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in),{});
    }
    void checkLatest() {
        std::error_code error;
        std::filesystem::create_directories(updateFolder(),error);
        const auto answer=updateFolder()/"latest.json";
        const char* source=std::getenv("BT2_UPDATE_SOURCE");
        if(!run({"curl","-fsSL","--max-time","20","-H","Accept: application/vnd.github+json",
                 source?std::string(source):"https://api.github.com/repos/"+repository_+"/releases/latest"},answer)) {state_=State::UpToDate;return;} // Offline: nothing to say.
        const auto bytes=read(answer);
        const auto latest=release_check::parseLatest(std::string(bytes.begin(),bytes.end()),archive_suffix);
        if(!latest || !release_check::offers(version_,latest->tag)) {state_=State::UpToDate;return;}
        {std::lock_guard guard(lock_);latest_=*latest;}
        state_=State::Available;
    }
    void fetchRelease() {
        release_check::Release release;
        {std::lock_guard guard(lock_);release=latest_;}
        std::error_code error;
        std::filesystem::remove_all(stagedFolder(),error);
        std::filesystem::create_directories(stagedFolder(),error);
        const auto archive=updateFolder()/"release.tar.gz",signature=updateFolder()/"release.tar.gz.sig";
        if(!run({"curl","-fsSL","--max-time","600","-o",archive.string(),release.archive_url}) ||
           !run({"curl","-fsSL","--max-time","60","-o",signature.string(),release.signature_url}))return fail("the download did not finish");
        const auto data=read(archive),sig=read(signature);
        std::array<std::uint8_t,64> signature_bytes{};
        if(sig.size()!=signature_bytes.size())return fail("the release's signature is not one");
        std::copy(sig.begin(),sig.end(),signature_bytes.begin());
        if(!release_check::signatureValid(data,signature_bytes,key_))return fail("the release's signature is not the publisher's");
        if(!run({"tar","-xzf",archive.string(),"-C",stagedFolder().string(),"--strip-components=1"}))return fail("the archive could not be unpacked");
        if(!std::filesystem::is_regular_file(stagedFolder()/"bt2-launcher",error))return fail("the archive holds no launcher");
        state_=State::Ready;
    }
#endif
};
