#include "pagegen_title.h"

#include "pagegen_log.h"
#include "pagegen_render.h"

#include <algorithm>
#include <cwctype>
#include <sstream>

namespace ir::pagegen {

static std::wstring ResolveSpellFamily(const SpellTextOverride& settings, std::wstring_view token)
{
    if (!settings.font.fontFamily.empty() || settings.font.fontFilePath.empty()) {
        return settings.font.fontFamily;
    }
    const std::wstring family = ir::pagegen::LoadFontFamilyFromFile(settings.font.fontFilePath);
    if (family.empty()) {
        std::wstringstream msg;
        msg << L"Spell font family missing for token " << token << L" path=" << settings.font.fontFilePath;
        log::WarnW("PAGEGEN_FONT", msg.str());
    }
    return family;
}

void RegisterTitleFontFaces(PageLayoutPreset& preset,
    const TitleFontOverride& titleFont,
    const TitleFontOverride& authorFont)
{
    auto addFace = [&](const std::wstring& token, const TitleFontOverride& font) {
        if (font.fontFilePath.empty() || font.fontSize <= 0.0f) {
            return;
        }
        PageLayoutPreset::FontFaceOverride face;
        face.faceToken = token;
        face.fontFilePath = font.fontFilePath;
        face.fontFamily = font.fontFamily;
        face.hasLineSpacingMul = font.hasLineSpacingMul;
        face.lineSpacingMul = font.lineSpacingMul;
        face.hasWordSpacing = font.hasWordSpacing;
        face.wordSpacing = font.wordSpacing;
        face.hasCharacterSpacing = font.hasCharacterSpacing;
        face.characterSpacing = font.characterSpacing;
        preset.fontFaces.push_back(std::move(face));
    };

    addFace(L"$titlefont", titleFont);
    addFace(L"$authorfont", authorFont);
}

void RegisterSpellFontFaces(PageLayoutPreset& preset,
    const SpellTextOverride& titleFont,
    const SpellTextOverride& incantationFont,
    const SpellTextOverride& scriptFont)
{
    auto addFace = [&](const std::wstring& token, const SpellTextOverride& font) {
        if (font.font.fontFilePath.empty() || font.font.fontSize <= 0.0f) {
            return;
        }
        PageLayoutPreset::FontFaceOverride face;
        face.faceToken = token;
        face.fontFilePath = font.font.fontFilePath;
        face.fontFamily = font.font.fontFamily;
        face.hasLineSpacingMul = font.font.hasLineSpacingMul;
        face.lineSpacingMul = font.font.lineSpacingMul;
        face.hasWordSpacing = font.font.hasWordSpacing;
        face.wordSpacing = font.font.wordSpacing;
        face.hasCharacterSpacing = font.font.hasCharacterSpacing;
        face.characterSpacing = font.font.characterSpacing;
        preset.fontFaces.push_back(std::move(face));
    };

    addFace(L"$spelltitlefont", titleFont);
    addFace(L"$spellincantationfont", incantationFont);
    addFace(L"$spellscriptfont", scriptFont);
}

static int FindTitleSectionIndex(const std::vector<SectionSpec>& sections)
{
    const size_t limit = std::min(sections.size(), size_t(2));
    for (size_t i = 0; i < limit; ++i) {
        const auto& sec = sections[i];
        if (!sec.hasLeadingPageBreak || !sec.hasTrailingPageBreak) {
            continue;
        }
        size_t contentChars = 0;

        for (const auto& block : sec.blocks) {
            for (wchar_t ch : block.text) {
                if (!std::iswspace(ch)) {
                    ++contentChars;
                }
            }
        }

        if (contentChars == 0 || contentChars > 150) {
            continue;
        }

        return static_cast<int>(i);
    }
    return -1;
}

struct TitleAuthorSplit
{
    size_t splitPos = 0;
    bool hasAuthor = false;
};

static TitleAuthorSplit DetectTitleAuthorSplit(const std::wstring& text)
{
    TitleAuthorSplit result;
    result.splitPos = text.size();
    result.hasAuthor = false;

    size_t lineStart = 0;
    while (lineStart < text.size()) {
        size_t lineEnd = text.find(L'\n', lineStart);
        if (lineEnd == std::wstring::npos) {
            lineEnd = text.size();
        }

        size_t ls = lineStart;
        size_t le = lineEnd;
        while (ls < le && std::iswspace(text[ls])) {
            ++ls;
        }
        while (le > ls && std::iswspace(text[le - 1])) {
            --le;
        }

        if (le - ls == 2) {
            wchar_t c0 = static_cast<wchar_t>(std::towlower(text[ls]));
            wchar_t c1 = static_cast<wchar_t>(std::towlower(text[ls + 1]));
            if (c0 == L'b' && c1 == L'y') {
                result.splitPos = lineStart;
                result.hasAuthor = true;
                return result;
            }
        }

        lineStart = (lineEnd < text.size()) ? lineEnd + 1 : text.size();
    }

    bool inContent = false;
    bool pastFirstParagraph = false;

    lineStart = 0;
    while (lineStart < text.size()) {
        size_t lineEnd = text.find(L'\n', lineStart);
        if (lineEnd == std::wstring::npos) {
            lineEnd = text.size();
        }

        bool blank = true;
        for (size_t i = lineStart; i < lineEnd; ++i) {
            if (!std::iswspace(text[i])) {
                blank = false;
                break;
            }
        }

        if (!blank) {
            if (pastFirstParagraph) {
                result.splitPos = lineStart;
                result.hasAuthor = true;
                return result;
            }
            inContent = true;
        } else if (inContent) {
            pastFirstParagraph = true;
        }

        lineStart = (lineEnd < text.size()) ? lineEnd + 1 : text.size();
    }

    return result;
}

static bool StartsWithBy(const std::wstring& text)
{
    size_t i = 0;
    while (i < text.size() && std::iswspace(text[i])) {
        ++i;
    }
    if (i + 2 > text.size()) {
        return false;
    }
    wchar_t c0 = static_cast<wchar_t>(std::towlower(text[i]));
    wchar_t c1 = static_cast<wchar_t>(std::towlower(text[i + 1]));
    if (c0 != L'b' || c1 != L'y') {
        return false;
    }
    if (i + 2 < text.size()) {
        wchar_t c2 = text[i + 2];
        if (!std::iswspace(c2)) {
            return false;
        }
    }
    return true;
}

static std::wstring TrimWide(std::wstring_view s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::iswspace(s[a])) { ++a; }
    while (b > a && std::iswspace(s[b - 1])) { --b; }
    return std::wstring(s.substr(a, b - a));
}

static void EnsureSingleTrailingNewline(RichTextBlock& block)
{
    if (block.text.empty()) {
        return;
    }

    size_t end = block.text.size();
    while (end > 0 && std::iswspace(block.text[end - 1])) {
        --end;
    }
    block.text.resize(end);
    block.text.push_back(L'\n');

    if (!block.fontRuns.empty() && block.fontRuns[0].start == 0) {
        block.fontRuns[0].length = block.text.size();
    }
}

// Strip leading/trailing whitespace from an anchored block so that empty
// lines in the source text don't push the content away from the anchor.
static void TrimAnchoredBlockWhitespace(RichTextBlock& block)
{
    if (block.anchorY < 0.0f) return;
    if (block.text.empty()) return;

    size_t leadTrim = 0;
    while (leadTrim < block.text.size() && std::iswspace(block.text[leadTrim])) {
        ++leadTrim;
    }

    size_t trailTrim = 0;
    {
        size_t end = block.text.size();
        while (end > leadTrim && std::iswspace(block.text[end - 1])) {
            ++trailTrim;
            --end;
        }
    }

    if (leadTrim == 0 && trailTrim == 0) return;

    const size_t newLen = block.text.size() - leadTrim - trailTrim;
    block.text = block.text.substr(leadTrim, newLen);

    for (auto it = block.fontRuns.begin(); it != block.fontRuns.end();) {
        auto& run = *it;
        if (run.start + run.length <= leadTrim) {
            it = block.fontRuns.erase(it);
            continue;
        }
        if (run.start < leadTrim) {
            run.length -= (leadTrim - run.start);
            run.start = 0;
        } else {
            run.start -= leadTrim;
        }
        if (run.start >= newLen) {
            it = block.fontRuns.erase(it);
            continue;
        }
        if (run.start + run.length > newLen) {
            run.length = newLen - run.start;
        }
        ++it;
    }
}

static void ApplyBlockOverrides(RichTextBlock& block, const TitleFontOverride& font)
{
    if (font.hasLineSpacingMul) {
        block.hasLineSpacingMulOverride = true;
        block.lineSpacingMulOverride = font.lineSpacingMul;
    }
    if (font.hasBaselineMul) {
        block.hasBaselineMulOverride = true;
        block.baselineMulOverride = font.baselineMul;
    }
    if (font.hasWordSpacing) {
        block.hasWordSpacingOverride = true;
        block.wordSpacingOverride = font.wordSpacing;
    }
    if (font.hasCharacterSpacing) {
        block.hasCharacterSpacingOverride = true;
        block.characterSpacingOverride = font.characterSpacing;
    }
    if (font.hasFontColor) {
        block.hasTextColorOverride = true;
        block.textR = font.textR;
        block.textG = font.textG;
        block.textB = font.textB;
        block.textA = font.textA;
    }
    if (font.hasFontBoldSim) {
        block.hasFontBoldSimOverride = true;
        block.fontBoldSim = font.fontBoldSim;
    }
}

static void ApplySpellTextOverride(RichTextBlock& block, const SpellTextOverride& settings,
    float fontSizeMultiplier,
    const std::wstring& fallbackFamily)
{
    if (block.type != BlockType::Text) {
        return;
    }

    if (settings.hasAlignment) {
        block.alignment = settings.alignment;
    }

    if (!block.text.empty()) {
        block.fontRuns.clear();
        FontRun run{};
        run.start = 0;
        run.length = block.text.size();
        if (settings.font.fontSize > 0.0f) {
            const float mul = (fontSizeMultiplier > 0.0f) ? fontSizeMultiplier : 1.0f;
            run.fontSize = settings.font.fontSize * mul;
        }
        if (!settings.font.fontFamily.empty()) {
            run.fontFamily = settings.font.fontFamily;
        } else if (!fallbackFamily.empty()) {
            run.fontFamily = fallbackFamily;
        }
        block.fontRuns.push_back(std::move(run));
    }

    ApplyBlockOverrides(block, settings.font);
    block.anchorY = settings.font.anchorY;
    TrimAnchoredBlockWhitespace(block);
}

void ApplyTitlePageFontOverrides(std::vector<SectionSpec>& sections,
    const TitleFontOverride& titleFont,
    const TitleFontOverride& authorFont,
    float fontSizeMultiplier,
    float imageAnchorY,
    float imageScale)
{
    if (titleFont.fontSize <= 0.0f) {
        return;
    }

    const int titleIdx = FindTitleSectionIndex(sections);
    if (titleIdx < 0) {
        return;
    }

    auto& sec = sections[titleIdx];
    sec.isTitlePage = true;
    const float mul = (fontSizeMultiplier > 0.0f) ? fontSizeMultiplier : 1.0f;
    const float titleSize = titleFont.fontSize * mul;
    const float authorSize = (authorFont.fontSize > 0.0f) ? authorFont.fontSize * mul : titleSize;

    std::vector<size_t> textBlockIndices;
    for (size_t i = 0; i < sec.blocks.size(); ++i) {
        auto& block = sec.blocks[i];
        if (block.type != BlockType::Text) {
            continue;
        }
        if (block.text.empty()) {
            continue;
        }
        bool hasContent = false;
        for (wchar_t ch : block.text) {
            if (!std::iswspace(ch)) {
                hasContent = true;
                break;
            }
        }
        if (hasContent) {
            textBlockIndices.push_back(i);
        }
    }

    if (textBlockIndices.empty()) {
        return;
    }

    std::wstring titleText;
    std::wstring authorText;

    size_t insertedBlocks = 0;
    for (size_t idx = 0; idx < textBlockIndices.size(); ++idx) {
        const size_t blockIndex = textBlockIndices[idx] + insertedBlocks;
        auto& block = sec.blocks[blockIndex];
        const bool isFirstTextBlock = (idx == 0);

        if (!isFirstTextBlock && StartsWithBy(block.text)) {
            block.fontRuns.clear();
            FontRun authorRun;
            authorRun.start = 0;
            authorRun.length = block.text.size();
            authorRun.fontSize = authorSize;
            if (!authorFont.fontFamily.empty()) {
                authorRun.fontFamily = authorFont.fontFamily;
            }
            block.fontRuns.push_back(std::move(authorRun));
            ApplyBlockOverrides(block, authorFont);
            block.anchorY = authorFont.anchorY;
            TrimAnchoredBlockWhitespace(block);

            if (authorText.empty()) {
                authorText = TrimWide(block.text);
            }
            continue;
        }

        const auto split = DetectTitleAuthorSplit(block.text);

        block.fontRuns.clear();

        std::wstring authorPart;
        if (split.hasAuthor && split.splitPos < block.text.size()) {
            authorPart = block.text.substr(split.splitPos);
            block.text = block.text.substr(0, split.splitPos);
        }

        FontRun titleRun;
        titleRun.start = 0;
        titleRun.length = block.text.size();
        titleRun.fontSize = titleSize;
        if (!titleFont.fontFamily.empty()) {
            titleRun.fontFamily = titleFont.fontFamily;
        }
        block.fontRuns.push_back(std::move(titleRun));
        ApplyBlockOverrides(block, titleFont);
        block.anchorY = titleFont.anchorY;

        if (isFirstTextBlock && titleText.empty()) {
            titleText = TrimWide(block.text);
        }

        TrimAnchoredBlockWhitespace(block);
        if (isFirstTextBlock) {
            EnsureSingleTrailingNewline(block);
        }

        if (!authorPart.empty()) {
            RichTextBlock authorBlock;
            authorBlock.type = BlockType::Text;
            authorBlock.alignment = block.alignment;
            authorBlock.text = std::move(authorPart);

            FontRun authorRun;
            authorRun.start = 0;
            authorRun.length = authorBlock.text.size();
            authorRun.fontSize = authorSize;
            if (!authorFont.fontFamily.empty()) {
                authorRun.fontFamily = authorFont.fontFamily;
            }
            authorBlock.fontRuns.push_back(std::move(authorRun));
            ApplyBlockOverrides(authorBlock, authorFont);
            authorBlock.anchorY = authorFont.anchorY;
            TrimAnchoredBlockWhitespace(authorBlock);

            sec.blocks.insert(sec.blocks.begin() + (blockIndex + 1), std::move(authorBlock));
            ++insertedBlocks;

            if (authorText.empty()) {
                authorText = TrimWide(sec.blocks[blockIndex + 1].text);
            }
        }
    }

    for (auto& block : sec.blocks) {
        if (block.type == BlockType::Image) {
            block.anchorY = imageAnchorY;
        }
    }

    {
        std::wostringstream msg;
        msg << L"Title page detected"
            << L" | Title: \"" << titleText << L"\""
            << L" | Author: " << (authorText.empty() ? L"(none)" : (L"\"" + authorText + L"\""))
            << L" | titleSize=" << titleSize << L" authorSize=" << authorSize;
        log::DebugW("PAGEGEN", msg.str());
    }
}

void ApplySpellFontOverrides(std::vector<SectionSpec>& sections,
    const SpellTextOverride& titleFont,
    const SpellTextOverride& incantationFont,
    const SpellTextOverride& scriptFont,
    float fontSizeMultiplier)
{
    const std::wstring titleFamily = ResolveSpellFamily(titleFont, L"$spelltitlefont");
    const std::wstring incantationFamily = ResolveSpellFamily(incantationFont, L"$spellincantationfont");
    const std::wstring scriptFamily = ResolveSpellFamily(scriptFont, L"$spellscriptfont");

    int textIndex = 0;
    for (auto& sec : sections) {
        for (auto& block : sec.blocks) {
            if (block.type != BlockType::Text) {
                continue;
            }

            const auto isEmpty = std::all_of(block.text.begin(), block.text.end(),
                [](wchar_t ch) { return std::iswspace(ch) != 0; });
            if (isEmpty) {
                continue;
            }

            if (textIndex == 0) {
                ApplySpellTextOverride(block, titleFont, fontSizeMultiplier, titleFamily);
            } else if (textIndex == 1) {
                ApplySpellTextOverride(block, incantationFont, fontSizeMultiplier, incantationFamily);
            } else if (textIndex == 2) {
                ApplySpellTextOverride(block, scriptFont, fontSizeMultiplier, scriptFamily);
            }
            ++textIndex;
        }
    }
}

}
