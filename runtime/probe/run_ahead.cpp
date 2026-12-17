#include "run_ahead.h"
#include "ee/ee_runtime.h"
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32

bool run_ahead::prepare() {return false;}
void run_ahead::start(EeRuntime&,char**,const std::string&,Aspect) {
    if(const char* on=std::getenv("BT2_RUN_AHEAD");on && std::string_view(on)=="1")throw std::runtime_error("BT2_RUN_AHEAD: run-ahead needs Linux");
}
bool run_ahead::running() {return false;}
std::shared_ptr<const run_ahead_children::List> run_ahead::listFor(std::uint64_t,std::chrono::steady_clock::time_point) {return nullptr;}

#else

#include "ee/vif1_list.h"
#include "host/linux/follower_feed.h"
#include "host/program_path.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>
#include <tuple>
#include <vector>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace {
constexpr int feed_descriptor=3,shared_descriptor=4; // The feed, and the memory shared with the follower's children.

// Switches that change what the game does (how it starts, patches of its code, its rules): a follower is given the game's.
// Every other BT2_ switch (pictures, sound, pacing, logs, reports) is the game's alone.
constexpr std::string_view game_switches[]={
    "BT2_START_BATTLE","BT2_START_BATTLE_PLAYER","BT2_START_BATTLE_CPU_LEVEL","BT2_START_BATTLE_STRUGGLE_CPU","BT2_START_SCREEN",
    "BT2_START_SCREEN_PLAYERS","BT2_START_EPISODE","BT2_UNLOCK_ROSTER","BT2_STRUGGLE_BUTTONS","BT2_NO_NATIVE_FUNCTIONS","BT2_EE_INTERPRET",
    "BT2_NO_INTERIOR_ENTRIES","BT2_EE_LOOP_LIMIT","BT2_STALL_FIELDS","BT2_PHASE_STOP","BT2_FIGHT_UNCAPPED","BT2_PAD2_SCRIPT",
    "BT2_EE_SOUND_DISPATCH_PROBE"};

bool on(const char* name) {const char* v=std::getenv(name);return v && std::string_view(v)=="1";}

double median(std::vector<double> v) {
    if(v.empty())return 0;
    std::nth_element(v.begin(),v.begin()+std::ptrdiff_t(v.size()/2),v.end());
    return v[v.size()/2];
}
double percentile(std::vector<double> v,double p) {
    if(v.empty())return 0;
    std::sort(v.begin(),v.end());
    return v[std::min(v.size()-1,std::size_t(p*double(v.size())))];
}
std::int64_t nowNs() {return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}

// The game's side: the follower's process, its feed, its copy of the memory card, and the children's lists checked against
// the lists the game then sends.
struct Game {
    pid_t pid=0;
    std::unique_ptr<follower_feed::Writer> feed;
    std::filesystem::path card_copy;
    // The children's lists by the field that will send them (null: the child for that field handed nothing over).
    std::map<std::uint64_t,std::shared_ptr<const run_ahead_children::List>> lists;
    void takeLists() {
        while(auto list=run_ahead_children::take()) {
            const auto field=list->field;
            lists.insert_or_assign(field,list->listed?std::make_shared<const run_ahead_children::List>(std::move(*list)):nullptr);
        }
    }
    std::array<std::int64_t,64> field_ends{};std::array<std::uint64_t,64> field_ended{}; // The game's field ends by field % 64.
    std::uint64_t equal=0,different=0,missing=0;
    std::vector<double> lead_ms,after_ms,lag_ms,first_ms,second_ms,faults; // Each list: before the game's own early read, after the field it was forked at; the follower's lag.
    std::optional<std::int64_t> endOf(std::uint64_t field) const {
        return field_ended[field%64]==field+1?std::optional(field_ends[field%64]):std::nullopt;
    }
    // The game ends: the follower is told (its feed closed), given a moment to write its last lines, then ended; its card
    // copy removed.
    ~Game() {
        if(!pid)return;
        if(feed && !feed->open())std::cerr<<"Run-ahead: "<<feed->failure()<<std::endl;
        const auto c=run_ahead_children::counts();
        if(c.forks) {
            std::ostringstream line;
            line<<std::fixed<<std::setprecision(1)<<"Run-ahead: "<<c.forks<<" children forked (fork "<<std::setprecision(2)<<c.fork_ms_mean<<" ms on average, the longest "
                     <<c.fork_ms_longest<<" ms), "<<c.delivered<<" handed a list over, "<<c.readbacks<<" read GS memory back, "<<c.no_list<<" had none, "<<c.ended
                     <<" ended early; of the lists the game then sent "<<equal<<" equal, "<<different<<" different, "<<missing<<" without a child's list. A list ready "
                     <<std::setprecision(1)<<median(lead_ms)<<" ms before the game's own early read (median; 10% "<<percentile(lead_ms,0.1)<<", 90% "<<percentile(lead_ms,0.9)
                     <<"), "<<median(after_ms)<<" ms after the end of the follower's field it was forked at (90% "<<percentile(after_ms,0.9)<<"); the follower ended its fields "
                     <<median(lag_ms)<<" ms after the game (90% "<<percentile(lag_ms,0.9)<<"). A child's first field "<<median(first_ms)<<" ms (90% "
                     <<percentile(first_ms,0.9)<<"), its second "<<median(second_ms)<<" ms (90% "<<percentile(second_ms,0.9)<<"), "<<std::setprecision(0)<<median(faults)<<" page faults.";
            std::cerr<<line.str()<<std::endl;
        }
        feed.reset();
        int status=0;
        for(int n=0;n<50 && ::waitpid(pid,&status,WNOHANG)==0;++n)::usleep(10000);
        if(::waitpid(pid,&status,WNOHANG)==0) {::kill(pid,SIGKILL);::waitpid(pid,&status,0);}
        if(!card_copy.empty()) {std::error_code error;std::filesystem::remove_all(card_copy,error);}
    }
} game;

// A copy of the card folder the follower writes to as the game writes the card (the same writes: the same game).
std::filesystem::path copyCard(const std::filesystem::path& folder) {
    std::string pattern=(std::filesystem::temp_directory_path()/"bt2-follower-card-XXXXXX").string();
    if(!::mkdtemp(pattern.data()))throw std::runtime_error("Run-ahead: cannot make a folder for the follower's memory card");
    const std::filesystem::path copy(pattern);
    std::error_code error;
    if(std::filesystem::exists(folder,error))
        std::filesystem::copy(folder,copy,std::filesystem::copy_options::recursive|std::filesystem::copy_options::overwrite_existing,error);
    if(error)throw std::runtime_error("Run-ahead: cannot copy the memory card for the follower: "+error.message());
    return copy;
}

void startFollower(EeRuntime& runtime,char** argv,const std::string& game_patches,run_ahead::Aspect aspect) {
    if(std::getenv("BT2_NET")) {std::cerr<<"Run-ahead: not in an online session."<<std::endl;return;}
    int sockets[2];
    if(::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,sockets))throw std::runtime_error("Run-ahead: cannot make the follower's feed");
    if(sockets[1]==feed_descriptor) { // dup2 onto itself would keep close-on-exec.
        const int moved=::fcntl(sockets[1],F_DUPFD_CLOEXEC,feed_descriptor+1);::close(sockets[1]);sockets[1]=moved;
    }
    const int shared=run_ahead_children::makeShared();
    if(!runtime.memory_card_folder.empty())game.card_copy=copyCard(runtime.memory_card_folder);
    // The follower's switches: the game's own, the patches as applied, its card copy, no frame limit.
    std::vector<std::string> environment;
    for(char** e=environ;*e;++e) {
        const std::string_view entry(*e);
        if(!entry.starts_with("BT2_")) {environment.emplace_back(entry);continue;}
        const auto name=entry.substr(0,entry.find('='));
        if(std::find(std::begin(game_switches),std::end(game_switches),name)!=std::end(game_switches))environment.emplace_back(entry);
    }
    environment.push_back("BT2_FOLLOWER="+std::to_string(feed_descriptor));
    environment.push_back("BT2_FRAME_LIMIT=0");
    if(!game_patches.empty())environment.push_back("BT2_GAME_PATCHES="+game_patches);
    if(!game.card_copy.empty())environment.push_back("BT2_CARD_FOLDER="+game.card_copy.string());
    if(runtime.on_pad2_input)environment.push_back("BT2_FOLLOWER_PAD2=1");
    if(const char* hash=std::getenv("BT2_FOLLOWER_STATE_HASH"))environment.push_back(std::string("BT2_STATE_HASH=")+hash);
    std::vector<char*> envp;
    for(auto& e:environment)envp.push_back(e.data());
    envp.push_back(nullptr);
    const std::string program=programPath().string();
    std::vector<char*> arguments{const_cast<char*>(program.c_str()),argv[1],argv[2],nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions,sockets[1],feed_descriptor);
    posix_spawn_file_actions_adddup2(&actions,shared,shared_descriptor);
    const char* log=std::getenv("BT2_FOLLOWER_LOG");
    posix_spawn_file_actions_addopen(&actions,STDOUT_FILENO,"/dev/null",O_WRONLY,0);
    posix_spawn_file_actions_addopen(&actions,STDERR_FILENO,log?log:"/dev/null",O_WRONLY|O_CREAT|O_TRUNC,0644);
    const int failed=::posix_spawn(&game.pid,program.c_str(),&actions,nullptr,arguments.data(),envp.data());
    posix_spawn_file_actions_destroy(&actions);
    ::close(sockets[1]);::close(shared);
    if(failed) {::close(sockets[0]);game.pid=0;throw std::runtime_error(std::string("Run-ahead: cannot start the follower: ")+std::strerror(failed));}
    game.feed=std::make_unique<follower_feed::Writer>(sockets[0]);
    std::cerr<<"Run-ahead: follower started (process "<<game.pid<<")"<<std::endl;
    // What the game reads from outside its memory, as it reads it.
    runtime.hash_service_requests=true;
    runtime.on_pad_field=[&runtime,get=std::move(aspect.get)](const PadField& pads) {
        follower_feed::Field field;
        field.number=static_cast<std::uint32_t>(runtime.vblank_deliveries);
        std::tie(field.aspect_width,field.aspect_height)=get();
        field.request_hash=runtime.service_request_hash;field.pads=pads;
        game.feed->field(field);
    };
    runtime.gs_download_source=[source=std::move(runtime.gs_download_source)](std::span<std::uint8_t> out) {
        if(source)source(out);
        game.feed->readback(out);
    };
    runtime.card_clock=[] {
        const auto time=CardFolder::hostNow();
        game.feed->cardTime(time);
        return time;
    };
    // The children's lists: taken at each field's end, checked against the list the game sends at their field.
    runtime.on_field_end=[&runtime,previous=std::move(runtime.on_field_end)] {
        if(previous)previous();
        const std::uint64_t ended=runtime.vblank_deliveries;
        game.field_ends[ended%64]=nowNs();game.field_ended[ended%64]=ended+1;
        if(const auto own=game.endOf(ended-4))
            if(const auto follower_end=run_ahead_children::followerFieldEnd(ended-4))game.lag_ms.push_back(double(*follower_end-*own)/1e6);
        game.takeLists();
        while(!game.lists.empty() && game.lists.begin()->first+8<ended)game.lists.erase(game.lists.begin());
    };
    runtime.on_vif1_list=[&runtime,previous=std::move(runtime.on_vif1_list)](const DmaChain& chain,const Vif1List& sent) {
        if(previous)previous(chain,sent);
        const std::uint64_t field=runtime.vblank_deliveries;
        const auto found=game.lists.find(field);
        if(found==game.lists.end() || !found->second) {if(!game.lists.empty())++game.missing;if(found!=game.lists.end())game.lists.erase(found);return;}
        const auto& list=*found->second;
        game.first_ms.push_back(double(list.between_ns-list.forked_ns)/1e6);game.second_ms.push_back(double(list.listed_ns-list.between_ns)/1e6);
        game.faults.push_back(double(list.faults));
        if(list.words==sent.words && list.hud==sent.hud)++game.equal;else ++game.different;
        if(const auto own_read=game.endOf(field-2))game.lead_ms.push_back(double(*own_read-list.listed_ns)/1e6);
        if(const auto forked_field=run_ahead_children::followerFieldEnd(field-4))game.after_ms.push_back(double(list.listed_ns-*forked_field)/1e6);
        game.lists.erase(found);
    };
}

// The follower's side: the feed played.
struct Follower {
    std::unique_ptr<follower_feed::Reader> feed;
    PadField last; // The last field's input: what a run-ahead child plays.
    std::vector<std::uint8_t> bytes;
    unsigned fields=0,caught_up=0,readbacks=0;
    std::chrono::steady_clock::duration waited{};
    std::string card_copy;
    // The next record, which must be of `kind`; the game's end ends the follower.
    std::span<const std::uint8_t> next(follower_feed::Kind kind,const EeRuntime& runtime) {
        follower_feed::Kind got{};bool was_waiting=false;
        const auto before=std::chrono::steady_clock::now();
        if(!feed->next(got,bytes,&was_waiting))end(runtime,"the game ended",0);
        if(was_waiting) {waited+=std::chrono::steady_clock::now()-before;if(kind==follower_feed::Kind::field)++caught_up;}
        if(got!=kind)end(runtime,std::string("expected ")+follower_feed::name(kind)+", the game read "+follower_feed::name(got),3);
        return bytes;
    }
    [[noreturn]] void end(const EeRuntime& runtime,const std::string& why,int code) {
        const auto seconds=[](int who) {rusage u{};::getrusage(who,&u);return double(u.ru_utime.tv_sec+u.ru_stime.tv_sec)+double(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e6;};
        std::cerr<<std::dec<<"Follower: "<<why<<" at field "<<runtime.vblank_deliveries<<"; "<<fields<<" fields followed, "<<caught_up
                 <<" found waiting for the game's input ("<<std::chrono::duration<double>(waited).count()<<" s waited), "<<readbacks
                 <<" read-backs; processor time "<<seconds(RUSAGE_SELF)<<" s, its run-ahead children's "<<seconds(RUSAGE_CHILDREN)<<" s."<<std::endl;
        if(!card_copy.empty()) {std::error_code error;std::filesystem::remove_all(card_copy,error);}
        ::_exit(code); // Nothing of the game's ending: no reports, no summaries.
    }
} follower;

void follow(EeRuntime& runtime,run_ahead::Aspect aspect) {
    follower.feed=std::make_unique<follower_feed::Reader>(feed_descriptor);
    if(const char* card=std::getenv("BT2_CARD_FOLDER"))follower.card_copy=card;
    runtime.hash_service_requests=true;
    runtime.pad2_connected=on("BT2_FOLLOWER_PAD2");
    runtime.pad_field_source=[&runtime,aspect=std::move(aspect)] {
        const auto bytes=follower.next(follower_feed::Kind::field,runtime);
        follower_feed::Field field;
        if(bytes.size()!=sizeof field)follower.end(runtime,"a field's input of another size",3);
        std::memcpy(&field,bytes.data(),sizeof field);
        if(field.number!=runtime.vblank_deliveries)
            follower.end(runtime,"the game's input is for field "+std::to_string(field.number),3);
        if(field.request_hash!=runtime.service_request_hash)follower.end(runtime,"went apart from the game (the service requests differ)",3);
        if(aspect.get()!=std::pair{field.aspect_width,field.aspect_height})aspect.set(field.aspect_width,field.aspect_height);
        ++follower.fields;follower.last=field.pads;
        return field.pads;
    };
    runtime.gs_download_source=[&runtime](std::span<std::uint8_t> out) {
        const auto bytes=follower.next(follower_feed::Kind::readback,runtime);
        if(bytes.size()!=out.size())follower.end(runtime,"GS memory read back in another size",3);
        std::memcpy(out.data(),bytes.data(),out.size());
        ++follower.readbacks;
    };
    runtime.card_clock=[&runtime] {
        const auto bytes=follower.next(follower_feed::Kind::card_time,runtime);
        CardFolder::Stamp time;
        if(bytes.size()!=time.size())follower.end(runtime,"a memory card time of another size",3);
        std::memcpy(time.data(),bytes.data(),time.size());
        return time;
    };
    // A run-ahead child at the end of each field that sent a fight frame's list (probe/run_ahead_children.h).
    run_ahead_children::follow(runtime,shared_descriptor,[]{return follower.last;});
    runtime.on_field_end=[&runtime,previous=std::move(runtime.on_field_end)] {
        if(previous)previous();
        run_ahead_children::followerFieldEnded(runtime);
    };
    std::cerr<<"Follower: following the game"<<std::endl;
}
}

bool run_ahead::prepare() {
    const char* feed=std::getenv("BT2_FOLLOWER");
    if(!feed)return false;
    if(std::string_view(feed)!=std::to_string(feed_descriptor))throw std::runtime_error("BT2_FOLLOWER is set by the game only");
    // Ends with the game, however it ends; keeps nothing else the game had open.
    ::prctl(PR_SET_PDEATHSIG,SIGKILL);
    if(::getppid()==1)::_exit(0);
    ::syscall(SYS_close_range,shared_descriptor+1,~0u,0u);
    return true;
}

void run_ahead::start(EeRuntime& runtime,char** argv,const std::string& game_patches,Aspect aspect) {
    if(std::getenv("BT2_FOLLOWER"))follow(runtime,std::move(aspect));
    else if(on("BT2_RUN_AHEAD"))startFollower(runtime,argv,game_patches,std::move(aspect));
}

bool run_ahead::running() {return game.pid && game.feed && game.feed->open();}

std::shared_ptr<const run_ahead_children::List> run_ahead::listFor(std::uint64_t field,std::chrono::steady_clock::time_point until) {
    if(!running())return nullptr;
    for(;;) {
        game.takeLists();
        if(const auto found=game.lists.find(field);found!=game.lists.end())return found->second;
        if(std::chrono::steady_clock::now()>=until)return nullptr;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

#endif
