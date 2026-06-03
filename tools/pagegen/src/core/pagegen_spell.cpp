#include "pagegen_spell.h"

#include "pagegen_log.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <string_view>

namespace ir::pagegen {
namespace {
    std::wstring TrimWide(std::wstring_view text)
    {
        size_t start = 0;
        size_t end = text.size();
        while (start < end && std::iswspace(text[start])) {
            ++start;
        }
        while (end > start && std::iswspace(text[end - 1])) {
            --end;
        }
        return std::wstring(text.substr(start, end - start));
    }

    std::wstring CollapseSpaces(std::wstring_view text)
    {
        std::wstring out;
        out.reserve(text.size());
        bool inSpace = false;
        for (wchar_t ch : text) {
            if (std::iswspace(ch)) {
                if (!inSpace) {
                    out.push_back(L' ');
                    inSpace = true;
                }
            } else {
                out.push_back(ch);
                inSpace = false;
            }
        }
        return TrimWide(out);
    }

    std::wstring StripTagsWide(std::wstring_view text)
    {
        std::wstring out;
        out.reserve(text.size());
        bool inTag = false;
        for (wchar_t ch : text) {
            if (ch == L'<') {
                inTag = true;
                continue;
            }
            if (ch == L'>') {
                inTag = false;
                continue;
            }
            if (!inTag) {
                out.push_back(ch);
            }
        }
        return out;
    }

    std::wstring ExtractSpellTitle(std::wstring_view key)
    {
        std::wstring title = TrimWide(key);
        size_t hash = title.find(L'#');
        if (hash != std::wstring::npos) {
            title = TrimWide(title.substr(0, hash));
        }

        if (!title.empty()) {
            const size_t maxPrefix = std::min<size_t>(title.size(), 4);
            bool hasPrefix = true;
            if (maxPrefix >= 3) {
                if (std::towlower(title[0]) != L'd' || std::towlower(title[1]) != L'l' ||
                    std::towlower(title[2]) != L'c') {
                    hasPrefix = false;
                } else if (maxPrefix == 3) {
                    hasPrefix = false;
                }
            } else {
                hasPrefix = false;
            }
            if (hasPrefix) {
                size_t pos = 0;
                while (pos < title.size() && title[pos] != L'_') {
                    ++pos;
                }
                if (pos < title.size()) {
                    size_t next = pos + 1;
                    if (next + 2 < title.size()) {
                        bool isUpper = true;
                        for (size_t i = 0; i < 3 && next + i < title.size(); ++i) {
                            if (title[next + i] < L'A' || title[next + i] > L'Z') {
                                isUpper = false;
                                break;
                            }
                        }
                        if (isUpper) {
                            title = title.substr(next + 3);
                            title = TrimWide(title);
                            if (!title.empty() && title.front() == L'_') {
                                title.erase(0, 1);
                            }
                        }
                    }
                }
            }
        }

        std::wstring out;
        out.reserve(title.size());
        bool newWord = true;
        for (wchar_t ch : title) {
            if (ch == L'_') {
                out.push_back(L' ');
                newWord = true;
                continue;
            }
            if (newWord) {
                out.push_back(static_cast<wchar_t>(std::towupper(ch)));
                newWord = false;
            } else {
                out.push_back(static_cast<wchar_t>(std::towlower(ch)));
            }
        }
        return TrimWide(out);
    }

    std::wstring ExtractQuotedText(std::wstring_view text)
    {
        const size_t first = text.find(L'"');
        if (first == std::wstring::npos) {
            return {};
        }
        const size_t second = text.find(L'"', first + 1);
        if (second == std::wstring::npos) {
            return {};
        }
        return std::wstring(text.substr(first, second - first + 1));
    }

    std::wstring_view TrimView(std::wstring_view text)
    {
        while (!text.empty() && std::iswspace(text.front())) {
            text.remove_prefix(1);
        }
        while (!text.empty() && std::iswspace(text.back())) {
            text.remove_suffix(1);
        }
        return text;
    }

    bool IsHexChar(wchar_t ch)
    {
        return (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
    }

    std::wstring NormalizeIncantationKey(std::wstring_view text)
    {
        std::wstring trimmed = TrimWide(text);
        if (trimmed.size() >= 2 && trimmed[0] == L'0' && (trimmed[1] == L'x' || trimmed[1] == L'X')) {
            trimmed = TrimWide(trimmed.substr(2));
        }
        std::wstring lower;
        lower.reserve(trimmed.size());
        for (wchar_t ch : trimmed) {
            lower.push_back(static_cast<wchar_t>(std::towlower(ch)));
        }
        const bool allHex = !lower.empty() && std::all_of(lower.begin(), lower.end(), IsHexChar);
        if (allHex && lower.size() < 8) {
            lower.insert(lower.begin(), 8 - lower.size(), L'0');
        }
        return lower;
    }

    std::optional<std::pair<std::wstring, std::wstring>> ParseIncantationLine(const std::wstring& line)
    {
        const auto trimmed = TrimWide(line);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        if (trimmed[0] == L'#' || trimmed[0] == L';') {
            return std::nullopt;
        }
        const auto firstSep = trimmed.find(L'|');
        if (firstSep == std::wstring::npos) {
            return std::nullopt;
        }
        std::wstring key = TrimWide(trimmed.substr(0, firstSep));
        const auto secondSep = trimmed.find(L'|', firstSep + 1);
        const auto valueEnd = (secondSep == std::wstring::npos) ? trimmed.size() : secondSep;
        std::wstring value = TrimWide(trimmed.substr(firstSep + 1, valueEnd - firstSep - 1));
        if (key.empty() || value.empty()) {
            return std::nullopt;
        }
        return std::make_pair(std::move(key), std::move(value));
    }

    std::wstring ExtractFormIdFromComment(std::wstring_view line)
    {
        const auto pos = line.find(L"[FormID:");
        if (pos == std::wstring_view::npos) {
            return {};
        }
        auto tail = line.substr(pos + 8);
        const auto end = tail.find(L']');
        if (end == std::wstring_view::npos) {
            return {};
        }
        return NormalizeIncantationKey(tail.substr(0, end));
    }

    std::wstring AlignToString(PageAlignment alignment)
    {
        switch (alignment) {
        case PageAlignment::Right:
            return L"right";
        case PageAlignment::Center:
            return L"center";
        default:
            return L"left";
        }
    }

    void AppendParagraph(std::wstring& out, PageAlignment alignment, std::wstring_view faceToken, float size,
        std::wstring_view text)
    {
        out += L"<p align='" + AlignToString(alignment) + L"'>";
        out += L"<font face='" + std::wstring(faceToken) + L"'><font size='" +
            std::to_wstring(static_cast<int>(size)) + L"'>";
        out += std::wstring(text);
        out += L"</p>";
    }

    float ResolveFontSize(const SpellTextOverride& font, float fallback)
    {
        return font.font.fontSize > 0.0f ? font.font.fontSize : fallback;
    }
}

void SpellIncantationDb::EnsureInitialized(const std::filesystem::path& dataDir)
{
    if (initialized_) {
        return;
    }
    initialized_ = true;
    LoadSpellIncantationFiles(dataDir);
}

bool SpellIncantationDb::IsModAvailable() const
{
    return modAvailable_;
}

std::size_t SpellIncantationDb::GetFilesCount() const
{
    return filesLoaded_;
}

std::optional<SpellText> SpellIncantationDb::FindSpellText(std::wstring_view spellEditorId) const
{
    if (spellEditorId.empty()) {
        return std::nullopt;
    }
    const auto key = NormalizeIncantationKey(spellEditorId);
    const auto it = incantations_.find(key);
    if (it == incantations_.end()) {
        return std::nullopt;
    }
    return it->second;
}

void SpellIncantationDb::LoadSpellIncantationFiles(const std::filesystem::path& dataDir)
{
    incantations_.clear();
    modAvailable_ = false;

    if (dataDir.empty()) {
        return;
    }

    std::error_code ec;
    if (!std::filesystem::exists(dataDir, ec)) {
        return;
    }

    filesLoaded_ = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dataDir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto& path = entry.path();
        auto filename = path.filename().wstring();
        const auto suffix = L"desc.ini";
        if (filename.size() < 8) {
            continue;
        }
        std::wstring lower;
        lower.reserve(filename.size());
        for (wchar_t ch : filename) {
            lower.push_back(static_cast<wchar_t>(std::towlower(ch)));
        }
        if (lower.size() < 8 || lower.substr(lower.size() - 8) != suffix) {
            continue;
        }

        modAvailable_ = true;
        std::wifstream file(path);
        if (!file.is_open()) {
            continue;
        }

        std::wstring line;
        bool firstLine = true;
        std::wstring pendingFormId;
        while (std::getline(file, line)) {
            if (firstLine) {
                firstLine = false;
                if (line.size() >= 1 && line[0] == 0xFEFF) {
                    line.erase(0, 1);
                }
            }
            const auto trimmed = TrimWide(line);
            if (!trimmed.empty() && (trimmed[0] == L'#' || trimmed[0] == L';')) {
                const auto formId = ExtractFormIdFromComment(trimmed);
                if (!formId.empty()) {
                    pendingFormId = formId;
                }
                continue;
            }

            const auto parsed = ParseIncantationLine(line);
            if (!parsed) {
                continue;
            }
            auto [key, value] = *parsed;
            SpellText text;
            const auto firstQuote = value.find(L'"');
            if (firstQuote != std::wstring::npos) {
                const auto secondQuote = value.find(L'"', firstQuote + 1);
                if (secondQuote != std::wstring::npos) {
                    const auto scriptPart = value.substr(firstQuote, secondQuote - firstQuote + 1);
                    text.incantationText = TrimWide(scriptPart);
                    text.incantationScript = TrimWide(StripTagsWide(value.substr(0, firstQuote)));
                } else {
                    text.incantationScript = TrimWide(StripTagsWide(value));
                }
            } else {
                text.incantationScript = TrimWide(StripTagsWide(value));
            }

            if (text.incantationText.empty()) {
                text.incantationText = text.incantationScript;
            }

            const auto normalizedKey = NormalizeIncantationKey(key);
            incantations_.insert_or_assign(normalizedKey, text);
            if (!pendingFormId.empty() && pendingFormId != normalizedKey) {
                incantations_.insert_or_assign(pendingFormId, text);
            }
            pendingFormId.clear();
        }
        ++filesLoaded_;
    }
}

SpellTemplate BuildSpellTemplateFromIncantation(std::wstring_view title,
    const SpellText& incantation,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options)
{
    SpellTemplate out;
    out.title = std::wstring(title);
    out.incantation = incantation.incantationText;
    out.script = incantation.incantationScript;

    const auto titleAlign = styles.title.hasAlignment ? styles.title.alignment : PageAlignment::Center;
    const auto incantationAlign = styles.incantation.hasAlignment ? styles.incantation.alignment : PageAlignment::Left;
    const auto scriptAlign = styles.script.hasAlignment ? styles.script.alignment : PageAlignment::Center;

    const float titleSize = ResolveFontSize(styles.title, 64.0f);
    const float incantationSize = ResolveFontSize(styles.incantation, 32.0f);
    const float scriptSize = ResolveFontSize(styles.script, 48.0f);

    std::wstring result;
    result.reserve(256 + out.title.size() + out.incantation.size() + out.script.size());
    if (options.prependPageBreak) {
        result += L"";
    }
    AppendParagraph(result, titleAlign, L"$SpellTitleFont", titleSize, out.title);
    result += L"\n";
    AppendParagraph(result, incantationAlign, L"$SpellIncantationFont", incantationSize, out.incantation);
    if (options.insertPageBreakBetween) {
        result += L"\n\n\n\n[pagebreak]\n\n\n\n";
    } else {
        result += L"\n\n\n";
    }
    AppendParagraph(result, scriptAlign, L"$SpellScriptFont", scriptSize, out.script);
    out.templateText = std::move(result);
    return out;
}

SpellTemplate BuildSpellTemplateFallbackTitle(std::wstring_view title,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options)
{
    SpellText text{};
    text.incantationText = std::wstring(title);
    text.incantationScript = std::wstring(title);
    return BuildSpellTemplateFromIncantation(title, text, styles, options);
}

SpellTemplate BuildSpellTemplateFallbackFromDescription(std::wstring_view rawDescription,
    std::wstring_view fallbackTitle,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options)
{
    std::wstring title = TrimWide(StripTagsWide(rawDescription));
    const auto lineEnd = title.find_first_of(L"\r\n");
    if (lineEnd != std::wstring::npos) {
        title = TrimWide(title.substr(0, lineEnd));
    }
    if (title.empty()) {
        title = std::wstring(fallbackTitle);
    }
    return BuildSpellTemplateFallbackTitle(title, styles, options);
}

SpellTemplate BuildSpellTemplateFromRawLine(std::wstring_view rawLine,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options)
{
    SpellTemplate out;
    std::wstring line = TrimWide(rawLine);
    if (line.empty()) {
        out.templateText = std::wstring(rawLine);
        return out;
    }

    const size_t firstSep = line.find(L'|');
    if (firstSep == std::wstring::npos) {
        out.templateText = std::wstring(rawLine);
        return out;
    }
    const size_t secondSep = line.find(L'|', firstSep + 1);
    const size_t valueEnd = (secondSep == std::wstring::npos) ? line.size() : secondSep;

    std::wstring key = TrimWide(line.substr(0, firstSep));
    std::wstring value = TrimWide(line.substr(firstSep + 1, valueEnd - firstSep - 1));

    if (key.empty() || value.empty()) {
        out.templateText = std::wstring(rawLine);
        return out;
    }

    std::wstring title = ExtractSpellTitle(key);
    if (title.empty()) {
        title = key;
    }

    std::wstring incantationText = ExtractQuotedText(value);
    std::wstring scriptText;
    {
        const size_t quotePos = value.find(L'"');
        std::wstring scriptPart = (quotePos == std::wstring::npos) ? value : value.substr(0, quotePos);
        scriptText = StripTagsWide(scriptPart);
        scriptText = CollapseSpaces(scriptText);
        scriptText = TrimWide(scriptText);
    }

    if (incantationText.empty()) {
        incantationText = scriptText;
    }

    SpellText incantation{ incantationText, scriptText };
    out = BuildSpellTemplateFromIncantation(title, incantation, styles, options);
    return out;
}

bool ContainsSpellMarkers(std::wstring_view text)
{
    return text.find(L"$MageScriptFont") != std::wstring::npos ||
        text.find(L"$spellscriptfont") != std::wstring::npos ||
        text.find(L"$spelltitlefont") != std::wstring::npos ||
        text.find(L"$spellincantationfont") != std::wstring::npos;
}

}