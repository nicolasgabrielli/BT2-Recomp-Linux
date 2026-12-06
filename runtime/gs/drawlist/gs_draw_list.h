// The frame record (docs/plans/graphics/NATIVE_RENDERER_PLAN.md, stage 2): what the GS was told to do in one frame, in
// order, as the native renderer and its in-between pictures will draw it. Primitives are expanded (strips and fans into
// their triangles) with their vertices' register values at the kick; each draw is a run of primitives of one type under
// one draw state; uploads, copies, readbacks and CLUT loads sit between the draws where the game put them.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

// A vertex as the GS took it: XYZ in its register's form (XYZ2: Z in bits 32-63; XYZF2: Z in 32-55, F in 56-63), and
// the RGBAQ, ST and UV registers and FOG's F (bits 56-63) when it was written. Every vertex is kept once, in the order
// the game sent them; primitives name theirs by index.
struct GsVertex {std::uint64_t xyz=0,rgbaq=0,st=0;std::uint32_t uv=0;std::uint8_t fog=0;bool fogged=false;};
static_assert(sizeof(GsVertex)==32);

// What decides how a primitive is drawn: the primitive's attributes (PRIM's or PRMODE's, by PRMODECONT) and the registers
// of its context and the global ones.
struct GsDrawState {
    std::uint64_t attributes=0; // PRIM bits 3-10: IIP, TME, FGE, ABE, AA1, FST, CTXT, FIX.
    std::uint64_t tex0=0,clamp=0,tex1=0,xyoffset=0,scissor=0,alpha=0,test=0,fba=0,frame=0,zbuf=0;
    std::uint64_t texa=0,fogcol=0,dimx=0,dthe=0,colclamp=0,pabe=0,texclut=0;
    bool operator==(const GsDrawState&) const=default;
};
struct GsDrawStateHash {
    std::size_t operator()(const GsDrawState& s) const {
        std::uint64_t h=0xCBF29CE484222325ull;
        for(const auto v:{s.attributes,s.tex0,s.clamp,s.tex1,s.xyoffset,s.scissor,s.alpha,s.test,s.fba,s.frame,s.zbuf,s.texa,s.fogcol,s.dimx,s.dthe,s.colclamp,s.pabe,s.texclut})
            h=(h^v)*0x100000001B3ull;
        return std::size_t(h);
    }
};

enum class GsPrimitive : std::uint8_t {point,line,triangle,sprite};
// A run of primitives of one type under one state: `index_count` indices into the frame's vertices from `first_index`
// (1 a point, 2 a line or sprite, 3 a triangle; strips and fans expanded into their triangles).
struct GsDraw {std::uint32_t state=0;GsPrimitive primitive=GsPrimitive::triangle;std::uint32_t first_index=0,index_count=0;};
// A transfer the GS was asked for (TRXDIR 0 host->local, 1 local->host, 2 local->local): its registers, and for an
// upload the hash of its data (FNV-1a over the bytes) and their count.
struct GsTransfer {std::uint64_t bitbltbuf=0,trxpos=0,trxreg=0;unsigned direction=0;std::uint64_t hash=0;std::uint64_t bytes=0;};
struct GsClutLoad {std::uint64_t tex0=0,texclut=0;};

struct GsEvent {enum class Kind : std::uint8_t {draw,transfer,clut_load,finish} kind;std::uint32_t index=0;};

struct GsFrameRecord {
    std::vector<GsDrawState> states;
    std::vector<GsVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<GsDraw> draws;
    std::vector<GsTransfer> transfers;
    std::vector<GsClutLoad> clut_loads;
    std::vector<GsEvent> events; // In GS order.
    std::uint64_t kicks=0;
    // Runs of vertices as tools/graphics/gpu/gif_dump_draws.py splits them (a PRIM write, a TRXDIR write or a change
    // of its state key ends one), so the two decoders' counts can be compared; the record's draws merge further.
    std::uint64_t runs=0;
    void clear() {states.clear();vertices.clear();indices.clear();draws.clear();transfers.clear();clut_loads.clear();events.clear();kicks=0;runs=0;}
};
