#include "pagegen_raw.h"

#include <algorithm>
#include <cwctype>
#include <sstream>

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

    bool IsOnlyWhitespace(std::wstring_view text)
    {
        for (wchar_t ch : text) {
            if (!std::iswspace(ch)) {
                return false;
            }
        }
        return true;
    }

    SpellTextStyles BuildSpellStyles(const PageGenConfig& cfg)
    {
        SpellTextStyles styles;
        styles.title = cfg.spellTitle;
        styles.incantation = cfg.spellIncantation;
        styles.script = cfg.spellScript;
        return styles;
    }
}

RawTextResult TransformRawBookText(std::wstring_view rawBookText,
    const PageGenConfig& cfg,
    const RawTextContext& context)
{
    RawTextResult result;
    const std::wstring raw = std::wstring(rawBookText);
    if (raw.empty()) {
        result.transformedText.clear();
        return result;
    }

    if (!context.isSpellBook) {
        result.transformedText = raw;
        return result;
    }

    const SpellTextStyles styles = BuildSpellStyles(cfg);
    SpellTemplateOptions options{};
    options.prependPageBreak = false;
    options.insertPageBreakBetween = true;

    if (context.incantationOverride.has_value()) {
        auto templ = BuildSpellTemplateFromIncantation(
            context.spellTitle,
            *context.incantationOverride,
            styles,
            options);
        result.transformedText = std::move(templ.templateText);
        result.usedSpellTemplate = true;
        result.incantationFound = true;
        return result;
    }

    if (!context.fallbackDescription.empty()) {
        auto templ = BuildSpellTemplateFallbackFromDescription(context.fallbackDescription,
            context.spellTitle, styles, options);
        result.transformedText = std::move(templ.templateText);
        result.usedSpellTemplate = true;
        return result;
    }

    if (!context.spellTitle.empty()) {
        auto templ = BuildSpellTemplateFallbackTitle(context.spellTitle, styles, options);
        result.transformedText = std::move(templ.templateText);
        result.usedSpellTemplate = true;
        return result;
    }

    result.transformedText = raw;
    return result;
}

bool IsLikelySpellTemplate(std::wstring_view text)
{
    if (text.empty()) {
        return false;
    }
    if (ContainsSpellMarkers(text)) {
        return true;
    }
    if (text.find(L'|') != std::wstring::npos) {
        const auto trimmed = TrimWide(text);
        const auto pipePos = trimmed.find(L'|');
        if (pipePos != std::wstring::npos && pipePos > 0 && pipePos + 1 < trimmed.size()) {
            return true;
        }
    }
    return false;
}

}