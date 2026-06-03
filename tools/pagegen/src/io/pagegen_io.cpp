#include "pagegen_io.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include <DirectXTex.h>
#include <wincodec.h>

#include "pagegen_dds.h"

namespace ir::pagegen {

bool WriteDDS(const std::wstring& path, const PageSurface& surface)
{
    ImageRGBA img;
    img.width = surface.width;
    img.height = surface.height;
    img.pixels = surface.rgba;
    return WriteDDS_Encoded(path, img, DdsCompression::BC7, true, true);
}

bool WriteDDS(const std::wstring& path,
    const PageSurface& surface,
    DdsCompression compression,
    bool enableAlpha,
    bool generateMips)
{
    ImageRGBA img;
    img.width = surface.width;
    img.height = surface.height;
    img.pixels = surface.rgba;
    return WriteDDS_Encoded(path, img, compression, enableAlpha, generateMips);
}

bool WritePNG(const std::wstring& path, const PageSurface& surface, bool enableAlpha)
{
    if (surface.width == 0 || surface.height == 0) {
        return false;
    }
    if (surface.rgba.size() != static_cast<size_t>(surface.width) * static_cast<size_t>(surface.height) * 4u) {
        return false;
    }

    DirectX::ScratchImage img;
    HRESULT hr = img.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM,
        static_cast<size_t>(surface.width), static_cast<size_t>(surface.height), 1, 1);
    if (FAILED(hr)) {
        return false;
    }

    const DirectX::Image* dstImg = img.GetImage(0, 0, 0);
    if (!dstImg || dstImg->format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(surface.width) * 4u;
    for (std::uint32_t y = 0; y < surface.height; ++y) {
        const std::uint8_t* src = surface.rgba.data() + static_cast<size_t>(y) * rowBytes;
        std::uint8_t* dst = dstImg->pixels + static_cast<size_t>(y) * dstImg->rowPitch;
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

    hr = DirectX::SaveToWICFile(*dstImg, DirectX::WIC_FLAGS_NONE, GUID_ContainerFormatPng, path.c_str());
    return SUCCEEDED(hr);
}

static std::uint8_t BlendByte(std::uint8_t base, std::uint8_t over, std::uint8_t overA)
{
    const unsigned ao = static_cast<unsigned>(overA);
    const unsigned inv = 255u - ao;
    const unsigned v = static_cast<unsigned>(over) * ao + static_cast<unsigned>(base) * inv;
    return static_cast<std::uint8_t>((v + 127u) / 255u);
}

bool AlphaBlendOver(ImageRGBA& base, const PageSurface& overlay)
{
    if (base.empty() || overlay.empty()) {
        return false;
    }
    if (base.width != overlay.width || base.height != overlay.height) {
        return false;
    }
    if (overlay.rgba.size() != static_cast<size_t>(overlay.width) * static_cast<size_t>(overlay.height) * 4u) {
        return false;
    }

    const size_t count = static_cast<size_t>(base.width) * static_cast<size_t>(base.height);
    for (size_t i = 0; i < count; ++i) {
        const size_t o = i * 4u;
        const std::uint8_t or_ = overlay.rgba[o + 0];
        const std::uint8_t og = overlay.rgba[o + 1];
        const std::uint8_t ob = overlay.rgba[o + 2];
        const std::uint8_t oa = overlay.rgba[o + 3];

        if (oa == 0) {
            continue;
        }

        base.pixels[o + 0] = BlendByte(base.pixels[o + 0], or_, oa);
        base.pixels[o + 1] = BlendByte(base.pixels[o + 1], og, oa);
        base.pixels[o + 2] = BlendByte(base.pixels[o + 2], ob, oa);

        const std::uint8_t ba = base.pixels[o + 3];
        const unsigned outA = static_cast<unsigned>(oa) + (static_cast<unsigned>(ba) * (255u - static_cast<unsigned>(oa)) + 127u) / 255u;
        base.pixels[o + 3] = static_cast<std::uint8_t>(std::min(outA, 255u));
    }

    return true;
}

bool AlphaBlendOver(ImageRGBA& base, const PageSurface& overlay, int offsetX, int offsetY)
{
    if (base.empty() || overlay.empty()) {
        return false;
    }
    if (overlay.rgba.size() != static_cast<size_t>(overlay.width) * static_cast<size_t>(overlay.height) * 4u) {
        return false;
    }

    const int baseW = static_cast<int>(base.width);
    const int baseH = static_cast<int>(base.height);
    const int overW = static_cast<int>(overlay.width);
    const int overH = static_cast<int>(overlay.height);

    const int x0 = std::max(0, offsetX);
    const int y0 = std::max(0, offsetY);
    const int x1 = std::min(baseW, offsetX + overW);
    const int y1 = std::min(baseH, offsetY + overH);

    if (x0 >= x1 || y0 >= y1) {
        return false;
    }

    for (int y = y0; y < y1; ++y) {
        const int oy = y - offsetY;
        const size_t baseRow = (static_cast<size_t>(y) * static_cast<size_t>(base.width) + static_cast<size_t>(x0)) * 4u;
        const size_t overRow = (static_cast<size_t>(oy) * static_cast<size_t>(overlay.width) + static_cast<size_t>(x0 - offsetX)) * 4u;

        size_t bi = baseRow;
        size_t oi = overRow;
        for (int x = x0; x < x1; ++x) {
            const std::uint8_t or_ = overlay.rgba[oi + 0];
            const std::uint8_t og = overlay.rgba[oi + 1];
            const std::uint8_t ob = overlay.rgba[oi + 2];
            const std::uint8_t oa = overlay.rgba[oi + 3];

            if (oa != 0) {
                base.pixels[bi + 0] = BlendByte(base.pixels[bi + 0], or_, oa);
                base.pixels[bi + 1] = BlendByte(base.pixels[bi + 1], og, oa);
                base.pixels[bi + 2] = BlendByte(base.pixels[bi + 2], ob, oa);

                const std::uint8_t ba = base.pixels[bi + 3];
                const unsigned outA = static_cast<unsigned>(oa) + (static_cast<unsigned>(ba) * (255u - static_cast<unsigned>(oa)) + 127u) / 255u;
                base.pixels[bi + 3] = static_cast<std::uint8_t>(std::min(outA, 255u));
            }

            bi += 4u;
            oi += 4u;
        }
    }

    return true;
}

}
