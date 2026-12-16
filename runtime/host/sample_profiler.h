// A sampling profiler for the runner's own thread (diagnostic, BT2_SAMPLE_PROFILE=<path>, and each GS thread's,
// BT2_SAMPLE_GS_THREADS): about a thousand times per second it notes where the sampled thread is executing. At the end it
// writes one line per place: the module's file name, the offset in it, the number of samples and, for a place in another
// module, the program's code that called it. `tools/perf/profile_report.py` turns the offsets into function names with the
// linker's map file (Windows) or the program's symbols (Linux).
// Windows: a helper thread stops the sampled thread and reads its context; callers inside the program are not noted.
// Linux: a timer on the thread's processor time signals it, and it notes its own stack (the program's frames of each
// sample, written beside as <path>.stacks for the time spent inside each function with what it calls).
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <cstdlib>
#include <cstdint>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

class SampleProfiler {
public:
    // Samples the calling thread from now until destruction.
    explicit SampleProfiler(std::string path):path_(std::move(path)) {
        DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&target_,THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,0);
        const auto* image=reinterpret_cast<const std::uint8_t*>(GetModuleHandleA(nullptr));
        const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(image+reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
        program_begin_=reinterpret_cast<std::uint64_t>(image);program_end_=program_begin_+nt->OptionalHeader.SizeOfImage;
        samples_.reserve(capacity); // Filled without allocating: the sampled thread may hold the heap's lock while it is stopped.
        sampler_=std::thread([this]{run();});
    }
    SampleProfiler(const SampleProfiler&)=delete;
    SampleProfiler& operator=(const SampleProfiler&)=delete;
    ~SampleProfiler() {
        stop_=true;sampler_.join();CloseHandle(target_);
        // One line per place: module file name, offset in it, samples, and for a place outside the
        // program the offset of the program's code that called into it (0 when none was found).
        std::map<std::tuple<std::string,std::uint64_t,std::uint64_t>,unsigned> places;
        for(const auto& sample:samples_) {
            HMODULE module=nullptr;
            if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCSTR>(sample.at),&module) && module) {
                char full[MAX_PATH];const auto length=GetModuleFileNameA(module,full,MAX_PATH);
                const std::string file(full,length);const auto slash=file.find_last_of("\\/");
                const bool own=sample.at>=program_begin_ && sample.at<program_end_;
                // Outside the program only the module and the caller matter, not the exact place.
                ++places[{slash==std::string::npos?file:file.substr(slash+1),own?sample.at-program_begin_:0,own || !sample.caller?0:sample.caller-program_begin_}];
            } else ++places[{"?",sample.at,0}];
        }
        std::ofstream out(path_);
        out<<"samples "<<samples_.size()<<"\n";
        for(const auto& [place,count]:places)out<<std::get<0>(place)<<' '<<std::hex<<std::get<1>(place)<<std::dec<<' '<<count<<' '<<std::hex<<std::get<2>(place)<<std::dec<<"\n";
    }

private:
    struct Sample {std::uint64_t at,caller;};
    static constexpr std::size_t capacity=4'000'000;
    void run() {
        timeBeginPeriod(1); // Millisecond sleeps: about a thousand samples per second.
        // BT2_SAMPLE_INTERVAL_US below 1000: a shorter interval, waited for by spinning (one core busy).
        const char* interval_text=std::getenv("BT2_SAMPLE_INTERVAL_US");
        const long long interval_us=interval_text?std::atoll(interval_text):1000;
        LARGE_INTEGER frequency;QueryPerformanceFrequency(&frequency);
        while(!stop_ && samples_.size()<capacity) {
            if(interval_us>=1000)Sleep(DWORD(interval_us/1000));
            else {
                LARGE_INTEGER begin,now;QueryPerformanceCounter(&begin);
                do {YieldProcessor();QueryPerformanceCounter(&now);} while((now.QuadPart-begin.QuadPart)*1000000/frequency.QuadPart<interval_us);
            }
            if(SuspendThread(target_)==DWORD(-1))continue;
            CONTEXT context{};context.ContextFlags=CONTEXT_CONTROL|CONTEXT_INTEGER;
            if(GetThreadContext(target_,&context)) {
                Sample sample{context.Rip,0};
                // Outside the program: unwind to the first frame inside it.
                for(unsigned depth=0;depth<24 && !(context.Rip>=program_begin_ && context.Rip<program_end_);++depth) {
                    DWORD64 base=0;
                    auto* function=RtlLookupFunctionEntry(context.Rip,&base,nullptr);
                    if(!function) { // A leaf: the return address is on top of the stack.
                        if(IsBadReadPtr(reinterpret_cast<const void*>(context.Rsp),8))break;
                        context.Rip=*reinterpret_cast<const DWORD64*>(context.Rsp);context.Rsp+=8;
                    } else {
                        void* handler_data=nullptr;DWORD64 frame=0;
                        RtlVirtualUnwind(UNW_FLAG_NHANDLER,base,context.Rip,function,&context,&handler_data,&frame,nullptr);
                    }
                    if(!context.Rip)break;
                }
                if(sample.at!=context.Rip && context.Rip>=program_begin_ && context.Rip<program_end_)sample.caller=context.Rip;
                samples_.push_back(sample);
            }
            ResumeThread(target_);
        }
        timeEndPeriod(1);
    }
    std::string path_;HANDLE target_=nullptr;
    std::uint64_t program_begin_=0,program_end_=0;
    std::vector<Sample> samples_;
    std::atomic<bool> stop_{false};std::thread sampler_;
};
#else
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <dlfcn.h>
#include <fstream>
#include <map>
#include <memory>
#include <pthread.h>
#include <stdexcept>
#include <string>
#include <tuple>
#include <ucontext.h>
#include <unistd.h>
#include <unwind.h>
#include <vector>
#ifndef sigev_notify_thread_id
#define sigev_notify_thread_id _sigev_un._tid
#endif

class SampleProfiler {
public:
    // Samples the calling thread's processor time from now until destruction (BT2_SAMPLE_INTERVAL_US, default 1000).
    explicit SampleProfiler(std::string path):path_(std::move(path)) {
        frames_.reset(new std::uint64_t[capacity*depth]); // Filled from the signal handler (no allocation there); untouched pages stay free.
        Dl_info own{};
        if(!dladdr(reinterpret_cast<void*>(&SampleProfiler::onSignal),&own))throw std::runtime_error("sample profiler: the program's own module not found");
        program_base_=reinterpret_cast<std::uint64_t>(own.dli_fbase);
        static std::atomic<bool> installed{false};
        if(!installed.exchange(true)) {
            struct sigaction action{};
            action.sa_sigaction=&SampleProfiler::onSignal;action.sa_flags=SA_SIGINFO|SA_RESTART;sigemptyset(&action.sa_mask);
            if(sigaction(SIGPROF,&action,nullptr))throw std::runtime_error("sample profiler: SIGPROF not taken");
        }
        current_=this;
        clockid_t clock{};
        if(pthread_getcpuclockid(pthread_self(),&clock))throw std::runtime_error("sample profiler: no processor time clock for the thread");
        sigevent event{};event.sigev_notify=SIGEV_THREAD_ID;event.sigev_signo=SIGPROF;event.sigev_notify_thread_id=gettid();
        if(timer_create(clock,&event,&timer_))throw std::runtime_error("sample profiler: no timer");
        const char* interval_text=std::getenv("BT2_SAMPLE_INTERVAL_US");
        const long long interval_ns=(interval_text?std::atoll(interval_text):1000)*1000;
        itimerspec spec{};spec.it_interval.tv_sec=time_t(interval_ns/1000000000);spec.it_interval.tv_nsec=long(interval_ns%1000000000);spec.it_value=spec.it_interval;
        timer_settime(timer_,0,&spec,nullptr);
    }
    SampleProfiler(const SampleProfiler&)=delete;
    SampleProfiler& operator=(const SampleProfiler&)=delete;
    ~SampleProfiler() {
        timer_delete(timer_);
        if(current_==this)current_=nullptr;
        const std::size_t count=std::min<std::size_t>(count_.load(),capacity);
        // One line per place as on Windows; and each sample's frames in the program (innermost first), counted per stack.
        std::map<std::tuple<std::string,std::uint64_t,std::uint64_t>,unsigned> places;
        std::map<std::vector<std::uint64_t>,unsigned> stacks;
        std::map<std::uint64_t,std::pair<std::string,std::uint64_t>> modules; // By address: file name and base.
        const auto module=[&](std::uint64_t at)->std::pair<std::string,std::uint64_t> {
            Dl_info info{};
            if(!dladdr(reinterpret_cast<void*>(at),&info) || !info.dli_fname)return {"?",0};
            std::string file(info.dli_fname);const auto slash=file.find_last_of('/');
            return {slash==std::string::npos?file:file.substr(slash+1),reinterpret_cast<std::uint64_t>(info.dli_fbase)};
        };
        for(std::size_t n=0;n<count;++n) {
            const std::uint64_t* frames=&frames_[n*depth];
            std::vector<std::uint64_t> own;std::uint64_t caller=0;
            for(std::size_t d=0;d<depth && frames[d];++d) {
                auto found=modules.find(frames[d]);
                if(found==modules.end())found=modules.emplace(frames[d],module(frames[d])).first;
                if(found->second.second!=program_base_)continue;
                own.push_back(frames[d]-program_base_);
                if(!caller && d)caller=frames[d]-program_base_;
            }
            const auto& [file,base]=modules.find(frames[0])->second;
            const bool inside=base==program_base_;
            ++places[{file,inside?frames[0]-base:0,inside?0:caller}];
            if(!own.empty())++stacks[own];
        }
        std::ofstream out(path_);
        out<<"samples "<<count<<"\n";
        for(const auto& [place,samples]:places)out<<std::get<0>(place)<<' '<<std::hex<<std::get<1>(place)<<std::dec<<' '<<samples<<' '<<std::hex<<std::get<2>(place)<<std::dec<<"\n";
        std::ofstream stack_out(path_+".stacks");
        for(const auto& [frames,samples]:stacks) {
            stack_out<<samples;
            for(const auto at:frames)stack_out<<' '<<std::hex<<at<<std::dec;
            stack_out<<"\n";
        }
    }

private:
    static constexpr std::size_t capacity=600'000,depth=24; // Ten minutes of a busy thread.
    static inline thread_local SampleProfiler* current_=nullptr;
    struct Walk {std::uint64_t* out;std::uint64_t at;std::size_t n=0;unsigned skipped=0;bool found=false;};
    static _Unwind_Reason_Code step(_Unwind_Context* context,void* data) {
        auto& walk=*static_cast<Walk*>(data);
        int before=0;const std::uint64_t ip=_Unwind_GetIPInfo(context,&before);
        if(!walk.found) { // The handler's own frames and the signal's return first.
            if(ip!=walk.at)return ++walk.skipped>8?_URC_END_OF_STACK:_URC_NO_REASON;
            walk.found=true;walk.out[walk.n++]=ip;return _URC_NO_REASON;
        }
        if(!ip)return _URC_END_OF_STACK;
        walk.out[walk.n++]=before?ip:ip-1; // A return address: the call before it.
        return walk.n<depth?_URC_NO_REASON:_URC_END_OF_STACK;
    }
    static void onSignal(int,siginfo_t*,void* context) {
        SampleProfiler* self=current_;
        if(!self)return;
        const std::size_t n=self->count_.load(std::memory_order_relaxed);
        if(n>=capacity)return;
        const int saved=errno;
        std::uint64_t* out=&self->frames_[n*depth];
        Walk walk{out,std::uint64_t(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP])};
        _Unwind_Backtrace(&SampleProfiler::step,&walk);
        if(!walk.found) {out[0]=walk.at;walk.n=1;} // Code without unwind information: the place alone.
        if(walk.n<depth)out[walk.n]=0;
        self->count_.store(n+1,std::memory_order_relaxed);
        errno=saved;
    }
    std::string path_;timer_t timer_{};
    std::uint64_t program_base_=0;
    std::unique_ptr<std::uint64_t[]> frames_;std::atomic<std::size_t> count_{0};
};
#endif
