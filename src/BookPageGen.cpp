#include "PCH.h"

#include "BookPageGen.h"

#include "Logging.h"
#include "SpellIncantationDb.h"

#include "pagegen_core.h"
#include "pagegen_image.h"
#include "pagegen_log.h"
#include "pagegen_preset.h"
#include "pagegen_io.h"
#include "pagegen_raw.h"
#include "pagegen_text.h"
#include "pagegen_render.h"
#include "pagegen_title.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <fmt/format.h>

namespace
{
    thread_local bool g_comInitialized = false;

    std::wstring Utf8ToWide(const std::string& utf8)
    {
        if (utf8.empty()) {
            return {};
        }

        const int len = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
            static_cast<int>(utf8.size()), nullptr, 0);
        if (len <= 0) {
            return {};
        }

        std::wstring result(static_cast<std::size_t>(len), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
            static_cast<int>(utf8.size()), result.data(), len);
        return result;
    }

    std::string WideToUtf8(const std::wstring& wide)
    {
        if (wide.empty()) {
            return {};
        }

        const int len = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(),
            static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (len <= 0) {
            return {};
        }

        std::string result(static_cast<std::size_t>(len), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, wide.data(),
            static_cast<int>(wide.size()), result.data(), len, nullptr, nullptr);
        return result;
    }

    std::filesystem::path ResolveFontPath(const std::filesystem::path& dataDir, const std::filesystem::path& configured)
    {
        if (configured.empty()) {
            return {};
        }

        std::filesystem::path candidate = configured;
        if (candidate.is_relative()) {
            candidate = dataDir / candidate;
        }

        std::error_code ec;
        if (std::filesystem::exists(candidate, ec)) {
            return candidate;
        }

        if (!configured.empty()) {
            const auto filename = configured.filename();
            std::filesystem::path fallback1 = dataDir / L"SKSE\\Plugins\\ImmersiveReading\\fonts" / filename;
            if (std::filesystem::exists(fallback1, ec)) {
                return fallback1;
            }

            std::filesystem::path fallback2 = dataDir / L"SKSE\\Plugins\\fonts" / filename;
            if (std::filesystem::exists(fallback2, ec)) {
                return fallback2;
            }
        }

        return candidate;
    }

    ir::pagegen::PageLayoutPreset MakePresetFromSettings(const immersive_reading::PageGenSettings& settings, bool isLeft)
    {
        ir::pagegen::PageLayoutPreset preset;

        preset.pageWidth = settings.pageWidth;
        preset.pageHeight = settings.pageHeight;
        preset.marginTop = settings.marginTop;
        preset.marginBottom = settings.marginBottom;
        const std::wstring defaultFontPath = settings.defaultFontFilePath.empty()
            ? settings.fontFilePath
            : settings.defaultFontFilePath;
        const std::wstring defaultFontFamily = settings.defaultFontFamily.empty()
            ? settings.fontFamily
            : settings.defaultFontFamily;

        preset.fontFilePath = defaultFontPath;
        preset.fontFamily = defaultFontFamily;
        preset.defaultFontFilePath = defaultFontPath;
        preset.defaultFontFamily = defaultFontFamily;
        preset.fontSize = settings.fontSize;
        preset.fontSizeMultiplier = settings.fontSizeMultiplier;

        preset.fontFaces.clear();
        for (const auto& entry : settings.fontOverrides) {
            ir::pagegen::PageLayoutPreset::FontFaceOverride face;
            face.faceToken = entry.first;
            face.fontFilePath = entry.second.filePath.empty() ? defaultFontPath : entry.second.filePath;
            face.fontFamily = entry.second.family.empty() ? defaultFontFamily : entry.second.family;
            face.hasLineSpacingMul = entry.second.hasLineSpacingMul;
            face.lineSpacingMul = entry.second.lineSpacingMul;
            face.hasWordSpacing = entry.second.hasWordSpacing;
            face.wordSpacing = entry.second.wordSpacing;
            face.hasCharacterSpacing = entry.second.hasCharacterSpacing;
            face.characterSpacing = entry.second.characterSpacing;
            face.usesDefaultFontFace = entry.second.usesDefaultFontFace;
            preset.fontFaces.push_back(std::move(face));
        }
        preset.characterSpacing = settings.characterSpacing;
        preset.wordSpacing = settings.wordSpacing;
        preset.lineSpacingMul = settings.lineSpacingMul;
        preset.baselineMul = settings.baselineMul;

        if (settings.marginLeft != 0.0f || settings.marginRight != 0.0f) {
            // Single-page presets: use marginLeft/marginRight for all page variants
            preset.marginL_L = settings.marginLeft;
            preset.marginR_L = settings.marginRight;
            preset.marginL_R = settings.marginLeft;
            preset.marginR_R = settings.marginRight;
        } else if (isLeft) {
            preset.marginL_L = settings.marginL_L;
            preset.marginR_L = settings.marginR_L;
            preset.marginL_R = settings.marginL_L;
            preset.marginR_R = settings.marginR_L;
        } else {
            preset.marginL_L = settings.marginL_R;
            preset.marginR_L = settings.marginR_R;
            preset.marginL_R = settings.marginL_R;
            preset.marginR_R = settings.marginR_R;
        }

        preset.titlePageImageY = settings.titlePageImageY;
        preset.titlePageImageScale = settings.titlePageImageScale;

        return preset;
    }

    ir::pagegen::RenderOptions MakeRenderOptionsFromSettings(const immersive_reading::PageGenSettings& settings)
    {
        ir::pagegen::RenderOptions opts;
        opts.textR = settings.textR;
        opts.textG = settings.textG;
        opts.textB = settings.textB;
        opts.textA = settings.textA;
        opts.edgeNoiseMax = settings.edgeNoiseMax;
        opts.edgeNoiseWordVar = settings.edgeNoiseWordVar;
        opts.lineJitterYMin = settings.lineJitterYMin;
        opts.lineJitterYMax = settings.lineJitterYMax;
        opts.lineJitterXMin = settings.lineJitterXMin;
        opts.lineJitterXMax = settings.lineJitterXMax;
        opts.handwriteEnable = settings.handwriteEnable;
        opts.handwriteIntensity = settings.handwriteIntensity;
        opts.characterJitterY = settings.characterJitterY;
        opts.characterJitterX = settings.characterJitterX;
        opts.handwriteSeed = settings.handwriteSeed;
        opts.debugBorders = settings.debugBorders;
        opts.fontBoldSim = settings.fontBoldSim;
        return opts;
    }

    ir::pagegen::TitleFontOverride ToTitleFontOverride(const immersive_reading::PageGenSettings::TitleFontSettings& settings)
    {
        ir::pagegen::TitleFontOverride out;
        out.fontFilePath = settings.fontFilePath;
        out.fontFamily = settings.fontFamily;
        out.fontSize = settings.fontSize;
        out.hasLineSpacingMul = settings.hasLineSpacingMul;
        out.lineSpacingMul = settings.lineSpacingMul;
        out.hasBaselineMul = settings.hasBaselineMul;
        out.baselineMul = settings.baselineMul;
        out.hasWordSpacing = settings.hasWordSpacing;
        out.wordSpacing = settings.wordSpacing;
        out.hasCharacterSpacing = settings.hasCharacterSpacing;
        out.characterSpacing = settings.characterSpacing;
        out.hasFontColor = settings.hasFontColor;
        out.textR = settings.textR;
        out.textG = settings.textG;
        out.textB = settings.textB;
        out.textA = settings.textA;
        out.hasFontBoldSim = settings.hasFontBoldSim;
        out.fontBoldSim = settings.fontBoldSim;
        out.anchorY = settings.anchorY;
        return out;
    }

    ir::pagegen::SpellTextOverride ToSpellTextOverride(const immersive_reading::PageGenSettings::SpellTextSettings& settings)
    {
        ir::pagegen::SpellTextOverride out;
        out.font = ToTitleFontOverride(settings.font);
        out.hasAlignment = settings.hasAlignment;
        out.alignment = settings.alignment;
        return out;
    }

    std::string GetFormName(const RE::TESForm* form)
    {
        if (!form) {
            return {};
        }

        if (const auto* fullName = form->As<RE::TESFullName>()) {
            const auto* fullNameValue = fullName->GetFullName();
            return fullNameValue ? std::string(fullNameValue) : std::string{};
        }

        return {};
    }

    std::string GetSpellEditorId(const RE::TESObjectBOOK& book)
    {
        auto* mutableBook = const_cast<RE::TESObjectBOOK*>(&book);
        auto* spell = mutableBook->GetSpell();
        if (!spell) {
            return {};
        }
        const auto* editor = spell->GetFormEditorID();
        return editor ? std::string(editor) : std::string{};
    }

    std::wstring Utf8ToWideSafe(const std::string& utf8)
    {
        if (utf8.empty()) {
            return {};
        }
        return Utf8ToWide(utf8);
    }

    std::filesystem::path GetDataDirectory()
    {
        wchar_t buf[MAX_PATH]{};
        const auto len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return {};
        }
        std::filesystem::path p(buf);
        return p.parent_path() / L"Data";
    }

    bool StartsWithInsensitive(std::string_view text, std::string_view prefix)
    {
        if (prefix.size() > text.size()) {
            return false;
        }
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            const auto a = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
            const auto b = static_cast<char>(std::tolower(static_cast<unsigned char>(prefix[i])));
            if (a != b) {
                return false;
            }
        }
        return true;
    }

    std::string NormalizeResourcePath(std::string path)
    {
        std::replace(path.begin(), path.end(), '/', '\\');

        constexpr std::string_view kDataPrefix = "data\\";
        if (StartsWithInsensitive(path, kDataPrefix)) {
            path.erase(0, kDataPrefix.size());
        }

        while (!path.empty() && (path.front() == '\\' || path.front() == '/')) {
            path.erase(0, 1);
        }

        return path;
    }

    bool ReadResourceBytes(std::string_view resourcePath, std::vector<std::uint8_t>& outBytes)
    {
        RE::BSResourceNiBinaryStream stream{ std::string(resourcePath) };
        if (!stream.good()) {
            return false;
        }

        const std::uint32_t totalSize = stream.stream ? stream.stream->totalSize : 0;
        if (totalSize == 0) {
            return false;
        }

        outBytes.resize(totalSize);
        return stream.read(reinterpret_cast<char*>(outBytes.data()), totalSize);
    }

    bool WriteUtf8TextFile(const std::filesystem::path& filePath, const std::string& content)
    {
        std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        return out.good();
    }

    std::wstring ExtractFirstNonEmptyLine(std::wstring_view text)
    {
        if (text.empty()) {
            return {};
        }

        std::size_t start = 0;
        while (start < text.size() && (text[start] == L'\r' || text[start] == L'\n')) {
            ++start;
        }
        if (start >= text.size()) {
            return {};
        }

        const auto end = text.find_first_of(L"\r\n", start);
        if (end == std::wstring_view::npos) {
            return std::wstring(text.substr(start));
        }

        return std::wstring(text.substr(start, end - start));
    }
}

namespace immersive_reading
{
    static void InitPagegenLogBridge()
    {
        static bool initialized = false;
        if (initialized) {
            return;
        }
        initialized = true;

        ir::pagegen::log::SetLevel(ir::pagegen::log::Level::Debug);
        ir::pagegen::log::SetCallback([](ir::pagegen::log::Level level,
                                           std::string_view tag,
                                           std::string_view message) {
            spdlog::level::level_enum spdLevel;
            switch (level) {
            case ir::pagegen::log::Level::Trace:
                spdLevel = spdlog::level::trace;
                break;
            case ir::pagegen::log::Level::Debug:
                spdLevel = spdlog::level::debug;
                break;
            case ir::pagegen::log::Level::Warn:
                spdLevel = spdlog::level::warn;
                break;
            case ir::pagegen::log::Level::Error:
                spdLevel = spdlog::level::err;
                break;
            default:
                spdLevel = spdlog::level::info;
                break;
            }
            log::Log(spdLevel, tag, "{}", message);
        });

        ir::pagegen::SetResourceLoader([](std::string_view path,
                                            std::vector<std::uint8_t>& outBytes) -> bool {
            return ReadResourceBytes(path, outBytes);
        });
    }

    bool BookPageGen::EnsureCOMInitialized()
    {
        if (g_comInitialized) {
            return true;
        }

        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr) || hr == S_FALSE || hr == RPC_E_CHANGED_MODE) {
            g_comInitialized = true;
            return true;
        }

        return false;
    }

    std::string BookPageGen::MakeEdidKey(const ActiveBookInfo& info)
    {
        if (!info.editorID.empty()) {
            return info.editorID;
        }
        return fmt::format("FORMID_{:08X}", info.formID);
    }

    std::filesystem::path BookPageGen::GetOutputDir(const ActiveBookInfo& info,
        const PageGenSettings& settings)
    {
        return std::filesystem::path(settings.outputDirRelative) / std::filesystem::path(MakeEdidKey(info));
    }

    BookRenderResult BookPageGen::GeneratePages(const ActiveBookInfo& info,
        const std::string& bookTextUtf8,
        const PageGenSettings& settings,
        const std::filesystem::path& dataDir,
        const BookRenderRequest& request) const
    {
        BookRenderResult result;

        InitPagegenLogBridge();

        if (!EnsureCOMInitialized()) {
            result.errorMessage = "Failed to initialize COM";
            return result;
        }

        if (bookTextUtf8.empty()) {
            result.success = true;
            return result;
        }

        std::wstring rawText = Utf8ToWide(bookTextUtf8);
        if (rawText.empty()) {
            result.success = true;
            return result;
        }

        ir::pagegen::PageLayoutPreset preset = MakePresetFromSettings(settings, true);
        preset.dataDir = dataDir.wstring();

        ir::pagegen::TitleFontOverride titleFO = ToTitleFontOverride(settings.titleFont);
        ir::pagegen::TitleFontOverride authorFO = ToTitleFontOverride(settings.authorFont);
        auto spellTitle = ToSpellTextOverride(settings.spellTitle);
        auto spellIncantation = ToSpellTextOverride(settings.spellIncantation);
        auto spellScript = ToSpellTextOverride(settings.spellScript);

        auto resolveSpellFont = [&](ir::pagegen::SpellTextOverride& dst) {
            if (dst.font.fontFilePath.empty()) {
                return;
            }
            const auto resolved = ResolveFontPath(dataDir, dst.font.fontFilePath);
            if (!resolved.empty()) {
                dst.font.fontFilePath = resolved.wstring();
            }
        };
        resolveSpellFont(spellTitle);
        resolveSpellFont(spellIncantation);
        resolveSpellFont(spellScript);
        if (!titleFO.fontFilePath.empty()) {
            const auto resolved = ResolveFontPath(dataDir, titleFO.fontFilePath);
            if (!resolved.empty()) {
                titleFO.fontFilePath = resolved.wstring();
            }
        }
        if (!authorFO.fontFilePath.empty()) {
            const auto resolved = ResolveFontPath(dataDir, authorFO.fontFilePath);
            if (!resolved.empty()) {
                authorFO.fontFilePath = resolved.wstring();
            }
        }

        ir::pagegen::RegisterTitleFontFaces(preset, titleFO, authorFO);
        ir::pagegen::RegisterSpellFontFaces(preset, spellTitle, spellIncantation, spellScript);

        if (!preset.defaultFontFilePath.empty()) {
            const auto resolvedFont = ResolveFontPath(dataDir, preset.defaultFontFilePath);
            if (!resolvedFont.empty()) {
                preset.defaultFontFilePath = resolvedFont.wstring();
                preset.fontFilePath = preset.defaultFontFilePath;
            }
            std::error_code ec;
            if (!resolvedFont.empty() && !std::filesystem::exists(resolvedFont, ec)) {
                result.errorMessage = "Font file not found: " + log::RelativePathForLog(resolvedFont);
                return result;
            }
        }

        for (auto& face : preset.fontFaces) {
            if (face.fontFilePath.empty()) {
                continue;
            }
            const auto resolved = ResolveFontPath(dataDir, face.fontFilePath);
            if (!resolved.empty()) {
                face.fontFilePath = resolved.wstring();
            }
        }

        ir::pagegen::NormalizeFontFamilies(preset);

        ir::pagegen::PageGenConfig cfg;
        cfg.preset = preset;
        cfg.titleFont = titleFO;
        cfg.authorFont = authorFO;
        cfg.spellTitle = spellTitle;
        cfg.spellIncantation = spellIncantation;
        cfg.spellScript = spellScript;

        const ir::pagegen::RenderOptions opts = MakeRenderOptionsFromSettings(settings);
        std::vector<ir::pagegen::PageSurface> surfaces;
        std::size_t totalPages = 0;
        try {
            const bool isSpellBook = info.book && info.book->TeachesSpell();
            bool spellIncantationDataAvailable = false;
            ir::pagegen::RawTextContext context{};
            context.isSpellBook = isSpellBook;
            if (isSpellBook && info.book) {
                std::string title;
                if (auto* spell = info.book->GetSpell()) {
                    title = GetFormName(spell);
                }
                if (title.empty()) {
                    title = GetSpellEditorId(*info.book);
                }
                if (!title.empty()) {
                    context.spellTitle = Utf8ToWideSafe(title);
                }

                std::string spellLookupKey = (!info.spellEditorID.empty())
                    ? info.spellEditorID
                    : GetSpellEditorId(*info.book);

                RE::FormID spellFormID = 0;
                if (auto* spell = info.book->GetSpell()) {
                    spellFormID = spell->GetFormID();
                }

                const auto dataDirForDb = GetDataDirectory();
                if (!dataDirForDb.empty()) {
                    auto& db = SpellIncantationDb::GetSingleton();
                    db.EnsureInitialized(dataDirForDb);
                    spellIncantationDataAvailable = db.GetLoadedFilesCount() > 0;
                    context.incantationOverride = db.FindByEditorIdOrFormId(spellLookupKey, spellFormID);
                }

                result.incantationFound = context.incantationOverride.has_value();
                if (spellIncantationDataAvailable) {
                    context.fallbackDescription = rawText;
                }
            }

            auto transformed = ir::pagegen::TransformRawBookText(rawText, cfg, context);
            if (isSpellBook && info.book && transformed.incantationFound) {
                result.incantationFound = true;
            }

            std::wstring finalText = transformed.transformedText.empty() ? rawText : transformed.transformedText;
            if (isSpellBook && !spellIncantationDataAvailable && !result.incantationFound &&
                !transformed.transformedText.empty()) {
                const auto headerOnly = ExtractFirstNonEmptyLine(transformed.transformedText);
                if (!headerOnly.empty()) {
                    finalText = std::move(headerOnly);
                }
            }
            if (settings.debugBookText) {
                const auto outputDir = dataDir / GetOutputDir(info, settings);
                std::error_code ioEc;
                std::filesystem::create_directories(outputDir, ioEc);
                if (ioEc) {
                    log::Warn("PAGEGEN", "DebugBookText: failed to create directory '{}' error='{}'",
                        log::RelativePathForLog(outputDir), ioEc.message());
                } else {
                    const auto genPath = outputDir / "BookTextGen.txt";
                    const std::string finalTextUtf8 = WideToUtf8(finalText);
                    if (!WriteUtf8TextFile(genPath, finalTextUtf8)) {
                        log::Warn("PAGEGEN", "DebugBookText: failed to write '{}'",
                            log::RelativePathForLog(genPath));
                    } else {
                        log::Debug("PAGEGEN", "DebugBookText: wrote generated text '{}'",
                            log::RelativePathForLog(genPath));
                    }
                }
            }
            auto sections = ir::pagegen::ParseVanillaBookSections(finalText, preset);

            const bool hasSpellMarkers = ir::pagegen::ContainsSpellMarkers(finalText);
            if (!isSpellBook && !hasSpellMarkers) {
                ir::pagegen::ApplyTitlePageFontOverrides(sections, titleFO, authorFO, settings.fontSizeMultiplier,
                    settings.titlePageImageY, settings.titlePageImageScale);
            }

            if (isSpellBook || hasSpellMarkers) {
                ir::pagegen::ApplySpellFontOverrides(sections, spellTitle, spellIncantation, spellScript,
                    settings.fontSizeMultiplier);
            }

            auto pages = ir::pagegen::PaginateSectionsToPages(sections, preset);
            totalPages = pages.size();

            const auto outW = static_cast<std::uint32_t>(preset.pageWidth);
            const auto outH = static_cast<std::uint32_t>(preset.pageHeight);

            const int firstPage = std::max(request.firstPage, 1);
            const int maxPage = static_cast<int>(totalPages);
            const int lastPage = request.pageCount > 0
                ? std::min(firstPage + request.pageCount - 1, maxPage)
                : maxPage;

            if (firstPage > maxPage) {
                result.success = true;
                result.totalPages = totalPages;
                result.generatedPages = 0;
                return result;
            }

            surfaces.reserve(static_cast<std::size_t>(lastPage - firstPage + 1));
            for (int pageIndex = firstPage; pageIndex <= lastPage; ++pageIndex) {
                const std::size_t i = static_cast<std::size_t>(pageIndex - 1);
                const auto side = (i % 2 == 0)
                    ? ir::pagegen::PageSide::Left
                    : ir::pagegen::PageSide::Right;

                ir::pagegen::ImageRGBA img;
                img.width = outW;
                img.height = outH;
                img.pixels.resize(static_cast<size_t>(outW) * outH * 4u, 0);

                ir::pagegen::RenderOptions pageOpts = opts;
                pageOpts.pageIndex = static_cast<std::uint32_t>(i);
                ir::pagegen::RenderPageOverSurface(img, pages[i], side, pageOpts, preset);

                ir::pagegen::PageSurface ps;
                ps.width = img.width;
                ps.height = img.height;
                ps.rgba = std::move(img.pixels);

                bool hasImage = false;
                bool hasText = false;
                for (const auto& block : pages[i].blocks) {
                    if (!block.images.empty()) { hasImage = true; }
                    for (wchar_t ch : block.text) {
                        if (ch != static_cast<wchar_t>(0xFFFC) && std::iswspace(ch) == 0) {
                            hasText = true;
                            break;
                        }
                    }
                    if (hasText) { break; }
                }
                ps.onlyImageNoText = hasImage && !hasText;
                surfaces.push_back(std::move(ps));
            }
        } catch (const std::exception& e) {
            result.errorMessage = std::string("PageGenCore exception: ") + e.what();
            return result;
        }

        if (surfaces.empty()) {
            result.success = true;
            return result;
        }

        const auto outputDir = dataDir / GetOutputDir(info, settings);
        std::error_code ec;
        std::filesystem::create_directories(outputDir, ec);
        if (ec) {
            result.errorMessage = "Cannot create output directory: " + ec.message();
            return result;
        }

        ir::pagegen::ImageRGBA baseLeft;
        if (settings.preferResourceForBasePage) {
            const std::string resourcePath = NormalizeResourcePath(WideToUtf8(settings.basePagePath));
            std::vector<std::uint8_t> resourceBytes;
            if (ReadResourceBytes(resourcePath, resourceBytes)) {
                try {
                    baseLeft = ir::pagegen::LoadImageRGBAFromMemory(resourceBytes.data(), resourceBytes.size());
                    log::Debug("PAGEGEN", "Base page loaded from resource path='{}' size={}x{}",
                        log::RelativePathForLog(resourcePath),
                        baseLeft.width,
                        baseLeft.height);
                } catch (const std::exception& e) {
                    log::Warn("PAGEGEN", "Base page resource decode failed path='{}' error='{}'",
                        log::RelativePathForLog(resourcePath),
                        e.what());
                }
            } else {
                log::Warn("PAGEGEN", "Base page resource load failed path='{}'",
                    log::RelativePathForLog(resourcePath));
            }
        } else {
            const std::filesystem::path basePageFullPath = dataDir / settings.basePagePath;
            try {
                baseLeft = ir::pagegen::LoadImageRGBA(basePageFullPath.wstring());
                log::Debug("PAGEGEN", "Base page loaded from file path='{}' size={}x{}",
                    log::RelativePathForLog(basePageFullPath),
                    baseLeft.width,
                    baseLeft.height);
            } catch (const std::exception&) {
            }
        }

        ir::pagegen::ImageRGBA baseRight = baseLeft;
        const bool haveBaseLeft = !baseLeft.empty();
        const bool haveBaseRight = !baseRight.empty();

        result.totalPages = totalPages;

        const int firstPage = std::max(request.firstPage, 1);
        const int lastPage = request.pageCount > 0
            ? std::min(firstPage + request.pageCount - 1, static_cast<int>(result.totalPages))
            : static_cast<int>(result.totalPages);

        int pageNum = firstPage;
        for (const auto& surface : surfaces) {
            const bool isLeft = ((pageNum - 1) % 2 == 0);
            if (surface.empty()) {
                ++pageNum;
                continue;
            }

            wchar_t filename[64]{};
            std::swprintf(filename, sizeof(filename) / sizeof(wchar_t), L"page%u.dds", pageNum);
            const std::filesystem::path outPath = outputDir / filename;

            ir::pagegen::ImageRGBA& base = isLeft ? baseLeft : baseRight;
            const bool haveBase = isLeft ? haveBaseLeft : haveBaseRight;

            if (haveBase) {
                ir::pagegen::ImageRGBA pageImage;
                pageImage.width = base.width;
                pageImage.height = base.height;
                pageImage.pixels = base.pixels;

                int blendX = settings.baseOffsetX;
                int blendY = settings.baseOffsetY;
                if (settings.centerContent && pageImage.width > 0 && pageImage.height > 0) {
                    blendX = (static_cast<int>(pageImage.width) - static_cast<int>(surface.width)) / 2;
                    blendY = (static_cast<int>(pageImage.height) - static_cast<int>(surface.height)) / 2;
                }
                if (surface.onlyImageNoText && pageImage.width > 0 && pageImage.height > 0) {
                    blendX = (static_cast<int>(pageImage.width) - static_cast<int>(surface.width)) / 2;
                    blendY = (static_cast<int>(pageImage.height) - static_cast<int>(surface.height)) / 2;
                }

                ir::pagegen::AlphaBlendOver(pageImage, surface, blendX, blendY);

                if (!ir::pagegen::WriteDDS_Encoded(outPath.wstring(), pageImage,
                        settings.compression, settings.enableAlpha, settings.generateMips)) {
                    result.errorMessage = "Failed to write DDS: " + log::RelativePathForLog(outPath);
                    return result;
                }
            } else {
                if (!ir::pagegen::WriteDDS_Encoded(outPath.wstring(),
                        ir::pagegen::ImageRGBA{surface.width, surface.height, surface.rgba},
                        settings.compression, settings.enableAlpha, settings.generateMips)) {
                    result.errorMessage = "Failed to write DDS: " + log::RelativePathForLog(outPath);
                    return result;
                }
            }

            const auto relW = (GetOutputDir(info, settings) / filename).wstring();
            result.relativePaths.push_back(WideToUtf8(relW));

            ++pageNum;
            if (pageNum > lastPage) {
                break;
            }
        }

        if (lastPage >= firstPage) {
            result.generatedPages = static_cast<std::size_t>(lastPage - firstPage + 1);
        }

        result.success = true;
        return result;
    }
}
