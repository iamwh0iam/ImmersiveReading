#include <Windows.h>

#include <filesystem>
#include <combaseapi.h> // For CoInitializeEx, CoUninitialize, COINIT_MULTITHREADED
#include <cwctype>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "pagegen_config.h"
#include "pagegen_core.h"
#include "pagegen_image.h"
#include "pagegen_io.h"
#include "pagegen_io_text.h"
#include "pagegen_log.h"
#include "pagegen_preset.h"
#include "pagegen_raw.h"
#include "pagegen_render.h"
#include "pagegen_text.h"
#include "pagegen_title.h"
#include "pagegen_spell.h"

namespace fs = std::filesystem;

static ir::pagegen::ImageRGBA MakeBlankSurface(std::uint32_t width, std::uint32_t height)
{
    ir::pagegen::ImageRGBA img;
    img.width = width;
    img.height = height;
    img.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    std::fill(img.pixels.begin(), img.pixels.end(), std::uint8_t{0});
    return img;
}

static std::wstring Utf8ToWide(std::string_view utf8)
{
    if (utf8.empty()) {
        return {};
    }

    const int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }

    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
    return out;
}

static std::wstring StripTexturePrefix(std::wstring path)
{
    std::replace(path.begin(), path.end(), L'/', L'\\');

    constexpr std::wstring_view kTexturesPrefix = L"textures\\";
    if (path.size() >= kTexturesPrefix.size()) {
        bool match = true;
        for (size_t i = 0; i < kTexturesPrefix.size(); ++i) {
            if (static_cast<wchar_t>(std::towlower(path[i])) != kTexturesPrefix[i]) {
                match = false;
                break;
            }
        }
        if (match) {
            path.erase(0, kTexturesPrefix.size());
        }
    }

    while (!path.empty() && (path.front() == L'\\' || path.front() == L'/')) {
        path.erase(0, 1);
    }

    return path;
}

static bool RemovePrefixI(std::wstring& path, std::wstring_view prefix)
{
    if (path.size() < prefix.size()) {
        return false;
    }

    for (size_t i = 0; i < prefix.size(); ++i) {
        if (static_cast<wchar_t>(std::towlower(path[i])) != prefix[i]) {
            return false;
        }
    }

    path.erase(0, prefix.size());
    while (!path.empty() && (path.front() == L'\\' || path.front() == L'/')) {
        path.erase(0, 1);
    }
    return true;
}

static bool ReadFileBytes(const fs::path& path, std::vector<std::uint8_t>& outBytes)
{
    outBytes.clear();

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }

    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size <= 0) {
        return false;
    }
    file.seekg(0, std::ios::beg);

    outBytes.resize(static_cast<size_t>(size));
    return static_cast<bool>(file.read(reinterpret_cast<char*>(outBytes.data()), size));
}

static bool EndsWithIEquals(std::wstring_view s, std::wstring_view suffix)
{
    if (suffix.size() > s.size()) {
        return false;
    }

    auto tail = s.substr(s.size() - suffix.size());
    for (size_t i = 0; i < suffix.size(); ++i) {
        wchar_t a = tail[i];
        wchar_t b = suffix[i];
        if (a >= L'A' && a <= L'Z') {
            a = static_cast<wchar_t>(a - L'A' + L'a');
        }
        if (b >= L'A' && b <= L'Z') {
            b = static_cast<wchar_t>(b - L'A' + L'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static void PrintUsage()
{
    std::cout
        << "PageGen_cli\n"
        << "Usage:\n"
    << "  PageGen_cli <path-to-bookText.txt> [pagegen.ini] [output_dir_override] [--png] [--mode=book|note] [--spell]\n"
        << "\n"
    << "Flags:\n"
    << "  --png            Write output as PNG (overrides .dds extension in outputPattern).\n"
    << "  --format=png     Same as --png.\n"
    << "  --mode=book|note Select [PageGenBook] or [PageGenNote] overrides.\n"
    << "  --spell          Convert Read The Spell Incantation format to spell page template.\n"
    << "\n"
        << "Config file format (UTF-8 INI, key=value):\n"
        << "  [PageGen], [PageGenBook], [PageGenNote]\n"
        << "  mode=book|note\n"
        << "  dataDir=... (base for img:// textures)\n"
        << "  InterfaceResourcesPath=... (CLI resource base for Textures\\Interface\\Books images)\n"
        << "  baseLeftPath=...\n"
        << "  baseRightPath=...\n"
        << "  basePagePath=... (optional, used if baseLeft/Right are missing)\n"
        << "  outputDir=...\n"
    << "  outputPattern=page%u.dds (or .png)\n"
        << "  outputIndexBase=0 or 1\n"
        << "  compression=bc7|bc3|bc1|rgba8 (or 0=RGBA8,1=BC1,2=BC3,3=BC7)\n"
        << "  alpha=1 or 0\n"
        << "  mips=1 or 0\n"
        << "  multithread=1 or 0\n"
        << "  (plus preset keys: fontFamily, defaultFont, font overrides, margins, etc)\n";
}

    static fs::path GetExeDir()
    {
        wchar_t buf[MAX_PATH]{};
        const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return fs::current_path();
        }
        return fs::path(buf).parent_path();
    }

static std::wstring MakeOutPath(const fs::path& outDir, const std::wstring& pattern, unsigned pageIndex)
{
    wchar_t nameBuf[512]{};
    const int written = _snwprintf_s(nameBuf, _countof(nameBuf), _TRUNCATE, pattern.c_str(), pageIndex);
    if (written <= 0) {
        return (outDir / L"page_invalid_name.dds").wstring();
    }
    return (outDir / nameBuf).wstring();
}

static std::wstring ResolveFontPath(const std::filesystem::path& dataDir, const std::wstring& configured)
{
    if (configured.empty()) {
        return {};
    }

    std::filesystem::path candidate = configured;
    if (candidate.is_relative() && !dataDir.empty()) {
        candidate = dataDir / candidate;
    }

    std::error_code ec;
    if (std::filesystem::exists(candidate, ec)) {
        return candidate.wstring();
    }

    if (!configured.empty()) {
        const auto filename = candidate.filename();
        if (!dataDir.empty()) {
            std::filesystem::path fallback1 = dataDir / L"SKSE\\Plugins\\ImmersiveReading\\fonts" / filename;
            if (std::filesystem::exists(fallback1, ec)) {
                return fallback1.wstring();
            }
            std::filesystem::path fallback2 = dataDir / L"SKSE\\Plugins\\fonts" / filename;
            if (std::filesystem::exists(fallback2, ec)) {
                return fallback2.wstring();
            }
        }
    }

    return candidate.wstring();
}

static std::wstring NormalizeOutputPattern(std::wstring pattern, bool outputPng)
{
    auto stripSideToken = [&](const std::wstring& token) {
        size_t pos = pattern.find(token);
        while (pos != std::wstring::npos) {
            pattern.erase(pos, token.size());
            pos = pattern.find(token);
        }
    };

    stripSideToken(L"%c");
    stripSideToken(L"%C");

    for (;;) {
        size_t pos = pattern.find(L"__");
        if (pos == std::wstring::npos) {
            break;
        }
        pattern.replace(pos, 2, L"_");
    }

    for (;;) {
        size_t pos = pattern.find(L"_.");
        if (pos == std::wstring::npos) {
            break;
        }
        pattern.replace(pos, 2, L".");
    }

    while (!pattern.empty() && (pattern.back() == L'_' || pattern.back() == L' ')) {
        pattern.pop_back();
    }

    if (pattern.find(L"%u") == std::wstring::npos && pattern.find(L"%U") == std::wstring::npos) {
        pattern = L"page%u";
    }

    const bool hasDds = EndsWithIEquals(pattern, L".dds");
    const bool hasPng = EndsWithIEquals(pattern, L".png");

    if (outputPng) {
        if (hasDds) {
            pattern = pattern.substr(0, pattern.size() - 4) + L".png";
        } else if (!hasPng) {
            pattern += L".png";
        }
    } else if (!hasDds && !hasPng) {
        pattern += L".dds";
    }

    return pattern;
}


int wmain(int argc, wchar_t** argv)
{
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    if (argc < 2) {
        PrintUsage();
        return 2;
    }

    bool outputPng = false;
    bool convertSpell = false;
    bool overrideMode = false;
    ir::pagegen::PageGenMode modeOverride = ir::pagegen::PageGenMode::Book;
    std::vector<std::wstring> positional;
    positional.reserve(static_cast<size_t>(argc));
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (!arg.empty() && (arg[0] == L'-' || arg[0] == L'/')) {
            if (arg == L"--png" || arg == L"-png" || arg == L"/png" ||
                arg == L"--format=png" || arg == L"-format=png" || arg == L"/format=png") {
                outputPng = true;
            } else if (arg == L"--spell" || arg == L"-spell" || arg == L"/spell") {
                convertSpell = true;
            } else if (arg.rfind(L"--mode=", 0) == 0) {
                const std::wstring modeValue = arg.substr(7);
                if (modeValue == L"book") {
                    modeOverride = ir::pagegen::PageGenMode::Book;
                    overrideMode = true;
                } else if (modeValue == L"note") {
                    modeOverride = ir::pagegen::PageGenMode::Note;
                    overrideMode = true;
                } else {
                    std::wcerr << L"Unknown mode: " << modeValue << L"\n";
                    PrintUsage();
                    return 2;
                }
            } else {
                std::wcerr << L"Unknown flag: " << arg << L"\n";
                PrintUsage();
                return 2;
            }
        } else {
            positional.push_back(std::move(arg));
        }
    }

    if (positional.empty() || positional.size() > 3) {
        PrintUsage();
        return 2;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        std::cerr << "CoInitializeEx failed\n";
        return 1;
    }

    try {
        const fs::path bookTextPath = fs::path(positional[0]);

        fs::path configPath;
        if (positional.size() >= 2) {
            configPath = fs::path(positional[1]);
        } else {
            configPath = GetExeDir() / L"pagegen.ini";
        }

        ir::pagegen::PageGenConfig cfg;
        if (!ir::pagegen::LoadPageGenConfigFromIni(configPath.wstring(), cfg, modeOverride, overrideMode)) {
            std::wcerr << L"Failed to load config: " << configPath.wstring() << L"\n";
            PrintUsage();
            CoUninitialize();
            return 2;
        }

        fs::path outDir = fs::path(cfg.outputDir);
        if (positional.size() >= 3) {
            outDir = fs::path(positional[2]);
        }
        if (outDir.empty()) {
            std::wcerr << L"Config missing outputDir (and no override provided).\n";
            CoUninitialize();
            return 2;
        }

        if (cfg.baseLeftPath.empty() || cfg.baseRightPath.empty()) {
            std::wcerr << L"Config missing baseLeftPath/baseRightPath.\n";
            CoUninitialize();
            return 2;
        }

        std::wstring outputPattern = NormalizeOutputPattern(cfg.outputPattern, outputPng);

        fs::create_directories(outDir);

        ir::pagegen::log::SetLevel(ir::pagegen::log::Level::Debug);
        ir::pagegen::log::SetLogFile((outDir / L"pagegen_cli.log").wstring());
        ir::pagegen::log::Info("PAGEGEN", "CLI logging enabled");
        {
            std::wstringstream msg;
            msg << L"outputDir='" << outDir.wstring() << L"' outputPattern='"
                << outputPattern << L"'";
            ir::pagegen::log::InfoW("PAGEGEN", msg.str());
        }
        {
            std::wstringstream msg;
            msg << L"baseLeftPath='" << cfg.baseLeftPath
                << L"' baseRightPath='" << cfg.baseRightPath
                << L"' basePagePath='" << cfg.basePagePath << L"'";
            ir::pagegen::log::InfoW("PAGEGEN", msg.str());
        }
        if (!cfg.preset.dataDir.empty()) {
            ir::pagegen::log::InfoW("PAGEGEN", L"dataDir='" + cfg.preset.dataDir + L"'");
        }
        if (!cfg.interfaceResourcesPath.empty()) {
            const fs::path resourceBase = fs::path(cfg.interfaceResourcesPath);
            ir::pagegen::log::InfoW("PAGEGEN", L"InterfaceResourcesPath='" + resourceBase.wstring() + L"'");

            ir::pagegen::SetResourceLoader([resourceBase](std::string_view path, std::vector<std::uint8_t>& outBytes) {
                std::wstring resourcePath = Utf8ToWide(path);
                if (resourcePath.empty()) {
                    return false;
                }
                std::replace(resourcePath.begin(), resourcePath.end(), L'/', L'\\');

                std::vector<fs::path> candidates;
                candidates.push_back(resourceBase / resourcePath);
                candidates.push_back(resourceBase / StripTexturePrefix(resourcePath));

                std::wstring interfaceBooksPath = resourcePath;
                if (RemovePrefixI(interfaceBooksPath, L"textures\\interface\\books\\")) {
                    candidates.push_back(resourceBase / interfaceBooksPath);
                }

                for (const auto& candidate : candidates) {
                    std::error_code ec;
                    if (!fs::is_regular_file(candidate, ec)) {
                        continue;
                    }
                    if (ReadFileBytes(candidate, outBytes)) {
                        ir::pagegen::log::DebugW("PAGEGEN_IMG",
                            L"CLI resource load path='" + resourcePath + L"' file='" + candidate.wstring() + L"'");
                        return true;
                    }
                }

                ir::pagegen::log::WarnW("PAGEGEN_IMG",
                    L"CLI resource not found path='" + resourcePath + L"' base='" + resourceBase.wstring() + L"'");
                return false;
            });
        }

        const std::filesystem::path dataDirPath = cfg.preset.dataDir.empty()
            ? fs::current_path()
            : fs::path(cfg.preset.dataDir);
        auto resolveSpellFont = [&](ir::pagegen::SpellTextOverride& dst) {
            if (dst.font.fontFilePath.empty()) {
                return;
            }
            dst.font.fontFilePath = ResolveFontPath(dataDirPath, dst.font.fontFilePath);
        };
        resolveSpellFont(cfg.spellTitle);
        resolveSpellFont(cfg.spellIncantation);
        resolveSpellFont(cfg.spellScript);
        if (!cfg.titleFont.fontFilePath.empty()) {
            cfg.titleFont.fontFilePath = ResolveFontPath(dataDirPath, cfg.titleFont.fontFilePath);
        }
        if (!cfg.authorFont.fontFilePath.empty()) {
            cfg.authorFont.fontFilePath = ResolveFontPath(dataDirPath, cfg.authorFont.fontFilePath);
        }

        ir::pagegen::RegisterTitleFontFaces(cfg.preset, cfg.titleFont, cfg.authorFont);
        ir::pagegen::RegisterSpellFontFaces(cfg.preset, cfg.spellTitle, cfg.spellIncantation, cfg.spellScript);
        ir::pagegen::NormalizeFontFamilies(cfg.preset);

        // Raw vanilla BOOK text copied from TESObjectBOOK.bookText.
        std::wstring rawText = ir::pagegen::LoadRawBookTextFromFileUTF8(bookTextPath.wstring());
        if (convertSpell) {
            ir::pagegen::SpellTextStyles styles{ cfg.spellTitle, cfg.spellIncantation, cfg.spellScript };
            ir::pagegen::SpellTemplateOptions options{};
            options.prependPageBreak = true;
            options.insertPageBreakBetween = true;
            const auto parsed = ir::pagegen::BuildSpellTemplateFromRawLine(rawText, styles, options);
            rawText = parsed.templateText;
            std::wcout << L"SpellTitle: " << parsed.title << L"\n";
            std::wcout << L"SpellIncantation: " << parsed.incantation << L"\n";
            std::wcout << L"SpellIncantationScript: " << parsed.script << L"\n";
        }

        ir::pagegen::ImageRGBA leftBase = ir::pagegen::LoadImageRGBA(cfg.baseLeftPath);
        ir::pagegen::ImageRGBA rightBase = ir::pagegen::LoadImageRGBA(cfg.baseRightPath);

        if (leftBase.width != rightBase.width || leftBase.height != rightBase.height) {
            std::cerr << "Base images size mismatch\n";
            CoUninitialize();
            return 1;
        }

        if (cfg.preset.pageWidth <= 0.0f || cfg.preset.pageHeight <= 0.0f) {
            cfg.preset.pageWidth = static_cast<float>(leftBase.width);
            cfg.preset.pageHeight = static_cast<float>(leftBase.height);
        } else if (static_cast<uint32_t>(cfg.preset.pageWidth) != leftBase.width ||
                   static_cast<uint32_t>(cfg.preset.pageHeight) != leftBase.height) {
            std::wcerr
                << L"Note: preset page size (" << cfg.preset.pageWidth << L"x" << cfg.preset.pageHeight
                << L") differs from base texture size (" << leftBase.width << L"x" << leftBase.height
                << L"); rendering text layer at preset size and compositing onto base.\n";
        }

        std::vector<ir::pagegen::PageSurface> pages;
        const bool hasSpellMarkers = convertSpell || ir::pagegen::ContainsSpellMarkers(rawText);

        if (cfg.enableMultithreading) {
            std::vector<ir::pagegen::SectionSpec> sections = ir::pagegen::ParseVanillaBookSections(rawText, cfg.preset);

            if (!hasSpellMarkers) {
                ir::pagegen::ApplyTitlePageFontOverrides(sections, cfg.titleFont, cfg.authorFont, cfg.preset.fontSizeMultiplier,
                    cfg.preset.titlePageImageY, cfg.preset.titlePageImageScale);
            }
            if (hasSpellMarkers) {
                ir::pagegen::ApplySpellFontOverrides(sections, cfg.spellTitle, cfg.spellIncantation, cfg.spellScript,
                    cfg.preset.fontSizeMultiplier);
            }

            const std::vector<ir::pagegen::PageSpec> pageSpecs = ir::pagegen::PaginateSectionsToPages(sections, cfg.preset);

            pages.resize(pageSpecs.size());
            if (!pageSpecs.empty()) {
                const auto outW = static_cast<std::uint32_t>(cfg.preset.pageWidth);
                const auto outH = static_cast<std::uint32_t>(cfg.preset.pageHeight);
                const size_t pageCount = pageSpecs.size();

                std::atomic<size_t> next{0};
                std::atomic<bool> hadError{false};
                std::mutex errorMutex;
                std::string errorMsg;

                auto renderPage = [&](size_t i) {
                    HRESULT hrThread = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    const bool uninit = SUCCEEDED(hrThread) && hrThread != RPC_E_CHANGED_MODE;
                    if (FAILED(hrThread)) {
                        std::lock_guard<std::mutex> lock(errorMutex);
                        hadError = true;
                        errorMsg = "CoInitializeEx failed in worker";
                        return;
                    }

                    try {
                        const ir::pagegen::PageSide side = (i % 2 == 0) ? ir::pagegen::PageSide::Left : ir::pagegen::PageSide::Right;
                        ir::pagegen::ImageRGBA img = MakeBlankSurface(outW, outH);
                        const ir::pagegen::RenderOptions opts = cfg.renderOptions;
                        (void)ir::pagegen::RenderPageOverSurface(img, pageSpecs[i], side, opts, cfg.preset);

                        ir::pagegen::PageSurface ps;
                        ps.width = img.width;
                        ps.height = img.height;
                        ps.rgba = std::move(img.pixels);

                        bool hasImage = false;
                        bool hasText = false;
                        for (const auto& block : pageSpecs[i].blocks) {
                            if (!block.images.empty()) hasImage = true;
                            for (wchar_t ch : block.text) {
                                if (ch != static_cast<wchar_t>(0xFFFC) && ::iswspace(ch) == 0) {
                                    hasText = true;
                                    break;
                                }
                            }
                            if (hasText) break;
                        }
                        ps.onlyImageNoText = hasImage && !hasText;

                        pages[i] = std::move(ps);
                    } catch (const std::exception& e) {
                        std::lock_guard<std::mutex> lock(errorMutex);
                        hadError = true;
                        errorMsg = e.what();
                    }

                    if (uninit) {
                        CoUninitialize();
                    }
                };

                const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
                const unsigned workerCount = static_cast<unsigned>(pageCount < static_cast<size_t>(hw)
                    ? pageCount
                    : static_cast<size_t>(hw));
                std::vector<std::thread> workers;
                workers.reserve(workerCount);
                for (unsigned i = 0; i < workerCount; ++i) {
                    workers.emplace_back([&]() {
                        for (;;) {
                            const size_t idx = next.fetch_add(1);
                            if (idx >= pageCount) {
                                break;
                            }
                            if (hadError) {
                                break;
                            }
                            renderPage(idx);
                        }
                    });
                }
                for (auto& t : workers) {
                    t.join();
                }

                if (hadError) {
                    std::cerr << "Error while rendering pages: " << errorMsg << "\n";
                    CoUninitialize();
                    return 1;
                }
            }
        } else {
            std::vector<ir::pagegen::SectionSpec> sections = ir::pagegen::ParseVanillaBookSections(rawText, cfg.preset);

            if (!hasSpellMarkers) {
                ir::pagegen::ApplyTitlePageFontOverrides(sections, cfg.titleFont, cfg.authorFont, cfg.preset.fontSizeMultiplier,
                    cfg.preset.titlePageImageY, cfg.preset.titlePageImageScale);
            }
            if (hasSpellMarkers) {
                ir::pagegen::ApplySpellFontOverrides(sections, cfg.spellTitle, cfg.spellIncantation, cfg.spellScript,
                    cfg.preset.fontSizeMultiplier);
            }

            const std::vector<ir::pagegen::PageSpec> pageSpecs = ir::pagegen::PaginateSectionsToPages(sections, cfg.preset);

            const auto outW = static_cast<std::uint32_t>(cfg.preset.pageWidth);
            const auto outH = static_cast<std::uint32_t>(cfg.preset.pageHeight);

            pages.resize(pageSpecs.size());
            for (size_t i = 0; i < pageSpecs.size(); ++i) {
                const ir::pagegen::PageSide side = (i % 2 == 0) ? ir::pagegen::PageSide::Left : ir::pagegen::PageSide::Right;
                ir::pagegen::ImageRGBA img = MakeBlankSurface(outW, outH);
                ir::pagegen::RenderOptions pageOpts = cfg.renderOptions;
                pageOpts.pageIndex = static_cast<std::uint32_t>(i);
                (void)ir::pagegen::RenderPageOverSurface(img, pageSpecs[i], side, pageOpts, cfg.preset);

                ir::pagegen::PageSurface ps;
                ps.width = img.width;
                ps.height = img.height;
                ps.rgba = std::move(img.pixels);

                bool hasImage = false;
                bool hasText = false;
                for (const auto& block : pageSpecs[i].blocks) {
                    if (!block.images.empty()) { hasImage = true; }
                    for (wchar_t ch : block.text) {
                        if (ch != static_cast<wchar_t>(0xFFFC) && ::iswspace(ch) == 0) {
                            hasText = true;
                            break;
                        }
                    }
                    if (hasText) { break; }
                }
                ps.onlyImageNoText = hasImage && !hasText;
                pages[i] = std::move(ps);
            }
        }

        std::wcout << L"Generated pages: " << pages.size() << L"\n";

        struct PageResult {
            unsigned pageU = 0;
            std::wstring outPath;
            bool ok = false;
        };

        const size_t pageCount = pages.size();
        std::vector<PageResult> results(pageCount);

        auto processPage = [&](size_t pageIndex) {
            const bool isLeft = (pageIndex % 2 == 0);
            ir::pagegen::ImageRGBA base = isLeft ? leftBase : rightBase;

            int blendX = cfg.baseOffsetX;
            int blendY = cfg.baseOffsetY;
            if (cfg.centerContent && base.width > 0 && base.height > 0) {
                blendX = (static_cast<int>(base.width) - static_cast<int>(pages[pageIndex].width)) / 2;
                blendY = (static_cast<int>(base.height) - static_cast<int>(pages[pageIndex].height)) / 2;
            }
            if (pages[pageIndex].onlyImageNoText && base.width > 0 && base.height > 0) {
                blendX = (static_cast<int>(base.width) - static_cast<int>(pages[pageIndex].width)) / 2;
                blendY = (static_cast<int>(base.height) - static_cast<int>(pages[pageIndex].height)) / 2;
            }

            (void)ir::pagegen::AlphaBlendOver(base, pages[pageIndex], blendX, blendY);

            const size_t outIndex = pageIndex + static_cast<size_t>(cfg.outputIndexBase);
            const unsigned pageU = static_cast<unsigned>(outIndex);
            const std::wstring outPath = MakeOutPath(outDir, outputPattern, pageU);

            const ir::pagegen::PageSurface surf{base.width, base.height, base.pixels};
            const bool ok = outputPng
                ? ir::pagegen::WritePNG(outPath, surf, cfg.outputEnableAlpha)
                : ir::pagegen::WriteDDS(outPath, surf,
                    cfg.outputCompression, cfg.outputEnableAlpha, cfg.outputGenerateMips);

            results[pageIndex] = PageResult{pageU, outPath, ok};
        };

        const bool useMt = cfg.enableMultithreading && pageCount > 1;
        if (useMt) {
            const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
            const unsigned workerCount = static_cast<unsigned>(pageCount < static_cast<size_t>(hw)
                ? pageCount
                : static_cast<size_t>(hw));
            std::atomic<size_t> next{0};
            std::vector<std::thread> workers;
            workers.reserve(workerCount);
            for (unsigned i = 0; i < workerCount; ++i) {
                workers.emplace_back([&]() {
                    for (;;) {
                        const size_t idx = next.fetch_add(1);
                        if (idx >= pageCount) {
                            break;
                        }
                        processPage(idx);
                    }
                });
            }
            for (auto& t : workers) {
                t.join();
            }
        } else {
            for (size_t pageIndex = 0; pageIndex < pageCount; ++pageIndex) {
                processPage(pageIndex);
            }
        }

        for (const auto& r : results) {
            std::wcout
                << L"Page " << r.pageU << L" -> "
                << (r.ok ? L"OK " : L"FAIL ") << r.outPath << L"\n";
        }

        QueryPerformanceCounter(&t1);
        double elapsed = double(t1.QuadPart - t0.QuadPart) / double(freq.QuadPart);
        std::wcout << L"Done. Output dir: " << outDir.wstring() << L"\n";
        std::wcout << L"Total time: " << elapsed << L" sec\n";
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        CoUninitialize();
        return 1;
    }

    CoUninitialize();
    return 0;
}
