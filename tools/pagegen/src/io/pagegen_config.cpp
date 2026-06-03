#include "pagegen_config.h"

#include "pagegen_io_utf8.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace ir::pagegen {

static std::wstring Trim(std::wstring s)
{
    auto notSpace = [](wchar_t ch) {
        return ch != L' ' && ch != L'\t' && ch != L'\r' && ch != L'\n';
    };

    while (!s.empty() && !notSpace(s.front())) {
        s.erase(s.begin());
    }
    while (!s.empty() && !notSpace(s.back())) {
        s.pop_back();
    }
    return s;
}

static bool IEquals(std::wstring_view a, std::wstring_view b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        const wchar_t ca = static_cast<wchar_t>(::towlower(a[i]));
        const wchar_t cb = static_cast<wchar_t>(::towlower(b[i]));
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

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

static bool ParseFontSpacingKey(std::wstring_view key, std::wstring& token, std::wstring& property)
{
    const std::wstring lower = ToLowerAscii(key);
    constexpr std::wstring_view prefix = L"font.";
    constexpr std::wstring_view lineSuffix = L".linespacingmul";
    constexpr std::wstring_view wordSuffix = L".wordspacing";
    constexpr std::wstring_view characterSuffix = L".characterspacing";

    if (lower.size() < prefix.size() || lower.compare(0, prefix.size(), prefix.data(), prefix.size()) != 0) {
        return false;
    }

    auto parseWithSuffix = [&](std::wstring_view suffix) {
        if (lower.size() <= prefix.size() + suffix.size()) {
            return false;
        }
        if (lower.compare(lower.size() - suffix.size(), suffix.size(), suffix.data(), suffix.size()) != 0) {
            return false;
        }
        token = lower.substr(prefix.size(), lower.size() - prefix.size() - suffix.size());
        property = std::wstring(suffix.substr(1));
        return !token.empty();
    };

    return parseWithSuffix(lineSuffix) || parseWithSuffix(wordSuffix) || parseWithSuffix(characterSuffix);
}

static std::wstring ResolveFontToken(std::wstring_view raw)
{
    const std::wstring token = ToLowerAscii(Trim(std::wstring(raw)));
    if (token.empty()) {
        return {};
    }
    if (token == L"$magescriptfont") {
        return L"$skyrimbooks_magescriptfont";
    }
    if (token.front() == L'$') {
        return token;
    }
    if (token == L"skyrimbooksfont") {
        return L"$skyrimbooks";
    }
    if (token == L"handwrittenfont") {
        return L"$handwrittenfont";
    }
    if (token == L"handwrittenboldfont") {
        return L"$handwrittenbold";
    }
    if (token == L"defaultfont") {
        return L"$defaultfont";
    }
    if (token == L"daedricfont") {
        return L"$daedricfont";
    }
    if (token == L"dwemerfont") {
        return L"$dwemerfont";
    }
    if (token == L"dragonfont") {
        return L"$dragonfont";
    }
    if (token == L"falmerfont") {
        return L"$falmerfont";
    }
    if (token == L"unreadablefont") {
        return L"$skyrimbooks_unreadablefont";
    }
    if (token == L"magescriptfont") {
        return L"$skyrimbooks_magescriptfont";
    }
    return {};
}

static bool ParseBool(std::wstring_view v, bool& out)
{
    const std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }
    if (IEquals(s, L"1") || IEquals(s, L"true") || IEquals(s, L"yes") || IEquals(s, L"on")) {
        out = true;
        return true;
    }
    if (IEquals(s, L"0") || IEquals(s, L"false") || IEquals(s, L"no") || IEquals(s, L"off")) {
        out = false;
        return true;
    }
    return false;
}

static bool ParseFloat(std::wstring_view v, float& out)
{
    const std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }

    wchar_t* end = nullptr;
    const float f = static_cast<float>(std::wcstod(s.c_str(), &end));
    if (!end || end == s.c_str()) {
        return false;
    }
    out = f;
    return true;
}

static bool ParseFloatPair(std::wstring_view v, float& outA, float& outB)
{
    std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }

    for (wchar_t& ch : s) {
        if (ch == L',' || ch == L';') {
            ch = L' ';
        }
    }

    std::wstringstream ss(s);
    if (!(ss >> outA)) {
        return false;
    }
    if (!(ss >> outB)) {
        return false;
    }
    return true;
}

static bool ParseRgbaString(std::wstring_view v, float& r, float& g, float& b, float& a)
{
    std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }

    const std::wstring lower = ToLowerAscii(s);
    if (lower.rfind(L"rgba(", 0) != 0) {
        return false;
    }
    if (lower.back() != L')') {
        return false;
    }
    s = Trim(s.substr(5, s.size() - 6));

    for (wchar_t& ch : s) {
        if (ch == L',' || ch == L';') {
            ch = L' ';
        }
    }

    std::wstringstream ss(s);
    float vals[4]{};
    for (int i = 0; i < 4; ++i) {
        if (!(ss >> vals[i])) {
            return false;
        }
    }

    r = vals[0];
    g = vals[1];
    b = vals[2];
    a = vals[3];
    if (r > 1.0f || g > 1.0f || b > 1.0f) {
        r /= 255.0f;
        g /= 255.0f;
        b /= 255.0f;
    }
    if (a > 1.0f) {
        a /= 255.0f;
    }
    return true;
}

static bool ParseIntStrict(std::wstring_view v, int& out)
{
    std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }
    size_t start = 0;
    if (s[0] == L'+' || s[0] == L'-') {
        start = 1;
    }
    if (start >= s.size()) {
        return false;
    }
    for (size_t i = start; i < s.size(); ++i) {
        if (s[i] < L'0' || s[i] > L'9') {
            return false;
        }
    }

    wchar_t* end = nullptr;
    const long n = std::wcstol(s.c_str(), &end, 10);
    if (!end || end == s.c_str()) {
        return false;
    }
    out = static_cast<int>(n);
    return true;
}

static bool ParseInt(std::wstring_view v, int& out)
{
    const std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }

    wchar_t* end = nullptr;
    const long n = std::wcstol(s.c_str(), &end, 10);
    if (!end || end == s.c_str()) {
        return false;
    }
    out = static_cast<int>(n);
    return true;
}

static bool ParseCompression(std::wstring_view v, DdsCompression& out)
{
    const std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }

    int iv = 0;
    if (ParseInt(s, iv)) {
        switch (iv) {
        case 0:
            out = DdsCompression::RGBA8;
            return true;
        case 1:
            out = DdsCompression::BC1;
            return true;
        case 2:
            out = DdsCompression::BC3;
            return true;
        case 3:
            out = DdsCompression::BC7;
            return true;
        default:
            return false;
        }
    }

    if (IEquals(s, L"bc7")) {
        out = DdsCompression::BC7;
        return true;
    }
    if (IEquals(s, L"bc3") || IEquals(s, L"dxt5")) {
        out = DdsCompression::BC3;
        return true;
    }
    if (IEquals(s, L"bc1") || IEquals(s, L"dxt1")) {
        out = DdsCompression::BC1;
        return true;
    }
    if (IEquals(s, L"rgba8") || IEquals(s, L"raw") || IEquals(s, L"uncompressed")) {
        out = DdsCompression::RGBA8;
        return true;
    }

    return false;
}

static bool ParseAlignment(std::wstring_view v, PageAlignment& out)
{
    const std::wstring s = Trim(std::wstring(v));
    if (s.empty()) {
        return false;
    }
    if (IEquals(s, L"center")) {
        out = PageAlignment::Center;
        return true;
    }
    if (IEquals(s, L"right")) {
        out = PageAlignment::Right;
        return true;
    }
    if (IEquals(s, L"left")) {
        out = PageAlignment::Left;
        return true;
    }
    return false;
}

static void ApplyFontColorPreset(int preset, TitleFontOverride& settings)
{
    switch (preset) {
    case 1:
        settings.textR = 0.08f;
        settings.textG = 0.08f;
        settings.textB = 0.07f;
        settings.textA = 0.94f;
        settings.hasFontColor = true;
        break;
    case 2:
        settings.textR = 0.17f;
        settings.textG = 0.13f;
        settings.textB = 0.10f;
        settings.textA = 0.90f;
        settings.hasFontColor = true;
        break;
    case 3:
        settings.textR = 0.10f;
        settings.textG = 0.13f;
        settings.textB = 0.22f;
        settings.textA = 0.90f;
        settings.hasFontColor = true;
        break;
    case 4:
        settings.textR = 0.10f;
        settings.textG = 0.20f;
        settings.textB = 0.14f;
        settings.textA = 0.85f;
        settings.hasFontColor = true;
        break;
    case 5:
        settings.textR = 0.30f;
        settings.textG = 0.08f;
        settings.textB = 0.07f;
        settings.textA = 0.90f;
        settings.hasFontColor = true;
        break;
    default:
        break;
    }
}

struct Entry {
    std::wstring section;
    std::wstring key;
    std::wstring value;
};

static void ApplySpellSection(SpellTextOverride& dst, const std::vector<Entry>& entries,
    std::wstring_view section)
{
    for (const auto& entry : entries) {
        if (!IEquals(entry.section, section)) {
            continue;
        }
        if (IEquals(entry.key, L"fontFilePath")) {
            dst.font.fontFilePath = entry.value;
        } else if (IEquals(entry.key, L"fontFamily")) {
            dst.font.fontFamily = entry.value;
        } else if (IEquals(entry.key, L"fontSize")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.fontSize = f;
            }
        } else if (IEquals(entry.key, L"lineSpacingMul")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.hasLineSpacingMul = true;
                dst.font.lineSpacingMul = f;
            }
        } else if (IEquals(entry.key, L"baselineMul")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.hasBaselineMul = true;
                dst.font.baselineMul = f;
            }
        } else if (IEquals(entry.key, L"wordSpacing")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.hasWordSpacing = true;
                dst.font.wordSpacing = f;
            }
        } else if (IEquals(entry.key, L"characterSpacing")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.hasCharacterSpacing = true;
                dst.font.characterSpacing = f;
            }
        } else if (IEquals(entry.key, L"fontColor")) {
            float rr = 0.0f, gg = 0.0f, bb = 0.0f, aa = 0.0f;
            if (ParseRgbaString(entry.value, rr, gg, bb, aa)) {
                dst.font.textR = std::clamp(rr, 0.0f, 1.0f);
                dst.font.textG = std::clamp(gg, 0.0f, 1.0f);
                dst.font.textB = std::clamp(bb, 0.0f, 1.0f);
                dst.font.textA = std::clamp(aa, 0.0f, 1.0f);
                dst.font.hasFontColor = true;
            } else {
                int preset = 0;
                if (ParseIntStrict(entry.value, preset)) {
                    ApplyFontColorPreset(preset, dst.font);
                }
            }
        } else if (IEquals(entry.key, L"fontBoldSim")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.hasFontBoldSim = true;
                dst.font.fontBoldSim = f;
            }
        } else if (IEquals(entry.key, L"anchorY")) {
            float f = 0.0f;
            if (ParseFloat(entry.value, f)) {
                dst.font.anchorY = f;
            }
        } else if (IEquals(entry.key, L"align")) {
            PageAlignment align = PageAlignment::Left;
            if (ParseAlignment(entry.value, align)) {
                dst.hasAlignment = true;
                dst.alignment = align;
            }
        }
    }
}

bool LoadPageGenConfigFromIni(const std::wstring& path, PageGenConfig& outConfig,
    PageGenMode modeOverride, bool overrideMode)
{
    std::wstring content;
    try {
        // Keep previous behavior: non-strict UTF-8, no newline normalization needed.
        content = LoadUtf8FileToWide(path, false, false);
    } catch (...) {
        return false;
    }
    if (content.empty()) {
        return false;
    }

    std::vector<Entry> entries;
    entries.reserve(128);

    std::wstringstream lines(content);
    std::wstring line;
    std::wstring currentSection;
    while (std::getline(lines, line)) {
        line = Trim(line);
        if (line.empty()) {
            continue;
        }
        if (line[0] == L';' || line[0] == L'#') {
            continue;
        }
        if (line.front() == L'[' && line.back() == L']') {
            currentSection = ToLowerAscii(Trim(line.substr(1, line.size() - 2)));
            continue;
        }

        const size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) {
            continue;
        }

        std::wstring key = Trim(line.substr(0, eq));
        std::wstring value = Trim(line.substr(eq + 1));

        if (value.size() >= 2 && ((value.front() == L'"' && value.back() == L'"') || (value.front() == L'\'' && value.back() == L'\''))) {
            value = value.substr(1, value.size() - 2);
        }

        if (key.empty()) {
            continue;
        }

        entries.push_back({ currentSection, key, value });
    }

    auto parseModeValue = [](std::wstring_view value, PageGenMode& out) {
        const std::wstring v = ToLowerAscii(Trim(std::wstring(value)));
        if (v == L"book") {
            out = PageGenMode::Book;
            return true;
        }
        if (v == L"note") {
            out = PageGenMode::Note;
            return true;
        }
        return false;
    };

    PageGenMode mode = PageGenMode::Book;
    if (overrideMode) {
        mode = modeOverride;
    } else {
        for (const auto& entry : entries) {
            if (!entry.section.empty() && !IEquals(entry.section, L"pagegen")) {
                continue;
            }
            if (IEquals(entry.key, L"mode")) {
                (void)parseModeValue(entry.value, mode);
            }
        }
    }

    bool any = false;

    auto applyKeyValue = [&](const std::wstring& key, const std::wstring& value) {
        float fval = 0.0f;
        bool bval = false;

        auto setFloat = [&](float& dst) {
            if (ParseFloat(value, fval)) {
                dst = fval;
                any = true;
            }
        };

        auto setBool = [&](bool& dst) {
            if (ParseBool(value, bval)) {
                dst = bval;
                any = true;
            }
        };

        if (IEquals(key, L"mode")) {
            return;
        }

        // --- IO keys ---
        if (IEquals(key, L"baseLeftPath")) {
            outConfig.baseLeftPath = value;
            any = true;
            return;
        }
        if (IEquals(key, L"baseRightPath")) {
            outConfig.baseRightPath = value;
            any = true;
            return;
        }
        if (IEquals(key, L"basePagePath")) {
            outConfig.basePagePath = value;
            any = true;
            return;
        }
        if (IEquals(key, L"interfaceResourcesPath")) {
            outConfig.interfaceResourcesPath = value;
            any = true;
            return;
        }
        if (IEquals(key, L"baseOffsetX")) {
            int v = outConfig.baseOffsetX;
            if (ParseInt(value, v)) {
                outConfig.baseOffsetX = v;
                any = true;
            }
            return;
        }
        if (IEquals(key, L"baseOffsetY")) {
            int v = outConfig.baseOffsetY;
            if (ParseInt(value, v)) {
                outConfig.baseOffsetY = v;
                any = true;
            }
            return;
        }
        if (IEquals(key, L"centerContent")) {
            bool v = false;
            if (ParseBool(value, v)) {
                outConfig.centerContent = v;
                any = true;
            }
            return;
        }
        if (IEquals(key, L"outputDir")) {
            outConfig.outputDir = value;
            any = true;
            return;
        }
        if (IEquals(key, L"outputPattern")) {
            outConfig.outputPattern = value;
            any = true;
            return;
        }

        if (IEquals(key, L"outputIndexBase")) {
            int base = outConfig.outputIndexBase;
            if (ParseInt(value, base) && (base == 0 || base == 1)) {
                outConfig.outputIndexBase = base;
                any = true;
            }
            return;
        }

        if (IEquals(key, L"compression") || IEquals(key, L"outputCompression")) {
            DdsCompression fmt = outConfig.outputCompression;
            if (ParseCompression(value, fmt)) {
                outConfig.outputCompression = fmt;
                any = true;
            }
            return;
        }
        if (IEquals(key, L"alpha") || IEquals(key, L"outputAlpha")) {
            setBool(outConfig.outputEnableAlpha);
            return;
        }
        if (IEquals(key, L"mips") || IEquals(key, L"outputMips")) {
            setBool(outConfig.outputGenerateMips);
            return;
        }
        if (IEquals(key, L"multithread") || IEquals(key, L"multithreading") || IEquals(key, L"enableMultithreading")) {
            setBool(outConfig.enableMultithreading);
            return;
        }

        PageLayoutPreset& p = outConfig.preset;

        auto ensureFontFace = [&](std::wstring_view token) -> PageLayoutPreset::FontFaceOverride* {
            const std::wstring normalizedToken = ToLowerAscii(token);
            for (auto& face : p.fontFaces) {
                if (IEquals(face.faceToken, normalizedToken)) {
                    return &face;
                }
            }
            p.fontFaces.push_back(PageLayoutPreset::FontFaceOverride{});
            PageLayoutPreset::FontFaceOverride& face = p.fontFaces.back();
            face.faceToken = normalizedToken;
            return &face;
        };

        auto setGenericFontSpacing = [&]() {
            std::wstring token;
            std::wstring property;
            if (!ParseFontSpacingKey(key, token, property)) {
                return false;
            }
            float f = 0.0f;
            if (!ParseFloat(value, f)) {
                return true;
            }
            auto* face = ensureFontFace(token);
            if (IEquals(property, L"linespacingmul")) {
                face->hasLineSpacingMul = true;
                face->lineSpacingMul = f;
                any = true;
            } else if (IEquals(property, L"wordspacing")) {
                face->hasWordSpacing = true;
                face->wordSpacing = f;
                any = true;
            } else if (IEquals(property, L"characterspacing")) {
                face->hasCharacterSpacing = true;
                face->characterSpacing = f;
                any = true;
            }
            return true;
        };

        auto setFontFaceOverride = [&](std::wstring_view fileKey, std::wstring_view familyKey, std::wstring_view token) {
            if (IEquals(key, fileKey)) {
                auto* face = ensureFontFace(token);
                face->fontFilePath = value;
                face->usesDefaultFontFace = false;
                any = true;
                return true;
            }
            if (IEquals(key, familyKey)) {
                auto* face = ensureFontFace(token);
                face->fontFamily = value;
                face->usesDefaultFontFace = false;
                any = true;
                return true;
            }
            return false;
        };

        if (IEquals(key, L"pageWidth")) {
            setFloat(p.pageWidth);
        } else if (IEquals(key, L"pageHeight")) {
            setFloat(p.pageHeight);
        } else if (IEquals(key, L"marginL_L")) {
            setFloat(p.marginL_L);
        } else if (IEquals(key, L"marginR_L")) {
            setFloat(p.marginR_L);
        } else if (IEquals(key, L"marginL_R")) {
            setFloat(p.marginL_R);
        } else if (IEquals(key, L"marginR_R")) {
            setFloat(p.marginR_R);
        } else if (IEquals(key, L"marginTop")) {
            setFloat(p.marginTop);
        } else if (IEquals(key, L"marginBottom")) {
            setFloat(p.marginBottom);
        } else if (IEquals(key, L"marginLeft")) {
            setFloat(p.marginL_L);
            setFloat(p.marginL_R);
        } else if (IEquals(key, L"marginRight")) {
            setFloat(p.marginR_L);
            setFloat(p.marginR_R);
        } else if (IEquals(key, L"fontFilePath")) {
            p.fontFilePath = value;
            any = true;
        } else if (IEquals(key, L"fontFamily")) {
            p.fontFamily = value;
            any = true;
        } else if (IEquals(key, L"defaultFont")) {
            p.defaultFontFilePath = value;
            any = true;
        } else if (IEquals(key, L"defaultFontFamily")) {
            p.defaultFontFamily = value;
            any = true;
        } else if (IEquals(key, L"dataDir")) {
            p.dataDir = value;
            any = true;
        } else if (setGenericFontSpacing()) {
            return;
        } else if (setFontFaceOverride(L"handwrittenFont", L"handwrittenFontFamily", L"$handwrittenfont")) {
            return;
        } else if (setFontFaceOverride(L"handwrittenBoldFont", L"handwrittenBoldFontFamily", L"$handwrittenbold")) {
            return;
        } else if (setFontFaceOverride(L"skyrimBooksFont", L"skyrimBooksFontFamily", L"$skyrimbooks")) {
            return;
        } else if (setFontFaceOverride(L"daedricFont", L"daedricFontFamily", L"$daedricfont")) {
            return;
        } else if (setFontFaceOverride(L"dwemerFont", L"dwemerFontFamily", L"$dwemerfont")) {
            return;
        } else if (setFontFaceOverride(L"dragonFont", L"dragonFontFamily", L"$dragonfont")) {
            return;
        } else if (setFontFaceOverride(L"falmerFont", L"falmerFontFamily", L"$falmerfont")) {
            return;
        } else if (setFontFaceOverride(L"unreadableFont", L"unreadableFontFamily", L"$skyrimbooks_unreadablefont")) {
            return;
        } else if (setFontFaceOverride(L"mageScriptFont", L"mageScriptFontFamily", L"$skyrimbooks_magescriptfont")) {
            return;
        } else if (setFontFaceOverride(L"mageScriptFont", L"mageScriptFontFamily", L"$magescriptfont")) {
            return;
        } else if (IEquals(key, L"fontSize")) {
            setFloat(p.fontSize);
        } else if (IEquals(key, L"fontSizeMultiplier") || IEquals(key, L"fontSizeMultipler")) {
            setFloat(p.fontSizeMultiplier);
        } else if (IEquals(key, L"lineSpacingMul")) {
            setFloat(p.lineSpacingMul);
        } else if (IEquals(key, L"baselineMul")) {
            setFloat(p.baselineMul);
        } else if (IEquals(key, L"tabStopPx")) {
            setFloat(p.tabStopPx);
        } else if (IEquals(key, L"characterSpacing")) {
            setFloat(p.characterSpacing);
        } else if (IEquals(key, L"wordSpacing")) {
            setFloat(p.wordSpacing);
        } else if (IEquals(key, L"enableDropCap")) {
            setBool(p.enableDropCap);
        } else if (IEquals(key, L"dropCapBoxW")) {
            setFloat(p.dropCapBoxW);
        } else if (IEquals(key, L"dropCapBoxH")) {
            setFloat(p.dropCapBoxH);
        } else if (IEquals(key, L"dropCapPadding")) {
            setFloat(p.dropCapPadding);
        } else {
            RenderOptions& r = outConfig.renderOptions;

            auto applyFontPreset = [&](int preset) {
                switch (preset) {
                case 1: // Deep charcoal black
                    r.textR = 0.08f;
                    r.textG = 0.08f;
                    r.textB = 0.07f;
                    r.textA = 0.94f;
                    any = true;
                    break;
                case 2: // Iron-gall ink
                    r.textR = 0.17f;
                    r.textG = 0.13f;
                    r.textB = 0.10f;
                    r.textA = 0.90f;
                    any = true;
                    break;
                case 3: // Indigo ink
                    r.textR = 0.10f;
                    r.textG = 0.13f;
                    r.textB = 0.22f;
                    r.textA = 0.90f;
                    any = true;
                    break;
                case 4: // Verdigris ink
                    r.textR = 0.10f;
                    r.textG = 0.20f;
                    r.textB = 0.14f;
                    r.textA = 0.85f;
                    any = true;
                    break;
                case 5: // Red ink
                    r.textR = 0.30f;
                    r.textG = 0.08f;
                    r.textB = 0.07f;
                    r.textA = 0.90f;
                    any = true;
                    break;
                default:
                    break;
                }
            };

            if (IEquals(key, L"fontColor")) {
                float rr = 0.0f, gg = 0.0f, bb = 0.0f, aa = 0.0f;
                if (ParseRgbaString(value, rr, gg, bb, aa)) {
                    rr = std::clamp(rr, 0.0f, 1.0f);
                    gg = std::clamp(gg, 0.0f, 1.0f);
                    bb = std::clamp(bb, 0.0f, 1.0f);
                    aa = std::clamp(aa, 0.0f, 1.0f);
                    r.textR = rr;
                    r.textG = gg;
                    r.textB = bb;
                    r.textA = aa;
                } else {
                    int preset = 0;
                    if (ParseIntStrict(value, preset)) {
                        applyFontPreset(preset);
                    }
                }
            } else if (IEquals(key, L"fontBoldSim")) {
                setFloat(r.fontBoldSim);
            } else if (IEquals(key, L"handwriteEnable") || IEquals(key, L"handwritingEnable")) {
                setBool(r.handwriteEnable);
            } else if (IEquals(key, L"handwriteIntensity")) {
                setFloat(r.handwriteIntensity);
            } else if (IEquals(key, L"characterJitterY")) {
                setFloat(r.characterJitterY);
            } else if (IEquals(key, L"characterJitterX")) {
                setFloat(r.characterJitterX);
            } else if (IEquals(key, L"handwriteSeed")) {
                int seed = static_cast<int>(r.handwriteSeed);
                if (ParseInt(value, seed) && seed >= 0) {
                    r.handwriteSeed = static_cast<std::uint32_t>(seed);
                    any = true;
                }
            } else if (IEquals(key, L"textR") || IEquals(key, L"textColorR")) {
                setFloat(r.textR);
            } else if (IEquals(key, L"textG") || IEquals(key, L"textColorG")) {
                setFloat(r.textG);
            } else if (IEquals(key, L"textB") || IEquals(key, L"textColorB")) {
                setFloat(r.textB);
            } else if (IEquals(key, L"textA") || IEquals(key, L"textAlpha")) {
                setFloat(r.textA);
            } else if (IEquals(key, L"edgeNoiseMax") || IEquals(key, L"edgeNoise") || IEquals(key, L"noiseMax")) {
                setFloat(r.edgeNoiseMax);
            } else if (IEquals(key, L"lineJitterY") || IEquals(key, L"lineJitterAmpPx")) {
                float a = 0.0f;
                float b = 0.0f;
                if (ParseFloatPair(value, a, b)) {
                    r.lineJitterYMin = std::min(a, b);
                    r.lineJitterYMax = std::max(a, b);
                    any = true;
                } else {
                    float v = 0.0f;
                    if (ParseFloat(value, v)) {
                        const float vabs = std::abs(v);
                        r.lineJitterYMin = -vabs;
                        r.lineJitterYMax = vabs;
                        any = true;
                    }
                }
            } else if (IEquals(key, L"lineJitterX") || IEquals(key, L"lineJitterAmpPxX")) {
                float a = 0.0f;
                float b = 0.0f;
                if (ParseFloatPair(value, a, b)) {
                    r.lineJitterXMin = std::min(a, b);
                    r.lineJitterXMax = std::max(a, b);
                    any = true;
                } else {
                    float v = 0.0f;
                    if (ParseFloat(value, v)) {
                        const float vabs = std::abs(v);
                        r.lineJitterXMin = -vabs;
                        r.lineJitterXMax = vabs;
                        any = true;
                    }
                }
            } else if (IEquals(key, L"edgeNoiseWordVar")) {
                setFloat(r.edgeNoiseWordVar);
            } else if (IEquals(key, L"debugBorders")) {
                setBool(r.debugBorders);
            } else if (IEquals(key, L"titlePageImageY")) {
                setFloat(p.titlePageImageY);
            } else if (IEquals(key, L"titlePageImageScale")) {
                setFloat(p.titlePageImageScale);
            }
        }
    };

    auto applySection = [&](std::wstring_view section) {
        for (const auto& entry : entries) {
            const bool matches = entry.section.empty()
                ? IEquals(section, L"pagegen")
                : IEquals(entry.section, section);
            if (matches) {
                applyKeyValue(entry.key, entry.value);
            }
        }
    };

    applySection(L"pagegen");
    if (mode == PageGenMode::Note) {
        outConfig.centerContent = true;
        applySection(L"pagegennote");
    } else {
        applySection(L"pagegenbook");
    }

    auto applyTitleSection = [&](TitleFontOverride& dst, std::wstring_view section) {
        for (const auto& entry : entries) {
            if (!IEquals(entry.section, section)) {
                continue;
            }
            if (IEquals(entry.key, L"fontFilePath")) {
                dst.fontFilePath = entry.value;
                any = true;
            } else if (IEquals(entry.key, L"fontFamily")) {
                dst.fontFamily = entry.value;
                any = true;
            } else if (IEquals(entry.key, L"fontSize")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.fontSize = f;
                    any = true;
                }
            } else if (IEquals(entry.key, L"lineSpacingMul")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.hasLineSpacingMul = true;
                    dst.lineSpacingMul = f;
                    any = true;
                }
            } else if (IEquals(entry.key, L"baselineMul")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.hasBaselineMul = true;
                    dst.baselineMul = f;
                    any = true;
                }
            } else if (IEquals(entry.key, L"wordSpacing")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.hasWordSpacing = true;
                    dst.wordSpacing = f;
                    any = true;
                }
            } else if (IEquals(entry.key, L"characterSpacing")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.hasCharacterSpacing = true;
                    dst.characterSpacing = f;
                    any = true;
                }
            } else if (IEquals(entry.key, L"fontColor")) {
                float rr = 0.0f, gg = 0.0f, bb = 0.0f, aa = 0.0f;
                if (ParseRgbaString(entry.value, rr, gg, bb, aa)) {
                    dst.textR = std::clamp(rr, 0.0f, 1.0f);
                    dst.textG = std::clamp(gg, 0.0f, 1.0f);
                    dst.textB = std::clamp(bb, 0.0f, 1.0f);
                    dst.textA = std::clamp(aa, 0.0f, 1.0f);
                    dst.hasFontColor = true;
                    any = true;
                } else {
                    int preset = 0;
                    if (ParseIntStrict(entry.value, preset)) {
                        ApplyFontColorPreset(preset, dst);
                        any = true;
                    }
                }
            } else if (IEquals(entry.key, L"fontBoldSim")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.hasFontBoldSim = true;
                    dst.fontBoldSim = f;
                    any = true;
                }
            } else if (IEquals(entry.key, L"anchorY")) {
                float f = 0.0f;
                if (ParseFloat(entry.value, f)) {
                    dst.anchorY = f;
                    any = true;
                }
            }
        }
    };

    if (mode == PageGenMode::Book) {
        applyTitleSection(outConfig.titleFont, L"pagegenbooktitle");
        applyTitleSection(outConfig.authorFont, L"pagegenbookauthor");
    }

    ApplySpellSection(outConfig.spellTitle, entries, L"pagegenspelltitle");
    ApplySpellSection(outConfig.spellIncantation, entries, L"pagegenspellincantation");
    ApplySpellSection(outConfig.spellScript, entries, L"pagegenspellincantationscript");

    auto sectionHasKey = [&](std::wstring_view section, std::wstring_view key) {
        for (const auto& entry : entries) {
            if (IEquals(entry.section, section) && IEquals(entry.key, key)) {
                return true;
            }
        }
        return false;
    };

    auto findFace = [&](std::wstring_view token) -> PageLayoutPreset::FontFaceOverride* {
        for (auto& face : outConfig.preset.fontFaces) {
            if (IEquals(face.faceToken, token)) {
                return &face;
            }
        }
        return nullptr;
    };

    auto findEntryValue = [&](std::wstring_view section, std::wstring_view key) -> std::wstring {
        for (const auto& entry : entries) {
            if (IEquals(entry.section, section) && IEquals(entry.key, key)) {
                return entry.value;
            }
        }
        return {};
    };

    auto ensureFace = [&](std::wstring_view token) -> PageLayoutPreset::FontFaceOverride* {
        if (auto* face = findFace(token)) {
            return face;
        }
        outConfig.preset.fontFaces.push_back(PageLayoutPreset::FontFaceOverride{});
        auto& face = outConfig.preset.fontFaces.back();
        face.faceToken = ToLowerAscii(token);
        return &face;
    };

    auto applyDefaultFontToTextFaces = [&]() {
        if (outConfig.preset.defaultFontFilePath.empty()) {
            return;
        }
        auto* defaultFace = ensureFace(L"$defaultfont");
        defaultFace->fontFilePath = outConfig.preset.defaultFontFilePath;
        defaultFace->fontFamily = outConfig.preset.defaultFontFamily;
        defaultFace->usesDefaultFontFace = false;

        auto apply = [&](std::wstring_view token) {
            auto* face = ensureFace(token);
            face->fontFilePath = outConfig.preset.defaultFontFilePath;
            face->fontFamily = outConfig.preset.defaultFontFamily;
            face->usesDefaultFontFace = true;
        };
        apply(L"$skyrimbooks");
        apply(L"$handwrittenfont");
        apply(L"$handwrittenbold");
    };

    if (sectionHasKey(L"pagegen", L"defaultFont")) {
        applyDefaultFontToTextFaces();
    }
    if (mode == PageGenMode::Note) {
        if (sectionHasKey(L"pagegennote", L"defaultFont")) {
            applyDefaultFontToTextFaces();
        }
    } else if (sectionHasKey(L"pagegenbook", L"defaultFont")) {
        applyDefaultFontToTextFaces();
    }

    auto applyNamedFontSection = [&](TitleFontOverride& dst, std::wstring_view section) {
        const std::wstring tokenValue = findEntryValue(section, L"font");
        if (tokenValue.empty()) {
            return;
        }
        const std::wstring token = ResolveFontToken(tokenValue);
        if (token.empty()) {
            return;
        }
        if (auto* face = findFace(token)) {
            dst.fontFilePath = face->fontFilePath;
            dst.fontFamily = face->fontFamily;
            if (!sectionHasKey(section, L"lineSpacingMul") && face->hasLineSpacingMul) {
                dst.hasLineSpacingMul = true;
                dst.lineSpacingMul = face->lineSpacingMul;
            }
            if (!sectionHasKey(section, L"wordSpacing") && face->hasWordSpacing) {
                dst.hasWordSpacing = true;
                dst.wordSpacing = face->wordSpacing;
            }
            if (!sectionHasKey(section, L"characterSpacing") && face->hasCharacterSpacing) {
                dst.hasCharacterSpacing = true;
                dst.characterSpacing = face->characterSpacing;
            }
            any = true;
        }

        const std::wstring explicitPath = findEntryValue(section, L"fontFilePath");
        const std::wstring explicitFamily = findEntryValue(section, L"fontFamily");
        if (!explicitPath.empty()) {
            dst.fontFilePath = explicitPath;
            if (explicitFamily.empty()) {
                dst.fontFamily.clear();
            }
            any = true;
        }
        if (!explicitFamily.empty()) {
            dst.fontFamily = explicitFamily;
            any = true;
        }
    };

    if (mode == PageGenMode::Book) {
        applyNamedFontSection(outConfig.titleFont, L"pagegenbooktitle");
        applyNamedFontSection(outConfig.authorFont, L"pagegenbookauthor");
    }
    applyNamedFontSection(outConfig.spellTitle.font, L"pagegenspelltitle");
    applyNamedFontSection(outConfig.spellIncantation.font, L"pagegenspellincantation");
    applyNamedFontSection(outConfig.spellScript.font, L"pagegenspellincantationscript");

    auto ensureAlias = [&](std::wstring_view source, std::wstring_view alias) {
        auto* src = findFace(source);
        if (!src) {
            return;
        }
        auto* dst = findFace(alias);
        if (!dst) {
            outConfig.preset.fontFaces.push_back(PageLayoutPreset::FontFaceOverride{});
            dst = &outConfig.preset.fontFaces.back();
            dst->faceToken = std::wstring(alias);
        }
        if (dst->fontFilePath.empty()) {
            dst->fontFilePath = src->fontFilePath;
        }
        if (dst->fontFamily.empty()) {
            dst->fontFamily = src->fontFamily;
        }
        if (!dst->hasLineSpacingMul && src->hasLineSpacingMul) {
            dst->hasLineSpacingMul = true;
            dst->lineSpacingMul = src->lineSpacingMul;
        }
        if (!dst->hasWordSpacing && src->hasWordSpacing) {
            dst->hasWordSpacing = true;
            dst->wordSpacing = src->wordSpacing;
        }
        if (!dst->hasCharacterSpacing && src->hasCharacterSpacing) {
            dst->hasCharacterSpacing = true;
            dst->characterSpacing = src->characterSpacing;
        }
    };

    ensureAlias(L"$skyrimbooks_magescriptfont", L"$magescriptfont");

    if (!outConfig.basePagePath.empty()) {
        if (outConfig.baseLeftPath.empty()) {
            outConfig.baseLeftPath = outConfig.basePagePath;
        }
        if (outConfig.baseRightPath.empty()) {
            outConfig.baseRightPath = outConfig.basePagePath;
        }
        any = true;
    }

    return any;
}

}
