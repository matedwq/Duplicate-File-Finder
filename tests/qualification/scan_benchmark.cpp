// Qualification-only benchmark: same deterministic data on the same runner.
#include "duplicate_engine.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
constexpr unsigned groups = 128;
constexpr std::size_t bytes = 512 * 1024;
void prepare(const fs::path& root) {
    fs::create_directories(root);
    std::vector<char> data(bytes);
    std::uint32_t seed = 0x9e3779b9u;
    for (unsigned i=0;i<groups*2;++i) {
        for (auto& x:data) {
            seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5;
            x=static_cast<char>(seed);
        }
        for (unsigned copy=0;copy<(i<groups?2u:1u);++copy) {
            std::ofstream out(root/(std::to_string(i)+"-"+std::to_string(copy)+".bin"),std::ios::binary);
            out.write(data.data(),static_cast<std::streamsize>(data.size()));
            if (!out) throw std::runtime_error("fixture write failed");
        }
    }
}
int main(int argc,char** argv) try {
    if (argc!=3) return 2;
    const fs::path root=argv[1];
    if (std::string(argv[2])=="prepare") { prepare(root); return 0; }
    dff::Options options; options.workers=static_cast<unsigned>(std::stoul(argv[2]));
    std::atomic_bool cancel{false};
    double elapsed=0;
    for (int rep=0;rep<3;++rep) {
        const auto start=std::chrono::steady_clock::now();
        const auto result=dff::find_duplicates({root},options,cancel);
        elapsed+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(result.cancelled || result.unreadable || result.examined!=groups*3 || result.groups.size()!=groups)
            throw std::runtime_error("fixture result mismatch");
        for(const auto& group:result.groups)
            if(group.files.size()!=2 || group.physicalCopies!=2 || group.size!=bytes)
                throw std::runtime_error("duplicate group mismatch");
    }
    std::cout<<elapsed/3<<'\n';
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
