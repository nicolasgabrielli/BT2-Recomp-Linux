// The run-ahead follower's feed (host/linux/follower_feed.h): records arrive whole and in order, of any size, the end of
// the stream ends the reader, and a follower that went away lets the game go on.
#include "host/linux/follower_feed.h"
#include <cstdlib>
#include <iostream>
#include <memory>
#include <numeric>
#include <sys/socket.h>
#include <unistd.h>

namespace {
void check(bool ok,const char* what) {
    if(!ok) {std::cerr<<"FAILED: "<<what<<"\n";std::exit(1);}
}
}

int main() {
    {
        int pair[2];check(::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)==0,"socket pair");
        auto writer=std::make_unique<follower_feed::Writer>(pair[0]);
        follower_feed::Reader reader(pair[1]);
        follower_feed::Field field;field.number=7;field.aspect_width=21;field.aspect_height=9;field.request_hash=0x1234;
        field.pads.port1.pressed=0x40;field.pads.port2.sticks={1,2,3,4};field.pads.presses=8;
        // A read-back larger than the reader's buffer and the socket's, so it arrives in pieces.
        std::vector<std::uint8_t> big(3u<<20);std::iota(big.begin(),big.end(),std::uint8_t(0));
        writer->field(field);writer->readback(big);writer->cardTime({0,1,2,3,4,5,6,7});writer->readback({});
        follower_feed::Kind kind{};std::vector<std::uint8_t> bytes;
        check(reader.next(kind,bytes) && kind==follower_feed::Kind::field && bytes.size()==sizeof field,"a field's input first");
        follower_feed::Field got;std::memcpy(&got,bytes.data(),sizeof got);
        check(got.number==7 && got.aspect_width==21 && got.aspect_height==9 && got.request_hash==0x1234 && got.pads==field.pads,"the field's input whole");
        check(reader.next(kind,bytes) && kind==follower_feed::Kind::readback && bytes==big,"a large read-back whole");
        check(reader.next(kind,bytes) && kind==follower_feed::Kind::card_time && bytes==std::vector<std::uint8_t>{0,1,2,3,4,5,6,7},"the card's time");
        check(reader.next(kind,bytes) && kind==follower_feed::Kind::readback && bytes.empty(),"an empty record");
        bool waited=false;
        writer->field(field);
        for(int n=0;n<200 && !waited;++n) {} // The record may or may not be there yet; either way it is read whole.
        check(reader.next(kind,bytes,&waited) && kind==follower_feed::Kind::field,"a later record");
        check(writer->open(),"the writer open while the follower reads");
        writer.reset(); // The game ends.
        check(!reader.next(kind,bytes),"the end of the stream ends the follower");
        ::close(pair[1]);
    }
    {
        // A follower that has gone: the game goes on, and the writer says why it stopped.
        int pair[2];check(::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)==0,"socket pair");
        follower_feed::Writer writer(pair[0]);
        ::close(pair[1]);
        follower_feed::Field field;
        for(int n=0;n<2000 && writer.open();++n) {writer.field(field);::usleep(100);}
        check(!writer.open() && writer.failure()=="the follower ended","a follower gone is let go");
    }
    {
        // A follower too far behind: the writer stops at its limit instead of holding the game's memory.
        int pair[2];check(::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)==0,"socket pair");
        follower_feed::Writer writer(pair[0],1u<<20);
        std::vector<std::uint8_t> chunk(256u<<10);
        for(int n=0;n<64 && writer.open();++n)writer.readback(chunk);
        check(!writer.open() && writer.failure()=="the follower fell behind","a follower that does not read is let go at the limit");
        ::close(pair[1]);
    }
    std::cout<<"Follower feed tests passed\n";
    return 0;
}
