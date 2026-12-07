#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl.h>

#include "d3d12/D3D12CommandContext.hpp"

#include "d3d12/D3D12Util.hpp"
#include "d3d12/GpuTextures.hpp"
#include "draw/D2DPainter.hpp"
#include "draw/Mesh.hpp"

// An update builds a mesh; every frame until the next one draws it into the back buffer.
class D3D12Renderer {
public:
    static constexpr int SRV_COUNT = 4096;

    D3D12Renderer(IDXGISwapChain* swapchain_, ID3D12Device* device_, ID3D12CommandQueue* cmd_queue_);
    virtual ~D3D12Renderer();

    void render(std::function<void(D2DPainter&)> draw_fn, bool update_d2d);

    auto& get_d2d() { return m_d2d; }

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    // The last update's upload buffer: the mesh, then the texture pixels.
    struct MeshBuffer {
        ComPtr<ID3D12Resource> resource{};
        D3D12_VERTEX_BUFFER_VIEW vertices{};
        D3D12_INDEX_BUFFER_VIEW indices{};
        std::vector<Mesh::Batch> batches{};
    };

    void create_pipeline(DXGI_FORMAT rtv_format);
    void release_mesh_buffer();
    void upload(ID3D12GraphicsCommandList* cmd_list);
    ComPtr<ID3D12Resource> take_upload_buffer(UINT64 size);
    void draw_mesh(ID3D12GraphicsCommandList* cmd_list, UINT backbuffer);

    ComPtr<IDXGISwapChain3> m_swapchain{};
    ComPtr<ID3D12Device> m_device{};
    ComPtr<ID3D12CommandQueue> m_cmd_queue{};

    ComPtr<ID3D12DescriptorHeap> m_rtv_heap{};
    // As many as DXGI allows: frame generation can use more than the usual 2 or 3.
    ComPtr<ID3D12Resource> m_backbuffers[DXGI_MAX_SWAP_CHAIN_BUFFERS]{};

    ComPtr<ID3D12RootSignature> m_root_signature{};
    ComPtr<ID3D12PipelineState> m_pipeline_state{};

    std::vector<std::unique_ptr<D3D12CommandContext>> m_cmd_contexts{};

    // In this order: the retire queue frees descriptors, and textures retire through it.
    std::unique_ptr<SrvHeap> m_srvs{};
    std::unique_ptr<RetireQueue> m_retire{};
    std::unique_ptr<GpuTextures> m_textures{};

    Mesh m_mesh{};
    MeshBuffer m_mesh_buffer{};
    std::vector<ComPtr<ID3D12Resource>> m_spare_buffers{}; // retired upload buffers, for reuse

    int m_width{};
    int m_height{};

    std::unique_ptr<D2DPainter> m_d2d{};

    D3D12_CPU_DESCRIPTOR_HANDLE get_cpu_rtv(UINT backbuffer) {
        return {m_rtv_heap->GetCPUDescriptorHandleForHeapStart().ptr +
                backbuffer * m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV)};
    }
};
