cbuffer Params : register(b0) { uint width; uint height; }
RWStructuredBuffer<uint> outputData : register(u0);
[numthreads(8,8,1)]
void main(uint3 p : SV_DispatchThreadID) {
    if (p.x >= width || p.y >= height) return;
    outputData[p.y * width + p.x] = (p.y << 16) | p.x;
}
