Texture2D<float4> source : register(t0);
#ifdef HISTORY
Texture2D<float4> previous : register(t1);
float distanceRGB(float3 diff) { return max(abs(diff.x),max(abs(diff.y),abs(diff.z))); }
#endif
struct Vertex { float4 p:SV_Position; float2 uv:TEXCOORD; };
Vertex vs(uint id:SV_VertexID) {
    Vertex v;
    v.uv=float2((id<<1)&2,id&2);
    v.p=float4(v.uv*float2(2,-2)+float2(-1,1),0,1);
    return v;
}
cbuffer Region : register(b0) { int2 origin; int2 extent; }
float3 texel(int2 p,int2 size) { return source.Load(int3(origin+clamp(p,0,size-1),0)).rgb; }
float4 cubic(float t) {
    float u=1-t;
    return float4(-.5*t*u*u,1-2.5*t*t+1.5*t*t*t,t*(.5+2*t-1.5*t*t),-.5*t*t*u);
}
#ifdef BOUNDS
float4 ps(Vertex v,out float4 low:SV_Target1,out float4 high:SV_Target2):SV_Target0 {
#else
float4 ps(Vertex v):SV_Target {
#endif
    int2 size=extent;
    float2 uv=v.uv*size-.5;
    int2 p=int2(floor(uv));
#ifdef SHARP
        int2 center=int2(v.p.xy);
        float3 m=texel(center,size);
        float3 l=texel(center-int2(1,0),size),r=texel(center+int2(1,0),size);
        float3 t=texel(center-int2(0,1),size),b0=texel(center+int2(0,1),size);
        float3 delta=clamp(.35*(m-.25*(l+r+t+b0)),-.035,.035);
        return float4(saturate(m+delta),1);
#else
#ifdef DETAIL
    const int4 offsets=int4(-1,0,1,2);
    int4 sx=origin.x+clamp(p.x+offsets,0,size.x-1);
    int4 sy=origin.y+clamp(p.y+offsets,0,size.y-1);
    float3 a,b,c,d;
    float4 wx=cubic(frac(uv.x)),wy=cubic(frac(uv.y));
    float3 sum=0;
#ifdef BOOST
    float2 phase=frac(uv);
    float4 bx=.25*float4(1-phase.x,2-phase.x,1+phase.x,phase.x);
    float4 by=.25*float4(1-phase.y,2-phase.y,1+phase.y,phase.y);
    float3 blur=0;
#endif
#ifdef FINE
    float minG=1,maxG=0;
#endif
    [unroll] for(int y=0;y<4;y++){
        float3 row=0,softRow=0;
        [unroll] for(int x=0;x<4;x++){
            float3 sampleRGB=source.Load(int3(sx[x],sy[y],0)).rgb;
            if(y==1 && x==1) a=sampleRGB;
            if(y==1 && x==2) b=sampleRGB;
            if(y==2 && x==1) c=sampleRGB;
            if(y==2 && x==2) d=sampleRGB;
#ifdef FINE
            float value=sampleRGB.g;
            minG=min(minG,value);
            maxG=max(maxG,value);
#endif
            row+=wx[x]*sampleRGB;
#ifdef BOOST
            softRow+=bx[x]*sampleRGB;
#endif
        }
        sum+=wy[y]*row;
#ifdef BOOST
        blur+=by[y]*softRow;
#endif
    }
    float3 lo=min(min(a,b),min(c,d)),hi=max(max(a,b),max(c,d));
#ifdef BOUNDS
    low=float4(lo,1);high=float4(hi,1);
#endif
    sum=clamp(sum,lo,hi);
#ifdef BOOST
    const float3 luma=float3(.2126,.7152,.0722);
#ifdef ADAPTIVE
    float ad=abs(dot(a-d,luma)),bc=abs(dot(b-c,luma));
    float direction=(bc-ad)/(bc+ad+.04);
    float edge=direction*direction*saturate(3*(bc+ad));
    float along=(direction>0 ? min(phase.x,phase.y) : max(phase.x+phase.y-1,0))-phase.x*phase.y;
    float3 base=lerp(lerp(a,b,phase.x),lerp(c,d,phase.x),phase.y);
    float3 tri=base+along*(a-b-c+d);
    float3 unsmoothed=sum;
#if defined(FINE) && !defined(BOUNDS) && !defined(HISTORY)
    sum=lerp(sum,tri,saturate(6*edge));
#else
    sum=lerp(sum,tri,.65*edge);
#endif
    float gxFine=abs(dot(a+c-b-d,luma)),gyFine=abs(dot(a+b-c-d,luma));
    float broad=saturate(gxFine+gyFine);
#ifdef FINE
    float structure=saturate(3*abs(dot(a-b-c+d,luma)));
    float3 cubicResult=unsmoothed;
    float3 boost=clamp(cubicResult+clamp(.45*dot(cubicResult-blur,luma),-.04,.04),lo,hi);
    float gain=(.9-.40*edge)*(1-.38*broad*broad);
    float spread=maxG-minG;
    gain-=1.15*saturate(2-20*spread)*saturate(10*structure-6*broad);
    float textureWeight=saturate(2-6*broad);
    gain-=.3*saturate(20*spread-3)*textureWeight*saturate(6*structure-2*broad);
    gain+=.38*saturate(12*structure-1.6)*textureWeight*saturate(1-abs(20*spread-3));
    float lineMask=saturate(5*spread-1.2)*saturate(4*broad-1);
    gain+=lineMask*(.24-.56*saturate(3*min(gxFine,gyFine)));
    gain+=lineMask*(.10-.22*saturate(7*min(gxFine,gyFine)-.35))*saturate(2-4*structure);
    float detailY=dot(sum-blur,luma);
    gain-=.65*lineMask*saturate(6-10*spread)*max(gain-.52,0)*saturate(18*abs(detailY)-.45);
#if !defined(BOUNDS) && !defined(HISTORY)
    gain*=1-.25*lineMask*(1-structure);
#endif
    sum=clamp(sum+clamp(gain*detailY,-.065,.065),lo,hi);
#if !defined(BOUNDS) && !defined(HISTORY)
    sum=lerp(sum,boost,.45*structure);
#else
    sum=lerp(sum,boost,.35*structure);
#endif
#ifdef HISTORY
    uint width,height;
    previous.GetDimensions(width,height);
    int2 pixel=int2(v.p.xy);
    float3 best=previous.Load(int3(pixel,0)).rgb;
    float cost=distanceRGB(sum-best);
    const int2 shifts[4]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
    // A shifted match pays .003, so none can improve a cheaper center.
    [branch] if(cost>.003){
        [unroll] for(int k=0;k<4;k++){
            int2 q=clamp(pixel+shifts[k],0,int2(width,height)-1);
            float3 match=previous.Load(int3(q,0)).rgb;
            float err=distanceRGB(sum-match)+.003;
            if(err<cost){best=match;cost=err;}
        }
    }
    sum=clamp(lerp(sum,best,.45*saturate(1-cost/.14)),lo,hi);
#endif
#else
    float gain=(.774-.405*edge)*(1-.67*broad*broad);
    sum=clamp(sum+clamp(gain*dot(sum-blur,luma),-.052,.052),lo,hi);
#endif
#else
    float delta=dot(sum-blur,luma);
    sum=clamp(sum+clamp(.45*delta,-.04,.04),lo,hi);
#endif
#endif
    return float4(sum,1);
#else
    float3 a=texel(p,size), b=texel(p+int2(1,0),size);
    float3 c=texel(p+int2(0,1),size), d=texel(p+1,size);
    float3 weights=float3(.2126,.7152,.0722);
    float gx=dot(abs(a-b)+abs(c-d),weights);
    float gy=dot(abs(a-c)+abs(b-d),weights);
    float2 f=frac(uv);
    f=lerp(f,step(.5,f),.5*saturate(2*abs(gx-gy)-.1));
    return float4(lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y),1);
#endif
#endif
}
float4 present(float4 p:SV_Position):SV_Target { return source.Load(int3(int2(p.xy),0)); }
