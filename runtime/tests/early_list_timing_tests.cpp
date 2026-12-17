// When the pictures drawn from display lists read a frame early go out (host/early_list_timing.h): synthetic times.
#include "host/early_list_timing.h"
#include <cstdlib>
#include <iostream>

namespace {
void check(bool value,const char* what) {if(!value){std::cerr<<"Early list timing check failed: "<<what<<'\n';std::exit(1);}}
using Clock=EarlyListTiming::Clock;
using std::chrono::microseconds;using std::chrono::milliseconds;
bool near(Clock::duration a,Clock::duration b) {return a-b<microseconds(2) && b-a<microseconds(2);}
}

int main() {
    EarlyListTiming timing;
    const Clock::time_point zero{};
    check(timing.usual()==Clock::duration::zero(),"no frames: at the anchor");
    // A frame's first picture ready 5 ms after its anchor: it goes out a millisecond later.
    timing.firstReady(zero,zero+milliseconds(5));
    check(near(timing.pictureAt(zero,0,1)-zero,milliseconds(6)),"own picture without in-between pictures");
    // With three in-between pictures they are a quarter of a frame apart and the own picture follows the last.
    const auto step=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(EarlyListTiming::frame_seconds/4));
    check(near(timing.pictureAt(zero,3,1)-zero,milliseconds(6)),"the first in-between picture first");
    check(near(timing.pictureAt(zero,3,4)-timing.pictureAt(zero,3,1),3*step),"the own picture three steps after it");
    // Nearly all recent frames count: one slow frame among a hundred does not move the moment, two do.
    for(int n=0;n<99;++n)timing.firstReady(zero,zero+milliseconds(5));
    timing.firstReady(zero,zero+milliseconds(20));
    check(near(timing.usual(),milliseconds(6)),"one slow frame in a hundred and one is left out");
    timing.firstReady(zero,zero+milliseconds(20));
    check(near(timing.usual(),milliseconds(21)),"two are not");
    // Only the last 120 frames count.
    for(int n=0;n<120;++n)timing.firstReady(zero,zero+milliseconds(3));
    check(near(timing.usual(),milliseconds(4)),"the last 120 frames");
    // Pictures ready before the anchor's field ended (a negative time) go out that much before it.
    for(int n=0;n<120;++n)timing.firstReady(zero+milliseconds(10),zero+milliseconds(8));
    check(near(timing.pictureAt(zero+milliseconds(10),0,1)-zero,milliseconds(9)),"before the anchor");
    std::cout<<"Early list timing tests passed\n";
    return 0;
}
