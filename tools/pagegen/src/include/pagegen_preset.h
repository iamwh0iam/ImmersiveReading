#pragma once

#include <string>
#include <vector>

namespace ir::pagegen {

struct PageLayoutPreset {
    float pageWidth = 762.0f;
    float pageHeight = 1024.0f;
    float marginL_L = 60.0f;
    float marginR_L = 60.0f;
    float marginL_R = 80.0f;
    float marginR_R = 80.0f;
    float marginTop = 50.0f;
    float marginBottom = 70.0f;
    std::wstring fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Gaelic.ttf";
    std::wstring fontFamily = L"SkyrimBooks_Gaelic";
    std::wstring defaultFontFilePath;
    std::wstring defaultFontFamily;

    struct FontFaceOverride {
        std::wstring faceToken;
        std::wstring fontFilePath;
        std::wstring fontFamily;
        bool hasLineSpacingMul = false;
        float lineSpacingMul = 0.0f;
        bool hasWordSpacing = false;
        float wordSpacing = 0.0f;
        bool hasCharacterSpacing = false;
        float characterSpacing = 0.0f;
        bool usesDefaultFontFace = false;
    };

    std::vector<FontFaceOverride> fontFaces;
    float fontSize = 46.0f;
    float fontSizeMultiplier = 1.0f;
    float lineSpacingMul = 1.0f;
    float baselineMul = 0.78f;
    float tabStopPx = 0.0f;
    float characterSpacing = 0.0f;
    float wordSpacing = 0.0f;
    bool enableDropCap = true;
    float dropCapBoxW = 0.0f;
    float dropCapBoxH = 0.0f;
    float dropCapPadding = 0.0f;
    float illuminatedLetterBottomPadding = 0.0f;
    std::wstring dataDir;
    float titlePageImageY = -1.0f;
    float titlePageImageScale = 0.0f;
};


}
