cbuffer Params : register(b0) { uint width; uint height; }
StructuredBuffer<float> src : register(t0);
RWStructuredBuffer<float> dst : register(u0);
float sampleAt(int2 p) {
    p = clamp(p, int2(0,0), int2(width,height)/2-1);
    return src[p.y*(width/2)+p.x];
}
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) {
    if(id.x>=width || id.y>=height) return;
    float2 uv = float2(id.xy)*0.5-0.25;
    int2 p = int2(floor(uv));
    float2 f = frac(uv);
    float a=sampleAt(p), b=sampleAt(p+int2(1,0));
    float c=sampleAt(p+int2(0,1)), d=sampleAt(p+1);
    float v=lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);
#if ADAPT
    float gx=abs(a-b)+abs(c-d), gy=abs(a-c)+abs(b-d);
    float k=0.5*saturate(2*abs(gx-gy)-0.1);
    float2 g=lerp(f,step(0.5,f),k);
    v=lerp(lerp(a,b,g.x),lerp(c,d,g.x),g.y);
#endif
    dst[id.y*width+id.x]=v;
}
