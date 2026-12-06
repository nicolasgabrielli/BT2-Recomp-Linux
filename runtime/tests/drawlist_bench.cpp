// The GS front end's cost on a recorded stream (docs/plans/graphics/NATIVE_RENDERER_PLAN.md, stage 2): a BT2_GIF_DUMP
// file (gs/gpu/gpu_gs_backend.cpp: 'T' size data, 'P' index value, 'F' flip) is read into memory, then the front end
// takes its transfers and flips `repeats` times over; the time per frame is printed (the plan asks at most 1 ms in a
// fight). Not a test: the dump is the game's output and stays local.
//
//     bt2-drawlist-bench <dump> [repeats] [--flips]
//
// --flips also prints each flip's runs and vertices (all four vertex registers), as gif_dump_draws.py's draws and
// their vertex counts, for the comparison of the two decoders.
#include "gs/drawlist/gs_front_end.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

int main(int argc,char** argv) {
    try {
        if(argc<2)throw std::runtime_error("usage: bt2-drawlist-bench <dump> [repeats]");
        const unsigned repeats=argc>2?unsigned(std::stoul(argv[2])):5;
        const bool per_flip=argc>3 && std::string(argv[3])=="--flips";
        std::ifstream in(argv[1],std::ios::binary);
        if(!in)throw std::runtime_error("cannot read the dump");
        const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
        // Each transfer as a span into the file; an empty span marks a flip.
        std::vector<std::span<const std::uint8_t>> items;std::vector<std::uint32_t> flip_numbers;
        for(std::size_t at=0;at<bytes.size();) {
            const char kind=char(bytes[at++]);
            std::uint32_t value;std::memcpy(&value,bytes.data()+at,4);at+=4;
            if(kind=='T') {items.push_back({bytes.data()+at,value});at+=value;}
            else if(kind=='P')at+=8;
            else if(kind=='F') {items.push_back({});flip_numbers.push_back(value);}
            else throw std::runtime_error("a record of an unknown kind");
        }
        // The walk alone, into handlers that do nothing: the floor under the front end.
        struct Nothing {void prim(std::uint64_t){} void packed(unsigned,std::uint64_t,std::uint64_t){} void reglist(unsigned,std::uint64_t){} void image(std::span<const std::uint8_t>){}};
        double walk=1e30;
        for(unsigned r=0;r<repeats;++r) {
            GifReader reader;Nothing nothing;std::uint64_t pass_frames=0;
            const auto start=std::chrono::steady_clock::now();
            for(const auto& item:items) {if(item.empty())++pass_frames;else reader.read(item,nothing);}
            walk=std::min(walk,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/double(pass_frames));
        }
        GsFrontEnd fe;
        std::uint64_t frames=0;
        double best=1e30,best_flips=1e30;
        for(unsigned r=0;r<repeats;++r) {
            GsFrontEnd pass;
            std::uint64_t pass_frames=0;double flips=0;
            const auto start=std::chrono::steady_clock::now();
            for(const auto& item:items) {
                if(item.empty()) {
                    const auto flip_start=std::chrono::steady_clock::now();
                    if(per_flip && r+1==repeats)std::cout<<"flip "<<flip_numbers[pass_frames]<<" runs "<<pass.record.runs<<" vertices "<<pass.record.vertices.size()<<"\n";
                    pass.flip();++pass_frames;
                    flips+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-flip_start).count();
                } else pass.transfer(item);
            }
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            best=std::min(best,ms/double(pass_frames));best_flips=std::min(best_flips,flips/double(pass_frames));frames=pass_frames;
            if(r+1==repeats)fe=std::move(pass);
        }
        std::cout<<std::dec<<fe.census.text(12)<<"\n"<<frames<<" frames, best of "<<repeats<<" passes: "<<best<<" ms a frame ("<<best_flips<<" of it the flip; the walk alone "<<walk<<")"<<std::endl;
        return 0;
    } catch(const std::exception& e) {std::cerr<<"bt2-drawlist-bench: "<<e.what()<<std::endl;return 1;}
}
