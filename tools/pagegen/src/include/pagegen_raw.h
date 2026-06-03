#pragma once

#include <optional>
#include <string>

#include "pagegen_config.h"
#include "pagegen_spell.h"
#include "pagegen_types.h"

namespace ir::pagegen {

struct RawTextContext {
    bool isSpellBook = false;
    std::wstring spellTitle;
    std::wstring fallbackDescription;
    std::optional<SpellText> incantationOverride;
};

struct RawTextResult {
    std::wstring transformedText;
    bool usedSpellTemplate = false;
    bool incantationFound = false;
};

RawTextResult TransformRawBookText(std::wstring_view rawBookText,
    const PageGenConfig& cfg,
    const RawTextContext& context);

bool IsLikelySpellTemplate(std::wstring_view text);

}