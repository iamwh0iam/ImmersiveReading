#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "pagegen_types.h"
#include "pagegen_preset.h"

namespace ir::pagegen {

using ResourceBytesCallback = std::function<bool(std::string_view path, std::vector<std::uint8_t>& outBytes)>;
void SetResourceLoader(ResourceBytesCallback callback);
std::vector<PageSpec> PaginateSectionsToPages(const std::vector<SectionSpec>& sections, const PageLayoutPreset& preset);
bool RenderPageOverSurface(ImageRGBA& image, const PageSpec& page, PageSide side, const RenderOptions& opts, const PageLayoutPreset& preset);
bool RenderTextOverSurface(ImageRGBA& image, const std::wstring& text, PageAlignment alignment, PageSide side, const RenderOptions& opts, const PageLayoutPreset& preset);
void NormalizeFontFamilies(PageLayoutPreset& preset);
std::wstring LoadFontFamilyFromFile(const std::wstring& fontFilePath);

}
