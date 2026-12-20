#include "../src/compute.hpp"
#include <iostream>
#include <fstream>
#include <string>
int main(int argc,char** argv) try {
    if(argc!=6) return 2;
    unsigned w=std::stoul(argv[2]), h=std::stoul(argv[3]);
    if(!w || !h || w>8192 || h>8192 || w%2 || h%2) return 2;
    bool scene=std::string(argv[4])=="--scene";
    std::vector<float> pixels;
    if(!scene) {
        pixels.resize(w*h/4);
        std::ifstream input(argv[4],std::ios::binary);
        if(!input.read(reinterpret_cast<char*>(pixels.data()),w*h)) return 3;
    }
    auto out=compute(argv[1],w,h,scene?nullptr:pixels.data(),scene);
    std::ofstream file(argv[5],std::ios::binary);
    file.write(reinterpret_cast<char*>(out.data()),out.size()*4);
    return file.close(), file.fail()?4:0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
