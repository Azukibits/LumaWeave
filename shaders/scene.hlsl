cbuffer Params : register(b0) { uint width; uint height; }
RWStructuredBuffer<float> dst : register(u0);

#if defined(MOTION)
// Eight 640x360 frames stacked vertically, motion in output pixels.
float distanceToWire(float2 p) {
    float frame = floor(p.y/360);
    float y = p.y-frame*360;
    return abs(frac((p.x-.125*y-.5*frame-8)/32+.5)-.5)*32;
}
float shade(int2 pixel, int2 extent) {
    float2 p = (pixel+.5)*(640.0/extent.x);
    return distanceToWire(p)<.42 ? .95 : .1;
}
#else
// Analytic ray intersections with a sphere and a checkerboard floor.
float shade(int2 pixel, int2 extent) {
    float2 uv = (2.0*(pixel+0.5)-extent)/extent.y;
    float3 ray = normalize(float3(uv.x,-uv.y,1.65));
    float3 center = float3(-0.35,0,3.2);
    float b = dot(ray,center);
    float disc = b*b-dot(center,center)+1;
    float3 light = normalize(float3(-1,2,-1));
    if (disc>0) {
        float3 n = ray*(b-sqrt(disc))-center;
        return saturate(.09+.72*saturate(dot(n,light))+
            .4*pow(saturate(dot(reflect(ray,n),light)),32));
    }
    if (ray.y>=0) return .54+.35*ray.y;
    float3 p = ray*(-1/ray.y);
    float fog = exp(-.09*p.z);
    float checker = frac(.5*(floor(p.x*2)+floor(p.z*2)));
    float3 delta = center-p;
    float shadow = smoothstep(.9,1.1,length(delta-light*max(0,dot(delta,light))));
    return lerp(.54,(.22+checker)*(.3+.7*shadow),fog);
}

#endif
groupshared float tile[36];
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID,uint3 group:SV_GroupID,uint lane:SV_GroupIndex) {
    int2 size = int2(width,height);
    int2 p = int2(id.xy);
#if MODE == 0
    if(any(p>=size)) return;
    float v = shade(p,size);
#else
    if(lane<36) {
        int2 q = int2(group.xy)*4 + int2(lane%6,lane/6)-1;
        tile[lane] = shade(clamp(q,0,size/2-1),size/2);
    }
    GroupMemoryBarrierWithGroupSync();
    if(any(p>=size)) return;
    float2 pos = float2(p%8)*.5+.75;
    int i = int(pos.x)+6*int(pos.y);
    float a=tile[i], b=tile[i+1], c=tile[i+6], d=tile[i+7];
    float2 f=frac(pos);
    float v=lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);
#if MODE == 3
    if(distanceToWire(p+.5)<2.2) v=shade(p,size);
#elif MODE == 2
    if(max(max(a,b),max(c,d))-min(min(a,b),min(c,d))>.12)
        v=shade(p,size);
#endif
#endif
    dst[p.y*width+p.x]=v;
}
