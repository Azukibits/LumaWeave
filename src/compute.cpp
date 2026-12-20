#include "compute.hpp"
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <fstream>
#include <stdexcept>
#include <iterator>
#include <cstring>
#include <iostream>
#include <chrono>
using Microsoft::WRL::ComPtr;
#define CHECK(expr) do { HRESULT hr = (expr); if (FAILED(hr)) throw std::runtime_error(#expr " failed " + std::to_string(hr)); } while(false)

std::vector<uint32_t> compute(const char* shader, unsigned w, unsigned h, const float* input, bool scene, bool once) {
    if (!w || !h || w > 8192 || h > 8192) throw std::invalid_argument("Invalid extent");
    std::ifstream file(shader, std::ios::binary);
    std::vector<char> code(std::istreambuf_iterator<char>{file}, {});
    if (code.empty()) throw std::runtime_error("Missing DXIL");
    ComPtr<ID3D12Device> device;
    CHECK(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants = {0,0,2};
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    D3D12_ROOT_SIGNATURE_DESC desc{3,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> blob;
    CHECK(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
    ComPtr<ID3D12RootSignature> root;
    CHECK(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)));
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
    pipeline.pRootSignature = root.Get();
    pipeline.CS = {code.data(),code.size()};
    ComPtr<ID3D12PipelineState> state;
    CHECK(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&state)));

    const UINT64 bytes = 4ull*w*h;
    auto buffer = [&](bool read, bool upload=false, UINT64 length=0) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = upload ? D3D12_HEAP_TYPE_UPLOAD : read ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC r{};
        r.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        r.Width = length ? length : bytes;
        r.Height = r.DepthOrArraySize = r.MipLevels = r.SampleDesc.Count = 1;
        r.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (!read && !upload && !length) r.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ComPtr<ID3D12Resource> result;
        CHECK(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&r,
            upload ? D3D12_RESOURCE_STATE_GENERIC_READ : (read || length) ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            nullptr,IID_PPV_ARGS(&result)));
        return result;
    };
    auto gpu = buffer(false), cpu = buffer(true);
    ComPtr<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC q{};
    CHECK(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    ComPtr<ID3D12CommandAllocator> allocator;
    CHECK(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator)));
    ComPtr<ID3D12GraphicsCommandList> list;
    CHECK(device->CreateCommandList(0,q.Type,allocator.Get(),state.Get(),IID_PPV_ARGS(&list)));
    list->SetComputeRootSignature(root.Get());
    unsigned size[]{w,h};
    list->SetComputeRoot32BitConstants(0,2,size,0);
    list->SetComputeRootUnorderedAccessView(1,gpu->GetGPUVirtualAddress());
    const unsigned count=once?1:110;
    ComPtr<ID3D12Resource> staging,source,times;
    ComPtr<ID3D12QueryHeap> queries;
    if(input || scene) {
        D3D12_RESOURCE_BARRIER b{};
        if(input) {
            staging=buffer(false,true,bytes/4);
            source=buffer(false,false,bytes/4);
            void* dst{};
            CHECK(staging->Map(0,nullptr,&dst));
            std::memcpy(dst,input,bytes/4);
            staging->Unmap(0,nullptr);
            list->CopyResource(source.Get(),staging.Get());
            b.Transition={source.Get(),0,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
            list->ResourceBarrier(1,&b);
            list->SetComputeRootShaderResourceView(2,source->GetGPUVirtualAddress());
        }
        D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,count*2,0};
        CHECK(device->CreateQueryHeap(&qd,IID_PPV_ARGS(&queries)));
        times=buffer(true,false,count*16);
        b.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
        b.UAV.pResource=gpu.Get();
        for(unsigned i=0;i<count;i++) {
            list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,i*2);
            list->Dispatch((w+7)/8,(h+7)/8,1);
            list->ResourceBarrier(1,&b);
            list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,i*2+1);
        }
        list->ResolveQueryData(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,count*2,times.Get(),0);
    } else list->Dispatch((w+7)/8,(h+7)/8,1);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition = {gpu.Get(),0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(1,&barrier);
    list->CopyResource(cpu.Get(),gpu.Get());
    CHECK(list->Close());
    ComPtr<ID3D12Fence> fence;
    CHECK(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    ID3D12CommandList* commands[]{list.Get()};
    auto start=std::chrono::steady_clock::now();
    queue->ExecuteCommandLists(1,commands);
    CHECK(queue->Signal(fence.Get(),1));
    CHECK(fence->SetEventOnCompletion(1,nullptr));
    CHECK(device->GetDeviceRemovedReason());
    if(!once && (input || scene)) {
        double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        UINT64 hz;
        CHECK(queue->GetTimestampFrequency(&hz));
        void* ptr{};
        CHECK(times->Map(0,nullptr,&ptr));
        auto ticks=static_cast<UINT64*>(ptr);
        FILETIME created,ended,kernel,user;
        if(!GetProcessTimes(GetCurrentProcess(),&created,&ended,&kernel,&user))
            throw std::runtime_error("GetProcessTimes");
        auto ms=[](FILETIME t){return (t.dwHighDateTime*4294967296.0+t.dwLowDateTime)/10000;};
        std::cout<<elapsed<<" "<<ms(kernel)+ms(user);
        for(unsigned i=10;i<count;i++) std::cout<<" "<<(ticks[2*i+1]-ticks[2*i])*1000.0/hz;
        std::cout<<"\n";
        D3D12_RANGE empty{};
        times->Unmap(0,&empty);
    }
    std::vector<uint32_t> data(w*h);
    void* mapped{};
    CHECK(cpu->Map(0,nullptr,&mapped));
    std::memcpy(data.data(),mapped,bytes);
    D3D12_RANGE written{};
    cpu->Unmap(0,&written);
    return data;
}
