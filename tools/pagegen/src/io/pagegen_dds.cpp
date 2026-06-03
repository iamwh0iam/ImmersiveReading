#include "pagegen_dds.h"

#include <cstdint>
#include <cstring>
#include <fstream>

#include <DirectXTex.h>

namespace ir::pagegen {

#pragma pack(push, 1)
struct DDS_PIXELFORMAT {
    std::uint32_t dwSize;
    std::uint32_t dwFlags;
    std::uint32_t dwFourCC;
    std::uint32_t dwRGBBitCount;
    std::uint32_t dwRBitMask;
    std::uint32_t dwGBitMask;
    std::uint32_t dwBBitMask;
    std::uint32_t dwABitMask;
};

struct DDS_HEADER {
    std::uint32_t dwSize;
    std::uint32_t dwFlags;
    std::uint32_t dwHeight;
    std::uint32_t dwWidth;
    std::uint32_t dwPitchOrLinearSize;
    std::uint32_t dwDepth;
    std::uint32_t dwMipMapCount;
    std::uint32_t dwReserved1[11];
    DDS_PIXELFORMAT ddspf;
    std::uint32_t dwCaps;
    std::uint32_t dwCaps2;
    std::uint32_t dwCaps3;
    std::uint32_t dwCaps4;
    std::uint32_t dwReserved2;
};
#pragma pack(pop)

static constexpr std::uint32_t DDSD_CAPS = 0x1;
static constexpr std::uint32_t DDSD_HEIGHT = 0x2;
static constexpr std::uint32_t DDSD_WIDTH = 0x4;
static constexpr std::uint32_t DDSD_PITCH = 0x8;
static constexpr std::uint32_t DDSD_PIXELFORMAT = 0x1000;

static constexpr std::uint32_t DDPF_ALPHAPIXELS = 0x1;
static constexpr std::uint32_t DDPF_RGB = 0x40;

static constexpr std::uint32_t DDSCAPS_TEXTURE = 0x1000;

static DXGI_FORMAT ToDxgiFormat(DdsCompression compression)
{
    switch (compression) {
    case DdsCompression::BC1:
        return DXGI_FORMAT_BC1_UNORM;
    case DdsCompression::BC3:
        return DXGI_FORMAT_BC3_UNORM;
    case DdsCompression::BC7:
        return DXGI_FORMAT_BC7_UNORM;
    case DdsCompression::RGBA8:
    default:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
}

bool WriteDDS_Encoded(const std::wstring& path,
    const ImageRGBA& image,
    DdsCompression compression,
    bool enableAlpha,
    bool generateMips)
{
    if (image.width == 0 || image.height == 0) {
        return false;
    }
    if (image.pixels.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4u) {
        return false;
    }

    DirectX::ScratchImage base;
    HRESULT hr = base.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM,
        static_cast<size_t>(image.width), static_cast<size_t>(image.height), 1, 1);
    if (FAILED(hr)) {
        return false;
    }

    const DirectX::Image* img0 = base.GetImage(0, 0, 0);
    if (!img0 || img0->format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(image.width) * 4u;
    for (std::uint32_t y = 0; y < image.height; ++y) {
        const std::uint8_t* src = image.pixels.data() + static_cast<size_t>(y) * rowBytes;
        std::uint8_t* dst = img0->pixels + static_cast<size_t>(y) * img0->rowPitch;
        if (enableAlpha) {
            std::memcpy(dst, src, rowBytes);
        } else {
            for (size_t x = 0; x < rowBytes; x += 4u) {
                dst[x + 0] = src[x + 0];
                dst[x + 1] = src[x + 1];
                dst[x + 2] = src[x + 2];
                dst[x + 3] = 255u;
            }
        }
    }

    DirectX::ScratchImage mipChain;
    const DirectX::ScratchImage* input = &base;
    if (generateMips) {
        hr = DirectX::GenerateMipMaps(base.GetImages(), base.GetImageCount(), base.GetMetadata(),
            DirectX::TEX_FILTER_DEFAULT, 0, mipChain);
        if (FAILED(hr)) {
            return false;
        }
        input = &mipChain;
    }

    const DirectX::TEX_COMPRESS_FLAGS compressFlags =
        static_cast<DirectX::TEX_COMPRESS_FLAGS>(DirectX::TEX_COMPRESS_PARALLEL | DirectX::TEX_COMPRESS_BC7_QUICK);
    if (compression == DdsCompression::RGBA8) {
        hr = DirectX::SaveToDDSFile(input->GetImages(), input->GetImageCount(), input->GetMetadata(),
            DirectX::DDS_FLAGS_NONE, path.c_str());
        return SUCCEEDED(hr);
    }

    const DXGI_FORMAT fmt = ToDxgiFormat(compression);
    DirectX::ScratchImage compressed;
    hr = DirectX::Compress(input->GetImages(), input->GetImageCount(), input->GetMetadata(),
        fmt, compressFlags, 1.0f, compressed);
    if (FAILED(hr)) {
        return false;
    }

    hr = DirectX::SaveToDDSFile(compressed.GetImages(), compressed.GetImageCount(), compressed.GetMetadata(),
        DirectX::DDS_FLAGS_NONE, path.c_str());
    return SUCCEEDED(hr);
}

bool WriteDDS_BC7(const std::wstring& path, const ImageRGBA& image, bool generateMips)
{
    return WriteDDS_Encoded(path, image, DdsCompression::BC7, true, generateMips);
}

bool WriteDDS_RGBA8(const std::wstring& path, const ImageRGBA& image)
{
    if (image.width == 0 || image.height == 0) {
        return false;
    }
    if (image.pixels.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4u) {
        return false;
    }

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }

    const char magic[4] = {'D', 'D', 'S', ' '};
    out.write(magic, 4);

    DDS_HEADER hdr{};
    hdr.dwSize = 124;
    hdr.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PIXELFORMAT | DDSD_PITCH;
    hdr.dwHeight = image.height;
    hdr.dwWidth = image.width;
    hdr.dwPitchOrLinearSize = image.width * 4u;

    hdr.ddspf.dwSize = 32;
    hdr.ddspf.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    hdr.ddspf.dwFourCC = 0;
    hdr.ddspf.dwRGBBitCount = 32;

    hdr.ddspf.dwRBitMask = 0x000000FFu;
    hdr.ddspf.dwGBitMask = 0x0000FF00u;
    hdr.ddspf.dwBBitMask = 0x00FF0000u;
    hdr.ddspf.dwABitMask = 0xFF000000u;

    hdr.dwCaps = DDSCAPS_TEXTURE;

    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(image.pixels.data()), static_cast<std::streamsize>(image.pixels.size()));

    return static_cast<bool>(out);
}

}
