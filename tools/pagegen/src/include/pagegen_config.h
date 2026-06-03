#pragma once

#include <string>

#include "pagegen_dds.h"
#include "pagegen_preset.h"
#include "pagegen_title.h"
#include "pagegen_types.h"

namespace ir::pagegen {

enum class PageGenMode
{
    Book,
    Note,
};

struct PageGenConfig {
    PageLayoutPreset preset{};
    RenderOptions renderOptions{};
    std::wstring basePagePath;
    std::wstring baseLeftPath;
    std::wstring baseRightPath;
    std::wstring interfaceResourcesPath;
    int baseOffsetX = 0;
    int baseOffsetY = 0;
    bool centerContent = false;
    std::wstring outputDir;
    std::wstring outputPattern = L"page%u.dds";
    int outputIndexBase = 1;
    DdsCompression outputCompression = DdsCompression::BC3;
    bool outputEnableAlpha = false;
    bool outputGenerateMips = true;
    bool enableMultithreading = true;
    TitleFontOverride titleFont{ L"", L"", 48.0f };
    TitleFontOverride authorFont{ L"", L"", 32.0f };
    SpellTextOverride spellTitle{};
    SpellTextOverride spellIncantation{};
    SpellTextOverride spellScript{};
};

bool LoadPageGenConfigFromIni(const std::wstring& path, PageGenConfig& outConfig,
    PageGenMode modeOverride = PageGenMode::Book, bool overrideMode = false);

}
