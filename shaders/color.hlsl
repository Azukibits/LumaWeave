cbuffer Params : register(b0) { uint width; uint height; }
StructuredBuffer<uint> src : register(t0);
RWStructuredBuffer<uint> dst : register(u0);
float3 readPixel(int2 p) {
    p=clamp(p,0,int2(width,height)/2-1);
    uint v=src[p.y*(width/2)+p.x];
    return float3(v&255,(v>>8)&255,(v>>16)&255);
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID) {
    if(id.x>=width || id.y>=height) return;
    float2 uv=id.xy*.5-.25;
    int2 p=int2(floor(uv));
    float3 a=readPixel(p), b=readPixel(p+int2(1,0));
    float3 c=readPixel(p+int2(0,1)), d=readPixel(p+1);
    float2 f=frac(uv);
#if ADAPT
    float3 weights=float3(.0722,.7152,.2126)/255;
    float gx=dot(abs(a-b)+abs(c-d),weights);
    float gy=dot(abs(a-c)+abs(b-d),weights);
    f=lerp(f,step(.5,f),.5*saturate(2*abs(gx-gy)-.1));
#endif
    uint3 v=uint3(round(lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y)));
    dst[id.y*width+id.x]=0xff000000u|v.x|(v.y<<8)|(v.z<<16);
}
