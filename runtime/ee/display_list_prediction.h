// A fight frame's display list read a game frame before the game sends it (docs/plans/ee/RESPONSIVENESS_PLAN.md,
// step 7). Checked on 2026-11-11 by comparing every sent VIF1 chain with copies of main RAM from the four field ends
// before it: a fight frame's list is built in the field in which the list before it was sent; at that field's end every
// tag and every data byte is already what will be sent, except the last tag, which the game turns into END just before
// sending; the game's write pointer (the word at 0x387EAC) then holds that last tag's address, and the lists start
// alternately at two addresses. Menus, which flip every field, build their list in the field before its kick, so the
// pattern does not hold there and nothing is predicted.
//
// The rule checks the pattern on every list sent: the next list is predicted at the end of a field in which a list was
// sent, only while the last two lists started at two different addresses and each ended at the tag the write pointer
// named at the end of the field two before the one that sent it. The prediction is then the chain from where the list
// before last started up to the tag the pointer names now. Nothing of the game is touched: the chain is only read.
#pragma once
#include <array>
#include <cstdint>
#include <optional>

class DisplayListPrediction {
public:
    static constexpr std::uint32_t write_pointer=0x387EAC; // Where the game's list being built ends (its last tag).
    struct Chain {
        std::uint32_t start=0,last_tag=0; // The first tag and the last (END when sent).
        bool operator==(const Chain&) const=default;
    };

    // A list sent (its VIF1 channel started) in field `field`.
    void sent(Chain chain,std::uint64_t field) {
        const auto pointer=pointerAt(field-2);
        const bool ends_as_named=pointer && *pointer==chain.last_tag;
        confirmed_=ends_as_named?confirmed_+1:0;
        if(known_ && chain.start==starts_[1])confirmed_=0; // Two lists in a row from one address: no alternation.
        starts_[0]=starts_[1];starts_[1]=chain.start;known_=known_<2?known_+1:2;
        sent_field_=field;
    }
    // The end of field `field` (the game's work for it done) with the write pointer then: the next list's chain when a
    // list was sent in this field and the pattern holds.
    std::optional<Chain> fieldEnded(std::uint64_t field,std::uint32_t pointer) {
        pointers_[field%pointers_.size()]={field,pointer};
        if(field!=sent_field_ || known_<2 || confirmed_<2 || starts_[0]==starts_[1])return std::nullopt;
        return Chain{starts_[0],pointer};
    }

private:
    struct FieldEnd {std::uint64_t field=~0ull;std::uint32_t pointer=0;};
    std::array<FieldEnd,4> pointers_{};
    std::optional<std::uint32_t> pointerAt(std::uint64_t field) const {
        const auto& p=pointers_[field%pointers_.size()];
        return p.field==field?std::optional<std::uint32_t>(p.pointer):std::nullopt;
    }
    std::array<std::uint32_t,2> starts_{}; // The last two lists' starts, the older first.
    unsigned known_=0,confirmed_=0;        // Lists seen (up to 2); lists in a row that ended where the pointer named.
    std::uint64_t sent_field_=~0ull;       // The field in which the last list was sent.
};
