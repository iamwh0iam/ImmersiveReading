#pragma once

#include "PCH.h"

#include "ActiveBookDetector.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "pagegen_dds.h"

namespace immersive_reading
{
    struct PageGenSettings
    {
        struct FontOverride
        {
            std::wstring filePath;
            std::wstring family;
            bool hasLineSpacingMul = false;
            float lineSpacingMul = 0.0f;
            bool hasWordSpacing = false;
            float wordSpacing = 0.0f;
            bool hasCharacterSpacing = false;
            float characterSpacing = 0.0f;
            bool usesDefaultFontFace = false;
        };

        std::wstring outputDirRelative = L"textures\\ImmersiveReading\\pages";
        std::wstring basePagePath = L"textures\\ImmersiveReading\\page.dds";
        int baseOffsetX = 0;
        int baseOffsetY = 0;
        bool centerContent = false;
        float pageWidth = 762.0f;
        float pageHeight = 1024.0f;
        float marginL_L = 60.0f;
        float marginR_L = 60.0f;
        float marginL_R = 80.0f;
        float marginR_R = 80.0f;
        float marginLeft = 0.0f;
        float marginRight = 0.0f;
        float marginTop = 50.0f;
        float marginBottom = 70.0f;
        std::wstring fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Gaelic.ttf";
        std::wstring fontFamily;
        std::wstring defaultFontFilePath;
        std::wstring defaultFontFamily;
        float fontSize = 46.0f;
        float fontSizeMultiplier = 1.0f;
        std::unordered_map<std::wstring, FontOverride> fontOverrides;
        float characterSpacing = 0.0f;
        float wordSpacing = 0.0f;
        float lineSpacingMul = 1.0f;
        float baselineMul = 0.78f;
        float textR = 0.08f;
        float textG = 0.08f;
        float textB = 0.07f;
        float textA = 0.94f;
        float fontBoldSim = 0.0f;
        float edgeNoiseMax = 0.0f;
        float edgeNoiseWordVar = 0.0f;
        float lineJitterYMin = 0.0f;
        float lineJitterYMax = 0.0f;
        float lineJitterXMin = 0.0f;
        float lineJitterXMax = 0.0f;
        bool handwriteEnable = false;
        float handwriteIntensity = 1.0f;
        float characterJitterY = 0.0f;
        float characterJitterX = 0.0f;
        std::uint32_t handwriteSeed = 1337u;
        bool debugBorders = false;
        ir::pagegen::DdsCompression compression = ir::pagegen::DdsCompression::BC3;
        bool enableAlpha = false;
        bool generateMips = true;
        bool enableMultithreading = true;
        bool debugBookText = false;
        bool preferResourceForBasePage = false;

        struct TitleFontSettings
        {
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

        struct SpellTextSettings
        {
            TitleFontSettings font;
            bool hasAlignment = false;
            ir::pagegen::PageAlignment alignment = ir::pagegen::PageAlignment::Left;
        };

        TitleFontSettings titleFont{
            L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Gaelic.ttf",
            L"",
            48.0f
        };
        TitleFontSettings authorFont{
            L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Gaelic.ttf",
            L"",
            32.0f
        };

        SpellTextSettings spellTitle{};
        SpellTextSettings spellIncantation{};
        SpellTextSettings spellScript{};

        float titlePageImageY = -1.0f;
        float titlePageImageScale = 0.0f;
    };

    struct BookRenderResult
    {
        bool success = false;
        std::size_t totalPages = 0;
        std::size_t generatedPages = 0;
        bool incantationFound = false;
        std::vector<std::string> relativePaths;
        std::string errorMessage;
    };

    struct BookRenderRequest
    {
        int firstPage = 1;
        int pageCount = 0;
    };

    class BookPageGen
    {
    public:
        static bool EnsureCOMInitialized();
        BookRenderResult GeneratePages(const ActiveBookInfo& info,
            const std::string& bookTextUtf8,
            const PageGenSettings& settings,
            const std::filesystem::path& dataDir,
            const BookRenderRequest& request = {}) const;

        static std::string MakeEdidKey(const ActiveBookInfo& info);
        static std::filesystem::path GetOutputDir(const ActiveBookInfo& info,
            const PageGenSettings& settings);
    };
}
