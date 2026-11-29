#include "tower_geometry_eye.hpp"
#include <d3dcompiler.h>
#include <cstdio>
#include <stdexcept>

using Microsoft::WRL::ComPtr;
namespace eye = thief::TowerGeometryEye;
namespace t = thief::tower;
void logf(const char*, ...) {}
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
void hr(HRESULT code, const char* message) { check(SUCCEEDED(code), message); }
template<class T> void put(std::byte* base, size_t offset, T value) {
    std::memcpy(base + offset, &value, sizeof value);
}
ID3D12Device* emitterDevice{};
void emit(const t::View* v, uint8_t type, uint32_t add, uint32_t count, uintptr_t target) {
    check(!type && !add && v->count == count, "native emitter convention");
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    desc.Format = v->stride == 16 ? DXGI_FORMAT_R32G32B32A32_UINT : DXGI_FORMAT_R32_UINT;
    desc.Buffer.FirstElement = v->offset / v->stride;
    desc.Buffer.NumElements = count;
    emitterDevice->CreateShaderResourceView(reinterpret_cast<ID3D12Resource*>(v->resource), &desc, {target});
}
struct Fixture {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> cpu, visible;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> shader;
    ComPtr<ID3D12PipelineState> raster;
    ComPtr<ID3D12Resource> target;
    ComPtr<ID3D12DescriptorHeap> rtv;
    ComPtr<ID3D12QueryHeap> occlusion;
    uint64_t serial{};
    UINT increment{};
    Fixture() {
        hr(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12 device");
        emitterDevice = device.Get();
        D3D12_COMMAND_QUEUE_DESC q{};
        hr(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)), "queue");
        hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "allocator");
        hr(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)), "list");
        hr(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)), "fence");
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.NumDescriptors = 21;
        hr(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&cpu)), "staging descriptors");
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&visible)), "draw descriptors");
        increment = device->GetDescriptorHandleIncrementSize(heap.Type);

        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0};
        D3D12_ROOT_PARAMETER params[3]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable = {1,&range};
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[2].Constants.Num32BitValues=1;
        D3D12_ROOT_SIGNATURE_DESC rs{3,params};
        ComPtr<ID3DBlob> blob;
        hr(D3D12SerializeRootSignature(&rs,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr), "serialize root");
        hr(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)), "root");
        constexpr char source[] = R"(
            Buffer<uint4> position : register(t0);
            Buffer<uint> material : register(t1);
            Buffer<uint> normal : register(t2);
            Buffer<uint4> previous : register(t3);
            RWByteAddressBuffer result : register(u0);
            [numthreads(1,1,1)] void main() {
                result.Store4(0,uint4(position[1].z,material[1],normal[2],previous[0].w));
            })";
        ComPtr<ID3DBlob> cs;
        hr(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&cs,nullptr), "compile shader");
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = root.Get();
        pipeline.CS = {cs->GetBufferPointer(),cs->GetBufferSize()};
        hr(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&shader)), "compute pipeline");
        constexpr char triangle[] = R"(
            Buffer<uint4> positions : register(t0);
            cbuffer Eye : register(b0) { float shift; };
            float4 vs(uint index : SV_VertexID) : SV_Position {
                return float4(asfloat(positions[index].xy) + float2(shift,0), 0.5,1);
            }
            float4 ps() : SV_Target { return float4(1,1,1,1); })";
        ComPtr<ID3DBlob> vs, ps;
        hr(D3DCompile(triangle,sizeof(triangle)-1,nullptr,nullptr,nullptr,"vs","vs_5_0",0,0,&vs,nullptr),"triangle VS");
        hr(D3DCompile(triangle,sizeof(triangle)-1,nullptr,nullptr,nullptr,"ps","ps_5_0",0,0,&ps,nullptr),"triangle PS");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC graphics{};
        graphics.pRootSignature=root.Get();
        graphics.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        graphics.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        graphics.SampleMask=UINT_MAX;
        graphics.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        graphics.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        graphics.RasterizerState.DepthClipEnable=TRUE;
        graphics.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        graphics.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        graphics.NumRenderTargets=graphics.SampleDesc.Count=1;
        graphics.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
        hr(device->CreateGraphicsPipelineState(&graphics,IID_PPV_ARGS(&raster)),"triangle pipeline");
        D3D12_RESOURCE_DESC surface{};
        surface.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        surface.Width=surface.Height=64;
        surface.DepthOrArraySize=surface.MipLevels=surface.SampleDesc.Count=1;
        surface.Format=graphics.RTVFormats[0];
        surface.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES properties{};
        properties.Type=D3D12_HEAP_TYPE_DEFAULT;
        properties.CreationNodeMask=properties.VisibleNodeMask=1;
        hr(device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&surface,D3D12_RESOURCE_STATE_RENDER_TARGET,
                                           nullptr,IID_PPV_ARGS(&target)),"triangle target");
        D3D12_DESCRIPTOR_HEAP_DESC targets{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
        hr(device->CreateDescriptorHeap(&targets,IID_PPV_ARGS(&rtv)),"RTV heap");
        device->CreateRenderTargetView(target.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_QUERY_HEAP_DESC query{D3D12_QUERY_HEAP_TYPE_OCCLUSION,1};
        hr(device->CreateQueryHeap(&query,IID_PPV_ARGS(&occlusion)),"triangle query");
    }
    ComPtr<ID3D12Resource> buffer(D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES initial, bool uav=false) {
        D3D12_HEAP_PROPERTIES props{};
        props.Type = type;
        props.CreationNodeMask = props.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = 16384;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (uav) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ComPtr<ID3D12Resource> resource;
        hr(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,initial,nullptr,IID_PPV_ARGS(&resource)), "buffer");
        return resource;
    }
    void finish() {
        hr(list->Close(), "close");
        ID3D12CommandList* cmd[]{list.Get()};
        queue->ExecuteCommandLists(1,cmd);
        hr(queue->Signal(fence.Get(),++serial), "signal");
        hr(fence->SetEventOnCompletion(serial,nullptr), "GPU completion");
        hr(device->GetDeviceRemovedReason(),"GPU health");
        hr(allocator->Reset(),"reset allocator");
        hr(list->Reset(allocator.Get(),nullptr),"reset list");
    }
    void submitDrawTable() {
        device->CopyDescriptorsSimple(4,visible->GetCPUDescriptorHandleForHeapStart(),cpu->GetCPUDescriptorHandleForHeapStart(),
                                      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    void submitMaterial(safetyhook::Context call) {
        if (call.rdi) {
            device->CopyDescriptorsSimple(4,visible->GetCPUDescriptorHandleForHeapStart(),{call.rdi},
                                          D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            return;
        }
        const auto* views = reinterpret_cast<const t::View*>(call.r15);
        auto target = visible->GetCPUDescriptorHandleForHeapStart().ptr;
        for (unsigned i=0;i<4;++i) emit(&views[i],0,0,views[i].count,target+i*increment);
    }
    uint64_t coveredPixels(float eyeShift) {
        auto result=buffer(D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
        auto handle=rtv->GetCPUDescriptorHandleForHeapStart();
        const D3D12_VIEWPORT viewport{0,0,64,64,0,1};
        const D3D12_RECT rect{0,0,64,64};
        list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        list->RSSetViewports(1,&viewport);
        list->RSSetScissorRects(1,&rect);
        ID3D12DescriptorHeap* heaps[]{visible.Get()};
        list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootSignature(root.Get());
        list->SetGraphicsRootDescriptorTable(0,visible->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRoot32BitConstant(2,std::bit_cast<unsigned>(eyeShift),0);
        list->SetPipelineState(raster.Get());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->BeginQuery(occlusion.Get(),D3D12_QUERY_TYPE_OCCLUSION,0);
        list->DrawInstanced(3,1,0,0);
        list->EndQuery(occlusion.Get(),D3D12_QUERY_TYPE_OCCLUSION,0);
        list->ResolveQueryData(occlusion.Get(),D3D12_QUERY_TYPE_OCCLUSION,0,1,result.Get(),0);
        finish();
        void* data{};
        hr(result->Map(0,nullptr,&data),"triangle sample count");
        const auto count=*static_cast<const uint64_t*>(data);
        result->Unmap(0,nullptr);
        return count;
    }
    std::array<unsigned,4> sample() {
        auto output = buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON,true);
        auto readback = buffer(D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
        ID3D12DescriptorHeap* heaps[]{visible.Get()};
        list->SetDescriptorHeaps(1,heaps);
        list->SetComputeRootSignature(root.Get());
        list->SetPipelineState(shader.Get());
        list->SetComputeRootDescriptorTable(0,visible->GetGPUDescriptorHandleForHeapStart());
        list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress());
        list->Dispatch(1,1,1);
        finish();
        list->CopyBufferRegion(readback.Get(),0,output.Get(),0,16);
        finish();
        void* mapped{};
        hr(readback->Map(0,nullptr,&mapped),"readback");
        std::array<unsigned,4> values;
        std::memcpy(values.data(),mapped,sizeof values);
        readback->Unmap(0,nullptr);
        return values;
    }
};
void run() {
    Fixture gpu;
    auto source = gpu.buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON,true);
    auto upload = gpu.buffer(D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    auto fill = [&](unsigned prefix) {
        void* mapped{};
        hr(upload->Map(0,nullptr,&mapped),"upload");
        for (unsigned i=0;i<4096;++i) static_cast<unsigned*>(mapped)[i] = prefix+i;
        constexpr float triangle[3][2]={{-0.5f,-0.5f},{0.5f,-0.5f},{0,0.5f}};
        constexpr float outside[2]={3,3};
        for(unsigned i=0;i<3;++i) {
            auto* bytes=static_cast<std::byte*>(mapped);
            std::memcpy(bytes+256+16*i, prefix==1000 ? triangle[i] : outside,sizeof(outside));
            std::memcpy(bytes+6400+16*i,outside,sizeof(outside));
        }
        upload->Unmap(0,nullptr);
        gpu.list->CopyBufferRegion(source.Get(),0,upload.Get(),0,16384);
        gpu.finish();
    };
    std::array<std::byte,0x200> mesh{};
    std::array<std::byte,0x400> sub{};
    std::array<std::byte,32> skin{}, wrapper{};
    auto pool = source.Get();
    auto wrapperAddress = wrapper.data();
    put(wrapper.data(),8,&pool);
    constexpr uint64_t frame=67262;
    const auto cpu = gpu.cpu->GetCPUDescriptorHandleForHeapStart().ptr;
    put(mesh.data(),0x178,"col-tower-sect-1-wall-main"); put(mesh.data(),0x188,sub.data());
    put(mesh.data(),0x1c0,1u); put(mesh.data(),0x118,uintptr_t(1));
    put(sub.data(),0,3u); put(sub.data(),8,uint64_t(1)); put(sub.data(),0x20,0x280ffu);
    put(sub.data(),0x3e0,uintptr_t(0x4500)); put(sub.data(),0x3e8,mesh.data());
    put(sub.data(),0x18,uintptr_t(0x3000)); put(sub.data(),0xa0,frame);
    put(sub.data(),0x78,skin.data()); put(sub.data(),0x90,uintptr_t(0x4000)); put(sub.data(),0x3c8,cpu);
    uint8_t async=0;
    eye::installed=true;
    eye::asyncMode=reinterpret_cast<uintptr_t>(&async);
    eye::poolSlot=reinterpret_cast<uintptr_t>(&wrapperAddress);
    eye::emitView=emit;
    auto buildViews = [&](unsigned shift) {
        t::Views v{};
        for (unsigned i : {0u,1u,2u,3u}) {
            const auto offset = i==1 ? 128u : 256u+1536*i+shift;
            const auto ptr = i==1 ? upload.Get() : source.Get();
            const auto stride = i==0 || i==3 ? 16u : 4u;
            v[i]={reinterpret_cast<uintptr_t>(ptr),0x2805000000000000ull+offset,offset,stride,4,2};
            emit(&v[i],0,0,4,cpu+i*gpu.increment);
        }
        put(sub.data(),0x128,v);
        put(skin.data(),4,v[0].tag);
        return v;
    };
    fill(1000);
    buildViews(0);
    gpu.submitDrawTable();
    const auto leftPixels=gpu.coveredPixels(-0.0625f);
    check(leftPixels==512,"left wall triangle must cover 512 samples");
    eye::begin(frame);
    safetyhook::Context collect{};
    collect.r9=frame; collect.rcx=reinterpret_cast<uintptr_t>(mesh.data()); collect.rip=0x1234;
    eye::collect(collect);
    check(collect.rip==0x1234 && eye::finishFirst(),"first eye captured and native job retained");
    check(eye::sectionPartCount==1,"the main tower wall enters geometry replay");
    eye::replay(gpu.queue.Get());
    eye::collect(collect);
    check(collect.rip==0x1234 && eye::phase==eye::Phase::second,"right eye keeps its own deformer job");
    fill(8000); // Same pool object, every old vertex now contains different bytes.
    auto native = buildViews(6144);
    gpu.submitDrawTable();
    check(gpu.coveredPixels(0.0625f)==0,"right control must reproduce missing geometry");
    const std::array<unsigned,4> expected{1000+256/4+6,8000+128/4+1,1000+(256+3072)/4+2,1000+(256+4608)/4+3};
    safetyhook::Context bind{};
    bind.r15=reinterpret_cast<uintptr_t>(sub.data()+0x128); bind.rbx=cpu;
    safetyhook::Context material{};
    material.r15=bind.r15; material.rdi=cpu;
    for (const auto sourceTable : {uintptr_t(0), uintptr_t(cpu)}) {
        auto cached=material;
        cached.rdi=sourceTable;
        eye::materialViews(cached);
        check(cached.r15!=material.r15 && !cached.rdi,"cached table reads a private draw view");
        gpu.submitMaterial(cached);
        check(gpu.sample()==expected,"material reads snapshot with no second table build");
        check(gpu.coveredPixels(0.0625f)==leftPixels,"cached wall triangle visible in right eye");
        check(t::field<t::Views>(material.r15,0)==native,"cached draw leaves game table alone");
    }
    put(sub.data(),8,uint64_t(2)); // Streamed replacement in the same slot.
    auto changed=material;
    eye::materialViews(changed);
    check(changed.r15==material.r15 && changed.rdi==cpu,"other index buffer stays native");
    put(sub.data(),8,uint64_t(1));
    auto incompatible=native;
    incompatible[2].count++;
    put(sub.data(),0x128,incompatible);
    eye::bind(bind);
    check(eye::bindings==0,"mismatched topology must stay native");
    put(sub.data(),0x128,native);
    eye::bind(bind);
    check(eye::bindings==1 && t::field<t::View>(bind.r15,0).resource!=native[0].resource,"right bound owned GPU geometry");
    auto prepared=material;
    eye::materialViews(prepared);
    check(prepared.r15==material.r15 && prepared.rdi==cpu && eye::preparedMaterialCalls==1,
          "prepared material uses the updated native staging table");
    gpu.submitMaterial(prepared);
    eye::endRecording();
    check(t::field<t::Views>(bind.r15,0)==native,"restore native right descriptors and records");
    check(gpu.coveredPixels(0.0625f)==leftPixels,"prepared right material still renders after native table restoration");
    check(gpu.sample()==expected,"GPU right draw must read original left vertices and live static stream");
    eye::retire(true);
    gpu.submitDrawTable();
    check(gpu.sample()==std::array<unsigned,4>{8000+6400/4+6,8000+128/4+1,8000+9472/4+2,8000+11008/4+3},
          "next draw must see restored native right GPU geometry");
    // The live tower sections retained their declarations but lost the
    // allocations for position, normals and previous position on the right.
    for (unsigned missingMask : {0b1101u, 0b1000u}) {
        fill(1000);
        buildViews(0);
        eye::begin(frame);
        eye::collect(collect);
        check(eye::finishFirst(),"capture geometry before the empty right allocation");
        eye::replay(gpu.queue.Get());
        fill(8000);
        auto empty = buildViews(6144);
        for (unsigned i=0;i<4;++i) {
            if (!(missingMask & (1u<<i))) continue;
            empty[i].resource=0;
            empty[i].tag=0;
            empty[i].offset=0;
            emit(&empty[i],0,0,empty[i].count,cpu+i*gpu.increment);
        }
        put(skin.data(),4,empty[0].tag);
        put(sub.data(),0x128,empty);
        gpu.submitDrawTable();
        check(gpu.coveredPixels(0.0625f)==0,"missing native geometry control");

        auto invalid=empty;
        invalid[3].tag=native[3].tag;
        put(sub.data(),0x128,invalid);
        changed=material;
        eye::materialViews(changed);
        check(changed.r15==material.r15,"reject unresolved nonzero allocation");
        invalid=empty;
        ++invalid[1].offset;
        put(sub.data(),0x128,invalid);
        eye::bind(bind);
        check(eye::bindings==0,"reject changed static stream alongside a missing dynamic stream");
        invalid=empty;
        ++invalid[3].count;
        put(sub.data(),0x128,invalid);
        eye::bind(bind);
        check(eye::bindings==0,"reject missing stream with changed vertex count");

        put(sub.data(),0x128,empty);
        auto cached=material;
        eye::materialViews(cached);
        check(cached.r15!=material.r15 && !cached.rdi,"recover missing streams in a cached material");
        gpu.submitMaterial(cached);
        check(gpu.coveredPixels(0.0625f)==leftPixels && gpu.sample()==expected,"cached missing streams render correctly");
        eye::bind(bind);
        prepared=material;
        eye::materialViews(prepared);
        check(eye::bindings==1 && eye::preparedMaterialCalls==1 && eye::missingStreamMaterialCalls==2,
              "count cached and rebuilt draws that actually used missing stream recovery");
        gpu.submitMaterial(prepared);
        eye::endRecording();
        check(t::field<t::Views>(bind.r15,0)==empty,"restore typed empty native views");
        check(gpu.coveredPixels(0.0625f)==leftPixels && gpu.sample()==expected,"rebuilt missing streams render correctly");
        gpu.submitDrawTable();
        check(gpu.coveredPixels(0.0625f)==0 && gpu.sample()[3]==0,"native descriptors also restored after the eye");
        eye::retire(true);
    }
    eye::begin(frame+1);
    eye::collect(collect);
    check(!eye::finishFirst(),"other frames cannot select old parts");
    async=1; eye::begin(frame); eye::collect(collect);
    check(!eye::finishFirst(),"async compute stays native");
    for (auto name : {"col-tower-sect-1-base","col-tower-sect-1-floor","col-tower-sect-1-wall-l-a",
                      "col-tower-sect-1-wall-l-b","col-tower-sect-1-wall-r-a","col-tower-sect-1-wall-r-b",
                      "col-tower-sect-2","col-tower-sect-3","col-tower-sect-4","col-tower-sect-5",
                      "col-tower-wall-collapse-a","col-tower-collapse-debris-a"})
        check(t::collapseModel(name),"recorded tower geometry selected");
    for (auto name : {"col-tower-undamaged","player","col-tower-sect-1-wall-light","col-tower-sect-2-probe",
                      "col-tower-sect-50","col-tower-grapple-hang","col-tower-end-probe-level"})
        check(!t::collapseModel(name),"other meshes stay native");
}
}
int main() {
    try {
        run();
        std::puts("Tower GPU test passed: left 512 samples, untreated right 0, corrected right 512 for cached and rebuilt draws. Empty and partially missing streams recovered; invalid layouts rejected and native descriptors restored.");
    } catch (const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 1; }
}
