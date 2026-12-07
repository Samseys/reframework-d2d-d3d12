#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <d3d12.h>
#include <wrl.h>

#include "d3d12/D3D12Util.hpp"
#include "draw/CpuTexture.hpp"

// Uploads go in the overlay's own command list, so nothing waits on the game's queue.
class GpuTextures {
public:
    GpuTextures(ID3D12Device* device, SrvHeap& srvs, RetireQueue& retire);

    // Textures released since the last update were only drawn by frames already submitted.
    void start_update();

    // 0 when the texture can't be made.
    D3D12_GPU_DESCRIPTOR_HANDLE get(const std::shared_ptr<CpuTexture>& texture);

    UINT64 upload_size() const;

    void record_uploads(ID3D12GraphicsCommandList* cmd_list, ID3D12Resource* buffer, uint8_t* data, UINT64 offset);

private:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct Texture {
        ComPtr<ID3D12Resource> resource{};
        int srv{-1};     // -1: couldn't be made
        bool uploaded{}; // false until its first upload, still in COPY_DEST
        bool queued{};   // in m_queued
    };

    void create(CpuTexture& texture, Texture& entry);
    CpuTexture::Rect upload_rect(const CpuTexture& texture) const;

    ComPtr<ID3D12Device> m_device{};
    SrvHeap& m_srvs;
    RetireQueue& m_retire;

    std::unordered_map<uint64_t, Texture> m_textures{};
    std::vector<std::shared_ptr<CpuTexture>> m_queued{}; // uploads for this update
};
