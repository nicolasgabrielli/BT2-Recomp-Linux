#include "gs/gpu/gpu_gs_mirror.h"
#include "gs/drawlist/gs_front_end.h"
#include "gs/textures/gs_texture_names.h"
#include "host/thread_priority.h"
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string_view>

struct DrawListFollower {
    GsFrontEnd front_end;
    bool checking=false;
    std::unique_ptr<GsTextureNames> names;GsCommandSink sink; // check: the reference, decoding everything.
    std::uint64_t compared=0,mismatched_transfers=0;std::string first_mismatch;
    void transfer(std::span<const std::uint8_t> data) {
        front_end.transfer(data);
        if(!checking)return;
        sink.transfer(data);++compared;
        bool differs=front_end.q!=sink.state.q;unsigned first=~0u;
        for(unsigned r=0;r<front_end.regs.size();++r)
            if(front_end.regs[r]!=sink.state.regs[r]) {differs=true;if(first==~0u)first=r;}
        if(differs) {
            if(!mismatched_transfers)first_mismatch="transfer "+std::to_string(compared)+(first!=~0u?", register "+std::to_string(first):", Q");
            ++mismatched_transfers;
        }
    }
    ~DrawListFollower() {
        std::cerr<<std::dec<<front_end.census.text()<<std::endl;
        if(front_end.refused) {
            std::cerr<<"GS draw list: "<<front_end.refused<<" refused (";
            bool first=true;
            for(const auto& [what,count]:front_end.refused_registers) {
                std::cerr<<(first?"":", ")<<(what==0x100?std::string("PRIM type 7"):what==0x153?std::string("upload format"):what==0x200?std::string("IMAGE without an upload")
                                           :"register 0x"+[](unsigned r){char b[8];std::snprintf(b,sizeof b,"%X",r);return std::string(b);}(what))<<" "<<count;
                first=false;
            }
            std::cerr<<")"<<std::endl;
        }
        if(checking)std::cerr<<"GS draw list check: "<<compared<<" transfers compared with the command sink, "<<mismatched_transfers
                             <<" with the register files differing"<<(mismatched_transfers?" (first: "+first_mismatch+")":"")<<std::endl;
    }
};

void GpuGsMirror::attach(GsCommandSink& cpu,unsigned super_sampling) {
    gpu_.init(super_sampling);
    startThread(cpu,0);
}

void GpuGsMirror::attachShared(GsCommandSink& cpu,GpuGsMirror& primary,unsigned super_sampling,bool graphics_queue) {
    primary.drain();
    // Set up while the main renderer and the window's presenter stand still: the new renderer's setup moves the shared
    // device to its next frame, which waits for every open command buffer, and while the game runs (the in-game menu
    // turning 60 fps battles on) the main renderer keeps one open until the game's thread, the one waiting here, goes
    // on. The pause submits the main renderer's work; the presenter changes frames only inside such a pause.
    primary.whilePaused([&] {
        gpu_.initShared(primary.gpu_,super_sampling,graphics_queue);
        startThread(cpu,1);
        primary_=&primary;primary.followers_.push_back(this);
    });
}

void GpuGsMirror::whileFollowersPaused(const std::function<void()>& fn,std::size_t from) {
    if(from==followers_.size()) {fn();return;}
    auto& follower=*followers_[from];
    const auto rest=[&]{whileFollowersPaused(fn,from+1);};
    if(follower.thread_)follower.thread_->whilePaused([&follower]{std::lock_guard hold(follower.use_);follower.gpu_.submit();},rest);else rest();
}

void GpuGsMirror::whilePaused(const std::function<void()>& fn) {
    const auto followers=[&]{whileFollowersPaused(fn);};
    if(thread_)thread_->whilePaused([this]{std::lock_guard hold(use_);gpu_.submit();},followers);else followers();
}

WindowPresenter& GpuGsMirror::windowPresenter() {
    drain();
    // The presenter's thread waits for old GPU work first, then changes the device's frame while the GS threads stand still.
    return gpu_.windowPresenter([this](const std::function<void()>& frame){gpu_.awaitFrameChange();whilePaused(frame);});
}

void GpuGsMirror::startThread(GsCommandSink& cpu,unsigned thread_index) {
    named_.on_accepted=[this](std::span<const std::uint8_t> data){gpu_.transfer(data);};
    // With texture names, transfers run again through the GS thread's sink, which hands them on in step.
    if(const char* mode=std::getenv("BT2_GS_DRAW_LIST"); mode && thread_index==0) {
        const std::string_view m(mode);
        if(m!="census" && m!="check")throw std::runtime_error("BT2_GS_DRAW_LIST is census or check");
        draw_list_.reset(new DrawListFollower);
        if(m=="check") {draw_list_->checking=true;draw_list_->names=std::make_unique<GsTextureNames>();draw_list_->sink.texture_names=draw_list_->names.get();}
    }
    thread_=std::make_unique<GsRenderThread>([this](std::span<const std::uint8_t> data,bool transfer) {
        if(transfer && draw_list_)draw_list_->transfer(data);
        if(transfer && named_.texture_names)named_.transfer(data);else gpu_.transfer(data);
    },[thread_index]{
        GpuGsBackend::registerRenderThread(thread_index);
        if(thread_index!=0)giveWayToTheGame(); // A second renderer's (the in-between pictures): optional work.
    });
    cpu.on_accepted=[this](std::span<const std::uint8_t> data){thread_->push(data,false);};
    cpu.on_accepted_transfer=[this](std::span<const std::uint8_t> data){thread_->push(data,true);};
}

void DrawListDeleter::operator()(DrawListFollower* follower) const {delete follower;}

void GpuGsMirror::flipDrawList() {draw_list_->front_end.flip();}

void GpuGsMirror::nameTextures(GsTextureNames& names) {
    drain();
    named_.texture_names=&names;
}

void GpuGsMirror::enableHdTextures(const std::filesystem::path& pack,std::uint64_t budget_bytes,GsTextureNames& names,bool playstation_buttons,
                                   const std::filesystem::path& overrides) {
    drain();
    gpu_.enableHdTextures(pack,budget_bytes,names,playstation_buttons,overrides);
    named_.texture_names=&names;
}

void GpuGsMirror::drain() {
    if(!thread_ || thread_->onThread())return;
    {
        FrameProfile::Scope timed(frame_profile.gs_wait);
        thread_->drain();
    }
    if(frame_profile.enabled)frame_profile.renderer+=thread_->takeBusySeconds();
}

DisplayFrame GpuGsMirror::scanout(const std::array<std::uint64_t,15>& privileged,unsigned crt_mode,unsigned field) {
    vsync(privileged,crt_mode,field);
    return readback();
}

std::pair<unsigned,unsigned> GpuGsMirror::vsync(const std::array<std::uint64_t,15>& privileged,unsigned crt_mode,unsigned field) {
    const auto hold=use();
    if(crt_mode!=2 && crt_mode!=3)throw std::runtime_error("GPU GS: unsupported SetGsCrt video mode");
    for(unsigned n=0;n<privileged.size();++n)gpu_.privileged(n,privileged[n]);
    gpu_.privileged(1,(32u<<3)|(crt_mode<<13)); // SMODE1: analog line clock (LC 32), CMOD NTSC/PAL.
    return gpu_.vsync(field);
}

GpuGsMirror::~GpuGsMirror() {
    try {drain();} catch(const std::exception& e) {std::cerr<<"GPU GS: "<<e.what()<<std::endl;}
    // Off the main renderer's list while its GS thread stands still: the presenter goes through the list inside that
    // pause, and a follower may leave while the game runs (the in-game menu turning 60 fps battles off).
    if(primary_) {
        const auto leave=[this]{std::erase(primary_->followers_,this);};
        if(primary_->thread_)primary_->thread_->whilePaused([]{},leave);else leave();
    }
    if(!gpu_.ready())return; // The renderer never started (no Vulkan driver, no device): nothing of it to close.
    gpu_.closeWindowPresenter(); // Its thread pauses the GS thread.
    thread_.reset();
    if(const auto hd=gpu_.hdTextureSummary();!hd.empty())std::cerr<<hd<<std::endl;
    if(const auto native=gpu_.nativePassSummary();!native.empty())std::cerr<<native<<std::endl;
    if(const auto times=gpu_.timestampSummary();!times.empty())std::cerr<<times<<std::endl;
    if(const auto intervals=gpu_.intervalSummary();!intervals.empty())std::cerr<<intervals<<std::endl;
}
