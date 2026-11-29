#pragma once
#include "tower_geometry_replay.hpp"
#include <d3d12.h>
#include <windows.h>
#include <wrl/client.h>
#include <memory>

namespace thief::tower {
// Submitted between two fully flushed native eyes. Buffer promotion/decay
// applies across this separate ExecuteCommandLists call on the direct queue.
class Snapshot {
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D12Device> device;
    Ptr<ID3D12CommandAllocator> allocator;
    Ptr<ID3D12GraphicsCommandList> list;
    Ptr<ID3D12Fence> fence;
    struct CloseEvent { void operator()(void* e) const { CloseHandle(e); } };
    std::unique_ptr<void, CloseEvent> event;
    Ptr<ID3D12Resource> storage, sourceLease;
    uint64_t serial{}, reserved{};
    bool untrackedSubmission{};
public:
    ID3D12Resource* buffer() const { return storage.Get(); }
    UINT descriptorSize() const { return device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); }

    bool copy(ID3D12CommandQueue* queue, ID3D12Resource* source,
              const std::vector<Region>& spans, uint64_t size) {
        if (untrackedSubmission || !queue || !source || !size || spans.empty() ||
            queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        if (sourceLease) {
            const auto completed = fence->GetCompletedValue();
            if (completed == UINT64_MAX || completed < serial) return false;
            sourceLease.Reset();
        }
        Ptr<ID3D12Device> current, owner;
        if (FAILED(queue->GetDevice(IID_PPV_ARGS(&current))) ||
            FAILED(source->GetDevice(IID_PPV_ARGS(&owner))) || current.Get() != owner.Get()) return false;
        const auto src = source->GetDesc();
        if (src.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER || size > UINT32_MAX) return false;
        for (const auto& s : spans)
            if (s.end <= s.begin || s.end > src.Width || s.destination > size ||
                s.end - s.begin > size - s.destination) return false;
        if (!device || current.Get() != device.Get()) {
            Snapshot fresh;
            fresh.device = current;
            fresh.event.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (!fresh.event || FAILED(current->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&fresh.allocator))) ||
                FAILED(current->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, fresh.allocator.Get(), nullptr,
                                                  IID_PPV_ARGS(&fresh.list))) ||
                FAILED(fresh.list->Close()) || FAILED(current->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fresh.fence))))
                return false;
            *this = std::move(fresh);
        }
        if (size > reserved) {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = (size + 0xfffff) & ~uint64_t(0xfffff);
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Ptr<ID3D12Resource> larger;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                       D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&larger)))) return false;
            storage = std::move(larger);
            reserved = desc.Width;
        }
        if (FAILED(allocator->Reset()) || FAILED(list->Reset(allocator.Get(), nullptr))) return false;
        for (const auto& s : spans)
            list->CopyBufferRegion(storage.Get(), s.destination, source, s.begin, s.end - s.begin);
        if (FAILED(list->Close())) return false;
        sourceLease = source;
        ID3D12CommandList* commands[]{list.Get()};
        queue->ExecuteCommandLists(1, commands);
        const uint64_t value = ++serial;
        // A failed signal/wait must never release a still-referenced buffer or
        // reset its command allocator. A failed right-eye fence is handled by the caller.
        if (FAILED(queue->Signal(fence.Get(), value))) { untrackedSubmission = true; return false; }
        auto completed = fence->GetCompletedValue();
        if (completed < value) {
            ResetEvent(event.get());
            auto hr = fence->SetEventOnCompletion(value, event.get());
            if (SUCCEEDED(hr)) WaitForSingleObject(event.get(), 250);
            completed = fence->GetCompletedValue();
        }
        if (completed == UINT64_MAX || completed < value) return false;
        sourceLease.Reset();
        return true;
    }
};
}
