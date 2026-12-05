// The updater from start to finish on this PC (host/updater.h), with no network: a "release" made here (a stub
// launcher in a tar.gz, signed with a test key) is announced through a local answer (BT2_UPDATE_SOURCE), found, downloaded,
// checked, unpacked and swapped in, and the updater restarts into the new launcher (a script that leaves a mark). A
// release signed with another key is refused and changes nothing. Linux only: Windows has no updater yet.
#include "host/updater.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>
#ifndef _WIN32
#include "monocypher-ed25519.h"
#include <sys/stat.h>
#endif

namespace fs=std::filesystem;
namespace {
void check(bool ok,const char* what) {if(!ok){std::cerr<<"Updater check failed: "<<what<<'\n';std::exit(1);}}
#ifndef _WIN32
void write(const fs::path& path,const std::string& text) {fs::create_directories(path.parent_path());std::ofstream(path,std::ios::binary)<<text;}
std::string readText(const fs::path& path) {std::ifstream in(path,std::ios::binary);return std::string(std::istreambuf_iterator<char>(in),{});}
bool waitFor(const Updater& u,Updater::State wanted) {
    for(int n=0;n<300;++n) {if(u.state()==wanted)return true;std::this_thread::sleep_for(std::chrono::milliseconds(20));}
    return false;
}
// A release folder as a package holds it: an old launcher (a script) and the player's own files.
void oldRelease(const fs::path& folder) {
    fs::remove_all(folder);
    write(folder/"bt2-launcher","#!/bin/sh\necho old\n");fs::permissions(folder/"bt2-launcher",fs::perms::owner_all,fs::perm_options::add);
    write(folder/"README.txt","old readme");write(folder/"saves/Card 1/save","the player's save");write(folder/"user/settings","disc = game.iso\n");
}
// The new release's archive: a launcher that leaves a mark when started, signed with `secret`.
void newRelease(const fs::path& work,const fs::path& mark,const std::uint8_t secret[64]) {
    const fs::path top=work/"BT2-Recomp-v2-linux-x64";
    fs::remove_all(work);
    write(top/"bt2-launcher","#!/bin/sh\necho updated > '"+mark.string()+"'\n");fs::permissions(top/"bt2-launcher",fs::perms::owner_all,fs::perm_options::add);
    write(top/"README.txt","new readme");
    const fs::path archive=work/"BT2-Recomp-v2-linux-x64.tar.gz";
    check(std::system(("tar -czf '"+archive.string()+"' -C '"+work.string()+"' BT2-Recomp-v2-linux-x64").c_str())==0,"the test archive made");
    const auto data=readText(archive);
    std::uint8_t signature[64];
    crypto_ed25519_sign(signature,secret,reinterpret_cast<const std::uint8_t*>(data.data()),data.size());
    std::ofstream(fs::path(archive.string()+".sig"),std::ios::binary).write(reinterpret_cast<const char*>(signature),64);
    write(work/"latest.json","{\"tag_name\":\"v2\",\"assets\":[{\"browser_download_url\":\"file://"+archive.string()+"\"},"
                              "{\"browser_download_url\":\"file://"+archive.string()+".sig\"}]}");
}
#endif
}

int main() {
#ifdef _WIN32
    std::cout<<"Updater tests: no updater on Windows yet\n";
    return 0;
#else
    const fs::path base=fs::temp_directory_path()/("bt2-updater-test-"+std::to_string(getpid()));
    const fs::path folder=base/"release",work=base/"server",mark=base/"started";
    std::uint8_t seed[32]={1,2,3},secret[64],other_seed[32]={9},other_secret[64];
    std::array<std::uint8_t,32> key{},other_key{};
    crypto_ed25519_key_pair(secret,key.data(),seed);crypto_ed25519_key_pair(other_secret,other_key.data(),other_seed);
    setenv("BT2_UPDATE_SOURCE",("file://"+(work/"latest.json").string()).c_str(),1);

    // A development build or no key: no check at all.
    oldRelease(folder);newRelease(work,mark,secret);
    check(Updater(folder,"v1-3-gabcdef1","a/b",true,key).state()==Updater::State::Off,"a development build does not check");
    check(Updater(folder,"v1","a/b",true,{}).state()==Updater::State::Off,"no key: no check");
    check(Updater(folder,"v1","a/b",false,key).state()==Updater::State::Off,"checking switched off");
    { // The same release: up to date.
        Updater u(folder,"v2","a/b",true,key);
        check(waitFor(u,Updater::State::UpToDate),"its own version is not offered");
    }
    { // Signed with another key: refused, nothing changed.
        Updater u(folder,"v1","a/b",true,other_key);
        check(waitFor(u,Updater::State::Available) && u.tag()=="v2","a newer release found");
        u.download();
        check(waitFor(u,Updater::State::Failed) && u.failure().find("signature")!=std::string::npos,"another key's release is refused");
        check(readText(folder/"README.txt")=="old readme","and nothing is replaced");
    }
    // Found, downloaded, checked, swapped in, restarted into.
    Updater u(folder,"v1","a/b",true,key);
    check(waitFor(u,Updater::State::Available),"the release is offered");
    u.download();
    check(waitFor(u,Updater::State::Ready) && u.status().find("restart")!=std::string::npos,"downloaded, checked and unpacked");
    std::fflush(nullptr);
    const pid_t child=fork();
    if(child==0) {u.restart();std::_Exit(3);} // Returns only when the swap failed.
    int status=0;waitpid(child,&status,0);
    check(WIFEXITED(status) && WEXITSTATUS(status)==0,"the updater restarted into the new launcher");
    check(readText(mark)=="updated\n","the new launcher ran");
    check(readText(folder/"README.txt")=="new readme" && readText(folder/"README.txt.old")=="old readme","the files swapped, the old ones kept once");
    check(readText(folder/"saves/Card 1/save")=="the player's save" && readText(folder/"user/settings")=="disc = game.iso\n","saves and settings untouched");
    Updater(folder,"v2","a/b",false,key); // The next start tidies.
    check(!fs::exists(folder/"README.txt.old") && !fs::exists(folder/"bt2-launcher.old") && !fs::exists(folder/"update"),"the next start removes the old files and the download");
    fs::remove_all(base);
    std::cout<<"Updater tests passed\n";
    return 0;
#endif
}
