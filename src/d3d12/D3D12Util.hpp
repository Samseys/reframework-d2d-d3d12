#pragma once

#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <d3d12.h>
#include <wrl.h>

inline Microsoft::WRL::ComPtr<ID3D12Resource> create_upload_buffer(ID3D12Device* device, UINT64 size, const char* what) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    Microsoft::WRL::ComPtr<ID3D12Resource> buffer{};
    if (FAILED(device->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer)))) {
        throw std::runtime_error{std::string{"Failed to create "} + what};
    }
    return buffer;
}

inline D3D12_RESOURCE_BARRIER transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

class SrvHeap {
public:
    SrvHeap(ID3D12Device* device, int count)
        : m_increment{device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)} {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.NumDescriptors = count;
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

        if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_heap)))) {
            throw std::runtime_error{"Failed to create SRV descriptor heap"};
        }

        for (int i = count - 1; i >= 0; i--) {
            m_free.push_back(i);
        }
    }

    // -1 when the heap is full.
    int allocate() {
        if (m_free.empty()) {
            return -1;
        }
        auto index = m_free.back();
        m_free.pop_back();
        return index;
    }

    void free(int index) { m_free.push_back(index); }

    ID3D12DescriptorHeap* heap() const { return m_heap.Get(); }

    D3D12_CPU_DESCRIPTOR_HANDLE cpu(int index) const {
        return {m_heap->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)index * m_increment};
    }

    D3D12_GPU_DESCRIPTOR_HANDLE gpu(int index) const {
        return {m_heap->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)index * m_increment};
    }

private:
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_heap{};
    UINT m_increment{};
    std::vector<int> m_free{};
};

// Frees GPU objects once every frame that could use them has finished. Destroy it only with the GPU idle.
class RetireQueue {
public:
    explicit RetireQueue(ID3D12Device* device) {
        if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) {
            throw std::runtime_error{"Failed to create the retire fence"};
        }
    }

    void retire(std::function<void()> release) { m_pending.emplace_back(m_frames_submitted, std::move(release)); }

    void frame_submitted(ID3D12CommandQueue* queue) {
        queue->Signal(m_fence.Get(), ++m_frames_submitted);

        const auto done = m_fence->GetCompletedValue();
        std::erase_if(m_pending, [done](auto& pending) {
            if (pending.first > done) {
                return false;
            }
            pending.second();
            return true;
        });
    }

private:
    Microsoft::WRL::ComPtr<ID3D12Fence> m_fence{};
    UINT64 m_frames_submitted{};
    std::vector<std::pair<UINT64, std::function<void()>>> m_pending{};
};
