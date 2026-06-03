#include "pagegen_core.h"

#include <algorithm>
#include <cwctype>
#include <stdexcept>

#include "pagegen_render.h"
#include "pagegen_text.h"
#include "pagegen_types.h"

namespace ir::pagegen {

static bool IsInlinePlaceholderOrSpace(wchar_t ch)
{
    return ch == static_cast<wchar_t>(0xFFFC) || std::iswspace(ch) != 0;
}

static bool IsOnlyImageNoTextPage(const PageSpec& page)
{
    bool hasImage = false;
    for (const auto& block : page.blocks) {
        for (wchar_t ch : block.text) {
            if (!IsInlinePlaceholderOrSpace(ch)) {
                return false;
            }
        }
        if (!block.images.empty()) {
            hasImage = true;
        }
    }
    return hasImage;
}

static ImageRGBA MakeBlankSurface(std::uint32_t width, std::uint32_t height)
{
    ImageRGBA img;
    img.width = width;
    img.height = height;
    img.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    std::fill(img.pixels.begin(), img.pixels.end(), std::uint8_t{ 0 });
    return img;
}

std::vector<PageSurface> GenerateBookPages(const std::wstring& bookText, const PageLayoutPreset& preset)
{
    RenderOptions opts;
    return GenerateBookPages(bookText, preset, opts);
}

std::vector<PageSurface> GenerateBookPages(const std::wstring& bookText, const PageLayoutPreset& preset, const RenderOptions& opts)
{
    if (preset.pageWidth <= 0.0f || preset.pageHeight <= 0.0f) {
        throw std::invalid_argument("preset pageWidth/pageHeight must be > 0");
    }

    const std::vector<SectionSpec> sections = ParseVanillaBookSections(bookText, preset);
    const std::vector<PageSpec> pages = PaginateSectionsToPages(sections, preset);

    const auto outW = static_cast<std::uint32_t>(preset.pageWidth);
    const auto outH = static_cast<std::uint32_t>(preset.pageHeight);

    std::vector<PageSurface> out;
    out.reserve(pages.size());

    for (size_t i = 0; i < pages.size(); ++i) {
        const PageSide side = (i % 2 == 0) ? PageSide::Left : PageSide::Right;

        ImageRGBA img = MakeBlankSurface(outW, outH);
        RenderOptions pageOpts = opts;
        pageOpts.pageIndex = static_cast<std::uint32_t>(i);
        (void)RenderPageOverSurface(img, pages[i], side, pageOpts, preset);

        PageSurface ps;
        ps.width = img.width;
        ps.height = img.height;
        ps.rgba = std::move(img.pixels);
        ps.onlyImageNoText = IsOnlyImageNoTextPage(pages[i]);
        out.push_back(std::move(ps));
    }

    return out;
}

}
