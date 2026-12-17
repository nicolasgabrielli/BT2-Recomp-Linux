// The feed from a game to its run-ahead follower (probe/run_ahead.h, docs/plans/ee/RUN_AHEAD_PLAN.md): what the game
// read from outside its memory, in the order it read it, so a second copy of the game given it stays the same game.
// Records on a stream socket between the two processes: a kind byte, the size (4 bytes), the bytes.
// The game's side never waits for the follower: records go into a buffer a thread of their own sends from; a follower
// that falls more than `limit` bytes behind, or has gone, is let go (open() turns false, the socket is closed).
#pragma once
#include "services/devices/pad_input.h"
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#include <sys/socket.h>
#include <unistd.h>

namespace follower_feed {

enum class Kind : std::uint8_t {field=1,readback=2,card_time=3};

// A field's input, as the game reads it at the field's start: the game's field count, its service requests' hash so far
// (the drift check: the follower's must be the same there), the controllers, and the aspect ratio's patch then in the
// game's memory (0 x 0: none).
struct Field {
    std::uint32_t number=0,aspect_width=0,aspect_height=0;
    std::uint64_t request_hash=0;
    PadField pads;
};
static_assert(std::is_trivially_copyable_v<Field>);
using CardTime=std::array<std::uint8_t,8>;

inline const char* name(Kind kind) {
    switch(kind) {
    case Kind::field:return "a field's input";
    case Kind::readback:return "GS memory read back";
    case Kind::card_time:return "the memory card's time";
    }
    return "an unknown record";
}

class Writer {
public:
    explicit Writer(int socket,std::size_t limit=std::size_t(256)<<20):socket_(socket),limit_(limit),thread_([this]{send();}) {}
    Writer(const Writer&)=delete;
    Writer& operator=(const Writer&)=delete;
    // Closes without waiting for the follower: it reads to the end and ends.
    ~Writer() {
        {std::lock_guard lock(mutex_);closing_=true;}
        ::shutdown(socket_,SHUT_RDWR); // A send waiting for the follower returns.
        wake_.notify_one();
        thread_.join();
        ::close(socket_);
    }
    void field(const Field& f) {put(Kind::field,&f,sizeof f);}
    void readback(std::span<const std::uint8_t> bytes) {put(Kind::readback,bytes.data(),bytes.size());}
    void cardTime(const CardTime& time) {put(Kind::card_time,time.data(),time.size());}
    // False once the follower has gone or fell too far behind; failure() says which.
    bool open() const {std::lock_guard lock(mutex_);return failure_.empty();}
    std::string failure() const {std::lock_guard lock(mutex_);return failure_;}

private:
    void put(Kind kind,const void* data,std::size_t size) {
        std::unique_lock lock(mutex_);
        if(!failure_.empty())return;
        if(pending_.size()+size+5>limit_) {failure_="the follower fell behind";pending_.clear();lock.unlock();::shutdown(socket_,SHUT_RDWR);return;}
        const auto u=static_cast<std::uint32_t>(size);
        pending_.push_back(static_cast<std::uint8_t>(kind));
        const auto* s=reinterpret_cast<const std::uint8_t*>(&u);pending_.insert(pending_.end(),s,s+4);
        const auto* b=static_cast<const std::uint8_t*>(data);pending_.insert(pending_.end(),b,b+size);
        lock.unlock();
        wake_.notify_one();
    }
    void send() {
        std::vector<std::uint8_t> sending;
        for(;;) {
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock,[&]{return closing_ || !pending_.empty();});
                if(pending_.empty() || !failure_.empty())return;
                sending.swap(pending_);pending_.clear();
            }
            for(std::size_t at=0;at<sending.size();) {
                const auto sent=::send(socket_,sending.data()+at,sending.size()-at,MSG_NOSIGNAL);
                if(sent<=0) {std::lock_guard lock(mutex_);if(failure_.empty())failure_="the follower ended";pending_.clear();return;}
                at+=std::size_t(sent);
            }
            sending.clear();
        }
    }
    int socket_;
    std::size_t limit_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::vector<std::uint8_t> pending_;
    std::string failure_;
    bool closing_=false;
    std::thread thread_; // Last: started once the rest is set up.
};

class Reader {
public:
    explicit Reader(int socket):socket_(socket) {}
    // The next record; false at the stream's end (the game ended). `waited`: whether the record was not there yet.
    bool next(Kind& kind,std::vector<std::uint8_t>& bytes,bool* waited=nullptr) {
        if(waited)*waited=at_==buffer_.size() && !fill(MSG_DONTWAIT);
        std::uint8_t head[5];
        if(!take(head,5))return false;
        kind=static_cast<Kind>(head[0]);
        std::uint32_t size;std::memcpy(&size,head+1,4);
        bytes.resize(size);
        return take(bytes.data(),size);
    }

private:
    // Refills the empty buffer; false when nothing came (the end, or nothing there yet without waiting).
    bool fill(int flags) {
        buffer_.resize(1<<20);at_=0;
        const auto got=::recv(socket_,buffer_.data(),buffer_.size(),flags);
        buffer_.resize(got>0?std::size_t(got):0);
        return got>0;
    }
    bool take(std::uint8_t* out,std::size_t size) {
        while(size) {
            if(at_==buffer_.size() && !fill(0))return false;
            const auto n=std::min(size,buffer_.size()-at_);
            std::memcpy(out,buffer_.data()+at_,n);at_+=n;out+=n;size-=n;
        }
        return true;
    }
    int socket_;
    std::vector<std::uint8_t> buffer_;
    std::size_t at_=0;
};

}
