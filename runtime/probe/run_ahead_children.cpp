#include "run_ahead_children.h"

#ifdef _WIN32

int run_ahead_children::makeShared() {return -1;}
void run_ahead_children::follow(EeRuntime&,int,std::function<PadField()>) {}
void run_ahead_children::followerFieldEnded(EeRuntime&) {}
std::optional<run_ahead_children::List> run_ahead_children::take() {return std::nullopt;}
std::optional<std::int64_t> run_ahead_children::followerFieldEnd(std::uint64_t) {return std::nullopt;}
run_ahead_children::Counts run_ahead_children::counts() {return {};}

#else

#include "ee/display_list_prediction.h"
#include "ee/dma_chain.h"
#include "ee/ee_runtime.h"
#include "ee/vif1_list.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <mutex>
#include <new>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
std::int64_t nowNs() {return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}

// Memory shared by the game, the follower and the children. Two slots for the children's lists, by child number: a
// child writes its slot and then names itself in `handed`; the game copies the slot and checks it was not rewritten
// meanwhile. A list is at most about 1.1 million words (the CPU fight's largest).
struct Shared {
    static constexpr std::size_t max_words=3u<<20,max_hud=8192;
    enum : std::uint32_t {writing=1,listed=2,read_back=3,no_list=4};
    struct Slot {
        std::atomic<std::uint64_t> child{0};
        std::atomic<std::uint32_t> state{0};
        std::uint64_t field=0;
        std::int64_t forked_ns=0,between_ns=0,listed_ns=0;
        std::uint64_t words=0,hud=0,faults=0;
        std::pair<std::uint64_t,std::uint64_t> hud_ranges[max_hud];
        std::uint32_t list[max_words];
    };
    struct FieldEnd {std::atomic<std::uint64_t> field{~0ull};std::atomic<std::int64_t> ns{0};};
    std::atomic<std::uint64_t> handed{0};
    std::atomic<std::uint64_t> forks{0},delivered{0},readbacks{0},no_list_count{0},ended{0};
    std::atomic<std::int64_t> fork_ns{0},fork_longest_ns{0};
    FieldEnd follower_ends[64]; // The follower's field ends by field % 64.
    Slot slots[2];
};
static_assert(std::atomic<std::uint64_t>::is_always_lock_free && std::atomic<std::int64_t>::is_always_lock_free);
Shared* shared=nullptr;

Shared* mapShared(int descriptor) {
    void* memory=::mmap(nullptr,sizeof(Shared),PROT_READ|PROT_WRITE,MAP_SHARED,descriptor,0);
    if(memory==MAP_FAILED)throw std::runtime_error("Run-ahead: cannot map the memory shared with the follower");
    return static_cast<Shared*>(memory);
}

// The follower's.
DisplayListPrediction rule;
std::function<PadField()> held_input;
pid_t child_pid=0;
std::uint64_t children=0;
// A child's.
bool in_child=false,child_read_back=false;
std::uint64_t child_number=0,target=0;
std::int64_t forked_at=0,between_at=0; // The fork; the end of the child's first field.

// The list of `chain` (none: why not, `state`) handed over: written straight into the shared slot, so the child copies no
// buffer of the follower's for it.
[[noreturn]] void handOver(std::uint32_t state,std::uint64_t field,const DmaChain* chain,const std::uint8_t* ram) {
    auto& slot=shared->slots[child_number%2];
    slot.state=Shared::writing;slot.child=child_number;
    slot.words=slot.hud=0;
    if(chain) {
        static hud_packets::Words hud;
        readVif1List(*chain,ram,slot.list,hud,nullptr);
        if(hud.size()>Shared::max_hud)state=Shared::no_list;
        else {
            for(std::size_t n=0;n<hud.size();++n)slot.hud_ranges[n]={hud[n].first,hud[n].second};
            slot.words=vif1ListWords(*chain);slot.hud=hud.size();
        }
    }
    rusage usage{};::getrusage(RUSAGE_SELF,&usage);
    slot.field=field;slot.forked_ns=forked_at;slot.between_ns=between_at;slot.listed_ns=nowNs();slot.faults=std::uint64_t(usage.ru_minflt);
    slot.state=state;
    (state==Shared::listed?shared->delivered:state==Shared::read_back?shared->readbacks:shared->no_list_count)+=1;
    shared->handed=child_number;
    ::_exit(0); // Nothing else of the game's: no reports, no files.
}

// The last child, when it has ended; still running and `end_running`: ended now.
void reap(bool end_running) {
    if(!child_pid)return;
    int status=0;
    pid_t done=::waitpid(child_pid,&status,WNOHANG);
    if(done==0) {
        if(!end_running)return;
        ::kill(child_pid,SIGKILL);::waitpid(child_pid,&status,0);++shared->ended;
    } else if(done==child_pid && !(WIFEXITED(status) && WEXITSTATUS(status)==0))++shared->ended;
    child_pid=0;
}

void forkChild(EeRuntime& runtime,std::uint64_t ended) {
    reap(true);
    const std::uint64_t number=++children;
    const auto before=nowNs();
    const pid_t pid=::fork();
    if(pid<0)return;
    if(pid==0) {
        in_child=true;child_number=number;target=ended+2;forked_at=before;
        // Ended by a watchdog, and by any fault without a core file: only that frame's list is lost.
        for(const int s:{SIGSEGV,SIGBUS,SIGFPE,SIGILL,SIGABRT,SIGALRM})std::signal(s,[](int){::_exit(3);});
        itimerval watchdog{{0,0},{0,100000}};::setitimer(ITIMER_REAL,&watchdog,nullptr);
        new(&hud_packets::ranges().lock) std::mutex(); // Only this thread is left: a lock is made anew.
        runtime.pad_field_source=[pads=held_input()] {return pads;};
        runtime.gs_download_source=[](std::span<std::uint8_t> out) {std::memset(out.data(),0,out.size());child_read_back=true;};
        runtime.card_clock=[] {child_read_back=true;return CardFolder::hostNow();};
        runtime.on_field_end=[&runtime] {run_ahead_children::followerFieldEnded(runtime);}; // Not the follower's logs.
        runtime.run_display_lists=false; // Only the next list is wanted: the lists sent meanwhile are not drawn.
        return;
    }
    const auto took=nowNs()-before;
    shared->fork_ns+=took;++shared->forks;
    for(auto longest=shared->fork_longest_ns.load();took>longest && !shared->fork_longest_ns.compare_exchange_weak(longest,took););
    child_pid=pid;
}
}

int run_ahead_children::makeShared() {
    const int descriptor=::memfd_create("bt2-run-ahead",MFD_CLOEXEC);
    if(descriptor<0 || ::ftruncate(descriptor,sizeof(Shared)))throw std::runtime_error("Run-ahead: cannot make the memory shared with the follower");
    shared=new(mapShared(descriptor)) Shared();
    return descriptor;
}

void run_ahead_children::follow(EeRuntime& runtime,int descriptor,std::function<PadField()> held) {
    shared=mapShared(descriptor);
    held_input=std::move(held);
    runtime.on_vif1_list=[&runtime](const DmaChain& chain,const Vif1List&) {
        rule.sent({chain.segments.front().tag,chain.segments.back().tag},runtime.vblank_deliveries);
    };
}

void run_ahead_children::followerFieldEnded(EeRuntime& runtime) {
    const std::uint64_t ended=runtime.vblank_deliveries; // Counted up after this hook.
    std::uint32_t pointer;std::memcpy(&pointer,runtime.memory().data()+DisplayListPrediction::write_pointer,4);
    const auto next=rule.fieldEnded(ended,pointer);
    if(in_child) {
        if(ended<target) {between_at=nowNs();return;}
        const auto* ram=runtime.memory().data();
        if(child_read_back)handOver(Shared::read_back,ended+2,nullptr,ram);
        if(!next)handOver(Shared::no_list,ended+2,nullptr,ram);
        DmaChain chain;
        try {chain=walkDmaSourceChain(std::span<const std::uint8_t>(ram,EeRuntime::ram_size),next->start,"VIF1 (run ahead)",next->last_tag);}
        catch(const std::exception&) {handOver(Shared::no_list,ended+2,nullptr,ram);}
        if(vif1ListWords(chain)>Shared::max_words)handOver(Shared::no_list,ended+2,nullptr,ram);
        handOver(Shared::listed,ended+2,&chain,ram);
    }
    auto& end=shared->follower_ends[ended%64];
    end.ns=nowNs();end.field=ended;
    if(next)forkChild(runtime,ended);
    else reap(false);
}

std::optional<run_ahead_children::List> run_ahead_children::take() {
    static std::uint64_t taken=0;
    if(!shared)return std::nullopt;
    const std::uint64_t handed=shared->handed.load();
    if(handed==taken)return std::nullopt;
    taken=handed;
    auto& slot=shared->slots[handed%2];
    if(slot.child.load()!=handed)return std::nullopt;
    List list;
    list.field=slot.field;
    if(slot.state.load()!=Shared::listed) {list.listed=false;return list;}list.forked_ns=slot.forked_ns;list.between_ns=slot.between_ns;list.listed_ns=slot.listed_ns;list.faults=slot.faults;
    list.words.assign(slot.list,slot.list+std::min<std::uint64_t>(slot.words,Shared::max_words));
    for(std::uint64_t n=0;n<std::min<std::uint64_t>(slot.hud,Shared::max_hud);++n)list.hud.emplace_back(std::size_t(slot.hud_ranges[n].first),std::size_t(slot.hud_ranges[n].second));
    if(slot.child.load()!=handed || slot.state.load()!=Shared::listed)return std::nullopt; // Rewritten meanwhile.
    return list;
}

std::optional<std::int64_t> run_ahead_children::followerFieldEnd(std::uint64_t field) {
    if(!shared)return std::nullopt;
    const auto& end=shared->follower_ends[field%64];
    const auto ns=end.ns.load();
    if(end.field.load()!=field)return std::nullopt;
    return ns;
}

run_ahead_children::Counts run_ahead_children::counts() {
    Counts c;
    if(!shared)return c;
    c.forks=shared->forks;c.delivered=shared->delivered;c.readbacks=shared->readbacks;c.no_list=shared->no_list_count;c.ended=shared->ended;
    c.fork_ms_mean=c.forks?double(shared->fork_ns)/double(c.forks)/1e6:0;c.fork_ms_longest=double(shared->fork_longest_ns)/1e6;
    return c;
}

#endif
