// A VIF1 display list as the DMA channel sends it from a source chain (EeRuntime::frameVif1Start): each tag's upper
// 64 bits (two VIF codes) and then its data qwords, in order, with the HUD's DIRECT blocks among them. Read the same way
// when the game sends the list and when it is read a frame before (ee/display_list_prediction.h).
#pragma once
#include "ee/dma_chain.h"
#include "ee/hud_packets.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

struct Vif1List {
    std::vector<std::uint32_t> words;
    std::vector<std::pair<std::size_t,std::uint32_t>> tags; // Each tag's first word index and its address.
    // The HUD's packets in the list (ee/hud_packets.h), as ranges of its words: their DIRECT blocks go on the HUD's route.
    hud_packets::Words hud;
};

// Fills `list` from `chain` (its buffers are reused). `ram` is the memory the chain was walked in.
void readVif1List(const DmaChain& chain,const std::uint8_t* ram,Vif1List& list);
// The same into memory of the caller's: the list's words (vif1ListWords(chain) of them) to `out`, its HUD ranges to `hud`,
// and each tag's first word and address to `tags` when given (a run-ahead child writes the words straight into the memory
// it shares with the game, probe/run_ahead_children.h).
std::size_t vif1ListWords(const DmaChain& chain);
void readVif1List(const DmaChain& chain,const std::uint8_t* ram,std::uint32_t* out,hud_packets::Words& hud,std::vector<std::pair<std::size_t,std::uint32_t>>* tags);
