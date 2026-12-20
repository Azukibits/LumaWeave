#include "../src/compute.hpp"
#include <cstring>
extern "C" __declspec(dllexport) int reconstruct(unsigned w,unsigned h,const void* low,void* out,int adaptive) {
    try {
        auto result=compute(adaptive?"color1.dxil":"color0.dxil",w,h,static_cast<const float*>(low),false,true);
        std::memcpy(out,result.data(),result.size()*4);
        return 0;
    } catch(...) { return 1; }
}
