#pragma once

#include <string>
#include <vector>

#include "pagegen_types.h"
#include "pagegen_preset.h"

namespace ir::pagegen {

struct TitleFontOverride {
    std::wstring fontFilePath;
    std::wstring fontFamily;
    float fontSize = 0.0f;
    bool hasLineSpacingMul = false;
    float lineSpacingMul = 0.0f;
    bool hasBaselineMul = false;
    float baselineMul = 0.0f;
    bool hasWordSpacing = false;
    float wordSpacing = 0.0f;
    bool hasCharacterSpacing = false;
    float characterSpacing = 0.0f;
    bool hasFontColor = false;
    float textR = 0.08f;
    float textG = 0.08f;
    float textB = 0.07f;
    float textA = 0.94f;
    bool hasFontBoldSim = false;
    float fontBoldSim = 0.0f;
    float anchorY = -1.0f;
};

struct SpellTextOverride {
    TitleFontOverride font;
    bool hasAlignment = false;
    PageAlignment alignment = PageAlignment::Left;
};

void RegisterTitleFontFaces(PageLayoutPreset& preset,
    const TitleFontOverride& titleFont,
    const TitleFontOverride& authorFont);

void RegisterSpellFontFaces(PageLayoutPreset& preset,
    const SpellTextOverride& titleFont,
    const SpellTextOverride& incantationFont,
    const SpellTextOverride& scriptFont);

void ApplyTitlePageFontOverrides(std::vector<SectionSpec>& sections,
    const TitleFontOverride& titleFont,
    const TitleFontOverride& authorFont,
    float fontSizeMultiplier,
    float imageAnchorY = -1.0f,
    float imageScale = 0.0f);

void ApplySpellFontOverrides(std::vector<SectionSpec>& sections,
    const SpellTextOverride& titleFont,
    const SpellTextOverride& incantationFont,
    const SpellTextOverride& scriptFont,
    float fontSizeMultiplier);


}
