#include <stdexcept>

#include "d3d12/D3D12CommandContext.hpp"

D3D12CommandContext::D3D12CommandContext(ID3D12Device* device, const wchar_t* name) {
    std::scoped_lock _{m_mtx};

    m_cmd_allocator.Reset();
    m_cmd_list.Reset();
    m_fence.Reset();

    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_cmd_allocator)))) {
        throw std::runtime_error{"Failed to create command allocator"};
    }

    m_cmd_allocator->SetName(name);

    if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_cmd_allocator.Get(), nullptr, IID_PPV_ARGS(&m_cmd_list)))) {
        throw std::runtime_error{"Failed to create command list"};
    }

    m_cmd_list->SetName(name);

    if (FAILED(device->CreateFence(m_fence_value, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) {
        throw std::runtime_error{"Failed to create fence"};
    }

    m_fence->SetName(name);

    m_fence_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);

    if (m_fence_event == nullptr) {
        throw std::runtime_error{"Failed to create fence event"};
    }

    m_device = device;
    m_is_setup = true;
}

void D3D12CommandContext::reset() {
    std::scoped_lock _{m_mtx};
    wait();

    m_cmd_allocator.Reset();
    m_cmd_list.Reset();
    m_fence.Reset();
    m_fence_value = 0;

    CloseHandle(m_fence_event);

    m_fence_event = nullptr;
    m_waiting_for_fence = false;
}

// Until the GPU has run the last list, or the device is lost and never will: freeing anything earlier could crash it.
// In slices, in case SetEventOnCompletion failed and the event never comes.
void D3D12CommandContext::wait() {
    std::scoped_lock _{m_mtx};

    if (!m_waiting_for_fence) {
        return;
    }

    while (m_fence->GetCompletedValue() < m_fence_value && m_device->GetDeviceRemovedReason() == S_OK) {
        WaitForSingleObject(m_fence_event, 100);
    }
}

D3D12CommandContext::ComPtr<ID3D12GraphicsCommandList>& D3D12CommandContext::begin() {
    m_mtx.lock();
    try {
        // Otherwise the list is still open from its creation or abandon().
        if (m_waiting_for_fence) {
            wait();

            if (FAILED(m_cmd_allocator->Reset())) {
                throw std::runtime_error{"Failed to reset command allocator"};
            }

            if (FAILED(m_cmd_list->Reset(m_cmd_allocator.Get(), nullptr))) {
                throw std::runtime_error{"Failed to reset command list"};
            }

            m_waiting_for_fence = false;
        }
    } catch (...) {
        m_mtx.unlock();
        throw;
    }
    return m_cmd_list;
}

// begin() waited for the GPU, so the allocator is free to reset.
void D3D12CommandContext::abandon() {
    m_cmd_list->Close();
    m_cmd_allocator->Reset();
    m_cmd_list->Reset(m_cmd_allocator.Get(), nullptr);
    m_mtx.unlock();
}

void D3D12CommandContext::end(ID3D12CommandQueue* command_queue) {
    if (FAILED(m_cmd_list->Close())) {
        throw std::runtime_error("Failed to close command list");
    }

    ID3D12CommandList* const cmd_lists[] = {m_cmd_list.Get()};

    command_queue->ExecuteCommandLists(1, cmd_lists);
    command_queue->Signal(m_fence.Get(), ++m_fence_value);
    m_fence->SetEventOnCompletion(m_fence_value, m_fence_event);

    m_waiting_for_fence = true;

    m_mtx.unlock();
}
