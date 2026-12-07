#include <cstring>

#include "reframework/API.hpp"

#include "d3d12/D3D12Util.hpp"

#include "d3d12/GpuTextures.hpp"

namespace {
UINT64 align_up(UINT64 value, UINT64 alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

DXGI_FORMAT dxgi_format(CpuTexture::Format format) {
    return format == CpuTexture::Format::RGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R8_UNORM;
}

UINT64 upload_pitch(const CpuTexture& texture, const CpuTexture::Rect& rect) {
    return align_up((UINT64)rect.width * texture.bytes_per_pixel(), D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
}
} // namespace

GpuTextures::GpuTextures(ID3D12Device* device, SrvHeap& srvs, RetireQueue& retire)
    : m_device{device}
    , m_srvs{srvs}
    , m_retire{retire} {
}

D3D12_GPU_DESCRIPTOR_HANDLE GpuTextures::get(const std::shared_ptr<CpuTexture>& texture) {
    auto [found, inserted] = m_textures.try_emplace(texture->id());
    auto& entry = found->second;
    if (inserted) {
        create(*texture, entry);
    }
    if (entry.srv < 0) {
        return {};
    }

    if ((!entry.uploaded || texture->dirty().width > 0) && !entry.queued) {
        entry.queued = true;
        m_queued.push_back(texture);
    }
    return m_srvs.gpu(entry.srv);
}

void GpuTextures::create(CpuTexture& texture, Texture& entry) {
    if (!texture.load_pixels()) {
        reframework::API::get()->log_error("[reframework-d2d] A texture's pixels couldn't be loaded again, it won't be drawn");
        return;
    }

    const auto srv = m_srvs.allocate();
    if (srv < 0) {
        reframework::API::get()->log_error("[reframework-d2d] Out of texture descriptors: too many images, some won't be drawn");
        return;
    }

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = texture.width();
    desc.Height = texture.height();
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = dxgi_format(texture.format());
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    if (FAILED(m_device->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&entry.resource)))) {
        m_srvs.free(srv);
        reframework::API::get()->log_error("[reframework-d2d] Failed to create a %dx%d texture", texture.width(), texture.height());
        return;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srv_desc{};
    srv_desc.Format = desc.Format;
    srv_desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MipLevels = 1;
    // R8 coverage reads as premultiplied white: (R, R, R, R).
    srv_desc.Shader4ComponentMapping = texture.format() == CpuTexture::Format::RGBA8
                                           ? D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING
                                           : D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0);
    m_device->CreateShaderResourceView(entry.resource.Get(), &srv_desc, m_srvs.cpu(srv));
    entry.srv = srv;
}

void GpuTextures::start_update() {
    for (auto id : CpuTexture::take_released()) {
        auto found = m_textures.find(id);
        if (found == m_textures.end()) {
            continue; // never drawn by this renderer
        }
        m_retire.retire([&srvs = m_srvs, resource = std::move(found->second.resource), srv = found->second.srv] {
            if (srv >= 0) {
                srvs.free(srv);
            }
        });
        m_textures.erase(found);
    }
}

CpuTexture::Rect GpuTextures::upload_rect(const CpuTexture& texture) const {
    if (!m_textures.at(texture.id()).uploaded) {
        return {0, 0, texture.width(), texture.height()};
    }
    return texture.dirty();
}

UINT64 GpuTextures::upload_size() const {
    UINT64 size = 0;
    for (const auto& texture : m_queued) {
        const auto rect = upload_rect(*texture);
        size += D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT + upload_pitch(*texture, rect) * rect.height;
    }
    return size;
}

void GpuTextures::record_uploads(ID3D12GraphicsCommandList* cmd_list, ID3D12Resource* buffer, uint8_t* data, UINT64 offset) {
    if (m_queued.empty()) {
        return;
    }

    std::vector<D3D12_RESOURCE_BARRIER> barriers{};
    for (const auto& texture : m_queued) {
        auto& entry = m_textures.at(texture->id());
        if (entry.uploaded) {
            barriers.push_back(
                transition(entry.resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST));
        }
    }
    if (!barriers.empty()) {
        cmd_list->ResourceBarrier((UINT)barriers.size(), barriers.data());
    }
    barriers.clear();

    for (const auto& texture : m_queued) {
        auto& entry = m_textures.at(texture->id());
        const auto rect = upload_rect(*texture);

        if (rect.width > 0 && rect.height > 0) {
            const auto row_bytes = (size_t)rect.width * texture->bytes_per_pixel();
            const auto pitch = upload_pitch(*texture, rect);
            offset = align_up(offset, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);

            for (int row = 0; row < rect.height; row++) {
                std::memcpy(data + offset + row * pitch, texture->pixels_at(rect.x, rect.y + row), row_bytes);
            }

            D3D12_TEXTURE_COPY_LOCATION src{};
            src.pResource = buffer;
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint.Offset = offset;
            src.PlacedFootprint.Footprint.Format = dxgi_format(texture->format());
            src.PlacedFootprint.Footprint.Width = rect.width;
            src.PlacedFootprint.Footprint.Height = rect.height;
            src.PlacedFootprint.Footprint.Depth = 1;
            src.PlacedFootprint.Footprint.RowPitch = (UINT)pitch;

            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = entry.resource.Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = 0;

            cmd_list->CopyTextureRegion(&dst, rect.x, rect.y, 0, &src, nullptr);
            offset += pitch * rect.height;
        }

        barriers.push_back(transition(entry.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
        texture->clear_dirty();
        if (!entry.uploaded) {
            entry.uploaded = true;
            texture->drop_pixels();
        }
        entry.queued = false;
    }
    cmd_list->ResourceBarrier((UINT)barriers.size(), barriers.data());

    m_queued.clear();
}
