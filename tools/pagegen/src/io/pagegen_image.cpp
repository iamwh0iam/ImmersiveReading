#include "pagegen_image.h"

#include "pagegen_log.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <DirectXTex.h>

namespace ir::pagegen {

static bool EndsWithIEquals(std::wstring_view s, std::wstring_view suffix)
{
    if (suffix.size() > s.size()) {
        return false;
    }

    auto tail = s.substr(s.size() - suffix.size());
    for (size_t i = 0; i < suffix.size(); ++i) {
        wchar_t a = tail[i];
        wchar_t b = suffix[i];
        if (a >= L'A' && a <= L'Z') {
            a = static_cast<wchar_t>(a - L'A' + L'a');
        }
        if (b >= L'A' && b <= L'Z') {
            b = static_cast<wchar_t>(b - L'A' + L'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static std::uint32_t ReadU32LE(const std::uint8_t* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 0) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

static std::uint16_t ReadU16LE(const std::uint8_t* p)
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 0) |
                                      (static_cast<std::uint16_t>(p[1]) << 8));
}

static void DecodeBC1Block(const std::uint8_t* block8, std::uint8_t* outRGBA, std::uint32_t outStride)
{
    const std::uint16_t c0 = ReadU16LE(block8 + 0);
    const std::uint16_t c1 = ReadU16LE(block8 + 2);
    const std::uint32_t idx = ReadU32LE(block8 + 4);

    auto decode565 = [](std::uint16_t c) -> std::array<std::uint8_t, 3> {
        const std::uint8_t r5 = static_cast<std::uint8_t>((c >> 11) & 0x1F);
        const std::uint8_t g6 = static_cast<std::uint8_t>((c >> 5) & 0x3F);
        const std::uint8_t b5 = static_cast<std::uint8_t>((c >> 0) & 0x1F);

        const std::uint8_t r = static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2));
        const std::uint8_t g = static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4));
        const std::uint8_t b = static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2));
        return {r, g, b};
    };

    const auto rgb0 = decode565(c0);
    const auto rgb1 = decode565(c1);

    std::array<std::array<std::uint8_t, 4>, 4> palette{};
    palette[0] = {rgb0[0], rgb0[1], rgb0[2], 255};
    palette[1] = {rgb1[0], rgb1[1], rgb1[2], 255};

    if (c0 > c1) {
        palette[2] = {
            static_cast<std::uint8_t>((2 * rgb0[0] + rgb1[0]) / 3),
            static_cast<std::uint8_t>((2 * rgb0[1] + rgb1[1]) / 3),
            static_cast<std::uint8_t>((2 * rgb0[2] + rgb1[2]) / 3),
            255};
        palette[3] = {
            static_cast<std::uint8_t>((rgb0[0] + 2 * rgb1[0]) / 3),
            static_cast<std::uint8_t>((rgb0[1] + 2 * rgb1[1]) / 3),
            static_cast<std::uint8_t>((rgb0[2] + 2 * rgb1[2]) / 3),
            255};
    } else {
        palette[2] = {
            static_cast<std::uint8_t>((rgb0[0] + rgb1[0]) / 2),
            static_cast<std::uint8_t>((rgb0[1] + rgb1[1]) / 2),
            static_cast<std::uint8_t>((rgb0[2] + rgb1[2]) / 2),
            255};
        palette[3] = {0, 0, 0, 0};
    }

    for (std::uint32_t py = 0; py < 4; ++py) {
        std::uint8_t* row = outRGBA + py * outStride;
        for (std::uint32_t px = 0; px < 4; ++px) {
            const std::uint32_t shift = 2u * (py * 4u + px);
            const std::uint32_t sel = (idx >> shift) & 0x3u;
            const auto& c = palette[sel];
            row[px * 4u + 0] = c[0];
            row[px * 4u + 1] = c[1];
            row[px * 4u + 2] = c[2];
            row[px * 4u + 3] = c[3];
        }
    }
}

static void DecodeBC2Block(const std::uint8_t* block16, std::uint8_t* outRGBA, std::uint32_t outStride)
{
    const std::uint8_t* alpha = block16;
    const std::uint8_t* color = block16 + 8;

    DecodeBC1Block(color, outRGBA, outStride);

    for (std::uint32_t py = 0; py < 4; ++py) {
        std::uint8_t* row = outRGBA + py * outStride;
        const std::uint16_t aRow0 = ReadU16LE(alpha + py * 2);
        for (std::uint32_t px = 0; px < 4; ++px) {
            const std::uint16_t a4 = static_cast<std::uint16_t>((aRow0 >> (px * 4)) & 0xFu);
            const std::uint8_t a8 = static_cast<std::uint8_t>((a4 << 4) | a4);
            row[px * 4u + 3] = a8;
        }
    }
}

static void DecodeBC3Block(const std::uint8_t* block16, std::uint8_t* outRGBA, std::uint32_t outStride)
{
    const std::uint8_t a0 = block16[0];
    const std::uint8_t a1 = block16[1];
    const std::uint8_t* aIdx = block16 + 2;
    const std::uint8_t* color = block16 + 8;

    std::array<std::uint8_t, 8> aPal{};
    aPal[0] = a0;
    aPal[1] = a1;
    if (a0 > a1) {
        aPal[2] = static_cast<std::uint8_t>((6 * a0 + 1 * a1) / 7);
        aPal[3] = static_cast<std::uint8_t>((5 * a0 + 2 * a1) / 7);
        aPal[4] = static_cast<std::uint8_t>((4 * a0 + 3 * a1) / 7);
        aPal[5] = static_cast<std::uint8_t>((3 * a0 + 4 * a1) / 7);
        aPal[6] = static_cast<std::uint8_t>((2 * a0 + 5 * a1) / 7);
        aPal[7] = static_cast<std::uint8_t>((1 * a0 + 6 * a1) / 7);
    } else {
        aPal[2] = static_cast<std::uint8_t>((4 * a0 + 1 * a1) / 5);
        aPal[3] = static_cast<std::uint8_t>((3 * a0 + 2 * a1) / 5);
        aPal[4] = static_cast<std::uint8_t>((2 * a0 + 3 * a1) / 5);
        aPal[5] = static_cast<std::uint8_t>((1 * a0 + 4 * a1) / 5);
        aPal[6] = 0;
        aPal[7] = 255;
    }

    std::uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) {
        bits |= (static_cast<std::uint64_t>(aIdx[i]) << (8ull * i));
    }

    DecodeBC1Block(color, outRGBA, outStride);

    for (std::uint32_t p = 0; p < 16; ++p) {
        const std::uint32_t sel = static_cast<std::uint32_t>((bits >> (3ull * p)) & 0x7ull);
        const std::uint8_t a = aPal[sel];
        const std::uint32_t py = p / 4u;
        const std::uint32_t px = p % 4u;
        outRGBA[py * outStride + px * 4u + 3] = a;
    }
}

static bool IsFourCC(std::uint32_t fourcc, char a, char b, char c, char d)
{
    return fourcc == (static_cast<std::uint32_t>(a) | (static_cast<std::uint32_t>(b) << 8) |
                      (static_cast<std::uint32_t>(c) << 16) | (static_cast<std::uint32_t>(d) << 24));
}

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

static constexpr std::uint32_t DDPF_FOURCC = 0x4;
static constexpr std::uint32_t DDPF_RGB = 0x40;
static constexpr std::uint32_t DDPF_ALPHAPIXELS = 0x1;

static void Require(bool ok, std::string_view msg)
{
    if (!ok) {
        throw std::runtime_error(std::string(msg));
    }
}

ImageRGBA LoadImageRGBA(const std::wstring& path)
{
    if (!EndsWithIEquals(path, L".dds")) {
        throw std::runtime_error("LoadImageRGBA: only .dds is supported for base pages");
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("DDS: failed to open file");
    }

    char magic[4]{};
    in.read(magic, 4);
    Require(in.good(), "DDS: failed to read magic");
    Require(magic[0] == 'D' && magic[1] == 'D' && magic[2] == 'S' && magic[3] == ' ', "DDS: bad magic");

    DDS_HEADER hdr{};
    in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    Require(in.good(), "DDS: failed to read header");
    Require(hdr.dwSize == 124, "DDS: invalid header size");
    Require(hdr.ddspf.dwSize == 32, "DDS: invalid pixel format size");
    Require(hdr.dwWidth > 0 && hdr.dwHeight > 0, "DDS: invalid dimensions");

    const std::uint32_t width = hdr.dwWidth;
    const std::uint32_t height = hdr.dwHeight;

    if ((hdr.ddspf.dwFlags & DDPF_FOURCC) != 0 && IsFourCC(hdr.ddspf.dwFourCC, 'D', 'X', '1', '0')) {
        DirectX::TexMetadata meta{};
        DirectX::ScratchImage scratch;
        HRESULT hr = DirectX::LoadFromDDSFile(path.c_str(), DirectX::DDS_FLAGS_NONE, &meta, scratch);
        if (FAILED(hr)) {
            throw std::runtime_error("DDS(DX10): DirectXTex LoadFromDDSFile failed");
        }

        DirectX::ScratchImage rgba;
        const DXGI_FORMAT target = DXGI_FORMAT_R8G8B8A8_UNORM;

        const bool isCompressed = DirectX::IsCompressed(meta.format);
        if (isCompressed) {
            hr = DirectX::Decompress(scratch.GetImages(), scratch.GetImageCount(), meta, target, rgba);
            if (FAILED(hr)) {
                throw std::runtime_error("DDS(DX10): DirectXTex Decompress failed");
            }
        } else if (meta.format != target) {
            hr = DirectX::Convert(scratch.GetImages(), scratch.GetImageCount(), meta, target, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba);
            if (FAILED(hr)) {
                throw std::runtime_error("DDS(DX10): DirectXTex Convert failed");
            }
        } else {
            rgba = std::move(scratch);
        }

        const DirectX::Image* img0 = rgba.GetImage(0, 0, 0);
        if (!img0 || img0->format != target) {
            throw std::runtime_error("DDS(DX10): unexpected image format after conversion");
        }

        ImageRGBA out;
        out.width = static_cast<std::uint32_t>(img0->width);
        out.height = static_cast<std::uint32_t>(img0->height);
        out.pixels.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4u);

        const size_t rowBytes = static_cast<size_t>(out.width) * 4u;
        for (std::uint32_t y = 0; y < out.height; ++y) {
            const std::uint8_t* src = img0->pixels + static_cast<size_t>(y) * img0->rowPitch;
            std::uint8_t* dst = out.pixels.data() + static_cast<size_t>(y) * rowBytes;
            std::memcpy(dst, src, rowBytes);
        }

        return out;
    }

    ImageRGBA img;
    img.width = width;
    img.height = height;
    img.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0);

    if ((hdr.ddspf.dwFlags & DDPF_FOURCC) != 0) {
        const std::uint32_t fourcc = hdr.ddspf.dwFourCC;

        enum class BcFormat { BC1, BC2, BC3 };
        BcFormat fmt;
        std::uint32_t blockBytes = 0;
        if (IsFourCC(fourcc, 'D', 'X', 'T', '1')) {
            fmt = BcFormat::BC1;
            blockBytes = 8;
        } else if (IsFourCC(fourcc, 'D', 'X', 'T', '3')) {
            fmt = BcFormat::BC2;
            blockBytes = 16;
        } else if (IsFourCC(fourcc, 'D', 'X', 'T', '5')) {
            fmt = BcFormat::BC3;
            blockBytes = 16;
        } else {
            throw std::runtime_error("DDS: unsupported FourCC (expected DXT1/DXT3/DXT5)");
        }

        const std::uint32_t blocksX = (width + 3u) / 4u;
        const std::uint32_t blocksY = (height + 3u) / 4u;
        const size_t dataSize = static_cast<size_t>(blocksX) * static_cast<size_t>(blocksY) * static_cast<size_t>(blockBytes);
        std::vector<std::uint8_t> data(dataSize);
        in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        Require(in.good(), "DDS: failed to read compressed data");

        for (std::uint32_t by = 0; by < blocksY; ++by) {
            for (std::uint32_t bx = 0; bx < blocksX; ++bx) {
                const std::uint8_t* block = data.data() + (static_cast<size_t>(by) * blocksX + bx) * blockBytes;

                std::uint8_t decoded[4 * 4 * 4]{};
                if (fmt == BcFormat::BC1) {
                    DecodeBC1Block(block, decoded, 16);
                } else if (fmt == BcFormat::BC2) {
                    DecodeBC2Block(block, decoded, 16);
                } else {
                    DecodeBC3Block(block, decoded, 16);
                }

                for (std::uint32_t py = 0; py < 4; ++py) {
                    const std::uint32_t y = by * 4u + py;
                    if (y >= height) {
                        continue;
                    }
                    for (std::uint32_t px = 0; px < 4; ++px) {
                        const std::uint32_t x = bx * 4u + px;
                        if (x >= width) {
                            continue;
                        }
                        const size_t dst = (static_cast<size_t>(y) * width + x) * 4u;
                        const size_t src = (static_cast<size_t>(py) * 16u) + (static_cast<size_t>(px) * 4u);
                        img.pixels[dst + 0] = decoded[src + 0];
                        img.pixels[dst + 1] = decoded[src + 1];
                        img.pixels[dst + 2] = decoded[src + 2];
                        img.pixels[dst + 3] = decoded[src + 3];
                    }
                }
            }
        }

        return img;
    }

    Require((hdr.ddspf.dwFlags & DDPF_RGB) != 0, "DDS: unsupported pixel format (expected RGB or FourCC)");
    Require(hdr.ddspf.dwRGBBitCount == 32, "DDS: unsupported bit depth (expected 32bpp)");
    Require((hdr.ddspf.dwFlags & DDPF_ALPHAPIXELS) != 0, "DDS: expected alpha channel");

    const std::uint32_t rMask = hdr.ddspf.dwRBitMask;
    const std::uint32_t gMask = hdr.ddspf.dwGBitMask;
    const std::uint32_t bMask = hdr.ddspf.dwBBitMask;
    const std::uint32_t aMask = hdr.ddspf.dwABitMask;

    const bool isRGBA = (rMask == 0x000000FFu && gMask == 0x0000FF00u && bMask == 0x00FF0000u && aMask == 0xFF000000u);
    const bool isBGRA = (rMask == 0x00FF0000u && gMask == 0x0000FF00u && bMask == 0x000000FFu && aMask == 0xFF000000u);
    Require(isRGBA || isBGRA, "DDS: unsupported channel masks (expected RGBA/BGRA 8:8:8:8)");

    const std::uint32_t rowBytes = width * 4u;
    std::vector<std::uint8_t> row(rowBytes);
    for (std::uint32_t y = 0; y < height; ++y) {
        in.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row.size()));
        Require(in.good(), "DDS: failed to read pixel data");
        for (std::uint32_t x = 0; x < width; ++x) {
            const size_t src = static_cast<size_t>(x) * 4u;
            const size_t dst = (static_cast<size_t>(y) * width + x) * 4u;
            if (isRGBA) {
                img.pixels[dst + 0] = row[src + 0];
                img.pixels[dst + 1] = row[src + 1];
                img.pixels[dst + 2] = row[src + 2];
                img.pixels[dst + 3] = row[src + 3];
            } else {
                img.pixels[dst + 0] = row[src + 2];
                img.pixels[dst + 1] = row[src + 1];
                img.pixels[dst + 2] = row[src + 0];
                img.pixels[dst + 3] = row[src + 3];
            }
        }
    }

    return img;
}

ImageRGBA LoadImageRGBAFromMemory(const std::uint8_t* data, std::size_t size)
{
    if (!data || size == 0) {
        throw std::runtime_error("LoadImageRGBAFromMemory: empty input");
    }

    DirectX::TexMetadata meta{};
    DirectX::ScratchImage scratch;
    HRESULT hr = DirectX::LoadFromDDSMemory(data, size, DirectX::DDS_FLAGS_NONE, &meta, scratch);
    if (FAILED(hr)) {
        throw std::runtime_error("LoadImageRGBAFromMemory: DirectXTex LoadFromDDSMemory failed");
    }

    DirectX::ScratchImage rgba;
    const DXGI_FORMAT target = DXGI_FORMAT_R8G8B8A8_UNORM;

    const bool isCompressed = DirectX::IsCompressed(meta.format);
    if (isCompressed) {
        hr = DirectX::Decompress(scratch.GetImages(), scratch.GetImageCount(), meta, target, rgba);
        if (FAILED(hr)) {
            throw std::runtime_error("LoadImageRGBAFromMemory: DirectXTex Decompress failed");
        }
    } else if (meta.format != target) {
        hr = DirectX::Convert(scratch.GetImages(), scratch.GetImageCount(), meta, target,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba);
        if (FAILED(hr)) {
            throw std::runtime_error("LoadImageRGBAFromMemory: DirectXTex Convert failed");
        }
    } else {
        rgba = std::move(scratch);
    }

    const DirectX::Image* img0 = rgba.GetImage(0, 0, 0);
    if (!img0 || img0->format != target) {
        throw std::runtime_error("LoadImageRGBAFromMemory: unexpected image format after conversion");
    }

    ImageRGBA out;
    out.width = static_cast<std::uint32_t>(img0->width);
    out.height = static_cast<std::uint32_t>(img0->height);
    out.pixels.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4u);

    const size_t rowBytes = static_cast<size_t>(out.width) * 4u;
    for (std::uint32_t y = 0; y < out.height; ++y) {
        const std::uint8_t* src = img0->pixels + static_cast<size_t>(y) * img0->rowPitch;
        std::uint8_t* dst = out.pixels.data() + static_cast<size_t>(y) * rowBytes;
        std::memcpy(dst, src, rowBytes);
    }

    return out;
}

ImageRGBA LoadImageRGBAFromFile(const std::wstring& path)
{
    if (EndsWithIEquals(path, L".dds")) {
        return LoadImageRGBA(path);
    }

    DirectX::TexMetadata meta{};
    DirectX::ScratchImage scratch;
    HRESULT hr = DirectX::LoadFromWICFile(path.c_str(), DirectX::WIC_FLAGS_NONE, &meta, scratch);
    if (FAILED(hr)) {
        throw std::runtime_error("LoadImageRGBAFromFile: WIC load failed");
    }

    const DirectX::Image* img = scratch.GetImage(0, 0, 0);
    if (!img || img->pixels == nullptr) {
        throw std::runtime_error("LoadImageRGBAFromFile: empty image");
    }

    DirectX::ScratchImage converted;
    if (img->format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        hr = DirectX::Convert(*img, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, 0.0f, converted);
        if (FAILED(hr)) {
            throw std::runtime_error("LoadImageRGBAFromFile: convert to RGBA8 failed");
        }
        img = converted.GetImage(0, 0, 0);
        if (!img || img->pixels == nullptr) {
            throw std::runtime_error("LoadImageRGBAFromFile: empty converted image");
        }
    }

    ImageRGBA out;
    out.width = static_cast<std::uint32_t>(meta.width);
    out.height = static_cast<std::uint32_t>(meta.height);
    out.pixels.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4u);

    const std::uint8_t* src = img->pixels;
    const size_t srcStride = img->rowPitch;
    const size_t dstStride = static_cast<size_t>(out.width) * 4u;

    for (std::uint32_t y = 0; y < out.height; ++y) {
        std::memcpy(out.pixels.data() + static_cast<size_t>(y) * dstStride,
            src + static_cast<size_t>(y) * srcStride,
            dstStride);
    }

    return out;
}

ImageRGBA LoadImageRGBAFromMemoryFile(const std::uint8_t* data, std::size_t size)
{
    if (!data || size == 0) {
        throw std::runtime_error("LoadImageRGBAFromMemoryFile: empty input");
    }

    {
        std::ostringstream msg;
        msg << "LoadImageRGBAFromMemoryFile begin size=" << size;
        log::Debug("PAGEGEN_IMG", msg.str().c_str());
    }

    DirectX::TexMetadata meta{};
    DirectX::ScratchImage scratch;

    HRESULT hr = DirectX::LoadFromDDSMemory(data, size, DirectX::DDS_FLAGS_NONE, &meta, scratch);
    bool loadedAsDDS = SUCCEEDED(hr);
    if (FAILED(hr)) {
        hr = DirectX::LoadFromWICMemory(data, size, DirectX::WIC_FLAGS_NONE, &meta, scratch);
    }
    if (FAILED(hr)) {
        std::ostringstream msg;
        msg << "LoadImageRGBAFromMemoryFile decode failed size=" << size;
        log::Warn("PAGEGEN_IMG", msg.str().c_str());
        throw std::runtime_error("LoadImageRGBAFromMemoryFile: unsupported or invalid image data");
    }

    {
        std::ostringstream msg;
        msg << "LoadImageRGBAFromMemoryFile decoded container=" << (loadedAsDDS ? "dds" : "wic")
            << " meta=" << meta.width << "x" << meta.height << " format=" << static_cast<int>(meta.format);
        log::Debug("PAGEGEN_IMG", msg.str().c_str());
    }

    const DXGI_FORMAT target = DXGI_FORMAT_R8G8B8A8_UNORM;
    DirectX::ScratchImage rgba;

    if (DirectX::IsCompressed(meta.format)) {
        hr = DirectX::Decompress(scratch.GetImages(), scratch.GetImageCount(), meta, target, rgba);
        if (FAILED(hr)) {
            throw std::runtime_error("LoadImageRGBAFromMemoryFile: DirectXTex Decompress failed");
        }
    } else if (meta.format != target) {
        hr = DirectX::Convert(scratch.GetImages(), scratch.GetImageCount(), meta, target,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba);
        if (FAILED(hr)) {
            throw std::runtime_error("LoadImageRGBAFromMemoryFile: DirectXTex Convert failed");
        }
    } else {
        rgba = std::move(scratch);
    }

    const DirectX::Image* img0 = rgba.GetImage(0, 0, 0);
    if (!img0 || img0->format != target) {
        throw std::runtime_error("LoadImageRGBAFromMemoryFile: unexpected image format after conversion");
    }

    ImageRGBA out;
    out.width = static_cast<std::uint32_t>(img0->width);
    out.height = static_cast<std::uint32_t>(img0->height);
    out.pixels.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4u);

    const size_t rowBytes = static_cast<size_t>(out.width) * 4u;
    for (std::uint32_t y = 0; y < out.height; ++y) {
        const std::uint8_t* src = img0->pixels + static_cast<size_t>(y) * img0->rowPitch;
        std::uint8_t* dst = out.pixels.data() + static_cast<size_t>(y) * rowBytes;
        std::memcpy(dst, src, rowBytes);
    }

    {
        std::ostringstream msg;
        msg << "LoadImageRGBAFromMemoryFile final=" << out.width << "x" << out.height;
        log::Debug("PAGEGEN_IMG", msg.str().c_str());
    }

    return out;
}

}
