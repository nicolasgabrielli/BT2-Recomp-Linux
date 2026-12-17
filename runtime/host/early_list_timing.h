// When the pictures of a fight frame drawn from its display list read a frame early go out (ee/display_list_prediction.h,
// docs/plans/ee/RESPONSIVENESS_PLAN.md step 7). Each frame's pictures go out at the same moments of the game's fields, so
// they stay evenly spaced whatever the work before them took: the frame's anchor is the deadline of the field in which its
// list was read (the game's pace), and its first picture (its first in-between picture, or its own without in-between
// pictures) goes out when 99% of the last 120 frames' first pictures were ready after their anchors, plus a millisecond, as
// FramePacer::waitToShow places the game's own pictures. The frame's in-between pictures follow a step (1/(count+1) of a
// frame) apart, and its own picture a step after the last of them; a picture ready later than its time goes out when
// ready.
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>

class EarlyListTiming {
public:
    using Clock=std::chrono::steady_clock;
    static constexpr double frame_seconds=2*1001.0/60000; // A fight frame: two NTSC fields.

    // A frame's first picture was ready at `ready` (its anchor `anchor`).
    void firstReady(Clock::time_point anchor,Clock::time_point ready) {
        ready_[next_++%ready_.size()]=ready-anchor;
        count_=std::min(count_+1,ready_.size());
    }
    // Picture `k` of a frame with `count` in-between pictures: 1 to count the in-between ones, count + 1 its own.
    Clock::time_point pictureAt(Clock::time_point anchor,unsigned count,unsigned k) const {
        const auto step=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(frame_seconds/(count+1)));
        return anchor+usual()+step*int(k-1);
    }
    // How long after its anchor a frame's first picture goes out (statistics).
    Clock::duration usual() const {
        if(!count_)return Clock::duration::zero();
        auto recent=ready_;
        std::sort(recent.begin(),recent.begin()+std::ptrdiff_t(count_));
        return recent[std::min(count_-1,count_*99/100)]+std::chrono::milliseconds(1);
    }

private:
    std::array<Clock::duration,120> ready_{};std::size_t next_=0,count_=0;
};
