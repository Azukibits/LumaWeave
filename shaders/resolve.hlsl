// Inputs are the unquantized spatial output, quantized previous result and clip bounds.
Texture2D<float4> currentFrame : register(t0);
Texture2D<float4> history : register(t1);
Texture2D<float4> lowerBound : register(t2);
Texture2D<float4> upperBound : register(t3);
RWTexture2D<float4> result : register(u0);
static const int2 stepDir[4]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
groupshared float costs[13][240];
groupshared float rows[13][192];
float diff(float3 a,float3 b){
    float3 d=abs(a-b);
    return max(d.x,max(d.y,d.z));
}
[numthreads(16,8,1)]
void main(uint3 id:SV_DispatchThreadID,uint lane:SV_GroupIndex,uint3 group:SV_GroupID){
    uint w,h;
    currentFrame.GetDimensions(w,h);
    int2 last=int2(w,h)-1;
    for(uint i=lane;i<240;i+=128){
        int2 q=clamp(int2(group.xy)*int2(16,8)+int2(i%20,i/20)-2,0,last);
        float3 a=currentFrame[q].rgb;
        costs[0][i]=diff(a,history[q].rgb);
        [unroll] for(int k=0;k<4;k++){
            float3 b=history[clamp(q+stepDir[k],0,last)].rgb;
            float3 c=history[clamp(q+2*stepDir[k],0,last)].rgb;
            costs[1+k][i]=diff(a,b)+.003;
            costs[5+k][i]=diff(a,c)+.003;
            costs[9+k][i]=diff(a,.5*(b+c))+.003;
        }
    }
    GroupMemoryBarrierWithGroupSync();
    for(uint r=lane;r<192;r+=128){
        uint j=r%16+20*(r/16);
        [unroll] for(int m=0;m<13;m++){
            float s=0;
            [unroll] for(int n=0;n<5;n++)s+=costs[m][j+n];
            rows[m][r]=s;
        }
    }
    GroupMemoryBarrierWithGroupSync();
    int2 p=int2(id.xy);
    if(any(p>last))return;
    uint center=lane%16+2+20*(lane/16+2);
    float patchCost[13];
    [unroll] for(int m=0;m<13;m++){
        float s=0;
        [unroll] for(int n=0;n<5;n++)s+=rows[m][lane+16*n];
        patchCost[m]=s/25;
    }
    float inner=patchCost[0],farCost=2,halfCost=0;
    int2 offset=0,farOffset=0;
    float best=costs[0][center],farPixel=0;
    [unroll] for(int k=0;k<4;k++){
        inner=min(inner,patchCost[1+k]);
        if(costs[1+k][center]<best){
            best=costs[1+k][center];offset=stepDir[k];
        }
        if(patchCost[5+k]<farCost){
            farCost=patchCost[5+k];halfCost=patchCost[9+k];
            farPixel=costs[5+k][center];farOffset=2*stepDir[k];
        }
    }
    if(farCost+.012<inner && farCost<.75*halfCost){
        best=farPixel;offset=farOffset;
    }
    float3 blend=lerp(currentFrame[p].rgb,history[clamp(p+offset,0,last)].rgb,.45*saturate(1-best/.14));
    result[p]=float4(clamp(blend,lowerBound[p].rgb,upperBound[p].rgb),1);
}
