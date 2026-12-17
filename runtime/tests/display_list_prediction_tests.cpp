// The rule that reads a fight frame's display list a frame early (ee/display_list_prediction.h), on synthetic field
// sequences: no game data.
#include "ee/display_list_prediction.h"
#include <cstdlib>
#include <iostream>

namespace {
void check(bool value,const char* what) {if(!value){std::cerr<<"Display list prediction check failed: "<<what<<'\n';std::exit(1);}}
using Chain=DisplayListPrediction::Chain;
constexpr std::uint32_t a=0x430600,b=0x530680;
// A fight: a list sent every second field from alternating starts, the next one built in the field that sent the last
// (the pointer names its end from that field's end on). Field `field` is the field of a send; returns the prediction at
// its end.
struct Fight {
    DisplayListPrediction rule;std::uint64_t field=10;unsigned frame=0;
    static std::uint32_t endOf(unsigned frame) {return (frame%2?b:a)+0x1000+frame*16;}
    std::optional<Chain> frameStep(bool send_as_built=true) {
        // Field of the send: the list of `frame` goes out; the pointer ends at the next frame's list.
        rule.sent({frame%2?b:a,send_as_built?endOf(frame):endOf(frame)+16},field);
        const auto predicted=rule.fieldEnded(field,endOf(frame+1));
        ++field;
        check(!rule.fieldEnded(field,endOf(frame+1)),"no prediction at the end of a field without a send");
        ++field;++frame;
        return predicted;
    }
};
}

int main() {
    {
        Fight fight;
        // The first list is sent before any pointer is known, the second is one confirmed list: not enough. The third
        // send is the second confirmed one.
        check(!fight.frameStep() && !fight.frameStep(),"nothing predicted before the pattern is seen");
        const auto predicted=fight.frameStep();
        check(predicted && *predicted==Chain{b,Fight::endOf(3)},"the next list: from the start before last to the pointer now");
        for(int n=0;n<10;++n) {
            const auto next=fight.frameStep();
            check(next && next->start==(fight.frame%2?b:a) && next->last_tag==Fight::endOf(fight.frame),"predicted on every fight frame");
        }
        // A list that did not end where the pointer named stops the predictions until two in a row do again.
        check(!fight.frameStep(false),"a list ending elsewhere stops them");
        check(!fight.frameStep(),"one confirmed list after it is not enough");
        check(fight.frameStep().has_value(),"two confirmed lists in a row resume them");
    }
    {
        // Menus: a list every field from alternating starts, each built in the field before its send.
        DisplayListPrediction rule;
        for(std::uint64_t field=10;field<40;++field) {
            const unsigned frame=unsigned(field);
            rule.sent({frame%2?b:a,Fight::endOf(frame)},field);
            check(!rule.fieldEnded(field,Fight::endOf(frame+1)),"nothing predicted in menus");
        }
    }
    {
        // Lists from one address (no alternation): never predicted, however the pointer matches.
        DisplayListPrediction rule;
        for(std::uint64_t field=10;field<40;field+=2) {
            rule.sent({a,Fight::endOf(unsigned(field))},field);
            check(!rule.fieldEnded(field,Fight::endOf(unsigned(field)+2)),"nothing predicted without alternating starts");
            rule.fieldEnded(field+1,Fight::endOf(unsigned(field)+2));
        }
    }
    std::cout<<"Display list prediction tests passed\n";
    return 0;
}
