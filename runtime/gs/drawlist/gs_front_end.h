// The GS front end (docs/plans/graphics/NATIVE_RENDERER_PLAN.md, stage 2): the GS register file followed through the
// accepted GIF stream (gif_reader.h), PACKED data decoded into register writes as the GS does (RGBAQ with the Q an ST
// write left, XYZF2/XYZ2 with ADC), the vertex queue and the assembly of points, lines, line strips, triangles, strips,
// fans and sprites (a PRIM write starts the queue again; XYZ3/XYZF3 add a vertex without drawing), into a frame record
// (gs_draw_list.h). It draws nothing and changes nothing: the native renderer will draw from the record. A register this
// does not know is refused by name (counted, `refused`), never guessed.
#pragma once
#include "gs/drawlist/gif_reader.h"
#include "gs/drawlist/gs_draw_list.h"
#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Counters over every frame recorded, for the census of what the game asks of the GS (feature keys counted per primitive).
struct GsCensus {
    std::uint64_t frames=0,transfers=0,kicks=0,draws=0,primitives=0,vertices=0,uploads=0,upload_bytes=0,copies=0,readbacks=0,clut_loads=0;
    std::uint64_t states=0,most_states=0,most_draws=0,runs=0;
    std::array<std::uint64_t,8> by_type{}; // Primitives by PRIM type 0-7.
    std::vector<std::pair<std::string,std::uint64_t>> features; // Name, primitives drawn with it.
    std::unordered_map<std::string,std::uint32_t> feature_index;
    std::uint32_t featureId(const std::string& name);
    std::uint64_t feature(const std::string& name) const; // Primitives drawn with a feature (0 for one never seen).
    std::string text(std::size_t most_features=60) const;
};

class GsFrontEnd final : public GifEvents {
public:
    GsFrontEnd() {regs[0x1A]=1;} // PRMODECONT starts at 1: PRIM's attributes apply.
    // One accepted GIF transfer, in the order the renderer takes them.
    void transfer(std::span<const std::uint8_t> data);
    // The display flipped: the frame's record is complete; counted into the census, then cleared (its contents stay
    // readable until then through `record`).
    void flip();
    std::array<std::uint64_t,0x64> regs{};
    std::uint32_t q=0x3F800000; // The Q an ST write leaves for the next RGBAQ (PACKED).
    GsFrameRecord record;
    GsCensus census;
    std::uint64_t refused=0;std::map<unsigned,std::uint64_t> refused_registers;

    void prim(std::uint64_t value) override {write(0x00,value);}
    void packed(unsigned descriptor,std::uint64_t lo,std::uint64_t hi) override;
    void reglist(unsigned descriptor,std::uint64_t value) override;
    void image(std::span<const std::uint8_t> data) override;

private:
    void write(unsigned reg,std::uint64_t value);
    void vertex(unsigned reg,std::uint64_t xyz,bool draw);
    void emit(std::uint32_t a,std::uint32_t b,std::uint32_t c,unsigned count,GsPrimitive primitive,unsigned type);
    GsDrawState state() const;
    std::uint32_t internState();
    void startTransfer(std::uint64_t trxdir);
    GifReader reader_;
    std::array<std::uint32_t,3> queue_{};unsigned queued_=0; // The last vertices (indices) and how many (a PRIM write empties it).
    std::uint32_t fan_first_=0;
    std::unordered_map<GsDrawState,std::uint32_t,GsDrawStateHash> state_index_;
    std::uint32_t last_state_=~0u;GsDrawState last_state_value_{};bool state_dirty_=true;
    // gif_dump_draws.py's runs: open while no PRIM or TRXDIR write came and its key (PRIM or PRMODE's attributes with
    // the type, the context's registers with TEX0 whole, the shared ones and SCANMSK) stayed.
    bool run_open_=false,run_key_dirty_=true;std::array<std::uint64_t,20> run_key_{};
    void countRun();
    // Each draw state's census features, kept across frames (states repeat), so a flip only adds counts.
    std::unordered_map<GsDrawState,std::vector<std::uint32_t>,GsDrawStateHash> state_features_;
    std::vector<std::uint64_t> per_state_;
    std::uint64_t upload_left_=0; // Bytes the upload in progress still takes.
    // The upload's hash in four lanes of 8-byte words (FNV-1a steps each, so a word costs one multiply off the critical
    // path), with the bytes taken so far deciding the lane; folded into the transfer's hash after each piece.
    std::array<std::uint64_t,4> upload_lanes_{};std::uint64_t upload_taken_=0;
};
