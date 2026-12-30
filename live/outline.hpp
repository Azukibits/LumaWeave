#pragma once
#include <emmintrin.h>
// GDI's low byte is the coverage channel. Preserve it so processed rows
// can still serve as neighbours. Other input channels never affect it.
inline void outline(DWORD* px,int w,int h,int& transparent,int& ink){
    const auto low=_mm_set1_epi32(255);
    const auto threshold=_mm_set1_epi32(128);
    auto clearCount=_mm_setzero_si128(),inkCount=clearCount;
    transparent=ink=0;
    for(int y=0;y<h;++y){
        DWORD* row=px+y*w;
        auto top=y?row-w:row;
        auto bottom=y+1<h?row+w:row;
        auto single=[&](int x){
            unsigned v=BYTE(row[x]),a=v;
            for(int j=std::max(0,x-1);j<=std::min(w-1,x+1);++j)
                a=std::max(a,unsigned(std::max({BYTE(top[j]),BYTE(row[j]),BYTE(bottom[j])})));
            row[x]=(a<<24)|(v*0x010101);
            transparent+=a==0;ink+=v>128;
        };
        single(0);
        int x=1;
        auto load=[](const DWORD* p){return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));};
        auto vertical=[&](int i){
            return _mm_max_epu8(load(top+i),_mm_max_epu8(load(row+i),load(bottom+i)));
        };
        for(;x+4<w;x+=4){
            auto v=_mm_and_si128(low,load(row+x));
            auto a=_mm_max_epu8(vertical(x),_mm_max_epu8(vertical(x-1),vertical(x+1)));
            auto alpha=_mm_slli_epi32(a,24);
            auto gray=_mm_or_si128(v,_mm_or_si128(_mm_slli_epi32(v,8),_mm_slli_epi32(v,16)));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(row+x),_mm_or_si128(alpha,gray));
            clearCount=_mm_sub_epi32(clearCount,_mm_cmpeq_epi32(alpha,_mm_setzero_si128()));
            inkCount=_mm_sub_epi32(inkCount,_mm_cmpgt_epi32(v,threshold));
        }
        for(;x<w;++x)single(x);
    }
    auto sum=[](__m128i v){
        v=_mm_add_epi32(v,_mm_srli_si128(v,8));
        return _mm_cvtsi128_si32(_mm_add_epi32(v,_mm_srli_si128(v,4)));
    };
    transparent+=sum(clearCount);ink+=sum(inkCount);
}
