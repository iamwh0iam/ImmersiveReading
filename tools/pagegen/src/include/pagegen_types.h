#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ir::pagegen {

enum class PageSide
{
    Left,
    Right,
};

enum class PageAlignment
{
    Left,
    Center,
    Right,
};

struct FontRun {
    size_t start = 0;
    size_t length = 0;
    float fontSize = 0.0f;
    std::wstring fontFamily;
    std::wstring faceToken;
};

struct InlineImage {
    size_t index = 0;
    std::wstring src;
    float width = 0.0f;
    float height = 0.0f;
};

enum class BlockType
{
    Text,
    Image,
};

struct RichTextBlock {
    BlockType type = BlockType::Text;
    PageAlignment alignment = PageAlignment::Left;

    std::wstring text;
    std::vector<FontRun> fontRuns;
    std::vector<InlineImage> images;
    bool hasLineSpacingMulOverride = false;
    float lineSpacingMulOverride = 0.0f;
    bool hasBaselineMulOverride = false;
    float baselineMulOverride = 0.0f;
    bool hasCharacterSpacingOverride = false;
    float characterSpacingOverride = 0.0f;
    bool hasWordSpacingOverride = false;
    float wordSpacingOverride = 0.0f;
    bool hasTextColorOverride = false;
    float textR = 0.08f;
    float textG = 0.08f;
    float textB = 0.07f;
    float textA = 0.94f;
    bool hasFontBoldSimOverride = false;
    float fontBoldSim = 0.0f;
    std::wstring imageSrc;
    float imageWidth = 0.0f;
    float imageHeight = 0.0f;
    float anchorY = -1.0f;
};

struct SectionSpec {
    bool hasDropCap = false;
    std::wstring dropCapPath;
    std::vector<RichTextBlock> blocks;
    bool hasLeadingPageBreak = false;
    bool hasTrailingPageBreak = false;
    bool isTitlePage = false;
};

struct PageSpec {
    bool hasDropCap = false;
    std::wstring dropCapPath;
    std::vector<RichTextBlock> blocks;
    bool isTitlePage = false;
};

struct ImageRGBA {
    uint32_t width{};
    uint32_t height{};
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] bool empty() const noexcept { return pixels.empty() || width == 0 || height == 0; }
    [[nodiscard]] uint32_t strideBytes() const noexcept { return width * 4u; }
};

struct RenderOptions {
    float textR = 0.08f;
    float textG = 0.08f;
    float textB = 0.07f;
    float textA = 0.94f;
    float edgeNoiseMax = 0.0f;
    float edgeNoiseWordVar = 0.0f;
    float lineJitterYMin = 0.0f;
    float lineJitterYMax = 0.0f;
    float lineJitterXMin = 0.0f;
    float lineJitterXMax = 0.0f;
    std::uint32_t pageIndex = 0u;
    bool handwriteEnable = false;
    float handwriteIntensity = 1.0f;
    float characterJitterY = 0.0f;
    float characterJitterX = 0.0f;
    std::uint32_t handwriteSeed = 1337u;
    bool debugBorders = false;
    float fontBoldSim = 0.0f;

};

}
