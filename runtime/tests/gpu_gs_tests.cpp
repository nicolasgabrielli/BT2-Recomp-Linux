// paraLLEl-GS backend on synthetic GIF packets (no game data): drawn pixels checked word by word.
#include "gs/gpu/gpu_gs_backend.h"
#include "gs/cpu/gs_command_sink.h"
#include "gs/gpu/hd_texture_pack.h"
#include "gs/gpu/sample_planes.h"
#include "gs/gpu/native/effect_settings.h"
#include "gs/textures/gs_texture_names.h"
#include "host/display_frame.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
// A+D-only PACKED packet: one GIF tag, then one register write per qword.
std::vector<std::uint8_t> packet(std::span<const std::pair<std::uint64_t,std::uint64_t>> writes) {
    std::vector<std::uint8_t> bytes;
    auto q=[&](std::uint64_t lo,std::uint64_t hi){std::uint8_t b[16];std::memcpy(b,&lo,8);std::memcpy(b+8,&hi,8);bytes.insert(bytes.end(),b,b+16);};
    q(writes.size()|(1ULL<<15)|(1ULL<<60),0xE); // NLOOP, EOP, PACKED, NREG 1: A+D.
    for(const auto& [reg,value]:writes)q(value,reg);
    return bytes;
}
std::vector<std::uint8_t> packet(std::initializer_list<std::pair<std::uint64_t,std::uint64_t>> writes) {
    return packet(std::span<const std::pair<std::uint64_t,std::uint64_t>>(writes.begin(),writes.size()));
}

// The PSMCT32 word at (x, y) of a frame buffer at page 0, 64 pixels wide.
std::uint32_t pixel(std::span<const std::uint32_t> vram,unsigned x,unsigned y) {return vram[GsCommandSink::ct32Word(0,1,x,y)];}
}

// HD texture packs (hd_texture_pack.h): names as PCSX2 reads them and the DDS files the pack loads.
void hdTexturePackFiles() {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("HD texture pack: ")+what);};
    const auto with=HdTexturePack::key("1a-2B-00005a53"),without=HdTexturePack::key("3c-00001a54");
    require(with && with->texture==0x1a && with->palette==0x2b && with->has_palette && with->format==0x1a53,"three parts, bit 14 cleared");
    require(without && without->texture==0x3c && !without->has_palette && without->palette==0 && without->format==0x1a54,"a name without a palette part");
    require(!HdTexturePack::key("1a") && !HdTexturePack::key("1a-2b-3c-4d") && !HdTexturePack::key("1a--2b") && !HdTexturePack::key("1a-zz")
            && !HdTexturePack::key("1a-100000000") && !HdTexturePack::key("11112222333344445-1a"),"not a name: refused");
    auto dds=[](const char* fourcc,std::uint32_t dxgi,std::uint32_t width,std::uint32_t height,std::uint32_t mips,std::size_t data) {
        std::vector<std::uint8_t> file(std::strcmp(fourcc,"DX10")?128:148);
        std::memcpy(file.data(),"DDS ",4);
        std::memcpy(file.data()+12,&height,4);std::memcpy(file.data()+16,&width,4);std::memcpy(file.data()+28,&mips,4);
        std::memcpy(file.data()+84,fourcc,4);
        if(!std::strcmp(fourcc,"DX10"))std::memcpy(file.data()+128,&dxgi,4);
        for(std::size_t i=0;i<data;++i)file.push_back(std::uint8_t(i));
        return file;
    };
    // BC3 (DXGI 77), 8 x 8 with two levels: 4 blocks, then 1.
    const auto bc3=HdTexturePack::readDds(dds("DX10",77,8,8,2,5*16));
    require(bc3 && bc3->format==137 && bc3->levels.size()==2 && bc3->levels[0].size()==64 && bc3->levels[1].size()==16 && bc3->levels[1][0]==64,"BC3 levels");
    // A mip chain shorter than the header says keeps the levels present.
    require(HdTexturePack::readDds(dds("DX10",77,8,8,4,5*16))->levels.size()==2,"short mip chain");
    // DXT1 (BC1, 8 bytes a block) without the DX10 header.
    const auto bc1=HdTexturePack::readDds(dds("DXT1",0,8,8,1,32));
    require(bc1 && bc1->format==133 && bc1->levels[0].size()==32,"DXT1");
    require(!HdTexturePack::readDds(dds("DX10",28,8,8,1,256)),"an uncompressed format is refused");
    require(!HdTexturePack::readDds(std::vector<std::uint8_t>(16)),"not a DDS file");
}

// The pack's loader (hd_texture_pack.h, streaming): a file asked for is loaded on the loader's thread;
// until then a lookup says it is loading; a file that is not a DDS ends refused; a name not in the pack is none.
void hdTexturePackLoading(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("HD texture loading: ")+what);};
    const auto folder=std::filesystem::temp_directory_path()/"bt2-hd-pack-test";
    std::filesystem::remove_all(folder);std::filesystem::create_directories(folder/"replacements");
    std::vector<std::uint8_t> file(148);
    std::memcpy(file.data(),"DDS ",4);
    const std::uint32_t size=8,levels=1,dxgi=77;
    std::memcpy(file.data()+12,&size,4);std::memcpy(file.data()+16,&size,4);std::memcpy(file.data()+28,&levels,4);
    std::memcpy(file.data()+84,"DX10",4);std::memcpy(file.data()+128,&dxgi,4);
    file.resize(file.size()+4*16);
    std::ofstream(folder/"replacements"/"1a-2b-00005a53.dds",std::ios::binary).write(reinterpret_cast<const char*>(file.data()),std::streamsize(file.size()));
    std::ofstream(folder/"replacements"/"3c-00001a54.dds")<<"not a DDS file";
    // Two lit variants of texture 77, opaque red and opaque blue, 16 x 16 BC3.
    for(const auto& [palette,colour]:{std::pair<const char*,std::uint16_t>{"1",0xF800},{"2",0x001F}}) {
        std::vector<std::uint8_t> variant(file.begin(),file.begin()+148);
        const std::uint32_t side=16;std::memcpy(variant.data()+12,&side,4);std::memcpy(variant.data()+16,&side,4);
        for(int block=0;block<16;++block) {
            const std::uint8_t b[16]{255,255,0,0,0,0,0,0,std::uint8_t(colour),std::uint8_t(colour>>8),std::uint8_t(colour),std::uint8_t(colour>>8),0,0,0,0};
            variant.insert(variant.end(),b,b+16);
        }
        std::ofstream(folder/"replacements"/(std::string("77-")+palette+"-00001a53.dds"),std::ios::binary).write(reinterpret_cast<const char*>(variant.data()),std::streamsize(variant.size()));
    }
    GsTextureNames names;
    gpu.enableHdTextures(folder,64<<20,names);
    auto& pack=*gpu.hdTexturePack();
    const HdTexturePack::Key good{0x1a,0x2b,0x1a53,true},bad{0x3c,0,0x1a54,false},absent{0x99,0,0x1a54,false};
    const auto first=pack.find(good);
    require(first.image || first.loading,"a file asked for is loading or loaded");
    pack.find(bad);
    pack.waitLoaded();
    const auto later=pack.find(good);
    require(later.image && !later.loading && pack.loaded==1,"loaded by the loader");
    const auto refused=pack.find(bad);
    require(!refused.image && !refused.loading && pack.refused==1,"not a DDS file: refused");
    const auto none=pack.find(absent);
    require(!none.image && !none.loading,"a name not in the pack");
    // Lit variants: the colours are read by the loader first; then the nearer variant within the limit.
    const auto colours=[](float r,float g,float b){TextureColours c;for(unsigned cell=0;cell<TextureColours::cells;++cell)c.add(cell,r,g,b,1,1);c.finish();return c;};
    require(pack.closest(0x77,0x1a53,colours(240,10,0)).loading,"variants' colours read first");
    pack.waitLoaded();
    const auto reddish=pack.closest(0x77,0x1a53,colours(240,10,0));
    require(reddish.key && reddish.key->palette==1 && pack.variants_chosen==1,"the nearer variant");
    require(!pack.closest(0x77,0x1a53,colours(0,200,0)).key && pack.variants_too_far==1,"none near enough");
    require(!pack.closest(0x78,0x1a53,colours(240,10,0)).key,"a texture without variants");
    std::error_code error;std::filesystem::remove_all(folder,error);
}

// A second renderer on the device (the in-between pictures), its work on the async compute queue: it takes the
// main renderer's kept state (keepState, takeState), draws on it and scans out on the graphics queue the picture
// the main renderer scans out after the same draw; the main renderer does not see its drawing.
void secondRenderer(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Second renderer: ")+what);};
    const auto frame=[](GpuGsBackend& r) {
        // The 64 x 32 frame at page 0, NTSC without interlace: DX 636, DY 25, MAGH 3 (four clocks a pixel), DW 255, DH 31.
        r.privileged(0,1u|(1u<<5)|(0xFFu<<8));r.privileged(1,(32u<<3)|(2u<<13));r.privileged(2,0);
        r.privileged(7,1u<<9);r.privileged(8,636u|(25u<<12)|(3u<<23)|(255ull<<32)|(31ull<<44));
        r.submit(); // Its drawing so far, as at a flip.
        return r.scanout(0);
    };
    gpu.flush();gpu.keepState(0);
    GpuGsBackend second;second.initShared(gpu);
    second.takeState(gpu,0);
    // A sprite in another colour at x 4..15, y 20..27, on both.
    const auto more=packet({{0x4C,0x0000000000010000ULL},{0x4E,0x0000000101000020ULL},{0x18,0},
        {0x40,0x001F0000003F0000ULL},{0x47,0x30000},{0x00,6},{0x01,0x0000000020C04080ULL},
        {0x05,0x0000000001400040ULL},{0x05,0x0000000001C00100ULL}});
    second.transfer(more);
    const auto drawn=second.readVram();
    require(pixel(drawn,8,8)==0x80402010u && pixel(drawn,40,16)==0x80208040u,"the kept state taken");
    require(pixel(drawn,8,24)==0x20C04080u,"its own drawing");
    require(pixel(gpu.readVram(),8,24)!=0x20C04080u,"the main renderer unchanged");
    gpu.transfer(more);
    const auto main_picture=frame(gpu),second_picture=frame(second);
    require(main_picture.width && main_picture.width==second_picture.width && main_picture.height==second_picture.height,"scanout sizes");
    require(main_picture.bgra==second_picture.bgra,"the same picture");
    require(std::count(main_picture.bgra.begin(),main_picture.bgra.end(),0xFF000000u)<std::ptrdiff_t(main_picture.bgra.size()),"a picture with the drawing");
}

// Native passes (gs/gpu/native/native_passes.h): the alpha fill leaves GS memory as the renderer's drawing does. Two
// renderers take the same kept state, one drawing everything and one with the pass, and draw the same sprites: two
// blended flat strips that write only the alpha byte of x 0..31, y 0..31.
void nativeAlphaFill(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native alpha fill: ")+what);};
    const auto passes=[](const char* value) {
#ifdef _WIN32
        _putenv_s("BT2_NATIVE_PASSES",value);
#else
        if(*value)setenv("BT2_NATIVE_PASSES",value,1);else unsetenv("BT2_NATIVE_PASSES"); // Empty takes it away, as on Windows.
#endif
    };
    gpu.flush();gpu.keepState(1);
    passes("none");GpuGsBackend emulated;emulated.initShared(gpu);
    passes("alpha-fill");GpuGsBackend native;native.initShared(gpu);
    passes("");
    const auto fill=packet({{0x4C,0x00FFFFFF00010000ULL},{0x4E,0x0000000101000020ULL},{0x18,0},
        {0x40,0x001F0000003F0000ULL},{0x47,0x30000},{0x42,0x44},{0x00,6|(1u<<6)},{0x01,0x0000000040FFFFFFULL},
        {0x05,0},{0x05,0x0000000002000100ULL},{0x05,0x0000000000000100ULL},{0x05,0x0000000002000200ULL}});
    std::vector<std::uint32_t> before;
    for(auto* r:{&emulated,&native}) {
        r->takeState(gpu,1);
        if(before.empty()) {const auto v=r->readVram();before.assign(v.begin(),v.end());}
        r->transfer(fill);
    }
    const auto e=emulated.readVram();
    const std::vector<std::uint32_t> expected(e.begin(),e.end());
    const auto n=native.readVram();
    require(native.nativePassSummary()=="Native passes: alpha-fill 1" && emulated.nativePassSummary().empty(),"the pass ran on its renderer only");
    require(pixel(expected,8,8)==((pixel(before,8,8)&0xFFFFFFu)|0x40000000u) && pixel(expected,40,8)==pixel(before,40,8),"the emulated fill");
    require(std::equal(expected.begin(),expected.end(),n.begin()),"the same GS memory");
}

// Native pass "depth-shuffle" (gs/gpu/native/depth_shuffle.cpp): at 1x (BT2_DEPTH_SHUFFLE_1X=1) it leaves GS memory as the
// renderer's drawing does. A 64 x 32 PSMCT32 frame (page 4) and a depth buffer (page 6) of random words, then BT2's copy:
// sprites into a PSMCT16 view of the frame (64 x 64) reading a PSMZ16 view of the depth eight pixels to their left, FBMSK
// 0x3FFF, every other 8-pixel column, as two render passes (one column, then the rest).
void nativeDepthShuffle(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native depth shuffle: ")+what);};
    const auto env=[](const char* name,const char* value) {
#ifdef _WIN32
        _putenv_s(name,value);
#else
        if(*value)setenv(name,value,1);else unsetenv(name); // Empty takes it away, as on Windows.
#endif
    };
    gpu.flush();gpu.keepState(1);
    env("BT2_NATIVE_PASSES","none");GpuGsBackend emulated;emulated.initShared(gpu);
    env("BT2_NATIVE_PASSES","depth-shuffle");GpuGsBackend native;native.initShared(gpu);
    env("BT2_NATIVE_PASSES","");
    env("BT2_DEPTH_SHUFFLE_1X","1");
    const auto image=[](unsigned block,unsigned seed) {
        auto bytes=packet({{0x50,(std::uint64_t(block)<<32)|(1ULL<<48)},{0x51,0},{0x52,64|(32ULL<<32)},{0x53,0}});
        const std::uint64_t tag[2]={(64*32*4/16)|(1ULL<<15)|(2ULL<<58),0};
        bytes.insert(bytes.end(),reinterpret_cast<const std::uint8_t*>(tag),reinterpret_cast<const std::uint8_t*>(tag)+16);
        for(std::uint32_t n=0;n<64*32;++n) {
            std::uint32_t h=(n+seed)*0x9E3779B1u;h^=h>>15;h*=0x2C1B3C6Du;h^=h>>12;
            const auto* b=reinterpret_cast<const std::uint8_t*>(&h);bytes.insert(bytes.end(),b,b+4);
        }
        return bytes;
    };
    const auto xy=[](unsigned x,unsigned y){return std::uint64_t(x*16)|(std::uint64_t(y*16)<<16);};
    const auto uv=[](unsigned u,unsigned v){return std::uint64_t(u*16)|(std::uint64_t(v*16)<<16);};
    // FRAME: page 4, width 1, PSMCT16, FBMSK 0x3FFF; ZBUF: page 6, Z24, no writes; TEX0: block 0xC0 (page 6), width 1, PSMZ16,
    // 64 x 64, TCC, DECAL; TEXA: TA0 0, TA1 0x80; TEST: depth test always.
    const std::uint64_t frame=4|(1ULL<<16)|(2ULL<<24)|(0x3FFFULL<<32),tex0=0xC0|(1ULL<<14)|(0x32ULL<<20)|(6ULL<<26)|(6ULL<<30)|(1ULL<<34)|(1ULL<<35);
    std::vector<std::pair<std::uint64_t,std::uint64_t>> first{{0x1A,1},{0x18,0},{0x40,0x003F0000003F0000ULL},{0x47,0x30000},{0x4C,frame},
        {0x4E,6|(1ULL<<24)|(1ULL<<32)},{0x3B,0x80ULL<<32},{0x06,tex0},{0x14,0},{0x00,6|(1u<<4)|(1u<<8)},
        {0x03,uv(0,0)},{0x05,xy(8,0)},{0x03,uv(8,64)},{0x05,xy(16,64)}};
    const auto one=packet(std::span<const std::pair<std::uint64_t,std::uint64_t>>(first.data(),first.size()));
    // A flush between: another kind of draw (a point elsewhere) ends the first render pass.
    const auto end=packet({{0x4C,8|(1ULL<<16)},{0x00,0},{0x05,xy(0,0)}});
    std::vector<std::pair<std::uint64_t,std::uint64_t>> rest{{0x4C,frame},{0x00,6|(1u<<4)|(1u<<8)}};
    for(unsigned x=24;x<64;x+=16) {rest.push_back({0x03,uv(x-8,0)});rest.push_back({0x05,xy(x,0)});rest.push_back({0x03,uv(x,64)});rest.push_back({0x05,xy(x+8,64)});}
    rest.push_back({0x4C,8|(1ULL<<16)});rest.push_back({0x00,0});rest.push_back({0x05,xy(0,0)});
    const auto others=packet(std::span<const std::pair<std::uint64_t,std::uint64_t>>(rest.data(),rest.size()));
    std::vector<std::uint32_t> before;
    for(auto* r:{&emulated,&native}) {
        r->takeState(gpu,1);
        r->transfer(image(128,1));r->transfer(image(192,2)); // The frame (page 4) and the depth (page 6).
        if(before.empty()) {r->flush();const auto v=r->readVram();before.assign(v.begin(),v.end());}
        r->transfer(one);r->transfer(end);r->transfer(others);
    }
    env("BT2_DEPTH_SHUFFLE_1X","");
    const auto e=emulated.readVram();
    const std::vector<std::uint32_t> expected(e.begin(),e.end());
    const auto n=native.readVram();
    require(native.nativePassSummary().find("depth-shuffle 2")!=std::string::npos && emulated.nativePassSummary().empty(),"the pass ran twice on its renderer only");
    // The emulated copy changed bytes of the frame and nothing outside it.
    bool changed=false;
    for(std::size_t w=0;w<before.size();++w) {
        const bool in_frame=w>=4*2048 && w<5*2048;
        if(before[w]!=expected[w]) {require(in_frame || w<2048*2,"only the frame changed");changed=changed || in_frame;}
    }
    require(changed,"the emulated copy changed the frame");
    require(std::equal(expected.begin(),expected.end(),n.begin()),"the same GS memory");
}

// Native pass "ink-edges" (gs/gpu/native/ink_edges.cpp): at 1x it leaves GS memory as the renderer's drawing does.
// Material ids in the alpha byte of a PSMCT32 buffer (page 8: sprites and a slanted triangle), a palette with two
// colours (page 10), then the edge pass as BT2 draws it into a PSMCT16 buffer (page 12): a clear, the ids through the
// palette, red minus the same texel half a pixel up, green minus the texel to the right.
void nativeInkEdges(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native ink edges: ")+what);};
    const auto passes=[](const char* value) {
#ifdef _WIN32
        _putenv_s("BT2_NATIVE_PASSES",value);
#else
        if(*value)setenv("BT2_NATIVE_PASSES",value,1);else unsetenv("BT2_NATIVE_PASSES"); // Empty takes it away, as on Windows.
#endif
    };
    passes("none");GpuGsBackend emulated;emulated.initShared(gpu);
    passes("ink-edges");GpuGsBackend native;native.initShared(gpu);
    passes("");
    // Vertex (x, y) in pixels with the offset of 16 pixels; u, v in texels.
    const auto xy=[](double x,double y){return std::uint64_t((x+16)*16)|(std::uint64_t((y+16)*16)<<16);};
    const auto uv=[](unsigned u,unsigned v){return std::uint64_t(u*16)|(std::uint64_t(v*16)<<16);};
    const std::uint64_t common_frame=1ull<<16,ids_frame=8|common_frame|(0x00FFFFFFull<<32),palette_frame=10|common_frame;
    const auto edge_frame=[](std::uint64_t mask){return 12|(1ull<<16)|(2ull<<24)|(mask<<32);};
    const std::uint64_t tex0=256|(1ull<<14)|(0x1Bull<<20)|(6ull<<26)|(5ull<<30)|(1ull<<34)|(1ull<<35)|(320ull<<37)|(1ull<<61);
    const std::uint64_t subtract=2|(2u<<4)|(1u<<6)|(0x80ull<<32); // (0 - Cs) * FIX / 128 + Cd.
    // PRMODECONT AC: PRIM's attributes apply.
    const auto draw=packet({{0x1A,1},{0x4E,0x0000000101000020ULL},{0x18,0x100|(0x100ull<<32)},{0x40,0x001F0000003F0000ULL},{0x47,0x30000},
        // Ids 0x10 everywhere, 0x90 in a slanted triangle and a sprite.
        {0x4C,ids_frame},{0x00,6},{0x01,0x10000000},{0x05,xy(0,0)},{0x05,xy(64,32)},
        {0x00,3},{0x01,0x90000000},{0x05,xy(10,2)},{0x05,xy(50,6)},{0x05,xy(20,30)},
        {0x00,6},{0x05,xy(40,20)},{0x05,xy(48,32)},
        // The palette in CSM1 order: ids below 0x80 in rows 0 to 7, the others in rows 8 to 15.
        {0x4C,palette_frame},{0x01,0x80002828},{0x05,xy(0,0)},{0x05,xy(16,8)},{0x01,0x80006060},{0x05,xy(0,8)},{0x05,xy(16,16)},
        // The edge pass.
        {0x4C,edge_frame(0)},{0x00,6},{0x01,0},{0x05,xy(0,0)},{0x05,xy(64,32)},
        {0x06,tex0},{0x42,0x44},{0x4C,edge_frame(0xFF000000)},{0x00,0x156},{0x01,0x80808080},
        {0x03,uv(0,0)},{0x05,xy(0,0)},{0x03,uv(64,32)},{0x05,xy(64,32)},
        {0x42,subtract},{0x4C,edge_frame(0xFFFFFF00)},{0x03,uv(0,0)},{0x05,xy(0,-0.5)},{0x03,uv(64,32)},{0x05,xy(64,31.5)},
        {0x4C,edge_frame(0xFFFF00FF)},{0x03,uv(0,0)},{0x05,xy(-1,0)},{0x03,uv(64,32)},{0x05,xy(63,32)},
        {0x00,6},{0x4C,common_frame},{0x01,0},{0x05,xy(0,0)},{0x05,xy(1,1)}}); // Another kind of draw ends the pass.
    for(auto* r:{&emulated,&native})r->transfer(draw);
    const auto e=emulated.readVram();
    const std::vector<std::uint32_t> expected(e.begin(),e.end());
    const auto n=native.readVram();
    require(native.nativePassSummary()=="Native passes: ink-edges 1" && emulated.nativePassSummary().empty(),"the pass ran on its renderer only");
    // The edge buffer: green where the right-hand neighbour's id differs, red nowhere.
    bool green=false,red=false;
    for(std::size_t w=12*2048;w<13*2048;++w)for(const std::uint32_t h:{expected[w]&0xFFFFu,expected[w]>>16}) {green=green || ((h>>5)&31);red=red || (h&31);}
    require(green && !red,"the emulated edges");
    require(std::equal(expected.begin(),expected.end(),n.begin()),"the same GS memory");
}

void setPasses(const char* value) {
#ifdef _WIN32
    _putenv_s("BT2_NATIVE_PASSES",value);
#else
    if(*value)setenv("BT2_NATIVE_PASSES",value,1);else unsetenv("BT2_NATIVE_PASSES"); // Empty takes it away, as on Windows.
#endif
}
// Vertex (x, y) in pixels with the offset of 16 pixels (XYOFFSET 0x100); u, v in texels.
std::uint64_t at(double x,double y) {return std::uint64_t((x+16)*16)|(std::uint64_t((y+16)*16)<<16);}
std::uint64_t texel(double u,double v) {return std::uint64_t(u*16)|(std::uint64_t(v*16)<<16);}

// Native pass "glare-off" (gs/gpu/native/glare.cpp): BT2's glare sum is left out. The frame (page 0, 64 x 48) is filled
// with one grey and a 32 x 32 PSMCT32 buffer (page 4) with another; then the buffer is added over the whole frame as the
// game adds its glare: two sprites enlarging it, (Cs - 0) x FIX / 128 + Cd with FIX 0x80. The renderer with the pass keeps
// the frame's grey; the one without adds the buffer's.
void nativeGlareOff(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native glare off: ")+what);};
    setPasses("none");GpuGsBackend emulated;emulated.initShared(gpu);
    setPasses("glare-off");GpuGsBackend native;native.initShared(gpu);
    setPasses("");
    const std::uint64_t frame=1ull<<16,buffer=4|(1ull<<16);
    const std::uint64_t tex0=128|(1ull<<14)|(5ull<<26)|(5ull<<30); // Block 128 (page 4), width 64, PSMCT32, 32 x 32, MODULATE, no texture alpha.
    const std::uint64_t add=(2u<<2)|(2u<<4)|(1u<<6)|(0x80ull<<32);  // (Cs - 0) x FIX / 128 + Cd.
    const auto draw=packet({{0x1A,1},{0x4E,0x0000000101000020ULL},{0x18,0x100|(0x100ull<<32)},{0x40,0x002F0000003F0000ULL},{0x47,0x30000},
        {0x4C,frame},{0x00,6},{0x01,0x80404040},{0x05,at(0,0)},{0x05,at(64,48)},
        {0x4C,buffer},{0x01,0x80202020},{0x05,at(0,0)},{0x05,at(32,32)},
        {0x06,tex0},{0x42,add},{0x4C,frame},{0x00,0x156},{0x01,0x80808080},
        {0x03,texel(0,0)},{0x05,at(0,0)},{0x03,texel(16,32)},{0x05,at(32,48)},
        {0x03,texel(16,0)},{0x05,at(32,0)},{0x03,texel(32,32)},{0x05,at(64,48)},
        {0x00,6},{0x4C,buffer},{0x01,0},{0x05,at(40,40)},{0x05,at(41,41)}}); // Another kind of draw ends the pass.
    for(auto* r:{&emulated,&native})r->transfer(draw);
    const auto e=emulated.readVram(),n=native.readVram();
    require(native.nativePassSummary()=="Native passes: glare-off 1" && emulated.nativePassSummary().empty(),"the pass ran on its renderer only");
    require((pixel(e,8,8)&0xFFFFFFu)==0x606060u && (pixel(e,60,40)&0xFFFFFFu)==0x606060u,"the emulated sum");
    require((pixel(n,8,8)&0xFFFFFFu)==0x404040u && (pixel(n,60,40)&0xFFFFFFu)==0x404040u,"the frame without the glare");
}

// Native pass "distance-blur-off" (gs/gpu/native/blends_left_out.cpp): with "Distance blur: Off" the depth of field's
// weight pass writes alpha 0 over the frame (page 0, 64 x 48: grey 0x40), and the blend back of a blurred copy (page 4,
// grey 0x20) by the frame's alpha, (Cs - Cd) x Ad + Cd writing colour only, is left out: GS memory as the renderer leaves
// it drawing the blend. Without the weight pass before it (the frame's alpha 0x80) the blend is drawn.
void nativeDistanceBlurOff(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native distance blur off: ")+what);};
    auto& effects=effectSettings();
    const std::uint32_t kept=effects.dof_strength;
    effects.dof_strength=0;
    const std::uint64_t frame=1ull<<16,buffer=4|(1ull<<16),palette=8|(1ull<<16);
    const std::uint64_t weights=frame|(0x00FFFFFFull<<32),colour_only=frame|(0xFF000000ull<<32);
    // The depth buffer's top byte (page 32) as T8H through the palette at page 8 (block 256), loaded now; DECAL.
    const std::uint64_t depth_byte=1024|(1ull<<14)|(0x1Bull<<20)|(6ull<<26)|(6ull<<30)|(1ull<<34)|(1ull<<35)|(256ull<<37)|(1ull<<61);
    const std::uint64_t copy=128|(1ull<<14)|(5ull<<26)|(5ull<<30); // The blurred copy: page 4, PSMCT32, 32 x 32, MODULATE.
    const std::uint64_t by_frame_alpha=(1u<<2)|(1u<<4)|(1u<<6);   // (Cs - Cd) x Ad + Cd.
    const auto scene=[&](bool weight_pass) {
        std::vector<std::pair<std::uint64_t,std::uint64_t>> r{{0x1A,1},{0x4E,0x0000000101000020ULL},{0x18,0x100|(0x100ull<<32)},
            {0x40,0x002F0000003F0000ULL},{0x47,0x30000},
            {0x4C,frame},{0x00,6},{0x01,0x80404040},{0x05,at(0,0)},{0x05,at(64,48)},
            {0x4C,buffer},{0x01,0x80202020},{0x05,at(0,0)},{0x05,at(32,32)},
            {0x4C,palette},{0x01,0x60FFFFFF},{0x05,at(0,0)},{0x05,at(16,16)}};
        if(weight_pass)r.insert(r.end(),{{0x06,depth_byte},{0x4C,weights},{0x00,0x116},{0x01,0x80808080},
            {0x03,texel(0,0)},{0x05,at(0,0)},{0x03,texel(64,48)},{0x05,at(64,48)}});
        r.insert(r.end(),{{0x06,copy},{0x42,by_frame_alpha},{0x4C,colour_only},{0x00,0x156},{0x01,0x80808080},
            {0x03,texel(0,0)},{0x05,at(0,0)},{0x03,texel(32,32)},{0x05,at(64,48)},
            {0x00,6},{0x4C,buffer},{0x01,0},{0x05,at(40,40)},{0x05,at(41,41)}}); // Another kind of draw ends the pass.
        return packet(std::span<const std::pair<std::uint64_t,std::uint64_t>>(r));
    };
    for(const bool weight_pass:{true,false}) {
        setPasses("dof-weight");GpuGsBackend drawn;drawn.initShared(gpu);
        setPasses("dof-weight,distance-blur-off");GpuGsBackend left_out;left_out.initShared(gpu);
        setPasses("");
        const auto draw=scene(weight_pass);
        for(auto* r:{&drawn,&left_out})r->transfer(draw);
        const auto d=drawn.readVram(),l=left_out.readVram();
        require(std::equal(d.begin(),d.end(),l.begin()),weight_pass?"the same GS memory with the blend left out":"the same GS memory with the blend drawn");
        if(weight_pass) {
            require(left_out.nativePassSummary()=="Native passes: dof-weight 1, distance-blur-off 1","the blend left out after the weights");
            require(pixel(l,8,8)==0x00404040u && pixel(l,60,40)==0x00404040u,"the frame's colour kept, its alpha 0");
        } else {
            require(left_out.nativePassSummary().empty(),"the blend drawn without the weights before it");
            require((pixel(l,8,8)&0xFFFFFFu)==0x202020u,"the copy blended in by the frame's alpha");
        }
    }
    effects.dof_strength=kept;
}

// Native pass "ink-darken" (gs/gpu/native/ink_darken.cpp): the outline's darkening, Cd - Cs x Ad by flat sprites, blended
// per sample as the renderer blends it: GS memory equal. The frame (page 0, 64 x 32) grey with alpha 0, a slanted
// triangle writing alpha 0x40 (with super-sampling its edges keep samples), then two sprites tiling the frame
// darkening it by 0x50 x Ad / 128 (COLCLAMP), as BT2 does after the outline's band.
void nativeInkDarken(GpuGsBackend& gpu,unsigned samples) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native ink darken: ")+what);};
    setPasses("none");GpuGsBackend emulated;emulated.initShared(gpu,samples);
    setPasses("ink-darken");GpuGsBackend native;native.initShared(gpu,samples);
    setPasses("");
    const std::uint64_t darken=2u|(0u<<2)|(1u<<4)|(1u<<6); // (0 - Cs) x Ad / 128 + Cd.
    const auto draw=packet({{0x1A,1},{0x4E,0x0000000101000020ULL},{0x18,0x100|(0x100ull<<32)},{0x40,0x001F0000003F0000ULL},
        {0x47,0x30000},{0x4C,1ull<<16},{0x46,1},
        {0x00,6},{0x01,0x00606060},{0x05,at(0,0)},{0x05,at(64,32)},
        {0x00,3},{0x01,0x40A08060},{0x05,at(3.3,1.7)},{0x05,at(50.6,9.2)},{0x05,at(12.1,30.4)},
        {0x42,darken},{0x00,6|(1u<<6)},{0x01,0x80505050},{0x05,at(0,0)},{0x05,at(32,32)},{0x05,at(32,0)},{0x05,at(64,32)},
        {0x00,6},{0x01,0},{0x05,at(60,30)},{0x05,at(61,31)}}); // Another kind of draw ends the pass.
    for(auto* r:{&emulated,&native})r->transfer(draw);
    const auto e=emulated.readVram(),n=native.readVram();
    require(native.nativePassSummary()=="Native passes: ink-darken 1" && emulated.nativePassSummary().empty(),"the pass ran on its renderer only");
    require((pixel(e,20,10)&0xFFFFFFu)==0x785838u && (pixel(e,62,2)&0xFFFFFFu)==0x606060u,"the emulated darkening by the frame's alpha");
    require(std::equal(e.begin(),e.end(),n.begin()),"the same GS memory");
}

// Native pass "far-ids-off" (gs/gpu/native/blends_left_out.cpp): with "Distance blur: Off" and "Depth tint: Off" the ids
// written into the depth buffer's top byte at the far plane are left out. The depth buffer (page 4, PSMZ24 seen as
// PSMCT32) 0x100 with the top byte 0x11; the frame (page 0) with alpha 0x40 as the ids; then BT2's sprites writing only the
// top byte through a palette (page 8, every entry's alpha 0x7F), depth-tested greater against 0xFFA8. The renderer with the
// pass keeps the byte; the one without writes the palette's.
void nativeFarIdsOff(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native far ids off: ")+what);};
    auto& effects=effectSettings();
    const std::uint32_t kept_dof=effects.dof_strength;const bool kept_tint=effects.depth_tint;
    effects.dof_strength=0;effects.depth_tint=false;
    setPasses("none");GpuGsBackend emulated;emulated.initShared(gpu);
    setPasses("far-ids-off");GpuGsBackend native;native.initShared(gpu);
    setPasses("");
    const std::uint64_t frame=1ull<<16,depth_as_colour=4|(1ull<<16),palette=8|(1ull<<16);
    const std::uint64_t top_byte=depth_as_colour|(0x00FFFFFFull<<32);
    const std::uint64_t zbuf=4|(1ull<<24)|(1ull<<32); // Page 4, PSMZ24, no depth writes.
    // The frame's alpha as T8H through the palette at page 8 (block 256), loaded now; DECAL.
    const std::uint64_t ids=0|(1ull<<14)|(0x1Bull<<20)|(6ull<<26)|(5ull<<30)|(1ull<<34)|(1ull<<35)|(256ull<<37)|(1ull<<61);
    const auto xyz=[](double x,double y,std::uint64_t z){return at(x,y)|(z<<32);};
    const auto draw=packet({{0x1A,1},{0x4E,0x0000000101000020ULL},{0x18,0x100|(0x100ull<<32)},{0x40,0x001F0000003F0000ULL},{0x47,0x30000},
        {0x4C,frame},{0x00,6},{0x01,0x40404040},{0x05,at(0,0)},{0x05,at(64,32)},
        {0x4C,depth_as_colour},{0x01,0x11000100},{0x05,at(0,0)},{0x05,at(64,32)},
        {0x4C,palette},{0x01,0x7F808080},{0x05,at(0,0)},{0x05,at(16,16)},
        {0x06,ids},{0x4C,top_byte},{0x4E,zbuf},{0x47,(1u<<16)|(3u<<17)},{0x00,0x116},{0x01,0x80808080},
        {0x03,texel(0.5,0.5)},{0x05,xyz(0,0,0xFFA8)},{0x03,texel(64.5,32.5)},{0x05,xyz(64,32,0xFFA8)},
        {0x00,6},{0x4C,frame},{0x47,0x30000},{0x01,0},{0x05,at(60,30)},{0x05,at(61,31)}}); // Another kind of draw ends the pass.
    for(auto* r:{&emulated,&native})r->transfer(draw);
    const auto e=emulated.readVram(),n=native.readVram();
    const auto depth_word=[](std::span<const std::uint32_t> vram,unsigned x,unsigned y){return pixel(vram,x,y+128);}; // Page 4: 64 x 32 below page 0's rows.
    require(native.nativePassSummary()=="Native passes: far-ids-off 1" && emulated.nativePassSummary().empty(),"the pass left out on its renderer only");
    require(depth_word(e,8,8)==0x7F000100u,"the emulated byte from the palette, the depth kept");
    require(depth_word(n,8,8)==0x11000100u,"the byte kept");
    effects.dof_strength=kept_dof;effects.depth_tint=kept_tint;
}

// With 32 samples (the 8 x 8 checkerboard) at eight times across, four times down (setScanoutScale(8, 4),
// parallel_gs_wide_scanout.patch) each pixel is the one sample of its column in its pair of grid rows: the pixel the eight
// times scanout shows at that column, on the row of the pair holding the sample.
void wideScanout(GpuGsBackend& checker) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Wide scanout: ")+what);};
    // Grey, a slanted red triangle and a green one (edges through the samples), on the 64 x 32 frame at page 0.
    checker.transfer(packet({{0x4C,1ull<<16},{0x4E,0x0000000101000020ULL},{0x18,0},{0x40,0x001F0000003F0000ULL},{0x47,0x30000},
        {0x00,6},{0x01,0x80404040},{0x05,at(-16,-16)},{0x05,at(48,16)},
        {0x00,3},{0x01,0x800000F0},{0x05,at(-14.3,-15.1)},{0x05,at(30.7,-12.2)},{0x05,at(-6.1,13.9)},
        {0x01,0x8000E000},{0x05,at(20.2,-1.3)},{0x05,at(46.9,3.4)},{0x05,at(10.5,15.6)}}));
    const auto picture=[&](unsigned down) {
        checker.setScanoutScale(8,down);
        checker.privileged(0,1u|(1u<<5)|(0xFFu<<8));checker.privileged(1,(32u<<3)|(2u<<13));checker.privileged(2,0);
        checker.privileged(7,1u<<9);checker.privileged(8,636u|(25u<<12)|(3u<<23)|(255ull<<32)|(31ull<<44));
        checker.submit();
        return checker.scanout(0);
    };
    const auto full=picture(8),wide=picture(4);
    require(full.width && full.height,"a picture eight times both ways");
    require(wide.width==full.width && wide.height*2==full.height,"four times down");
    bool both=false;
    for(unsigned y=0;y<wide.height;++y)for(unsigned x=0;x<wide.width;++x) {
        const auto w=wide.bgra[std::size_t(y)*wide.width+x],f=full.bgra[std::size_t(2*y+(x&1))*full.width+x];
        if(w!=f)throw std::runtime_error("Wide scanout: pixel "+std::to_string(x)+", "+std::to_string(y)+" is not its column's sample");
        both=both || w!=wide.bgra[0];
    }
    require(both,"a picture with the drawing");
    checker.setScanoutScale(2);
}

// A renderer with 16 samples per pixel takes a state drawn with 32 (the in-between pictures drawn with fewer samples than
// the main ones, GpuGsBackend::takeState): each of its samples is the 32's at its place (gs/gpu/sample_planes.h). Slanted
// triangles drawn with 32 samples and taken so equal the same triangles drawn with 16 on the state from before them,
// sample for sample (the scanout four times both ways shows each sample).
void fewerSamples(GpuGsBackend& checker) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Fewer samples: ")+what);};
    const auto taken=sample_planes::taken(32,16);
    require(taken.size()==16 && taken[0]==0 && taken[1]==4 && taken[2]==2 && taken[15]==30,"the 4 x 4 grid's places on the checkerboard");
    require(sample_planes::taken(64,16).size()==16 && sample_planes::taken(64,32).size()==32,"from the 8 x 8 grid");
    require(sample_planes::taken(16,32).empty() && sample_planes::taken(4,16).empty(),"none from fewer samples");
    const auto triangles=packet({{0x4C,1ull<<16},{0x4E,0x0000000101000020ULL},{0x18,0},{0x40,0x001F0000003F0000ULL},{0x47,0x30000},
        {0x00,6},{0x01,0x80404040},{0x05,at(-16,-16)},{0x05,at(48,16)},
        {0x00,3},{0x01,0x800000F0},{0x05,at(-14.3,-15.1)},{0x05,at(30.7,-12.2)},{0x05,at(-6.1,13.9)},
        {0x01,0x8000E000},{0x05,at(20.2,-1.3)},{0x05,at(46.9,3.4)},{0x05,at(10.5,15.6)}});
    checker.flush();checker.keepState(0,16);
    checker.transfer(triangles);checker.flush();checker.keepState(1,16);
    const auto picture=[](GpuGsBackend& r) {
        r.setScanoutScale(4);
        r.privileged(0,1u|(1u<<5)|(0xFFu<<8));r.privileged(1,(32u<<3)|(2u<<13));r.privileged(2,0);
        r.privileged(7,1u<<9);r.privileged(8,636u|(25u<<12)|(3u<<23)|(255ull<<32)|(31ull<<44));
        r.submit();
        return r.scanout(0);
    };
    GpuGsBackend drawn;drawn.initShared(checker,16);
    require(drawn.superSampling()==16,"16 samples");
    drawn.takeState(checker,0);drawn.transfer(triangles);
    GpuGsBackend moved;moved.initShared(checker,16);moved.takeState(checker,1);
    const auto own=picture(drawn),from_32=picture(moved);
    if(!own.width || own.width!=from_32.width || own.height!=from_32.height)throw std::runtime_error("Fewer samples: scanout sizes "+std::to_string(own.width)+" x "+std::to_string(own.height)+" and "+std::to_string(from_32.width)+" x "+std::to_string(from_32.height));
    require(own.bgra==from_32.bgra,"the same samples");
    require(std::count(own.bgra.begin(),own.bgra.end(),own.bgra[0])<std::ptrdiff_t(own.bgra.size()),"a picture with the drawing");
}

// GS memory made for the starting resolution grows when it is raised (GSRenderer::grow_vram,
// tools/graphics/gpu/parallel_gs_less_memory.patch): a renderer started at 1x and raised to 16 samples keeps the game's
// pixels, and the slanted triangles it draws then give the picture of a renderer started with 16 samples (its samples
// start again from the pixels, as at the start).
void growingMemory() {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Growing GS memory: ")+what);};
    const auto grey=packet({{0x4C,1ull<<16},{0x4E,0x0000000101000020ULL},{0x18,0},{0x40,0x001F0000003F0000ULL},{0x47,0x30000},
        {0x00,6},{0x01,0x80404040},{0x05,at(-16,-16)},{0x05,at(48,16)}});
    const auto triangles=packet({{0x00,3},{0x01,0x800000F0},{0x05,at(-14.3,-15.1)},{0x05,at(30.7,-12.2)},{0x05,at(-6.1,13.9)},
        {0x01,0x8000E000},{0x05,at(20.2,-1.3)},{0x05,at(46.9,3.4)},{0x05,at(10.5,15.6)}});
    const auto picture=[](GpuGsBackend& r) {
        r.setScanoutScale(4);
        r.privileged(0,1u|(1u<<5)|(0xFFu<<8));r.privileged(1,(32u<<3)|(2u<<13));r.privileged(2,0);
        r.privileged(7,1u<<9);r.privileged(8,636u|(25u<<12)|(3u<<23)|(255ull<<32)|(31ull<<44));
        r.submit();
        return r.scanout(0);
    };
    GpuGsBackend started;started.init(16);
    GpuGsBackend raised;raised.init(1);
    require(started.superSampling()==16 && raised.superSampling()==1,"16 samples and 1 at the start");
    started.transfer(grey);raised.transfer(grey);
    const auto read=[](GpuGsBackend& r){const auto words=r.readVram();return std::vector<std::uint32_t>(words.begin(),words.end());};
    const auto before=read(raised);
    require(pixel(before,8,8)==0x80404040u,"the grey drawn");
    // GS memory with its shadow copy: single-rate, reference and one slice of 4 MB per sample.
    const auto gs_memory=[](const GpuGsBackend& r){const auto report=r.memoryReport();const auto at=report.find("GS memory ");
                                                   return at==std::string::npos?0ul:std::stoul(report.substr(at+10));};
    require(gs_memory(raised)==24,"GS memory for 1x at the start (24 MB)");
    require(raised.setSuperSampling(16)==16,"16 samples drawn after it grew");
    require(gs_memory(raised)==144,"GS memory for 16 samples after it (144 MB)");
    require(read(raised)==before,"the game's pixels kept");
    started.transfer(triangles);raised.transfer(triangles);
    const auto own=picture(started),grown=picture(raised);
    require(own.width && own.width==grown.width && own.height==grown.height,"the same scanout size");
    require(own.bgra==grown.bgra,"the same picture");
    require(std::count(own.bgra.begin(),own.bgra.end(),own.bgra[0])<std::ptrdiff_t(own.bgra.size()),"a picture with the drawing");
}

// Native pass "ink-band" (gs/gpu/native/ink_band.cpp): the ink outline's band put into the frame's alpha. A 16-bit edge
// buffer (page 12) holds an edge at x 8..23, y 8..23; then the band's render pass as BT2 draws it: the frame's alpha
// cleared, then the edge buffer copied into it 0, 1 and 2 pixels down where it is not zero (alpha test, TEXA's 0x30).
// Outline "Off" (1x): only the clear, the alpha 0 everywhere. Outline "Fine" (16 samples): the alpha from the edge
// buffer per sample, full inside the edge, none away from it, between at its sides.
void nativeInkBand(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native ink band: ")+what);};
    const std::uint64_t frame=(1ull<<16)|(0x00FFFFFFull<<32),edges=12|(1ull<<16)|(2ull<<24);
    const std::uint64_t tex0=384|(1ull<<14)|(2ull<<20)|(6ull<<26)|(5ull<<30)|(1ull<<34)|(1ull<<35); // The edge buffer, PSMCT16, DECAL.
    const auto band=packet({{0x1A,1},{0x4E,0x0000000101000020ULL},{0x18,0x100|(0x100ull<<32)},{0x40,0x001F0000003F0000ULL},{0x47,0x30000},
        {0x4C,1ull<<16},{0x00,6},{0x01,0x80404040},{0x05,at(0,0)},{0x05,at(64,32)},
        {0x4C,edges},{0x01,0},{0x05,at(0,0)},{0x05,at(64,32)},{0x01,0x00F8F8F8},{0x05,at(8,8)},{0x05,at(24,24)},
        {0x4C,frame},{0x01,0},{0x05,at(0,0)},{0x05,at(64,32)},
        {0x06,tex0},{0x3B,0x8030},{0x47,0x3000F},{0x00,0x116},{0x01,0x80808080},
        {0x03,texel(0,0)},{0x05,at(0,-2)},{0x03,texel(64,32)},{0x05,at(64,30)},
        {0x03,texel(0,0)},{0x05,at(0,0)},{0x03,texel(64,32)},{0x05,at(64,32)},
        {0x03,texel(0,0)},{0x05,at(0,-1)},{0x03,texel(64,32)},{0x05,at(64,31)},
        {0x47,0x30000},{0x00,6},{0x4C,edges},{0x01,0},{0x05,at(40,28)},{0x05,at(41,29)}}); // Another kind of draw ends the pass.
    auto& effects=effectSettings();
    const Outline kept=effects.outline;
    {
        setPasses("none");GpuGsBackend emulated;emulated.initShared(gpu);
        setPasses("ink-band");GpuGsBackend native;native.initShared(gpu);
        setPasses("");
        effects.outline=Outline::Off;
        for(auto* r:{&emulated,&native})r->transfer(band);
        const auto e=emulated.readVram(),n=native.readVram();
        require(native.nativePassSummary()=="Native passes: ink-band 1" && emulated.nativePassSummary().empty(),"Off: the pass ran on its renderer only");
        require(pixel(e,16,16)>>24==0x30 && pixel(e,40,16)>>24==0,"Off: the emulated copies");
        require(pixel(n,16,16)==0x00404040u && pixel(n,40,16)==0x00404040u,"Off: the alpha cleared, nothing copied");
    }
    {
        setPasses("ink-band");GpuGsBackend native;native.initShared(gpu,16);
        setPasses("");
        effects.outline=Outline::Fine;
        native.transfer(band);
        const auto n=native.readVram();
        require(native.nativePassSummary()=="Native passes: ink-band 1","Fine: the pass ran");
        const auto alpha=[&n](unsigned x,unsigned y){return pixel(n,x,y)>>24;};
        require(alpha(16,16)==0xFF && alpha(40,16)==0 && (pixel(n,16,16)&0xFFFFFFu)==0x404040u,"Fine: full inside the edge, none away, the colour kept");
        require(alpha(7,16)>0 && alpha(7,16)<0x80 && alpha(8,16)>0x80 && alpha(8,16)<0xFF,"Fine: smoothed at the edge's sides");
    }
    effects.outline=kept;
}

// Native pass "alpha-to-depth" (gs/gpu/native/alpha_to_depth.cpp): at 1x it leaves GS memory as the renderer's drawing
// does. A slanted triangle drawn near with depth writes (the depth buffer at page 32, PSMZ24) and alpha 0x90 over a frame
// of alpha 0x10 (page 0, 64 x 32); then the frame's alpha copied into the depth buffer's top byte as BT2 copies it (its
// memory as a PSMCT32 frame writing only alpha, the frame as a texture one texel per pixel); the depth's low 24 bits kept.
// Its samples kept with super-sampling were checked in a fight's pictures (docs/plans/graphics/QUALITY_BEYOND_4X_PLAN.md,
// item 7).
void nativeAlphaToDepth(GpuGsBackend& gpu) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native alpha to depth: ")+what);};
    const std::uint64_t frame=1ull<<16,depth_as_frame=32|(1ull<<16)|(0x00FFFFFFull<<32);
    const std::uint64_t zbuf_write=32|(1ull<<24),zbuf_masked=zbuf_write|(1ull<<32); // Page 32, PSMZ24.
    const std::uint64_t tex0=0|(1ull<<14)|(6ull<<26)|(5ull<<30)|(1ull<<34)|(1ull<<35); // The frame, PSMCT32, 64 x 32, DECAL.
    const auto z=[](double x,double y,std::uint32_t depth){return at(x,y)|(std::uint64_t(depth)<<32);};
    const auto draw=packet({{0x1A,1},{0x18,0x100|(0x100ull<<32)},{0x40,0x001F0000003F0000ULL},
        {0x4C,frame},{0x4E,zbuf_write},{0x47,0x30000},{0x00,6},{0x01,0x10000000},{0x05,z(0,0,0)},{0x05,z(64,32,0)},
        {0x00,3},{0x01,0x90FFFFFF},{0x05,z(4,2,0x8000)},{0x05,z(60,6,0x8000)},{0x05,z(10,30,0x8000)},
        {0x4E,zbuf_masked},{0x4C,depth_as_frame},{0x06,tex0},{0x00,0x116},{0x01,0x80808080},
        {0x03,texel(0.5,0.5)},{0x05,at(0,0)},{0x03,texel(64.5,32.5)},{0x05,at(64,32)},
        {0x4C,frame},{0x00,6},{0x01,0x80808080},{0x05,z(40,28,0)},{0x05,z(41,29,0)}}); // Another kind of draw ends the pass.
    setPasses("none");GpuGsBackend emulated;emulated.initShared(gpu);
    setPasses("alpha-to-depth");GpuGsBackend native;native.initShared(gpu);
    setPasses("");
    for(auto* r:{&emulated,&native})r->transfer(draw);
    const auto e=emulated.readVram(),n=native.readVram();
    require(native.nativePassSummary()=="Native passes: alpha-to-depth 1" && emulated.nativePassSummary().empty(),"the pass ran on its renderer only");
    const auto inside=GsCommandSink::ct32Word(32*32,1,30,5),outside=GsCommandSink::ct32Word(32*32,1,2,30);
    require(e[inside]>>24==0x90 && e[outside]>>24==0x10,"the emulated copy");
    require(std::equal(e.begin(),e.end(),n.begin()),"the same GS memory");
}

// Native pass "glow" (gs/gpu/native/glow.cpp): with super-sampling, textured quads blended into the frame with a depth
// test draw as the renderer draws them, within one step of the texture filter; at 1x the renderer draws them. An 8 x 8
// texture (a ramp) is uploaded at block 0x100, the frame (page 0, 64 x 32) and the depth buffer (page 2) are filled,
// then a quad added to the frame and 300 layers of it alpha-blended (about a screen of area, so the pass takes them)
// cover x 8..40, y 4..28, half of it behind the depth buffer's value.
// `deep`: the quad's right side deeper than its left. Depth-tested, flat or not, the renderer shades it per sample
// (parallel_gs_depth_tested_per_sample.patch) and the pass at four points a pixel.
void nativeGlow(GpuGsBackend& gpu,unsigned samples=16,bool deep=false) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native glow: ")+what);};
    const auto passes=[](const char* value) {
#ifdef _WIN32
        _putenv_s("BT2_NATIVE_PASSES",value);
#else
        if(*value)setenv("BT2_NATIVE_PASSES",value,1);else unsetenv("BT2_NATIVE_PASSES"); // Empty takes it away, as on Windows.
#endif
    };
    passes("none");GpuGsBackend emulated;emulated.initShared(gpu,samples);
    passes("glow");GpuGsBackend native;native.initShared(gpu,samples);GpuGsBackend single;single.initShared(gpu,1);
    passes("");
    // The texture: an IMAGE transfer of 8 x 8 PSMCT32 texels (16 quadwords).
    std::vector<std::uint8_t> upload=packet({{0x50,(0x100ull<<32)|(1ull<<48)},{0x51,0},{0x52,8|(8ull<<32)},{0x53,0}});
    const std::uint64_t image_tag[2]={16|(1ull<<15)|(2ull<<58),0};
    upload.insert(upload.end(),reinterpret_cast<const std::uint8_t*>(image_tag),reinterpret_cast<const std::uint8_t*>(image_tag)+16);
    for(std::uint32_t y=0;y<8;++y)for(std::uint32_t x=0;x<8;++x) {
        const std::uint32_t texel=(x*30)|((y*30)<<8)|(0x40u<<16)|(0x80u<<24);
        upload.insert(upload.end(),reinterpret_cast<const std::uint8_t*>(&texel),reinterpret_cast<const std::uint8_t*>(&texel)+4);
    }
    const auto xyz=[](unsigned x,unsigned y,std::uint64_t z){return std::uint64_t(x*16)|(std::uint64_t(y*16)<<16)|(z<<32);};
    const auto uv=[](unsigned u,unsigned v){return std::uint64_t(u*16)|(std::uint64_t(v*16)<<16);};
    const std::uint64_t zbuf=2|(1ull<<24); // Page 2, PSMZ24.
    const std::uint64_t right=deep?240:200; // The quad's depth at its right side.
    std::vector<std::pair<std::uint64_t,std::uint64_t>> writes={{0x1A,1},{0x18,0},{0x40,0x001F0000003F0000ULL},{0x4C,0x0000000000010000ULL},
        // The frame a dark grey; the depth buffer 100 on the left half, 300 on the right (the quad's 200 passes on the left).
        {0x4E,zbuf},{0x47,(1u<<16)|(1u<<17)},{0x00,6},{0x01,0x80202020},{0x05,xyz(0,0,100)},{0x05,xyz(32,32,100)},
        {0x05,xyz(32,0,300)},{0x05,xyz(64,32,300)},
        // The quad: textured (FST), bilinear, MODULATE, (Cs - 0) x As / 128 + Cd with COLCLAMP, depth greater or equal.
        {0x4E,zbuf|(1ull<<32)},{0x47,(1u<<16)|(2u<<17)},{0x46,1},{0x42,0x48},
        {0x06,0x100|(1ull<<14)|(3ull<<26)|(3ull<<30)|(1ull<<34)},{0x14,0x60},
        {0x00,4|(1u<<4)|(1u<<6)|(1u<<8)},{0x01,0x80808080},
        {0x03,uv(0,0)},{0x05,xyz(8,4,200)},{0x03,uv(8,0)},{0x05,xyz(40,4,right)},
        {0x03,uv(0,8)},{0x05,xyz(8,28,200)},{0x03,uv(8,8)},{0x05,xyz(40,28,right)}};
    // The layers: (Cs - Cd) x As / 128 + Cd, As = 0x10 (the texture's 0x80 modulated by the colour's 0x10).
    writes.insert(writes.end(),{{0x42,0x44},{0x01,0x10808080}});
    for(int layer=0;layer<300;++layer)
        writes.insert(writes.end(),{{0x00,4|(1u<<4)|(1u<<6)|(1u<<8)},{0x03,uv(0,0)},{0x05,xyz(8,4,200)},{0x03,uv(8,0)},{0x05,xyz(40,4,right)},
                                    {0x03,uv(0,8)},{0x05,xyz(8,28,200)},{0x03,uv(8,8)},{0x05,xyz(40,28,right)}});
    writes.insert(writes.end(),{{0x00,6},{0x4E,zbuf|(1ull<<32)},{0x47,0x30000},{0x4C,0x0000000000010000ULL|(10ull)},{0x01,0},{0x05,xyz(0,0,0)},{0x05,xyz(1,1,0)}});
    const auto draw=packet(writes);
    for(auto* r:{&emulated,&native,&single}) {r->transfer(upload);r->transfer(draw);}
    const auto e=emulated.readVram();
    const std::vector<std::uint32_t> expected(e.begin(),e.end());
    const auto n=native.readVram();
    require(native.nativePassSummary()=="Native passes: glow 1" && emulated.nativePassSummary().empty(),"the pass ran with super-sampling only where asked");
    single.readVram();
    require(single.nativePassSummary().empty(),"not at 1x");
    // The frame's resolved pixels: the glow on the left half only, and the same within a few levels.
    unsigned largest=0;
    for(unsigned y=0;y<32;++y)for(unsigned x=0;x<64;++x) {
        const std::uint32_t a=pixel(expected,x,y),b=pixel(n,x,y);
        for(int c=0;c<24;c+=8)largest=std::max<unsigned>(largest,unsigned(std::abs(int((a>>c)&255)-int((b>>c)&255))));
    }
    require(pixel(expected,20,16)!=0x80202020u && (pixel(expected,36,16)&0xFFFFFFu)==0x202020u,"the emulated glow and its depth test");
    // The GS filters with weights in sixteenths, the GPU's sampler finer: one step of the texture's steepest ramp (210 a
    // texel, where it repeats) is about 13 levels.
    require(largest<=16,"the same picture within one filter step");
}

// The picture under water (native pass "underwater"): the frame (512 x 448) copied into a buffer half as tall by a
// bilinear sprite and drawn back by a triangle strip, as BT2 does on Namek, here without the game's wave or tint. The
// frame's rows alternate white and black: through the copy each pair of rows becomes grey (the renderer); the pass reads
// the frame's own samples, so the strip gives the rows back exactly. Not at 1x.
void nativeUnderwater(GpuGsBackend& gpu,unsigned samples=16) {
    auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("Native underwater: ")+what);};
    const auto passes=[](const char* value) {
#ifdef _WIN32
        _putenv_s("BT2_NATIVE_PASSES",value);
#else
        if(*value)setenv("BT2_NATIVE_PASSES",value,1);else unsetenv("BT2_NATIVE_PASSES"); // Empty takes it away, as on Windows.
#endif
    };
    passes("none");GpuGsBackend emulated;emulated.initShared(gpu,samples);
    passes("underwater");GpuGsBackend native;native.initShared(gpu,samples);GpuGsBackend single;single.initShared(gpu,1);
    passes("");
    const auto xy=[](unsigned x,unsigned y){return std::uint64_t(x*16)|(std::uint64_t(y*16)<<16);};
    const std::uint64_t frame=0|(8ull<<16),copy=0x150|(8ull<<16); // Page 0 and block 0x2a00, both 512 wide, PSMCT32.
    const std::uint64_t tex0_frame=0|(8ull<<14)|(9ull<<26)|(9ull<<30),tex0_copy=0x2a00|(8ull<<14)|(9ull<<26)|(9ull<<30);
    std::vector<std::pair<std::uint64_t,std::uint64_t>> writes={{0x1A,1},{0x18,0},{0x40,0x01BF000001FF0000ULL},{0x4C,frame},
        {0x4E,2|(1ull<<32)},{0x47,0x30000},{0x46,1},{0x00,6},{0x01,0x80000000},{0x05,xy(0,0)},{0x05,xy(512,448)},{0x01,0x80FFFFFF}};
    for(unsigned y=0;y<448;y+=2)writes.insert(writes.end(),{{0x05,xy(0,y)},{0x05,xy(512,y+1)}});
    // The copy: one bilinear sprite of the whole frame into 512 x 224, held to the frame (REGION_CLAMP to 512 and 448).
    writes.insert(writes.end(),{{0x4C,copy},{0x40,0x00DF000001FF0000ULL},{0x06,tex0_frame},{0x14,0x60},{0x08,0x7000080000aULL},
        {0x00,6|(1u<<4)|(1u<<8)},{0x01,0x80808080},{0x03,xy(0,0)},{0x05,xy(0,0)},{0x03,xy(512,448)},{0x05,xy(512,224)}});
    // Drawn back over the frame by one strip, the copy held to 512 and 224 as the game holds it.
    writes.insert(writes.end(),{{0x4C,frame},{0x40,0x01BF000001FF0000ULL},{0x06,tex0_copy},{0x08,0x3800080000aULL},
        {0x00,4|(1u<<4)|(1u<<8)},{0x01,0x80808080},{0x03,xy(0,0)},{0x05,xy(0,0)},{0x03,xy(512,0)},{0x05,xy(512,0)},
        {0x03,xy(0,224)},{0x05,xy(0,448)},{0x03,xy(512,224)},{0x05,xy(512,448)},
        {0x00,6},{0x4C,0x10|(1ull<<16)},{0x40,0x003F0000003F0000ULL},{0x01,0},{0x05,xy(0,0)},{0x05,xy(1,1)}});
    const auto draw=packet(writes);
    for(auto* r:{&emulated,&native,&single})r->transfer(draw);
    const auto e=emulated.readVram();
    const std::vector<std::uint32_t> expected(e.begin(),e.end());
    const auto n=native.readVram();
    require(native.nativePassSummary()=="Native passes: underwater 1" && emulated.nativePassSummary().empty(),"the pass ran with super-sampling only where asked");
    single.readVram();
    require(single.nativePassSummary().empty(),"not at 1x");
    const auto at=[](std::span<const std::uint32_t> vram,unsigned x,unsigned y){return vram[GsCommandSink::ct32Word(0,8,x,y)];};
    const std::uint32_t grey=at(expected,100,100)&0xFFu;
    require(grey>0x60 && grey<0xA0 && (at(expected,100,101)&0xFFu)>0x60,"the renderer's copy greys the rows");
    for(unsigned y=2;y<440;y+=37)for(unsigned x=3;x<512;x+=61) {
        const std::uint32_t want=(y%2?0x000000u:0xFFFFFFu)|0x80000000u;
        if(at(n,x,y)!=want)throw std::runtime_error("Native underwater: the frame's rows drawn back as they were");
    }
}

// A 24-bit host-to-local upload (PSMCT24) as BT2 fades into a fight: 512 x 224 at block 0x1c00, 3 bytes a pixel. On the
// GS each pixel's colour goes into the low three bytes of its 32-bit word and the top byte is kept. paraLLEl-GS
// unpacks it on the GPU (vram_copy.comp); its 3-byte vector loads and stores came out striped on an RX 9070 XT
// (docs/plans/graphics/GPU_COMPATIBILITY.md).
void ct24Upload(GpuGsBackend& gpu) {
    constexpr unsigned base=0x1c00,width=512,height=224,bw=width/64;
    const auto image=[&](unsigned psm,std::span<const std::uint8_t> data) {
        // BITBLTBUF, TRXPOS, TRXREG, TRXDIR host to local; then the data in an IMAGE loop.
        auto bytes=packet({{0x50,(std::uint64_t(base)<<32)|(std::uint64_t(bw)<<48)|(std::uint64_t(psm)<<56)},{0x51,0},
                           {0x52,width|(std::uint64_t(height)<<32)},{0x53,0}});
        const std::uint64_t tag[2]={(data.size()/16)|(1ULL<<15)|(2ULL<<58),0};
        bytes.insert(bytes.end(),reinterpret_cast<const std::uint8_t*>(tag),reinterpret_cast<const std::uint8_t*>(tag)+16);
        bytes.insert(bytes.end(),data.begin(),data.end());
        gpu.transfer(bytes);
    };
    const auto colour=[](unsigned x,unsigned y) {std::uint32_t h=x*0x9E3779B1u^y*0x85EBCA77u;h^=h>>15;h*=0x2C1B3C6Du;return (h^(h>>12))&0xFFFFFFu;};
    // First every word with a top byte of its own (PSMCT32), then the 24-bit picture over them.
    std::vector<std::uint8_t> words(std::size_t(width)*height*4),packed(std::size_t(width)*height*3);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x) {
        const std::uint32_t old=((x+y*7u)&0xFFu)<<24|0x00ABCDEFu,rgb=colour(x,y);
        std::memcpy(&words[(std::size_t(y)*width+x)*4],&old,4);
        std::memcpy(&packed[(std::size_t(y)*width+x)*3],&rgb,3);
    }
    image(0x00,words);
    image(0x01,packed);
    const auto vram=gpu.readVram();
    std::size_t wrong=0;
    std::string shown;
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x) {
        const std::uint32_t want=((x+y*7u)&0xFFu)<<24|colour(x,y),got=vram[GsCommandSink::ct32Word(base,bw,x,y)];
        if(got!=want && ++wrong<=4) {
            char line[96];std::snprintf(line,sizeof line,"\n  x %u, y %u: 0x%08x, not 0x%08x",x,y,got,want);shown+=line;
        }
    }
    if(wrong)throw std::runtime_error("24-bit upload: "+std::to_string(wrong)+" of "+std::to_string(width*height)+" words wrong:"+shown);
}

// The window's filter for a picture shown at another size (present_scale.h): made smaller (2.56 times, as the 8x picture
// on a 1440-line screen) rows alternating white and black become an even grey, every source row weighed (a filter that
// skips rows, as a bilinear blit, leaves stripes); enlarged, a flat colour stays the same colour.
void presentScale(GpuGsBackend& gpu) {
    DisplayFrame stripes;stripes.width=256;stripes.height=256;stripes.bgra.resize(256*256);
    for(unsigned y=0;y<256;++y)for(unsigned x=0;x<256;++x)stripes.bgra[y*256+x]=y%2?0xFF000000u:0xFFFFFFFFu;
    const auto smaller=gpu.scaledPicture(stripes,256,100);
    for(unsigned y=2;y<98;++y)for(unsigned x=0;x<256;x+=17) {
        const unsigned level=smaller.bgra[y*256+x]&0xFF;
        if(level<96 || level>160)throw std::runtime_error("Window scaling: rows made smaller to "+std::to_string(level)+" at "+std::to_string(x)+", "+std::to_string(y)+", not an even grey");
    }
    DisplayFrame flat;flat.width=64;flat.height=64;flat.bgra.assign(64*64,0xFF806040u);
    const auto larger=gpu.scaledPicture(flat,96,80);
    for(const auto p:larger.bgra)if((p&0xFFFFFFu)!=0x806040u)throw std::runtime_error("Window scaling: a flat colour enlarged changed");
}

// The window's FSR 1 (present_fsr.h): a flat colour stays the same colour enlarged across and made smaller down (the 4x
// picture on a 21:9 screen); a black and white edge enlarged twice stays black and white away from it and rises without
// a step back across it (EASU and RCAS keep within the neighbours' range: no ringing), with nothing left black (a NaN).
void presentFsr(GpuGsBackend& gpu) {
    DisplayFrame flat;flat.width=64;flat.height=64;flat.bgra.assign(64*64,0xFF806040u);
    const auto fitted=gpu.scaledPicture(flat,86,51,true);
    if(fitted.width!=86 || fitted.height!=51)throw std::runtime_error("FSR: the picture is not 86 x 51");
    for(const auto p:fitted.bgra)
        for(unsigned c=0;c<3;++c) {
            const int got=int((p>>(8*c))&0xFF),want=int((0x806040u>>(8*c))&0xFF);
            if(got<want-1 || got>want+1)throw std::runtime_error("FSR: a flat colour fitted changed to "+std::to_string(p&0xFFFFFFu));
        }
    DisplayFrame edge;edge.width=32;edge.height=32;edge.bgra.resize(32*32);
    for(unsigned y=0;y<32;++y)for(unsigned x=0;x<32;++x)edge.bgra[y*32+x]=x<16?0xFF000000u:0xFFFFFFFFu;
    const auto larger=gpu.scaledPicture(edge,64,64,true);
    for(unsigned y=0;y<64;++y) {
        int last=-1;
        for(unsigned x=0;x<64;++x) {
            const int level=int(larger.bgra[y*64+x]&0xFF);
            if(x<26 && level>4)throw std::runtime_error("FSR: black side at "+std::to_string(level)+", x "+std::to_string(x));
            if(x>37 && level<251)throw std::runtime_error("FSR: white side at "+std::to_string(level)+", x "+std::to_string(x));
            if(level+2<last)throw std::runtime_error("FSR: the edge steps back at x "+std::to_string(x)+", y "+std::to_string(y));
            last=std::max(last,level);
        }
    }
}

// The bars beside a narrower picture filled with it (present_sides.h): a picture red on its left half and blue on its right,
// 64 x 48 in a window 160 wide: the picture's own columns stay exactly, the left bar is a darkened red, the right a
// darkened blue (the blur stretches the picture over the window), neither black nor as bright as the picture.
void presentSides(GpuGsBackend& gpu) {
    DisplayFrame picture;picture.width=64;picture.height=48;picture.bgra.resize(64*48);
    for(unsigned y=0;y<48;++y)for(unsigned x=0;x<64;++x)picture.bgra[y*64+x]=x<32?0xFFFF0000u:0xFF0000FFu;
    const auto window=gpu.sidesPicture(picture,160,48,48);
    for(unsigned y=0;y<48;++y)for(unsigned x=0;x<64;++x)
        if(window.bgra[y*160+48+x]!=picture.bgra[y*64+x])throw std::runtime_error("Side fill: the picture's own columns changed");
    const auto left=window.bgra[24*160+4],right=window.bgra[24*160+155];
    const unsigned lr=(left>>16)&0xFF,lb=left&0xFF,rr=(right>>16)&0xFF,rb=right&0xFF;
    if(!(lr>60 && lr<200 && lb<40) || !(rb>60 && rb<200 && rr<40))
        throw std::runtime_error("Side fill: the bars are "+std::to_string(left)+" and "+std::to_string(right)+", not a darkened red and blue");
}

// The 2D art upscaled as it is cached (gs/gpu/texture_upscale.h): a 16 x 16 palette texture (PSMT8) split by a stepped
// diagonal, white above it and black below, drawn by a sprite four times as large with 16 samples. As 2D art (no depth
// test) it is drawn from the texture made four times as large with its diagonal smoothed, so pixels along the diagonal
// come out grey while the flat areas keep their colours exactly; drawn with a depth test (as 3D is) it is the original
// texture, every pixel black or white.
void textureUpscaling(GpuGsBackend& gpu) {
    auto require=[](bool ok,const std::string& what){if(!ok)throw std::runtime_error("2D upscaling: "+what);};
    const auto draw=[&](GpuGsBackend& renderer,std::uint64_t test) {
        const auto image=[&](unsigned block,unsigned psm,unsigned width,unsigned height,std::span<const std::uint8_t> data) {
            auto bytes=packet({{0x50,(std::uint64_t(block)<<32)|(1ull<<48)|(std::uint64_t(psm)<<56)},{0x51,0},
                               {0x52,width|(std::uint64_t(height)<<32)},{0x53,0}});
            const std::uint64_t tag[2]={(data.size()/16)|(1ULL<<15)|(2ULL<<58),0};
            bytes.insert(bytes.end(),reinterpret_cast<const std::uint8_t*>(tag),reinterpret_cast<const std::uint8_t*>(tag)+16);
            bytes.insert(bytes.end(),data.begin(),data.end());
            renderer.transfer(bytes);
        };
        std::vector<std::uint8_t> texels(16*16);
        for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x)texels[y*16+x]=x>y?1:0;
        image(0x100,0x13,16,16,texels); // PSMT8 at block 0x100.
        std::vector<std::uint8_t> palette(16*16*4,0);
        const std::uint32_t black=0x80000000u,white=0x80FFFFFFu;
        std::memcpy(&palette[0],&black,4);std::memcpy(&palette[4],&white,4);
        image(0x140,0x00,16,16,palette); // The palette, PSMCT32, entries 0 and 1.
        const std::uint64_t tex0=0x100|(1ull<<14)|(0x13ull<<20)|(4ull<<26)|(4ull<<30)|(1ull<<34)|(1ull<<35)|(0x140ull<<37)|(1ull<<61);
        const auto uv=[](unsigned u,unsigned v){return std::uint64_t(u*16)|(std::uint64_t(v*16)<<16);};
        renderer.transfer(packet({{0x1A,1},{0x3F,0},{0x4C,1ull<<16},{0x4E,0x0000000101000020ULL},{0x18,0},{0x40,0x003F0000003F0000ULL},
            {0x47,test},{0x06,tex0},{0x14,0},{0x08,0x5},{0x00,6|(1u<<4)|(1u<<8)},{0x01,0x80808080},
            {0x03,uv(0,0)},{0x05,uv(0,0)},{0x03,uv(16,16)},{0x05,uv(64,64)}}));
        return renderer.readVram();
    };
    const auto grey=[](std::uint32_t p){const unsigned r=p&0xFF;return r>8 && r<247;};
    GpuGsBackend flat;flat.initShared(gpu,16);
    const auto up=draw(flat,0x30000); // ZTE, ZTST always: 2D.
    unsigned greys=0;
    for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)greys+=grey(pixel(up,x,y));
    require(greys>=32,"the diagonal smoothed ("+std::to_string(greys)+" grey pixels)");
    require((pixel(up,60,2)&0xFFFFFFu)==0xFFFFFFu && (pixel(up,2,60)&0xFFFFFFu)==0,"the flat areas kept");
    GpuGsBackend deep;deep.initShared(gpu,16);
    const auto original=draw(deep,0x50000); // ZTE, ZTST greater or equal: as 3D.
    unsigned original_greys=0;
    for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)original_greys+=grey(pixel(original,x,y));
    require(original_greys==0,"a depth-tested draw keeps the original ("+std::to_string(original_greys)+" grey pixels)");
}

// --scale <in.ppm> <out.ppm> <width> <height> [sharp|fsr]: a saved picture (BT2_GPU_GS_SNAPSHOT's PPM) fitted to another
// size as the window fits it, with the setting "Upscaling" (BT2_FSR_SHARPNESS gives FSR's sharpness): to compare them.
int scaleFile(char** argv,int argc) {
    if(argc<6)throw std::runtime_error("--scale <in.ppm> <out.ppm> <width> <height> [sharp|fsr]");
    std::ifstream in(argv[2],std::ios::binary);
    std::string magic;unsigned width=0,height=0,top=0;
    in>>magic>>width>>height>>top;in.get();
    if(magic!="P6" || top!=255 || !width || !height)throw std::runtime_error(std::string("Not an 8-bit PPM: ")+argv[2]);
    std::vector<unsigned char> rgb(std::size_t(width)*height*3);
    if(!in.read(reinterpret_cast<char*>(rgb.data()),std::streamsize(rgb.size())))throw std::runtime_error(std::string("Short PPM: ")+argv[2]);
    DisplayFrame picture;picture.width=width;picture.height=height;picture.bgra.resize(std::size_t(width)*height);
    for(std::size_t i=0;i<picture.bgra.size();++i)picture.bgra[i]=0xFF000000u|(unsigned(rgb[3*i])<<16)|(unsigned(rgb[3*i+1])<<8)|rgb[3*i+2];
    GpuGsBackend gpu;gpu.init();
    const unsigned out_width=unsigned(std::stoul(argv[4])),out_height=unsigned(std::stoul(argv[5]));
    const bool fsr=argc>6 && std::string_view(argv[6])=="fsr";
    const auto scaled=gpu.scaledPicture(picture,out_width,out_height,fsr);
    std::ofstream out(argv[3],std::ios::binary);
    out<<"P6\n"<<scaled.width<<' '<<scaled.height<<"\n255\n";
    for(const auto p:scaled.bgra) {const char c[3]{char((p>>16)&0xFF),char((p>>8)&0xFF),char(p&0xFF)};out.write(c,3);}
    std::cout<<argv[2]<<" ("<<width<<" x "<<height<<") to "<<argv[3]<<" ("<<out_width<<" x "<<out_height<<", "<<(fsr?"FSR 1":"Lanczos-2")<<")\n";
    return 0;
}

int main(int argc,char** argv) try {
    if(argc>1 && std::string_view(argv[1])=="--scale")return scaleFile(argv,argc);
    hdTexturePackFiles();
    GpuGsBackend gpu;
    try {gpu.init();}
    catch(const std::exception& e) {std::cout<<"skipped: "<<e.what()<<'\n';return 77;}
    // Flat sprite into a 64-pixel-wide PSMCT32 frame at page 0; depth writes masked.
    const auto sprite=packet({{0x4C,0x0000000000010000ULL},{0x4E,0x0000000101000020ULL},{0x18,0},
        {0x40,0x001F0000003F0000ULL},{0x47,0x30000},{0x00,6},{0x01,0x0000000080402010ULL},
        {0x05,0x0000000000400040ULL},{0x05,0x0000000001000100ULL}});
    gpu.transfer(sprite);
    {
        // Pixels (4,4) to (15,15) take the colour; the right and bottom edges and beyond do not.
        const auto vram=gpu.readVram();
        for(unsigned y=4;y<16;++y)for(unsigned x=4;x<16;++x)if(pixel(vram,x,y)!=0x80402010u)throw std::runtime_error("Sprite pixel missing");
        if(pixel(vram,16,8)==0x80402010u || pixel(vram,8,16)==0x80402010u || pixel(vram,3,3)==0x80402010u)throw std::runtime_error("Sprite drew past its edges");
    }
    {
        // A draw packet that reaches the renderer in pieces ending inside the packet (as the texture names'
        // lockstep sends it) draws as the whole packet does: a PACKED UV/RGBAQ/XYZ2 triangle strip (the layout
        // the renderer runs a whole loop at a time; no texture), 4 vertices.
        std::vector<std::uint8_t> strip;
        auto q=[&](std::uint64_t lo,std::uint64_t hi){std::uint8_t b[16];std::memcpy(b,&lo,8);std::memcpy(b+8,&hi,8);strip.insert(strip.end(),b,b+16);};
        q(4|(1ULL<<15)|(1ULL<<46)|(4ULL<<47)|(3ULL<<60),0x513); // NLOOP 4, EOP, PRE triangle strip, NREG 3: UV, RGBAQ, XYZ2.
        const std::uint64_t xy[4][2]={{0x200,0x80},{0x300,0x80},{0x200,0x180},{0x300,0x180}}; // 12.4: x 32..48, y 8..24.
        for(const auto& v:xy) {q(0,0);q(0x40ULL|(0x80ULL<<32),0x20ULL|(0x80ULL<<32));q(v[0]|(v[1]<<32),0);}
        // Each piece in its own buffer followed by poison (a vertex over the whole scissor area), so reading
        // past a piece's end draws pixels outside the square.
        for(std::size_t at=0;at<strip.size();at+=48) {
            const std::size_t size=std::min<std::size_t>(48,strip.size()-at);
            std::vector<std::uint8_t> piece(strip.begin()+std::ptrdiff_t(at),strip.begin()+std::ptrdiff_t(at+size));
            for(int k=0;k<8;++k) {const std::uint64_t poison[2]={0x0FF000000FF0ULL,0};piece.insert(piece.end(),reinterpret_cast<const std::uint8_t*>(poison),reinterpret_cast<const std::uint8_t*>(poison)+16);}
            gpu.transfer(std::span<const std::uint8_t>(piece).first(size));
        }
        // The square x 32..47, y 8..23 in R 0x40, G 0x80, B 0x20, A 0x80; nothing outside it.
        const auto vram=gpu.readVram();
        for(unsigned y=8;y<24;++y)for(unsigned x=32;x<48;++x)if(pixel(vram,x,y)!=0x80208040u)throw std::runtime_error("Strip pixel missing");
        if(pixel(vram,48,16) || pixel(vram,40,24) || pixel(vram,60,28))throw std::runtime_error("The strip drew outside its square (read past a piece)");
    }
    // The sink checks the packet's framing and passes it on; it draws nothing.
    GsCommandSink validator;validator.transfer(sprite);
    if(validator.transfers!=1)throw std::runtime_error("The sink lost the transfer");
    presentScale(gpu);
    presentFsr(gpu);
    presentSides(gpu);
    textureUpscaling(gpu);
    secondRenderer(gpu);
    nativeAlphaFill(gpu);
    nativeInkEdges(gpu);
    nativeDepthShuffle(gpu);
    nativeGlareOff(gpu);
    nativeDistanceBlurOff(gpu);
    nativeFarIdsOff(gpu);
    nativeInkDarken(gpu,1);
    nativeInkDarken(gpu,16);
    nativeInkBand(gpu);
    nativeAlphaToDepth(gpu);
    nativeGlow(gpu);
    nativeGlow(gpu,16,true);
    nativeUnderwater(gpu);
    ct24Upload(gpu);
    // 64 samples (8x) on a renderer made for them, where the graphics card draws them (subgroups of 64 lanes): the
    // passes' samples on the 8 x 8 grid, and GS memory sized at the start.
    bool eight=false;
    {
        GpuGsBackend wide;wide.init(64);
        if(wide.superSampling()==64) {
            nativeGlow(wide,64);nativeGlow(wide,64,true);
            nativeUnderwater(wide,64);
            if(wide.setSuperSampling(16)!=16 || wide.setSuperSampling(64)!=64)throw std::runtime_error("8x: down and up again");
            eight=true;
        }
        else if(wide.superSampling()!=16)throw std::runtime_error("8x asked on a card without it: 16 drawn");
        GpuGsBackend narrow;narrow.init(16);
        if(narrow.setSuperSampling(64)!=(eight?64u:16u))throw std::runtime_error("8x asked of GS memory made for 16: made larger");
    }
    growingMemory();
    // 32 samples, the checkerboard on the 8 x 8 grid (the menu's "8x"): the passes' samples placed on it as the renderer
    // places them (native/shaders/sample_grid.h), against the renderer's own drawing.
    bool checkerboard=false;
    {
        GpuGsBackend checker;checker.init(32);
        if(checker.superSampling()==32) {
            nativeGlow(checker,32);nativeGlow(checker,32,true);
            nativeUnderwater(checker,32);
            nativeInkDarken(checker,32);
            wideScanout(checker);
            fewerSamples(checker);
            if(checker.setSuperSampling(16)!=16 || checker.setSuperSampling(32)!=32)throw std::runtime_error("8x (32): down and up again");
            checkerboard=true;
        }
        else if(checker.superSampling()!=16)throw std::runtime_error("8x (32) asked on a card without it: 16 drawn");
    }
    hdTexturePackLoading(gpu); // Last: the pack stays on the renderer.
    std::cout<<"GPU GS draws the sprite and the strip as expected; the window's filter makes a picture smaller without skipping rows and FSR 1 enlarges an edge without ringing; the bars beside a narrower picture are filled with it, blurred; 2D art is upscaled with its diagonals smoothed and 3D is not; a second renderer on the compute queue takes the kept state and scans out the same picture; the native alpha fill and ink edges leave the same GS memory and the glow the same picture; the glare is left out, and the distance blur's blend back after weights of 0, and the ids at the far plane; the ink band cleared or drawn fine and the outline's darkening blended as the renderer does; the ids copied into the depth keep its samples; the underwater pass draws the frame back from its own samples; a 24-bit upload keeps each word's top byte; GS memory made at 1x grows to 16 samples with its pixels kept; "
             <<(eight?"at 8x the glow and underwater passes too, and 8x and 4x change places; ":"8x not drawn by this card (4x in its place); ")
             <<(checkerboard?"with 32 samples on the 8 x 8 checkerboard as well (the darkening too), its scanout four times down shows each column's sample, and a renderer with 16 takes its state sample for sample; ":"")
             <<"HD textures load on their thread\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
