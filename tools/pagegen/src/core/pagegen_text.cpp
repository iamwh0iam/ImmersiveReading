// Vanilla BOOK text parser.

#include "pagegen_text.h"

#include "pagegen_log.h"
#include "pagegen_string.h"

#include <algorithm>
#include <cctype>
#include <cwchar>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace ir::pagegen {

static bool IEqualsAsciiInsensitive(std::wstring_view a, std::wstring_view b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= L'A' && ca <= L'Z') {
            ca = static_cast<wchar_t>(ca - L'A' + L'a');
        }
        if (cb >= L'A' && cb <= L'Z') {
            cb = static_cast<wchar_t>(cb - L'A' + L'a');
        }
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

static size_t FindAsciiInsensitive(std::wstring_view haystack, std::wstring_view needle, size_t from = 0)
{
    if (needle.empty() || haystack.size() < needle.size() || from >= haystack.size()) {
        return std::wstring::npos;
    }
    for (size_t i = from; i + needle.size() <= haystack.size(); ++i) {
        if (IEqualsAsciiInsensitive(haystack.substr(i, needle.size()), needle)) {
            return i;
        }
    }
    return std::wstring::npos;
}

struct TagInfo {
    std::wstring name;
    bool isClosing = false;
    bool selfClosing = false;
    std::unordered_map<std::wstring, std::wstring> attrs;
};

static std::wstring ToLowerAscii(std::wstring_view s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch >= L'A' && ch <= L'Z') {
            out.push_back(static_cast<wchar_t>(ch - L'A' + L'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

static std::wstring_view TrimView(std::wstring_view s)
{
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'\r' || s.front() == L'\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n')) {
        s.remove_suffix(1);
    }
    return s;
}

static bool ParseTag(std::wstring_view inner, TagInfo& out)
{
    inner = TrimView(inner);
    if (inner.empty()) {
        return false;
    }

    out = TagInfo{};
    if (inner.front() == L'/') {
        out.isClosing = true;
        inner.remove_prefix(1);
        inner = TrimView(inner);
    }

    if (inner.empty()) {
        return false;
    }

    if (inner.back() == L'/') {
        out.selfClosing = true;
        inner.remove_suffix(1);
        inner = TrimView(inner);
    }

    size_t pos = 0;
    while (pos < inner.size() && inner[pos] != L' ' && inner[pos] != L'\t') {
        ++pos;
    }
    out.name = ToLowerAscii(inner.substr(0, pos));
    inner.remove_prefix(pos);

    while (!inner.empty()) {
        inner = TrimView(inner);
        if (inner.empty()) {
            break;
        }

        size_t keyEnd = 0;
        while (keyEnd < inner.size() && inner[keyEnd] != L'=' && inner[keyEnd] != L' ' && inner[keyEnd] != L'\t') {
            ++keyEnd;
        }
        if (keyEnd == 0) {
            break;
        }

        std::wstring key = ToLowerAscii(inner.substr(0, keyEnd));
        inner.remove_prefix(keyEnd);
        inner = TrimView(inner);

        std::wstring value;
        if (!inner.empty() && inner.front() == L'=') {
            inner.remove_prefix(1);
            inner = TrimView(inner);
            if (!inner.empty() && (inner.front() == L'\'' || inner.front() == L'\"')) {
                const wchar_t quote = inner.front();
                inner.remove_prefix(1);
                size_t end = inner.find(quote);
                if (end != std::wstring::npos) {
                    value = std::wstring(inner.substr(0, end));
                    inner.remove_prefix(end + 1);
                } else {
                    value = std::wstring(inner);
                    inner = std::wstring_view{};
                }
            } else {
                size_t end = 0;
                while (end < inner.size() && inner[end] != L' ' && inner[end] != L'\t') {
                    ++end;
                }
                value = std::wstring(inner.substr(0, end));
                inner.remove_prefix(end);
            }
        }

        if (!key.empty()) {
            out.attrs[key] = value;
        }
    }

    return !out.name.empty();
}

static bool TryParseFloatAttr(const TagInfo& tag, std::wstring_view key, float& out)
{
    const auto it = tag.attrs.find(std::wstring(key));
    if (it == tag.attrs.end()) {
        return false;
    }
    const std::wstring& s = it->second;
    if (s.empty()) {
        return false;
    }
    wchar_t* end = nullptr;
    const float v = static_cast<float>(std::wcstod(s.c_str(), &end));
    if (!end || end == s.c_str()) {
        return false;
    }
    out = v;
    return true;
}

static PageAlignment ParseAlignmentValue(std::wstring_view value)
{
    const std::wstring v = ToLowerAscii(value);
    if (v == L"center") {
        return PageAlignment::Center;
    }
    if (v == L"right") {
        return PageAlignment::Right;
    }
    return PageAlignment::Left;
}

static std::wstring ResolveFaceFamily(std::wstring_view face, const PageLayoutPreset& preset)
{
    if (face.empty()) {
        return {};
    }

    std::wstring key = ToLowerAscii(face);
    auto findFamily = [&](std::wstring_view token) -> std::wstring {
        for (const auto& entry : preset.fontFaces) {
            if (IEqualsAsciiInsensitive(entry.faceToken, token)) {
                return entry.fontFamily;
            }
        }
        return {};
    };

    if (const std::wstring direct = findFamily(key); !direct.empty()) {
        return direct;
    }
    if (IEqualsAsciiInsensitive(key, L"$magescriptfont")) {
        if (const std::wstring alt = findFamily(L"$skyrimbooks_magescriptfont"); !alt.empty()) {
            return alt;
        }
    }
    if (IEqualsAsciiInsensitive(key, L"$everywherefont")) {
        if (!preset.defaultFontFamily.empty()) {
            return preset.defaultFontFamily;
        }
        if (!preset.fontFamily.empty()) {
            return preset.fontFamily;
        }
    }
    return {};
}

static std::wstring ResolveSpacingFaceToken(std::wstring_view face, const PageLayoutPreset& preset)
{
    if (face.empty()) {
        return {};
    }

    const std::wstring key = ToLowerAscii(face);
    for (const auto& entry : preset.fontFaces) {
        if (IEqualsAsciiInsensitive(entry.faceToken, key)) {
            return entry.usesDefaultFontFace ? L"$defaultfont" : key;
        }
    }
    return key;
}

struct TextStyle {
    float fontSize = 0.0f;
    std::wstring fontFamily;
    std::wstring faceToken;
};

static void AppendTextRun(RichTextBlock& block, std::wstring_view text,
    const TextStyle& style, const TextStyle& defaultStyle)
{
    if (text.empty()) {
        return;
    }

    const size_t start = block.text.size();
    block.text.append(text);

    FontRun run{};
    if (style.fontSize > 0.0f && style.fontSize != defaultStyle.fontSize) {
        run.fontSize = style.fontSize;
    }
    if (!style.fontFamily.empty() && style.fontFamily != defaultStyle.fontFamily) {
        run.fontFamily = style.fontFamily;
    }
    if (!style.faceToken.empty()) {
        run.faceToken = style.faceToken;
    }
    if (run.fontSize == 0.0f && run.fontFamily.empty() && run.faceToken.empty()) {
        return;
    }

    run.start = start;
    run.length = text.size();

    if (!block.fontRuns.empty()) {
        FontRun& last = block.fontRuns.back();
        if (last.start + last.length == run.start &&
            last.fontSize == run.fontSize &&
            last.fontFamily == run.fontFamily &&
            last.faceToken == run.faceToken) {
            last.length += run.length;
            return;
        }
    }

    block.fontRuns.push_back(std::move(run));
}

static const PageLayoutPreset::FontFaceOverride* FindFontFaceOverride(std::wstring_view token, const PageLayoutPreset& preset)
{
    if (token.empty()) {
        return nullptr;
    }
    for (const auto& face : preset.fontFaces) {
        if (IEqualsAsciiInsensitive(face.faceToken, token)) {
            return &face;
        }
    }
    return nullptr;
}

static bool IsBlockWhitespace(wchar_t ch)
{
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' || ch == static_cast<wchar_t>(0xFFFC);
}

static std::wstring GetUniformFaceTokenForBlock(const RichTextBlock& block)
{
    std::wstring token;
    for (size_t i = 0; i < block.text.size(); ++i) {
        if (IsBlockWhitespace(block.text[i])) {
            continue;
        }

        const FontRun* matchedRun = nullptr;
        for (const auto& run : block.fontRuns) {
            if (!run.faceToken.empty() && i >= run.start && i < run.start + run.length) {
                matchedRun = &run;
                break;
            }
        }
        if (!matchedRun) {
            return {};
        }

        if (token.empty()) {
            token = matchedRun->faceToken;
        } else if (!IEqualsAsciiInsensitive(token, matchedRun->faceToken)) {
            return {};
        }
    }
    return token;
}

static void ApplyBlockFontFaceSpacing(RichTextBlock& block, const PageLayoutPreset& preset)
{
    const std::wstring token = GetUniformFaceTokenForBlock(block);
    const auto* face = FindFontFaceOverride(token, preset);
    if (!face) {
        return;
    }
    if (face->hasLineSpacingMul && face->lineSpacingMul > 0.0f) {
        block.hasLineSpacingMulOverride = true;
        block.lineSpacingMulOverride = face->lineSpacingMul;
    }
    if (face->hasWordSpacing) {
        block.hasWordSpacingOverride = true;
        block.wordSpacingOverride = face->wordSpacing;
    }
    if (face->hasCharacterSpacing) {
        block.hasCharacterSpacingOverride = true;
        block.characterSpacingOverride = face->characterSpacing;
    }
}

std::vector<SectionSpec> ParseVanillaBookSections(const std::wstring& rawBookText, const PageLayoutPreset& preset)
{
    std::wstring normalized = rawBookText;
    NormalizeNewlinesInPlace(normalized);

    std::vector<SectionSpec> sections;
    size_t imageCount = 0;
    std::unordered_map<std::wstring, std::wstring> usedFaceTokens;

    // Split on [pagebreak] (case-insensitive).
    const std::wstring_view marker = L"[pagebreak]";
    size_t start = 0;
    while (start <= normalized.size()) {
        size_t pos = FindAsciiInsensitive(std::wstring_view(normalized), marker, start);
        const size_t end = (pos == std::wstring::npos) ? normalized.size() : pos;

        std::wstring chunk = normalized.substr(start, end - start);

        {
            const size_t first = chunk.find_first_not_of(L" \t\r\n");
            if (first != std::wstring::npos) {
                chunk.erase(0, first);
            } else {
                chunk.clear();
            }
        }

        const bool hasLeadingPageBreak = (start > 0);
        const bool hasTrailingPageBreak = (pos != std::wstring::npos);

        SectionSpec sec;
        sec.hasDropCap = false;
        sec.dropCapPath.clear();
        sec.hasLeadingPageBreak = hasLeadingPageBreak;
        sec.hasTrailingPageBreak = hasTrailingPageBreak;

        const float mul = (preset.fontSizeMultiplier > 0.0f) ? preset.fontSizeMultiplier : 1.0f;
        const float defaultSize = preset.fontSize * mul;
        TextStyle defaultStyle{ defaultSize, preset.defaultFontFamily.empty() ? preset.fontFamily : preset.defaultFontFamily, L"" };

        std::vector<PageAlignment> alignStack;
        alignStack.push_back(PageAlignment::Left);

        std::vector<TextStyle> styleStack;
        styleStack.push_back(defaultStyle);

        RichTextBlock current;
        current.alignment = alignStack.back();

        auto flushBlock = [&]() {
            if (!current.text.empty() || !current.images.empty()) {
                ApplyBlockFontFaceSpacing(current, preset);
                sec.blocks.push_back(std::move(current));
                current = RichTextBlock{};
            }
            current.alignment = alignStack.back();
        };

        for (size_t i = 0; i < chunk.size();) {
            if (chunk[i] != L'<') {
                const size_t next = chunk.find(L'<', i);
                const size_t endPos = (next == std::wstring::npos) ? chunk.size() : next;
                AppendTextRun(current, std::wstring_view(chunk).substr(i, endPos - i), styleStack.back(), defaultStyle);
                i = endPos;
                continue;
            }

            const size_t gt = chunk.find(L'>', i + 1);
            if (gt == std::wstring::npos) {
                AppendTextRun(current, std::wstring_view(chunk).substr(i), styleStack.back(), defaultStyle);
                break;
            }

            TagInfo tag;
            if (!ParseTag(std::wstring_view(chunk).substr(i + 1, gt - i - 1), tag)) {
                i = gt + 1;
                continue;
            }

            if (tag.name == L"br") {
                AppendTextRun(current, L"\n", styleStack.back(), defaultStyle);
                i = gt + 1;
                continue;
            }

            if (tag.name == L"p" || tag.name == L"div") {
                if (tag.isClosing) {
                    if (alignStack.size() > 1) {
                        alignStack.pop_back();
                    }
                    flushBlock();
                } else {
                    PageAlignment nextAlign = alignStack.back();
                    const auto it = tag.attrs.find(L"align");
                    if (it != tag.attrs.end()) {
                        nextAlign = ParseAlignmentValue(it->second);
                    }
                    alignStack.push_back(nextAlign);
                    flushBlock();
                }
                i = gt + 1;
                continue;
            }

            if (tag.name == L"font") {
                if (tag.isClosing) {
                    if (styleStack.size() > 1) {
                        styleStack.pop_back();
                    }
                } else {
                    TextStyle next = styleStack.back();
                    float size = 0.0f;
                    if (TryParseFloatAttr(tag, L"size", size)) {
                        next.fontSize = std::max(size * mul, defaultSize);
                    }
                    const auto it = tag.attrs.find(L"face");
                    if (it != tag.attrs.end()) {
                        const std::wstring face = it->second;
                        const std::wstring faceKey = ResolveSpacingFaceToken(face, preset);
                        const std::wstring family = ResolveFaceFamily(face, preset);
                        if (!family.empty()) {
                            next.fontFamily = family;
                        }
                        next.faceToken = faceKey;
                        auto [ins, inserted] = usedFaceTokens.emplace(faceKey, family);
                        if (!inserted && ins->second.empty() && !family.empty()) {
                            ins->second = family;
                        }
                    }
                    styleStack.push_back(std::move(next));
                }
                i = gt + 1;
                continue;
            }

            if (tag.name == L"img") {
                std::wstring src;
                const auto it = tag.attrs.find(L"src");
                if (it != tag.attrs.end()) {
                    src = it->second;
                }

                if (!src.empty()) {
                    std::wstring srcLower = ToLowerAscii(src);
                    if (srcLower.rfind(L"img://", 0) == 0) {
                        src = src.substr(6);
                    } else {
                        src.clear();
                    }
                }

                if (!src.empty()) {
                    float width = 0.0f;
                    float height = 0.0f;
                    (void)TryParseFloatAttr(tag, L"width", width);
                    (void)TryParseFloatAttr(tag, L"height", height);

                    const std::wstring srcLower2 = ToLowerAscii(src);
                    const bool isIlluminated =
                        srcLower2.find(L"/interface/books/illuminated_letters/") != std::wstring::npos ||
                        srcLower2.find(L"interface/books/illuminated_letters/") != std::wstring::npos;

                    if (isIlluminated) {
                        const size_t index = current.text.size();
                        current.text.push_back(static_cast<wchar_t>(0xFFFC));
                        current.images.push_back(InlineImage{ index, src, width, height });
                    } else {
                        flushBlock();

                        RichTextBlock imgBlock;
                        imgBlock.type = BlockType::Image;
                        imgBlock.alignment = alignStack.back();
                        imgBlock.imageSrc = src;
                        imgBlock.imageWidth = width;
                        imgBlock.imageHeight = height;
                        sec.blocks.push_back(std::move(imgBlock));

                        current = RichTextBlock{};
                        current.alignment = alignStack.back();
                    }

                    std::wstringstream msg;
                    msg << L"img tag: src='" << src << L"' w=" << width << L" h=" << height
                        << L" illuminated=" << (isIlluminated ? L"yes" : L"no");
                    log::DebugW("PAGEGEN_IMG", msg.str());
                    ++imageCount;
                } else {
                    log::Debug("PAGEGEN_IMG", "img tag skipped: missing or non-img:// src");
                }

                i = gt + 1;
                continue;
            }

            i = gt + 1;
        }

        flushBlock();
        if (sec.blocks.empty()) {
            sec.blocks.push_back(RichTextBlock{});
        }

        sections.push_back(std::move(sec));

        if (pos == std::wstring::npos) {
            break;
        }
        start = pos + marker.size();
    }

    if (sections.empty()) {
        SectionSpec empty{};
        empty.blocks.push_back(RichTextBlock{});
        sections.push_back(std::move(empty));
    }

    {
        std::ostringstream msg;
        msg << "Parsed inline images: " << imageCount;
        log::Debug("PAGEGEN_IMG", msg.str());
    }
    {
        std::ostringstream msg;
        std::size_t imageBlocks = 0;
        std::size_t inlineImages = 0;
        for (const auto& section : sections) {
            for (const auto& block : section.blocks) {
                if (block.type == BlockType::Image) {
                    ++imageBlocks;
                }
                inlineImages += block.images.size();
            }
        }
        msg << "ParseVanillaBookSections: sections=" << sections.size()
            << " imageBlocks=" << imageBlocks
            << " inlineImages=" << inlineImages
            << " imgTags=" << imageCount;
        log::Debug("PAGEGEN", msg.str());
    }
    if (!usedFaceTokens.empty()) {
        std::wstringstream msg;
        msg << L"used face tokens: ";
        bool first = true;
        for (const auto& [token, family] : usedFaceTokens) {
            if (!first) {
                msg << L"; ";
            }
            msg << token;
            if (!family.empty()) {
                msg << L"=" << family;
            } else {
                msg << L"=<missing>";
            }
            first = false;
        }
        log::InfoW("PAGEGEN_FONT", msg.str());
    }
    return sections;
}
}
