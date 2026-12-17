#include "gs/gpu/in_between_frames.h"
#include "ee/hud_packets.h"
#include "host/thread_priority.h"
#include "host/thread_time.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

InBetweenFrames::InBetweenFrames(GpuGsMirror& primary,const Vif1& vif1,unsigned super_sampling,bool hd_textures,bool replay_only,bool graphics_queue)
    :replay_only(replay_only),graphics_queue(graphics_queue),primary_(primary),
     thread_([](std::span<const std::uint8_t>,bool){throw std::logic_error("60 fps battles: the thread takes tasks only");},
             []{GpuGsBackend::registerRenderThread(1);giveWayToTheGame();}) {
    mirror_.attachShared(sink_,primary,super_sampling,graphics_queue);
    if(std::getenv("BT2_GPU_TIMESTAMPS"))mirror_.enableTimestamps(); // Its GPU time per picture, printed at the end.
    names_.count_drawn=false; // Only the main renderer's names keep the naming log.
    timing_=std::getenv("BT2_IN_BETWEEN_TIMES")!=nullptr;
    // The renderer's GS thread names its textures; replays draw each frame after its flip.
    if(hd_textures)mirror_.shareHdTextures(primary,names_,replay_only);
    recording_.start=std::make_unique<Vif1>(vif1);
    if(const char* dump=std::getenv("BT2_IN_BETWEEN_GIF_DUMP")) {
        unsigned from=0,count=0;int used=0;
        if(std::sscanf(dump,"%u:%u:%n",&from,&count,&used)!=2 || !used)throw std::runtime_error("BT2_IN_BETWEEN_GIF_DUMP: expected <first flip>:<flips>:<file>");
        gif_dump_.open(dump+used,std::ios::binary);
        if(!gif_dump_)throw std::runtime_error("BT2_IN_BETWEEN_GIF_DUMP: cannot write the file");
        gif_dump_from_=from;gif_dump_to_=from+count;
    }
}

InBetweenFrames::~InBetweenFrames() {
    try {thread_.drain();} catch(...) {} // A queued frame uses this.
    std::cerr<<std::dec<<"60 fps battles: "<<drawn<<" in-between pictures drawn, "<<shown<<" shown";
    if(others_drawn+others_left_out)std::cerr<<" (of them "<<others_drawn<<" after the first of their frame; "<<others_left_out<<" more left out as late ("<<others_gpu_busy<<" with the GPU busy), "
                                             <<primary_.picturesDroppedLate()<<" by the window, "<<primary_.picturesReplaced()<<" replaced there by newer ones; with the GPU busy "
                                             <<others_main_busy<<" with the main frame on it; "<<others_no_room
                                             <<" frames ended without room for the next; frames with 0 to 7 after the first:";
    if(others_drawn+others_left_out) {for(const auto n:others_per_frame)std::cerr<<' '<<n;std::cerr<<")";}
    std::cerr<<"; "<<unpaired<<" fight frames unpaired, "
        <<not_fights<<" other frames, "<<skipped<<" skipped with the GPU behind, "<<camera_cuts<<" camera cuts, "<<scene_changes<<" scene changes, "<<blended_words<<" words blended, "<<refused_pairs<<" changed unpack pairs left as the newer frame's; "<<late<<" not ready in time (skipped); the game waited "<<waited_seconds*1000<<" ms for them (over 2 ms at "<<paced_waits<<" flips; "<<rests<<" heavy stretches rested); "
        <<(drawn?drawing_seconds*1000/drawn:0)<<" ms per in-between picture drawn (the longest "<<slowest_seconds*1000<<" ms)";
    if(names_.shared_hits+names_.shared_misses)std::cerr<<"; texture hashes taken from the main renderer's: "<<names_.shared_hits<<" of "<<names_.shared_hits+names_.shared_misses;
    if(drawn) {
        const double per=1000.0/drawn;
        std::cerr<<"; per picture drawn: state taken "<<split.take*per<<" ms, lists paired and blended "<<split.blend*per
            <<", VIF1/VU1 run and handed on "<<split.run*per<<", the rest handed on and waits for the GS thread "<<split.finish*per
            <<" (the thread's processor time "<<split.processor*per<<" ms)";
    }
    if(started_) {
        const auto gs=mirror_.renderThreadTotals();
        std::cerr<<"; its GS thread per frame: "<<gs.busy*1000/double(started_)<<" ms working, "<<gs.processor*1000/double(started_)<<" ms of processor time, "
                 <<gs.paused*1000/double(started_)<<" ms paused for the device's frame changes";
    }
    std::cerr<<std::endl;
    if(timing_) {
        std::ofstream out(std::getenv("BT2_IN_BETWEEN_TIMES"));
        out<<"job wait begin done t end\n";
        for(const auto& x:timings_)out<<x.job<<' '<<x.wait<<' '<<x.begin<<' '<<x.done<<' '<<x.t<<' '<<x.end<<'\n';
    }
}

void InBetweenFrames::run() {
    Job job;
    {std::lock_guard<std::mutex> hold(lock_);job=std::move(jobs_.front());jobs_.pop_front();}
    bool ready=false;std::exception_ptr failure;
    try {ready=job.predicted?drawPredicted(std::move(job.frame),job):draw(std::move(job.frame),job);}
    catch(...) {failure=std::current_exception();}
    {
        std::lock_guard<std::mutex> hold(lock_);
        if(ready && ready_job_!=job.id) {ready_job_=job.id;ready_at_=std::chrono::steady_clock::now();} // A replay's picture.
        if(failure && !failure_)failure_=failure;++finished_;
        held_[job.id%held_.size()]=Held{job.id,ready && !failure,first_picture_};
    }
    done_.notify_all();
}

bool InBetweenFrames::readyFor(std::uint64_t job) {
    std::lock_guard<std::mutex> hold(lock_);
    const auto& h=held_[job%held_.size()];return h.job==job && h.ready && !failure_;
}

std::pair<unsigned,unsigned> InBetweenFrames::pictureSizeFor(std::uint64_t job) {
    std::lock_guard<std::mutex> hold(lock_);
    const auto& h=held_[job%held_.size()];return h.job==job?h.size:std::pair<unsigned,unsigned>{0,0};
}

bool InBetweenFrames::wait() {
    // Also what is drawn as it comes, when no frame is pending.
    const auto begin=std::chrono::steady_clock::now();
    thread_.drain();
    waited_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
    std::lock_guard<std::mutex> hold(lock_);
    if(failure_) {auto failure=failure_;failure_=nullptr;std::rethrow_exception(failure);}
    return started_ && ready_job_==started_-1;
}

void InBetweenFrames::markReady(std::uint64_t job) {
    std::lock_guard<std::mutex> hold(lock_);ready_job_=job;ready_at_=std::chrono::steady_clock::now();
}

void InBetweenFrames::keepPace() {
    const auto begin=std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> hold(lock_);
    const std::uint64_t depth=running_ahead.load()?2:1;
    done_.wait(hold,[this,depth]{return finished_+depth>=started_ || failure_;});
    if(failure_) {auto failure=failure_;failure_=nullptr;std::rethrow_exception(failure);}
    const double waited=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
    waited_seconds+=waited;
    const bool long_wait=waited>0.002;
    paced_waits+=long_wait;
    recent_waits_=(recent_waits_<<1)|(long_wait?1u:0u);
    if(resting_)--resting_;
    else if(std::popcount(recent_waits_&0xFFu)>=3) {resting_=rest_flips;recent_waits_=0;++rests;}
    rested_[rested_at_++%rested_.size()]=resting_!=0;
    if(rested_.count()>rested_.size()/2)
        throw std::runtime_error("the processor does not keep up with the in-between pictures (they rested at "+std::to_string(rested_.count())
                                 +" of the last "+std::to_string(rested_.size())+" flips, the game waiting for them); turned off to keep the game's pace");
}

bool InBetweenFrames::busy() {
    std::lock_guard<std::mutex> hold(lock_);
    return finished_<started_;
}

bool InBetweenFrames::keepsUp(bool late) {
    recent_=(recent_<<1)|(late?0u:1u);
    return std::popcount(recent_)>=29;
}

bool InBetweenFrames::ready() {
    std::lock_guard<std::mutex> hold(lock_);
    return started_ && ready_job_==started_-1 && !failure_;
}

void InBetweenFrames::start(bool fight,const Vif1& vif1,const std::array<std::uint64_t,15>& privileged,unsigned crt_mode,unsigned field,unsigned next_slot) {
    {
        // Done at the flip already (wait or keepPace); kept for callers that start without it.
        std::unique_lock<std::mutex> hold(lock_);
        done_.wait(hold,[this]{return finished_+1>=started_ || failure_;});
    }
    // The recording becomes the job's frame; a frame the thread is done with records the next one.
    Frame finished=std::move(recording_);
    finished.fight=fight;
    {
        std::lock_guard<std::mutex> hold(lock_);
        if(free_.empty())recording_=Frame{};
        else {recording_=std::move(free_.back());free_.pop_back();}
    }
    recording_.used=0;recording_.handed=0;recording_.fight=false;recording_.streamed=false;
    recording_.start=std::make_unique<Vif1>(vif1);recording_.slot=next_slot;
    if(predicting) {
        // Drawn from its prediction (predict): the frame as the game sent it was only checked. The next frame is drawn
        // from its prediction too, not as it comes.
        {std::lock_guard<std::mutex> hold(lock_);free_.push_back(std::move(finished));}
        previous_fight_=false;
        return;
    }
    skipped_last_=skip_next_ && fight && !replay_only && !resting_;
    skipped+=skipped_last_;
    previous_fight_=fight && !replay_only && !resting_ && !skip_next_; // The next frame is drawn as it comes (not while resting: keepPace).
    skip_next_=false;
    {
        std::lock_guard<std::mutex> hold(lock_);
        jobs_.push_back(Job{std::move(finished),privileged,crt_mode,field,started_,std::chrono::steady_clock::now()});
        ++started_;
    }
    thread_.pushTask([this]{run();});
}

InBetweenFrames::Event& InBetweenFrames::Frame::next(bool vif1) {
    if(used==events.size())events.emplace_back();
    auto& e=events[used++];
    e.vif1=vif1;e.words.clear();e.output.clear();e.ends.clear();e.walked=false;
    return e;
}

std::span<const std::uint32_t> InBetweenFrames::takeVif1Transfer(std::vector<std::uint32_t>& words,const std::vector<std::pair<std::size_t,std::size_t>>& hud) {
    // The frame's first list: the GS input before it, for the frame two later's prediction (predict).
    if(std::none_of(recording_.events.begin(),recording_.events.begin()+std::ptrdiff_t(recording_.used),[](const Event& e){return e.vif1;})) {
        pre_list_[0]=std::move(pre_list_[1]);pre_list_[1].clear();
        for(std::size_t n=0;n<recording_.used;++n)pre_list_[1].push_back(recording_.events[n].output);
        pre_lists_seen_=std::min(pre_lists_seen_+1,2u);
    }
    // The event's words are not written again until its frame is recycled (events lie in a deque: they stay put).
    auto& e=recording_.next(true);
    e.words.swap(words);e.hud=hud;
    if(previous_fight_)hand();
    return e.words;
}

void InBetweenFrames::gsInput(std::span<const std::uint8_t> data,bool from_vif1) {
    auto& f=recording_;
    auto& e=from_vif1 && f.used && f.events[f.used-1].vif1?f.events[f.used-1]:f.next(false);
    e.output.insert(e.output.end(),data.begin(),data.end());e.ends.push_back(e.output.size());
}

void InBetweenFrames::hand() {
    auto& f=recording_;
    std::vector<const Event*> events;
    for(std::size_t n=f.handed;n<f.used;++n)events.push_back(&f.events[n]);
    if(events.empty())return;
    const bool first=!f.streamed;
    f.streamed=true;f.handed=f.used;
    // Its failure is the frame's (wait rethrows it); nothing is drawn after one.
    thread_.pushTask([this,events=std::move(events),first,start=f.start.get(),slot=f.slot] {
        {std::lock_guard<std::mutex> hold(lock_);if(failure_)return;}
        try {drawEvents(events,first,start,slot);}
        catch(...) {std::lock_guard<std::mutex> hold(lock_);if(!failure_)failure_=std::current_exception();}
    });
}

void InBetweenFrames::send(std::span<const std::uint8_t> data,GsCommandSink::Route route) {
    if(data.empty())return;
    if(gif_dump_.is_open()) {
        const auto size=std::uint32_t(data.size());
        gif_dump_frame_.push_back('T');
        gif_dump_frame_.insert(gif_dump_frame_.end(),reinterpret_cast<const char*>(&size),reinterpret_cast<const char*>(&size)+4);
        gif_dump_frame_.insert(gif_dump_frame_.end(),reinterpret_cast<const char*>(data.data()),reinterpret_cast<const char*>(data.data())+data.size());
    }
    sink_.transferFrom(route,data);
}

void InBetweenFrames::sendDirect(std::span<const std::uint8_t> data,const Event& event,std::span<const std::uint32_t> list) {
    const auto* first=reinterpret_cast<const std::uint8_t*>(list.data());
    const bool hud=!event.hud.empty() && data.data()>=first && data.data()<first+list.size()*4
                   && hud_packets::inWords(event.hud,std::size_t(data.data()-first)/4);
    send(data,hud?GsCommandSink::Route::hud:GsCommandSink::Route::direct);
}

// On the thread: the newer frame's input with its lists blended against the older frame's, run on a copy of
// VIF1/VU1 as the frame started and drawn over the main renderer's GS state as it started. The VIF1 transfers
// pair in order and each pair must pair code for code; no in-between picture across a camera cut
// (vu/vif1_blend.h). Once a pair fails the rest runs as it is (that picture is not shown).
void InBetweenFrames::drawEvents(const std::vector<const Event*>& events,bool first,const Vif1* start,unsigned slot,unsigned count) {
    using Clock=std::chrono::steady_clock;
    const auto since=[](Clock::time_point from){return std::chrono::duration<double>(Clock::now()-from).count();};
    const auto begin=Clock::now();
    const double begin_processor=threadProcessorSeconds();
    if(first) {
        stream_=Stream{};
        for(std::size_t n=0;n<previous_.used;++n)if(previous_.events[n].vif1)stream_.older.push_back(&previous_.events[n]);
        stream_.vif1.emplace(*start);stream_.vif1->vu.hash_kicks=false; // The game's output alone is hashed.
        stream_.count=std::clamp(count?count:pictures.load(),1u,7u);
        sink_.hud_stretch=hud_stretch.load();
        mirror_.takeState(primary_,slot);
        stream_.split.take+=since(begin);
    }
    const Vu1::Kick to_gs=[this](std::span<const std::uint8_t> data){send(data,GsCommandSink::Route::kick);};
    for(const auto* e:events) {
        if(!e->vif1) {
            const auto at=Clock::now();
            e->eachOutput([this](std::span<const std::uint8_t> data){send(data);});
            stream_.split.run+=since(at);
            continue;
        }
        const auto blend_begin=Clock::now();
        const Event* older=stream_.next<stream_.older.size()?stream_.older[stream_.next]:nullptr;
        ++stream_.next;
        bool mid=false; // The list blended into blended_.
        if(stream_.paired && older) {
            const auto* x=older->walk();const auto* y=e->walk();
            auto pairing=x && y?pairVif1(x->unpacks,y->unpacks):std::nullopt;
            if(pairing) {pairing->older_directs=&x->directs;pairing->newer_directs=&y->directs;}
            if(!pairing)stream_.paired=false;
            else if(cameraTurn(*pairing,older->words,e->words)<0.906f) {++camera_cuts;stream_.paired=false;}
            else {
                std::size_t refused=0,words=0;
                blendVif1(blended_,*pairing,older->words,e->words,scan_replay?1.0f:1.0f/float(stream_.count+1),&words,nullptr,&refused);mid=true;
                refused_pairs+=refused;blended_words+=words;
                if(!sameScene(refused,pairing->pairs.size())) {++scene_changes;stream_.paired=false;mid=false;} // vu/vif1_blend.h
            }
            if(mid && stream_.count>1)stream_.pairings.push_back(std::move(pairing));
        } else stream_.paired=false;
        const auto run_begin=Clock::now();
        stream_.split.blend+=std::chrono::duration<double>(run_begin-blend_begin).count();
        const std::span<const std::uint32_t> list=mid?std::span<const std::uint32_t>(blended_):std::span<const std::uint32_t>(e->words);
        stream_.vif1->run(list,[this,e,list](std::span<const std::uint8_t> data){sendDirect(data,*e,list);},to_gs);
        stream_.split.run+=since(run_begin);
    }
    const auto submit_begin=Clock::now();
    mirror_.submit(); // The device's frame changes never wait for an open command buffer of this renderer.
    stream_.split.finish+=since(submit_begin);
    stream_.seconds+=since(begin);
    stream_.split.processor+=threadProcessorSeconds()-begin_processor;
}

// On the thread, at the newer frame's flip: the in-between picture drawn as the frame came, or else the
// real frame. The second renderer only submits (its flushes leave the device's frame to the main renderer).
bool InBetweenFrames::draw(Frame finished,const Job& job) {
    const auto begin=std::chrono::steady_clock::now();
    const double begin_processor=threadProcessorSeconds();
    // BT2_SIXTY_FPS_SLOW=<from flip>:<to flip>:<ms>: each in-between picture of those flips takes that much longer (a heavy
    // stretch on demand, to check keepPace's rest).
    static const auto slow=[]()->std::array<unsigned,3> {
        const char* text=std::getenv("BT2_SIXTY_FPS_SLOW");unsigned from=0,to=0,ms=0;
        if(text && std::sscanf(text,"%u:%u:%u",&from,&to,&ms)!=3)throw std::runtime_error("BT2_SIXTY_FPS_SLOW is <from flip>:<to flip>:<ms>");
        return {from,to,ms};
    }();
    if(finished.streamed && job.field>=slow[0] && job.field<slow[1])std::this_thread::sleep_for(std::chrono::milliseconds(slow[2]));
    bool ready=false;
    if(finished.streamed) {
        for(std::size_t n=finished.handed;n<finished.used;++n)finished.events[n].eachOutput([this](std::span<const std::uint8_t> data){send(data);});
        mirror_.submit();
        if(finished.fight && stream_.paired && !stream_.older.empty() && stream_.next==stream_.older.size()) {
            picture_=mirror_.vsync(job.privileged,job.crt_mode,job.field);
            ready=picture_.first!=0;
            if(ready) {
                first_picture_=picture_;
                if(stream_.count>1)mirror_.markGpuPoint(); // drawOthers.
                if(hold_pictures)mirror_.holdPicture(unsigned(job.id%GpuGsBackend::held_slots)); // Shown a field later in delayed fights.
                markReady(job.id);
                if(on_picture) {++due;on_picture(job.id,1.0/double(stream_.count+1),1.0/double(stream_.count+1));}
            }
        }
        if(ready) {
            ++drawn;
            const double finishing=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
            const double took=stream_.seconds+finishing;
            stream_estimate_=stream_estimate_==0?stream_.seconds:0.8*stream_estimate_+0.2*stream_.seconds;
            drawing_seconds+=took;slowest_seconds=std::max(slowest_seconds,took);
            split.take+=stream_.split.take;split.blend+=stream_.split.blend;split.run+=stream_.split.run;
            split.finish+=stream_.split.finish+finishing;
            split.processor+=stream_.split.processor+threadProcessorSeconds()-begin_processor;
            if(on_picture && stream_.count>1 && stream_.pairings.size()==stream_.older.size()) {due+=stream_.count-1;drawOthers(finished,job,took);}
        } else ++(finished.fight?unpaired:not_fights);
    } else {
        if(!replay_only)++(finished.fight?unpaired:not_fights);
        // Only replayed: the renderer follows the frame (its registers, transfers and palettes) without drawing it, as the
        // next picture takes the main renderer's GS memory anyway (takeState). Replay checks scan these frames out: drawn.
        const bool skip=!replay_only;
        if(skip)mirror_.skipDrawing(true);
        for(std::size_t n=0;n<finished.used;++n)finished.events[n].eachOutput([this](std::span<const std::uint8_t> data){send(data);});
        mirror_.submit();
        if(skip)mirror_.skipDrawing(false);
        if(replay_only) {picture_=mirror_.vsync(job.privileged,job.crt_mode,job.field);ready=picture_.first!=0;first_picture_=picture_;}
    }
    dumpFrame(job.field);
    {std::lock_guard<std::mutex> hold(lock_);free_.push_back(std::move(previous_));}
    previous_=std::move(finished);
    previous_.start.reset(); // Only the newer frame's start is used.
    return ready;
}

bool InBetweenFrames::predict(Predicted p) {
    if(pre_lists_seen_<2)return false;
    {
        std::unique_lock<std::mutex> hold(lock_);
        const std::uint64_t depth=running_ahead.load()?2:1;
        done_.wait(hold,[this,depth]{return finished_+depth>=started_ || failure_;});
    }
    Frame frame;
    {
        std::lock_guard<std::mutex> hold(lock_);
        if(!free_.empty()) {frame=std::move(free_.back());free_.pop_back();}
    }
    frame.used=0;frame.handed=0;frame.fight=true;frame.streamed=false;
    const auto& pre=pre_list_[p.further?1:0]; // The GS input before the list two frames before this one.
    for(const auto& output:pre) {auto& e=frame.next(false);e.output=output;e.ends.push_back(output.size());}
    auto& list=frame.next(true);
    list.words=p.words;list.hud=p.hud;
    frame.start=std::make_unique<Vif1>(*recording_.start);frame.slot=recording_.slot;
    while(!expected_.empty() && expected_.front().field>=p.tag)expected_.pop_front(); // A field predicted again.
    expected_.push_back(Expected{p.tag,pre,std::move(p.words),std::move(p.hud)});
    while(expected_.size()>2)expected_.pop_front();
    skipped_last_=skip_next_ && !replay_only && !resting_;skipped+=skipped_last_;skip_next_=false;
    const unsigned count=resting_ || skipped_last_ || p.own_only?0u:std::min(pictures.load(),7u);
    {
        std::lock_guard<std::mutex> hold(lock_);
        job_timing_[started_%job_timing_.size()]=JobTiming{started_,p.anchor,count};
        jobs_.push_back(Job{std::move(frame),p.privileged,p.crt_mode,p.shown_flip,started_,std::chrono::steady_clock::now(),true,p.anchor,p.tag,count,!p.own_only});
        ++started_;
    }
    ++predicted_frames;predicting=true;previous_fight_=false;
    thread_.pushTask([this]{run();});
    return true;
}

bool InBetweenFrames::matchesPrediction(std::span<const std::uint32_t> words,const hud_packets::Words& hud,std::uint64_t field) {
    while(!expected_.empty() && expected_.front().field<field)expected_.pop_front();
    if(expected_.empty() || expected_.front().field!=field)return false;
    const Expected e=std::move(expected_.front());expected_.pop_front();
    if(!std::equal(words.begin(),words.end(),e.words.begin(),e.words.end()) || hud!=e.hud)return false;
    if(recording_.used!=e.pre.size())return false;
    for(std::size_t n=0;n<recording_.used;++n)if(recording_.events[n].vif1 || recording_.events[n].output!=e.pre[n])return false;
    return true;
}

std::chrono::steady_clock::time_point InBetweenFrames::predictedOwnAt(std::uint64_t job) {
    const auto& j=job_timing_[job%job_timing_.size()];
    std::lock_guard<std::mutex> hold(timing_lock_);
    return early_timing_.pictureAt(j.anchor,j.count,j.count+1);
}

void InBetweenFrames::predictedOwnReady(std::uint64_t job,std::chrono::steady_clock::time_point ready) {
    const auto& j=job_timing_[job%job_timing_.size()];
    if(j.job!=job)return;
    const auto step=std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(frame_seconds/double(j.count+1)));
    std::lock_guard<std::mutex> hold(timing_lock_);
    early_timing_.firstReady(j.anchor,ready-step*int(j.count));
}

bool InBetweenFrames::drawOwn(const Frame& frame,const Job& job) {
    sink_.hud_stretch=hud_stretch.load();
    mirror_.takeState(primary_,frame.slot);
    Vif1 vif1(*frame.start);vif1.vu.hash_kicks=false;
    const Vu1::Kick to_gs=[this](std::span<const std::uint8_t> data){send(data,GsCommandSink::Route::kick);};
    for(std::size_t n=0;n<frame.used;++n) {
        const auto& e=frame.events[n];
        if(!e.vif1) {e.eachOutput([this](std::span<const std::uint8_t> data){send(data);});continue;}
        vif1.run(e.words,[this,&e](std::span<const std::uint8_t> data){sendDirect(data,e,e.words);},to_gs);
    }
    mirror_.submit();
    picture_=mirror_.vsync(job.privileged,job.crt_mode,job.field);
    return picture_.first!=0;
}

// On the thread: a predicted frame's pictures (the top). The first in-between picture is drawn as a frame that came is
// (drawEvents: its lists blended against the frame before's); then with own_pictures the frame's own picture, replayed as
// it is, its scanout held; then the other in-between pictures while the GPU has room for them before their times, as
// drawOthers places them. Each in-between picture is handed over for its time
// (EarlyListTiming), left out by the presenter when it comes out more than half a step late; the own picture a step after
// the last of them, never left out.
bool InBetweenFrames::drawPredicted(Frame finished,const Job& job) {
    using Clock=std::chrono::steady_clock;
    const auto span=[](double seconds){return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));};
    const unsigned count=job.count;
    const auto step=span(frame_seconds/double(count+1));
    const auto at=[&](unsigned k){std::lock_guard<std::mutex> hold(timing_lock_);return early_timing_.pictureAt(job.anchor,count,k);};
    bool own=false;Clock::time_point own_ready{};
    const auto drawOwnHere=[&] {
        if(!own_pictures.load() || own)return;
        const auto from=Clock::now();
        if(!drawOwn(finished,job))return;
        mirror_.markGpuPoint();
        mirror_.holdPicture(ownSlot(job.id));
        own=true;own_ready=Clock::now();
        const double took=std::chrono::duration<double>(own_ready-from).count();
        other_seconds_=other_seconds_==0?took:0.8*other_seconds_+0.2*took;
    };
    bool paired=false;
    if(count && previous_.fight) {
        const auto begin=Clock::now();
        const double begin_processor=threadProcessorSeconds();
        std::vector<const Event*> events;
        for(std::size_t n=0;n<finished.used;++n)events.push_back(&finished.events[n]);
        drawEvents(events,true,finished.start.get(),finished.slot,count);
        paired=stream_.paired && !stream_.older.empty() && stream_.next==stream_.older.size();
        if(paired) {picture_=mirror_.vsync(job.privileged,job.crt_mode,job.field);paired=picture_.first!=0;}
        if(paired) {
            const auto ready=Clock::now();
            if(job.learn) {std::lock_guard<std::mutex> hold(timing_lock_);early_timing_.firstReady(job.anchor,ready);}
            first_picture_=picture_;markReady(job.id);mirror_.markGpuPoint();
            ++drawn;due+=count;
            const double took=std::chrono::duration<double>(ready-begin).count();
            drawing_seconds+=took;slowest_seconds=std::max(slowest_seconds,took);
            split.take+=stream_.split.take;split.blend+=stream_.split.blend;split.run+=stream_.split.run;split.finish+=stream_.split.finish;
            split.processor+=threadProcessorSeconds()-begin_processor;
            if(other_seconds_==0)other_seconds_=took;
            if(on_predicted_picture && on_predicted_picture(job.id,at(1),step/2,false,job.tag,-1))++shown;
            if(!running_ahead.load())drawOwnHere();
            const auto idle=[this]{return mirror_.gpuPassedPointBefore() && primary_.gpuPassedPoint();};
            unsigned drawn_here=0;
            for(unsigned k=2;k<=count;++k) {
                // Drawn by its time, give or take half a step.
                const auto latest=at(k)+step/2-span(other_seconds_);
                bool gpu_idle=idle();
                while(!gpu_idle && Clock::now()<latest) {std::this_thread::sleep_for(std::chrono::microseconds(500));gpu_idle=idle();}
                // Left out; a later one may still fit (the main renderer's frame may hold the GPU over this one's time only).
                if(!gpu_idle || Clock::now()>latest) {++others_left_out;if(!gpu_idle) {++others_gpu_busy;others_main_busy+=!primary_.gpuPassedPoint();}continue;}
                const auto from=Clock::now();
                if(!drawAt(finished,job,float(double(k)/double(count+1))))break;
                mirror_.markGpuPoint();
                const double other=std::chrono::duration<double>(Clock::now()-from).count();
                other_seconds_=0.8*other_seconds_+0.2*other;
                ++others_drawn;++drawn;++drawn_here;drawing_seconds+=other;slowest_seconds=std::max(slowest_seconds,other);
                if(on_predicted_picture && on_predicted_picture(job.id,at(k),step/2,false,job.tag,-1))++shown;
            }
            ++others_per_frame[std::min<std::size_t>(drawn_here,others_per_frame.size()-1)];
        } else ++unpaired;
    }
    drawOwnHere();
    if(own) {
        // It is ready by its time when the frame's first picture is: with it, the first picture's time covers both.
        if(job.learn) {std::lock_guard<std::mutex> hold(timing_lock_);early_timing_.firstReady(job.anchor,own_ready-step*int(count));}
        if(!paired) {markReady(job.id);first_picture_=picture_;}
        if(on_predicted_picture)on_predicted_picture(job.id,at(count+1),Clock::duration::max(),true,job.tag,int(ownSlot(job.id)));
    }
    {std::lock_guard<std::mutex> hold(lock_);free_.push_back(std::move(previous_));}
    previous_=std::move(finished);
    previous_.start.reset();
    return paired || own;
}

// On the thread, after the first in-between picture of a job: the others, as many as the GPU has room for, each drawn from
// the main renderer's state as the frame started and handed over at once.
// They go only into the GPU's idle time: each waits until the GPU has passed the picture before the last and the main
// renderer's last frame (GpuGsBackend::gpuPassedPoint), and none starts too late to be drawn before the next frame's first
// picture needs the thread. Drawn behind earlier work they queued up on the GPU and held the game's own frames back: at
// 4x a fight at 240 ran at 34 fields a second, and the pictures waiting to be freed filled the video memory (the user's 8x
// fight at 21:9, 2026-12-05).
// Each is placed where it can be shown: drawn in about the time the last one took, after the job's main picture (as the
// window presented it, or as usual when it has not yet), never closer than a step (1/(count+1)) to the picture before, and
// not within half a step of the next frame's own picture. So the pictures follow what the GPU manages instead of fixed
// places, of which the ones it missed left gaps (at 4x and 240: 115 a second shown, gaps of 13 to 22 ms).
// This thread waits for the renderer's GS thread at each picture's end. Handing the state taken, the scanout and the
// handing over to the GS thread instead, so that this thread ran the next picture's VIF1/VU1 meanwhile, was tried on
// 2026-12-16 and dropped: equal at 8x (the GPU the bound), worse at 1x (138 pictures a second against 152 and 160), the GS
// thread falling behind with both threads, given way to the game's, running at once.
void InBetweenFrames::drawOthers(const Frame& frame,const Job& job,double first_seconds) {
    using Clock=std::chrono::steady_clock;
    const auto span=[](double seconds){return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));};
    const double step=1.0/double(stream_.count+1);
    if(other_seconds_==0)other_seconds_=first_seconds;
    // One picture of its own in flight: the processor prepares the next while the GPU draws the last (waiting for the last
    // made them take turns: about 140 pictures a second even at 1x).
    const auto idle=[this]{return mirror_.gpuPassedPointBefore() && primary_.gpuPassedPoint();};
    // The next frame's first picture is drawn on this thread from that frame's commands as they come (they wait behind
    // these): its share of the frame is kept for it, so it is ready at its flip.
    const auto stop=job.at+span(frame_seconds-stream_estimate_-0.002);
    const auto main_shown=[&] {
        const auto shown=primary_.lastMainPresent();
        if(shown>=job.at-std::chrono::milliseconds(5)) {main_offset_=0.9*main_offset_+0.1*std::chrono::duration<double>(shown-job.at).count();return shown;}
        return job.at+span(main_offset_);
    };
    const auto ms=[&job](Clock::time_point at){return std::chrono::duration<double,std::milli>(at-job.at).count();};
    double last=step; // The first picture's place.
    unsigned drawn_here=0;int end=0;
    for(;;) {
        const auto latest=stop-span(other_seconds_);
        const auto wait_from=Clock::now();
        bool gpu_idle=idle();
        while(!gpu_idle && Clock::now()<latest) {std::this_thread::sleep_for(std::chrono::microseconds(500));gpu_idle=idle();}
        if(!gpu_idle || Clock::now()>latest) {
            ++others_left_out;end=1;
            if(!gpu_idle) {++others_gpu_busy;others_main_busy+=!primary_.gpuPassedPoint();}
            break;
        }
        const auto begin=Clock::now();
        const double ready=std::chrono::duration<double>(begin+span(other_seconds_)-main_shown()).count()/frame_seconds;
        const double t=std::max(last+step,ready);
        if(t>1.0-step/2) {++others_no_room;end=2;break;} // The next frame's own picture comes first.
        if(!drawAt(frame,job,float(t))) {end=3;break;}
        mirror_.markGpuPoint();
        const auto done=Clock::now();
        const double took=std::chrono::duration<double>(done-begin).count();
        other_seconds_=0.8*other_seconds_+0.2*took;
        ++others_drawn;++drawn;drawing_seconds+=took;slowest_seconds=std::max(slowest_seconds,took);
        if(timing_)timings_.push_back(Timing{job.id,ms(wait_from),ms(begin),ms(done),float(t),0});
        on_picture(job.id,t,step);
        last=t;++drawn_here;
    }
    ++others_per_frame[std::min<std::size_t>(drawn_here,others_per_frame.size()-1)];
    if(timing_)timings_.push_back(Timing{job.id,0,0,0,0,end});
}

bool InBetweenFrames::drawAt(const Frame& frame,const Job& job,float t) {
    mirror_.takeState(primary_,frame.slot);
    Vif1 vif1(*frame.start);vif1.vu.hash_kicks=false;
    const Vu1::Kick to_gs=[this](std::span<const std::uint8_t> data){send(data,GsCommandSink::Route::kick);};
    std::size_t m=0;
    for(std::size_t n=0;n<frame.used;++n) {
        const auto& e=frame.events[n];
        if(!e.vif1) {e.eachOutput([this](std::span<const std::uint8_t> data){send(data);});continue;}
        if(m>=stream_.pairings.size() || !stream_.pairings[m])return false;
        blendVif1(blended_,*stream_.pairings[m],stream_.older[m]->words,e.words,t);++m;
        vif1.run(blended_,[this,&e](std::span<const std::uint8_t> data){sendDirect(data,e,blended_);},to_gs);
    }
    mirror_.submit();
    picture_=mirror_.vsync(job.privileged,job.crt_mode,job.field);
    return picture_.first!=0;
}

void InBetweenFrames::dumpFrame(unsigned flip) {
    if(!gif_dump_.is_open())return;
    if(flip>=gif_dump_from_ && flip<gif_dump_to_) {
        gif_dump_.write(gif_dump_frame_.data(),std::streamsize(gif_dump_frame_.size()));
        gif_dump_.put('F');gif_dump_.write(reinterpret_cast<const char*>(&flip),4);
    }
    gif_dump_frame_.clear();
}
