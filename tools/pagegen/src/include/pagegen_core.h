#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pagegen_preset.h"
#include "pagegen_types.h"

namespace ir::pagegen {

struct PageSurface {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::uint8_t> rgba;
    bool onlyImageNoText = false;

    [[nodiscard]] bool empty() const noexcept { return rgba.empty() || width == 0 || height == 0; }
};

std::vector<PageSurface> GenerateBookPages(const std::wstring& bookText, const PageLayoutPreset& preset);
std::vector<PageSurface> GenerateBookPages(const std::wstring& bookText, const PageLayoutPreset& preset, const RenderOptions& opts);

}
