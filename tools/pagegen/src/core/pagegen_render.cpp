#include "pagegen_render.h"

#include <Windows.h>

#include "pagegen_types.h"
#include "pagegen_image.h"
#include "pagegen_log.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sstream>
#include <unordered_map>
#include <vector>

#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace ir::pagegen {

namespace {
    ResourceBytesCallback g_resourceLoader;
}

void SetResourceLoader(ResourceBytesCallback callback)
{
    g_resourceLoader = std::move(callback);
}

static Microsoft::WRL::ComPtr<IWICImagingFactory> CreateWicFactory()
{
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        throw std::runtime_error("CoCreateInstance(CLSID_WICImagingFactory) failed");
    }
    return factory;
}

static Microsoft::WRL::ComPtr<ID2D1Factory> CreateD2DFactory()
{
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        throw std::runtime_error("D2D1CreateFactory failed");
    }
    return factory;
}

static Microsoft::WRL::ComPtr<IDWriteFactory> CreateDWriteFactory()
{
    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    HRESULT hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(factory.GetAddressOf()));
    if (FAILED(hr)) {
        throw std::runtime_error("DWriteCreateFactory(ISOLATED) failed");
    }
    return factory;
}

struct CustomFontCollection
{
    Microsoft::WRL::ComPtr<IDWriteFactory3> factory3;
    Microsoft::WRL::ComPtr<IDWriteFontCollection1> collection;
    std::wstring familyName;
};

static std::wstring GetFirstFamilyName(IDWriteFontCollection* col)
{
    if (!col) {
        return L"";
    }

    const UINT32 familyCount = col->GetFontFamilyCount();
    if (familyCount == 0) {
        return L"";
    }

    Microsoft::WRL::ComPtr<IDWriteFontFamily> fam;
    if (FAILED(col->GetFontFamily(0, &fam))) {
        return L"";
    }

    Microsoft::WRL::ComPtr<IDWriteLocalizedStrings> names;
    if (FAILED(fam->GetFamilyNames(&names))) {
        return L"";
    }

    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(names->FindLocaleName(L"ru-ru", &index, &exists)) || !exists) {
        names->FindLocaleName(L"en-us", &index, &exists);
        if (!exists) {
            index = 0;
        }
    }

    UINT32 len = 0;
    if (FAILED(names->GetStringLength(index, &len))) {
        return L"";
    }

    std::wstring out(len + 1, L'\0');
    if (FAILED(names->GetString(index, out.data(), len + 1))) {
        return L"";
    }
    out.resize(len);
    return out;
}

static CustomFontCollection LoadFontCollectionFromFiles(const std::vector<std::wstring>& fontPaths)
{
    CustomFontCollection out{};

    if (fontPaths.empty()) {
        return out;
    }

    Microsoft::WRL::ComPtr<IDWriteFactory3> f3;
    HRESULT hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory3),
        reinterpret_cast<IUnknown**>(f3.GetAddressOf()));
    if (FAILED(hr)) {
        return out;
    }

    Microsoft::WRL::ComPtr<IDWriteFontSetBuilder> builder;
    if (FAILED(f3->CreateFontSetBuilder(&builder))) {
        return out;
    }

    for (const auto& fontPath : fontPaths) {
        if (fontPath.empty()) {
            continue;
        }

        Microsoft::WRL::ComPtr<IDWriteFontFile> fontFile;
        if (FAILED(f3->CreateFontFileReference(fontPath.c_str(), nullptr, &fontFile))) {
            continue;
        }

        Microsoft::WRL::ComPtr<IDWriteFontFaceReference> faceRef;
        if (FAILED(f3->CreateFontFaceReference(fontFile.Get(), 0, DWRITE_FONT_SIMULATIONS_NONE, &faceRef))) {
            continue;
        }

        (void)builder->AddFontFaceReference(faceRef.Get());
    }

    Microsoft::WRL::ComPtr<IDWriteFontSet> fontSet;
    if (FAILED(builder->CreateFontSet(&fontSet))) {
        return out;
    }

    Microsoft::WRL::ComPtr<IDWriteFontCollection1> collection;
    if (FAILED(f3->CreateFontCollectionFromFontSet(fontSet.Get(), &collection))) {
        return out;
    }

    out.factory3 = f3;
    out.collection = collection;
    out.familyName = GetFirstFamilyName(collection.Get());
    return out;
}

std::wstring LoadFontFamilyFromFile(const std::wstring& fontFilePath)
{
    if (fontFilePath.empty()) {
        return {};
    }
    const auto collection = LoadFontCollectionFromFiles({ fontFilePath });
    return collection.familyName;
}

static Microsoft::WRL::ComPtr<IDWriteFontCollection> GetSystemFontCollection(IDWriteFactory* dwrite)
{
    if (!dwrite) {
        return nullptr;
    }
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    HRESULT hr = dwrite->GetSystemFontCollection(&fonts, FALSE);
    if (FAILED(hr)) {
        return nullptr;
    }
    return fonts;
}

static bool FontFamilyExists(IDWriteFontCollection* fonts, const std::wstring& family)
{
    if (!fonts || family.empty()) {
        return false;
    }
    UINT32 idx = 0;
    BOOL exists = FALSE;
    return SUCCEEDED(fonts->FindFamilyName(family.c_str(), &idx, &exists)) && exists;
}

static std::uint8_t Premul(std::uint8_t c, std::uint8_t a)
{
    return static_cast<std::uint8_t>((static_cast<unsigned>(c) * static_cast<unsigned>(a) + 127u) / 255u);
}

static std::uint8_t Unpremul(std::uint8_t c, std::uint8_t a)
{
    if (a == 0) {
        return 0;
    }
    unsigned v = static_cast<unsigned>(c) * 255u + static_cast<unsigned>(a) / 2u;
    v /= static_cast<unsigned>(a);
    return static_cast<std::uint8_t>(std::min(v, 255u));
}

struct __declspec(uuid("7A9C8A44-5F9F-4C6B-9D9E-5E2F0B3D2C11")) IJitterEffect : IUnknown
{
    virtual void GetOffsets(float* dx, float* dy) = 0;
};

class JitterEffect final : public IJitterEffect
{
public:
    JitterEffect(float dx, float dy) : _ref(1), _dx(dx), _dy(dy) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IJitterEffect)) {
            *ppvObject = static_cast<IJitterEffect*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&_ref));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG val = static_cast<ULONG>(InterlockedDecrement(&_ref));
        if (val == 0) {
            delete this;
        }
        return val;
    }

    void GetOffsets(float* dx, float* dy) override
    {
        if (dx) {
            *dx = _dx;
        }
        if (dy) {
            *dy = _dy;
        }
    }

private:
    ~JitterEffect() = default;

    volatile LONG _ref = 0;
    float _dx = 0.0f;
    float _dy = 0.0f;
};

static Microsoft::WRL::ComPtr<IUnknown> MakeJitterEffect(float dx, float dy)
{
    Microsoft::WRL::ComPtr<IUnknown> out;
    out.Attach(static_cast<IUnknown*>(new JitterEffect(dx, dy)));
    return out;
}

class DWriteJitterRenderer final : public IDWriteTextRenderer
{
public:
    DWriteJitterRenderer(ID2D1RenderTarget* rt, ID2D1Brush* brush)
        : _ref(1), _rt(rt), _brush(brush)
    {
        if (_rt) {
            _rt->AddRef();
        }
        if (_brush) {
            _brush->AddRef();
        }
    }

    ~DWriteJitterRenderer()
    {
        if (_rt) {
            _rt->Release();
        }
        if (_brush) {
            _brush->Release();
        }
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextRenderer) || riid == __uuidof(IDWritePixelSnapping)) {
            *ppvObject = static_cast<IDWriteTextRenderer*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&_ref));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG val = static_cast<ULONG>(InterlockedDecrement(&_ref));
        if (val == 0) {
            delete this;
        }
        return val;
    }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* isDisabled) override
    {
        if (!isDisabled) {
            return E_POINTER;
        }
        *isDisabled = FALSE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override
    {
        if (!transform || !_rt) {
            return E_POINTER;
        }
        D2D1_MATRIX_3X2_F d2dTransform{};
        _rt->GetTransform(&d2dTransform);
        transform->m11 = d2dTransform._11;
        transform->m12 = d2dTransform._12;
        transform->m21 = d2dTransform._21;
        transform->m22 = d2dTransform._22;
        transform->dx = d2dTransform._31;
        transform->dy = d2dTransform._32;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override
    {
        if (!pixelsPerDip || !_rt) {
            return E_POINTER;
        }
        FLOAT dpiX = 96.0f;
        FLOAT dpiY = 96.0f;
        _rt->GetDpi(&dpiX, &dpiY);
        *pixelsPerDip = dpiX / 96.0f;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*, FLOAT baselineOriginX, FLOAT baselineOriginY,
        DWRITE_MEASURING_MODE measuringMode,
        const DWRITE_GLYPH_RUN* glyphRun,
        const DWRITE_GLYPH_RUN_DESCRIPTION*, IUnknown* clientDrawingEffect) override
    {
        float dx = 0.0f;
        float dy = 0.0f;
        if (clientDrawingEffect) {
            Microsoft::WRL::ComPtr<IJitterEffect> effect;
            if (SUCCEEDED(clientDrawingEffect->QueryInterface(__uuidof(IJitterEffect), &effect)) && effect) {
                effect->GetOffsets(&dx, &dy);
            }
        }

        if (_rt && _brush && glyphRun) {
            _rt->DrawGlyphRun(D2D1::Point2F(baselineOriginX + dx, baselineOriginY + dy), glyphRun, _brush, measuringMode);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(
        void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawStrikethrough(
        void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawInlineObject(
        void* clientDrawingContext, FLOAT originX, FLOAT originY,
        IDWriteInlineObject* inlineObject, BOOL isSideways, BOOL isRightToLeft, IUnknown* clientDrawingEffect) override
    {
        if (inlineObject) {
            return inlineObject->Draw(clientDrawingContext, this, originX, originY, isSideways, isRightToLeft, clientDrawingEffect);
        }
        return S_OK;
    }

private:
    volatile LONG _ref = 0;
    ID2D1RenderTarget* _rt = nullptr;
    ID2D1Brush* _brush = nullptr;
};

class InlineBitmapObject final : public IDWriteInlineObject
{
public:
    InlineBitmapObject(float width, float height, float baseline, Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap,
                       float pageBoundsW = 0.0f, float pageBoundsH = 0.0f,
                       float metricsBottomPadding = 0.0f)
        : _ref(1), _width(width), _height(height), _baseline(baseline)
        , _pageBoundsW(pageBoundsW), _pageBoundsH(pageBoundsH)
        , _metricsBottomPadding(metricsBottomPadding), _bitmap(std::move(bitmap))
    {
        if (_baseline < 0.0f) {
            _baseline = 0.0f;
        }
        if (_baseline > _height) {
            _baseline = _height;
        }
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteInlineObject)) {
            *ppvObject = static_cast<IDWriteInlineObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&_ref));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG val = static_cast<ULONG>(InterlockedDecrement(&_ref));
        if (val == 0) {
            delete this;
        }
        return val;
    }

    HRESULT STDMETHODCALLTYPE Draw(
        void* clientDrawingContext, IDWriteTextRenderer*, FLOAT originX, FLOAT originY,
        BOOL, BOOL, IUnknown* clientDrawingEffect) override
    {
        (void)clientDrawingEffect;
        if (!_bitmap) {
            return S_OK;
        }

        auto* rt = reinterpret_cast<ID2D1RenderTarget*>(clientDrawingContext);
        if (!rt) {
            return S_OK;
        }

        float fx = originX;
        float fy = originY - _baseline;
        if (_pageBoundsW > 0.0f && _pageBoundsH > 0.0f) {
            if (fx + _width > _pageBoundsW) fx = _pageBoundsW - _width;
            if (fy + _height > _pageBoundsH) fy = _pageBoundsH - _height;
            if (fx < 0.0f) fx = 0.0f;
            if (fy < 0.0f) fy = 0.0f;
        }

        const D2D1_RECT_F dest = D2D1::RectF(fx, fy, fx + _width, fy + _height);
        rt->DrawBitmap(_bitmap.Get(), dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* metrics) override
    {
        if (!metrics) {
            return E_POINTER;
        }
        metrics->width = _width;
        metrics->height = (_height - _baseline) + _metricsBottomPadding;
        metrics->baseline = _baseline;
        metrics->supportsSideways = FALSE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* overhangs) override
    {
        if (!overhangs) {
            return E_POINTER;
        }
        *overhangs = {};
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetBreakConditions(
        DWRITE_BREAK_CONDITION* breakConditionBefore,
        DWRITE_BREAK_CONDITION* breakConditionAfter) override
    {
        if (breakConditionBefore) {
            *breakConditionBefore = DWRITE_BREAK_CONDITION_NEUTRAL;
        }
        if (breakConditionAfter) {
            *breakConditionAfter = DWRITE_BREAK_CONDITION_NEUTRAL;
        }
        return S_OK;
    }

private:
    ~InlineBitmapObject() = default;

    volatile LONG _ref = 0;
    float _width = 0.0f;
    float _height = 0.0f;
    float _baseline = 0.0f;
    float _pageBoundsW = 0.0f;
    float _pageBoundsH = 0.0f;
    float _metricsBottomPadding = 0.0f;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> _bitmap;
};

static std::vector<std::wstring> CollectFontFilePaths(const PageLayoutPreset& preset)
{
    std::vector<std::wstring> out;
    auto pushUnique = [&](const std::wstring& path) {
        if (path.empty()) {
            return;
        }
        if (std::find(out.begin(), out.end(), path) == out.end()) {
            out.push_back(path);
        }
    };

    const std::wstring defaultPath = preset.defaultFontFilePath.empty() ? preset.fontFilePath : preset.defaultFontFilePath;
    pushUnique(defaultPath);
    for (const auto& face : preset.fontFaces) {
        pushUnique(face.fontFilePath);
    }

    return out;
}

static void NormalizeFontFamilyEntry(PageLayoutPreset::FontFaceOverride& entry,
    const CustomFontCollection& customFonts,
    IDWriteFontCollection* fonts,
    const std::wstring& fallbackFamily)
{
    if (entry.fontFilePath.empty()) {
        return;
    }

    if (fonts && !entry.fontFamily.empty() && FontFamilyExists(fonts, entry.fontFamily)) {
        return;
    }

    if (!customFonts.collection || customFonts.familyName.empty()) {
        if (!fallbackFamily.empty()) {
            entry.fontFamily = fallbackFamily;
        }
        return;
    }

    entry.fontFamily = customFonts.familyName;
}

static std::wstring GetDefaultFontFamilyName(const PageLayoutPreset& preset, const CustomFontCollection& customFonts)
{
    if (!preset.defaultFontFamily.empty()) {
        return preset.defaultFontFamily;
    }
    if (!preset.fontFamily.empty()) {
        return preset.fontFamily;
    }
    return customFonts.familyName;
}

void NormalizeFontFamilies(PageLayoutPreset& preset)
{
    CustomFontCollection defaultFonts;
    std::vector<std::wstring> defaults;
    const std::wstring defaultPath = preset.defaultFontFilePath.empty()
        ? preset.fontFilePath
        : preset.defaultFontFilePath;
    if (!defaultPath.empty()) {
        defaults.push_back(defaultPath);
    }
    if (!defaults.empty()) {
        defaultFonts = LoadFontCollectionFromFiles(defaults);
    }

    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite = CreateDWriteFactory();
    Microsoft::WRL::ComPtr<IDWriteFontCollection> systemFonts = GetSystemFontCollection(dwrite.Get());

    for (auto& entry : preset.fontFaces) {
        CustomFontCollection faceFonts;
        if (!entry.fontFilePath.empty()) {
            faceFonts = LoadFontCollectionFromFiles({ entry.fontFilePath });
        }
        const std::wstring fallbackFamily =
            !faceFonts.familyName.empty() ? faceFonts.familyName : defaultFonts.familyName;
        NormalizeFontFamilyEntry(entry, faceFonts, systemFonts.Get(), fallbackFamily);
    }

    if (!preset.defaultFontFamily.empty() && systemFonts && FontFamilyExists(systemFonts.Get(), preset.defaultFontFamily)) {
        return;
    }

    if (!defaultFonts.familyName.empty()) {
        preset.defaultFontFamily = defaultFonts.familyName;
    }
}

static std::filesystem::path ResolveImagePath(const PageLayoutPreset& preset, const std::wstring& src)
{
    if (src.empty()) {
        return {};
    }

    std::filesystem::path path(src);
    if (path.is_relative() && !preset.dataDir.empty()) {
        path = std::filesystem::path(preset.dataDir) / path;
    }
    {
        std::wstringstream msg;
        msg << L"resolve img src='" << src << L"' dataDir='" << preset.dataDir
            << L"' -> '" << path.wstring() << L"'";
        log::DebugW("PAGEGEN_IMG", msg.str());
    }
    return path;
}

static std::string WideToUtf8(std::wstring_view wide)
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

static bool StartsWithInsensitive(std::string_view text, std::string_view prefix)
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

static std::string NormalizeResourcePathUtf8(std::string path)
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

static std::wstring NormalizeResourcePathWide(std::wstring path)
{
    std::replace(path.begin(), path.end(), L'/', L'\\');

    constexpr std::wstring_view kDataPrefix = L"data\\";
    if (path.size() >= kDataPrefix.size()) {
        bool match = true;
        for (std::size_t i = 0; i < kDataPrefix.size(); ++i) {
            const auto a = static_cast<wchar_t>(std::towlower(path[i]));
            const auto b = static_cast<wchar_t>(std::towlower(kDataPrefix[i]));
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) {
            path.erase(0, kDataPrefix.size());
        }
    }

    while (!path.empty() && (path.front() == L'\\' || path.front() == L'/')) {
        path.erase(0, 1);
    }

    return path;
}

static bool LoadImageRGBAFromResourcePath(const std::wstring& path, ImageRGBA& outImage)
{
    if (!g_resourceLoader) {
        std::wstringstream msg;
        msg << L"no resource loader registered, cannot load img src='" << path << L"'";
        log::WarnW("PAGEGEN_IMG", msg.str());
        return false;
    }

    const std::string resourcePath = NormalizeResourcePathUtf8(WideToUtf8(path));
    if (resourcePath.empty()) {
        log::WarnW("PAGEGEN_IMG", L"resource path normalization produced empty path");
        return false;
    }

    {
        std::wstringstream msg;
        msg << L"resource load begin path='" << path << L"' normalized='" << std::wstring(resourcePath.begin(), resourcePath.end()) << L"'";
        log::DebugW("PAGEGEN_IMG", msg.str());
    }

    std::vector<std::uint8_t> bytes;
    if (!g_resourceLoader(resourcePath, bytes)) {
        std::wstringstream msg;
        msg << L"resource loader failed path='" << path << L"' normalized='" << std::wstring(resourcePath.begin(), resourcePath.end()) << L"'";
        log::WarnW("PAGEGEN_IMG", msg.str());
        return false;
    }

    if (bytes.empty()) {
        std::wstringstream msg;
        msg << L"resource loader returned empty bytes path='" << path << L"' normalized='" << std::wstring(resourcePath.begin(), resourcePath.end()) << L"'";
        log::WarnW("PAGEGEN_IMG", msg.str());
        return false;
    }

    {
        std::wstringstream msg;
        msg << L"resource loaded path='" << path << L"' normalized='" << std::wstring(resourcePath.begin(), resourcePath.end()) << L"' bytes=" << bytes.size();
        log::DebugW("PAGEGEN_IMG", msg.str());
    }

    outImage = LoadImageRGBAFromMemoryFile(bytes.data(), bytes.size());
    if (outImage.empty()) {
        std::wstringstream msg;
        msg << L"resource decode failed path='" << path << L"' bytes=" << bytes.size();
        log::WarnW("PAGEGEN_IMG", msg.str());
        return false;
    }

    {
        std::wstringstream msg;
        msg << L"resource decode ok path='" << path << L"' size=" << outImage.width << L"x" << outImage.height;
        log::DebugW("PAGEGEN_IMG", msg.str());
    }
    return true;
}

static bool ResolveInlineImageSize(const InlineImage& img,
    const PageLayoutPreset& preset,
    std::unordered_map<std::wstring, ImageRGBA>& cache,
    float& outW,
    float& outH)
{
    if (img.src.empty()) {
        return false;
    }

    const std::wstring resourceKey = NormalizeResourcePathWide(img.src);
    if (resourceKey.empty()) {
        return false;
    }

    ImageRGBA* image = nullptr;
    auto it = cache.find(resourceKey);
    if (it != cache.end()) {
        std::wstringstream cacheMsg;
        cacheMsg << L"inline img cache hit src='" << resourceKey << L"' "
            << it->second.width << L"x" << it->second.height;
        log::DebugW("PAGEGEN_IMG", cacheMsg.str());
        image = &it->second;
    } else {
        try {
            std::wstringstream beginMsg;
            beginMsg << L"inline img load start src='" << resourceKey << L"'";
            log::DebugW("PAGEGEN_IMG", beginMsg.str());

            ImageRGBA loaded;
            if (LoadImageRGBAFromResourcePath(resourceKey, loaded)) {
                std::wstringstream srcMsg;
                srcMsg << L"loaded img from resource '" << resourceKey << L"' "
                    << loaded.width << L"x" << loaded.height;
                log::DebugW("PAGEGEN_IMG", srcMsg.str());
            } else {
                std::wstringstream failMsg;
                failMsg << L"resource load failed for img src='" << resourceKey << L"'";
                log::WarnW("PAGEGEN_IMG", failMsg.str());
                throw std::runtime_error("resource load failed");
            }

            auto [ins, ok] = cache.emplace(resourceKey, std::move(loaded));
            image = &ins->second;
        } catch (const std::exception& e) {
            std::wstringstream msg;
            msg << L"failed to load img '" << resourceKey << L"': " << e.what();
            log::WarnW("PAGEGEN_IMG", msg.str());
            return false;
        } catch (...) {
            std::wstringstream msg;
            msg << L"failed to load img '" << resourceKey << L"': unknown error";
            log::WarnW("PAGEGEN_IMG", msg.str());
            return false;
        }
    }

    if (!image || image->empty()) {
        std::wstringstream msg;
        msg << L"img empty after load: '" << resourceKey << L"'";
        log::WarnW("PAGEGEN_IMG", msg.str());
        return false;
    }

    const float intrinsicW = static_cast<float>(image->width);
    const float intrinsicH = static_cast<float>(image->height);

    float width = img.width;
    float height = img.height;

    if (width <= 0.0f && height <= 0.0f) {
        width = intrinsicW;
        height = intrinsicH;
    } else if (width > 0.0f && height <= 0.0f) {
        height = (intrinsicH > 0.0f) ? (width * (intrinsicH / intrinsicW)) : width;
    } else if (height > 0.0f && width <= 0.0f) {
        width = (intrinsicW > 0.0f) ? (height * (intrinsicW / intrinsicH)) : height;
    }

    outW = width;
    outH = height;
    {
        std::wstringstream msg;
        msg << L"inline img size: src='" << resourceKey
            << L"' w=" << outW << L" h=" << outH;
        log::DebugW("PAGEGEN_IMG", msg.str());
    }
    return true;
}

static float MeasureImageBlockHeight(const RichTextBlock& block,
    float contentWidth,
    float contentHeight,
    const PageLayoutPreset& preset,
    std::unordered_map<std::wstring, ImageRGBA>& imageCache)
{
    {
        std::wstringstream msg;
        msg << L"MeasureImageBlockHeight src='" << block.imageSrc
            << L"' requested=" << block.imageWidth << L"x" << block.imageHeight
            << L" content=" << contentWidth << L"x" << contentHeight;
        log::InfoW("PAGEGEN", msg.str());
    }

    InlineImage tmp;
    tmp.src = block.imageSrc;
    tmp.width = block.imageWidth;
    tmp.height = block.imageHeight;

    float w = 0.0f;
    float h = 0.0f;
    if (!ResolveInlineImageSize(tmp, preset, imageCache, w, h)) {
        std::wstringstream msg;
        msg << L"MeasureImageBlockHeight failed src='" << block.imageSrc << L"'";
        log::WarnW("PAGEGEN", msg.str());
        return 0.0f;
    }

    if (contentWidth > 0.0f && w > contentWidth) {
        const float scale = contentWidth / w;
        h *= scale;
        w = contentWidth;
    }
    if (contentHeight > 0.0f && h > contentHeight) {
        const float scale = contentHeight / h;
        w *= scale;
        h = contentHeight;
    }

    {
        std::wstringstream msg;
        msg << L"MeasureImageBlockHeight resolved src='" << block.imageSrc
            << L"' final=" << w << L"x" << h;
        log::InfoW("PAGEGEN", msg.str());
    }
    return h;
}

static Microsoft::WRL::ComPtr<ID2D1Bitmap> CreateBitmapFromRGBA(ID2D1RenderTarget* rt, const ImageRGBA& image)
{
    if (!rt || image.empty()) {
        return nullptr;
    }

    const UINT width = image.width;
    const UINT height = image.height;
    const UINT stride = width * 4u;

    std::vector<std::uint8_t> pbgra;
    pbgra.resize(static_cast<size_t>(stride) * static_cast<size_t>(height));

    for (UINT y = 0; y < height; ++y) {
        const std::uint8_t* src = image.pixels.data() + static_cast<size_t>(y) * stride;
        std::uint8_t* dst = pbgra.data() + static_cast<size_t>(y) * stride;
        for (UINT x = 0; x < width; ++x) {
            const std::uint8_t r = src[x * 4u + 0];
            const std::uint8_t g = src[x * 4u + 1];
            const std::uint8_t b = src[x * 4u + 2];
            const std::uint8_t a = src[x * 4u + 3];

            dst[x * 4u + 0] = Premul(b, a);
            dst[x * 4u + 1] = Premul(g, a);
            dst[x * 4u + 2] = Premul(r, a);
            dst[x * 4u + 3] = a;
        }
    }

    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    HRESULT hr = rt->CreateBitmap(D2D1::SizeU(width, height), pbgra.data(), stride, &props, &bitmap);
    if (FAILED(hr)) {
        return nullptr;
    }

    return bitmap;
}

static std::uint32_t EdgeNoiseHash(std::uint32_t x, std::uint32_t y)
{
    std::uint32_t h = x * 0x9E3779B9u + y * 0x85EBCA6Bu + 0xC2B2AE35u;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

static float HashToUnitFloat(std::uint32_t v)
{
    return static_cast<float>(v & 0xFFFFu) / 65535.0f;
}

static float JitterInRange(std::uint32_t seed, std::uint32_t x, std::uint32_t y, float range)
{
    const std::uint32_t h = EdgeNoiseHash(x ^ seed, y + seed * 33u);
    const float u = HashToUnitFloat(h) * 2.0f - 1.0f;
    return u * range;
}

struct WordRect {
    float x{};
    float y{};
    float width{};
    float height{};
    std::uint32_t wordIndex{};
    std::uint32_t wordLen{};
};

static void BuildWordRects(IDWriteTextLayout* layout, const std::wstring& text, float originX, float originY,
    std::vector<WordRect>& out)
{
    out.clear();
    if (!layout || text.empty()) {
        return;
    }

    std::uint32_t wordIndex = 0;
    size_t i = 0;
    while (i < text.size()) {
        if (std::iswspace(text[i])) {
            ++i;
            continue;
        }

        const size_t start = i;
        while (i < text.size() && !std::iswspace(text[i])) {
            ++i;
        }
        const size_t len = i - start;
        if (len == 0) {
            continue;
        }

        std::vector<DWRITE_HIT_TEST_METRICS> metrics(len);
        UINT32 actualCount = 0;
        HRESULT hr = layout->HitTestTextRange(
            static_cast<UINT32>(start), static_cast<UINT32>(len),
            originX, originY,
            metrics.data(), static_cast<UINT32>(metrics.size()),
            &actualCount);
        if (FAILED(hr) || actualCount == 0) {
            ++wordIndex;
            continue;
        }

        metrics.resize(actualCount);
        for (const auto& m : metrics) {
            if (m.width <= 0.0f || m.height <= 0.0f) {
                continue;
            }
            WordRect wr;
            wr.x = m.left;
            wr.y = m.top;
            wr.width = m.width;
            wr.height = m.height;
            wr.wordIndex = wordIndex;
            wr.wordLen = static_cast<std::uint32_t>(len);
            out.push_back(wr);
        }

        ++wordIndex;
    }
}

static const WordRect* FindWordRectAt(const std::vector<WordRect>& wordRects, float x, float y)
{
    for (const auto& wr : wordRects) {
        if (x >= wr.x && x < (wr.x + wr.width) && y >= wr.y && y < (wr.y + wr.height)) {
            return &wr;
        }
    }
    return nullptr;
}

static float ComputeEdgeNoiseScale(const RenderOptions& opts, const WordRect& wr, float px)
{
    const float wordVar = std::max(0.0f, opts.edgeNoiseWordVar);
    if (wordVar <= 0.0f) {
        return 1.0f;
    }

    const std::uint32_t baseSeed = opts.handwriteSeed ^ (opts.pageIndex * 131u);
    const std::uint32_t wordSeed = EdgeNoiseHash(baseSeed, wr.wordIndex * 0x9E3779B9u);
    const float u = HashToUnitFloat(wordSeed) * 2.0f - 1.0f;
    float scale = 1.0f + (wordVar * u);

    constexpr float kMicroVar = 0.12f;
    if (wr.wordLen > 0 && wr.width > 0.0f) {
        const float localX = px - wr.x;
        const float t = std::clamp(localX / wr.width, 0.0f, 0.999f);
        const std::uint32_t charIndex = std::min<std::uint32_t>(wr.wordLen - 1u,
            static_cast<std::uint32_t>(t * static_cast<float>(wr.wordLen)));
        const std::uint32_t microSeed = EdgeNoiseHash(wordSeed ^ (charIndex * 131u), 0x5Fu);
        const float um = HashToUnitFloat(microSeed) * 2.0f - 1.0f;
        scale *= (1.0f + (kMicroVar * um));
    }

    return std::max(0.0f, scale);
}

static void ApplyEdgeNoiseToAlpha(ImageRGBA& image, float noiseMax, const RenderOptions& opts,
    const std::vector<WordRect>& wordRects)
{
    if (image.empty() || noiseMax <= 0.0f) {
        return;
    }

    noiseMax = std::max(0.0f, noiseMax);

    const std::uint32_t w = image.width;
    const std::uint32_t h = image.height;
    const size_t stride = static_cast<size_t>(w) * 4u;

    if (w < 3 || h < 3) {
        return;
    }

    for (std::uint32_t y = 1; y + 1 < h; ++y) {
        for (std::uint32_t x = 1; x + 1 < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4u + 3u;
            const std::uint8_t a = image.pixels[idx];
            if (a == 0) {
                continue;
            }

            bool edge = false;
            for (int dy = -1; dy <= 1 && !edge; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) {
                        continue;
                    }
                    const size_t nidx = static_cast<size_t>(y + static_cast<std::uint32_t>(dy)) * stride +
                        static_cast<size_t>(x + static_cast<std::uint32_t>(dx)) * 4u + 3u;
                    if (image.pixels[nidx] == 0) {
                        edge = true;
                        break;
                    }
                }
            }

            if (!edge) {
                continue;
            }

            float noiseMaxEffective = noiseMax;
            if (!wordRects.empty() && opts.edgeNoiseWordVar > 0.0f) {
                if (const WordRect* wr = FindWordRectAt(wordRects, static_cast<float>(x), static_cast<float>(y))) {
                    const float scale = ComputeEdgeNoiseScale(opts, *wr, static_cast<float>(x) + 0.5f);
                    noiseMaxEffective = std::max(0.0f, noiseMax * scale);
                }
            }

            const std::uint32_t hsh = EdgeNoiseHash(x, y);
            const float rnd = static_cast<float>(hsh & 0xFFFFu) / 65535.0f;
            const float factor = 1.0f - (noiseMaxEffective * rnd);
            const float scaled = static_cast<float>(a) * factor;
            const std::uint8_t outA = static_cast<std::uint8_t>(std::clamp(scaled, 0.0f, 255.0f));
            image.pixels[idx] = outA;
        }
    }
}

static std::vector<Microsoft::WRL::ComPtr<IUnknown>> ApplyHandwriteJitter(
    IDWriteTextLayout* layout,
    const std::wstring& text,
    const RenderOptions& opts)
{
    std::vector<Microsoft::WRL::ComPtr<IUnknown>> effects;
    if (!layout || text.empty()) {
        return effects;
    }

    if (!opts.handwriteEnable) {
        return effects;
    }


    const float intensity = opts.handwriteIntensity;
    if (intensity <= 0.0f) {
        return effects;
    }

    const float lineRange = 0.0f;
    const float glyphRangeY = std::max(0.0f, opts.characterJitterY) * intensity;
    const float glyphRangeX = std::max(0.0f, opts.characterJitterX) * intensity;
    const std::uint32_t seed = opts.handwriteSeed;

    UINT32 lineCount = 0;
    HRESULT hr = layout->GetLineMetrics(nullptr, 0, &lineCount);
    if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER) {
        return effects;
    }

    std::vector<DWRITE_LINE_METRICS> lines;
    lines.resize(lineCount);
    if (lineCount > 0) {
        hr = layout->GetLineMetrics(lines.data(), lineCount, &lineCount);
        if (FAILED(hr)) {
            return effects;
        }
    }

    UINT32 textPos = 0;
    for (UINT32 lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
        const DWRITE_LINE_METRICS& lm = lines[lineIndex];
        const UINT32 lineLen = lm.length;
        if (lineLen == 0) {
            textPos += lineLen;
            continue;
        }

        float baseLineJitterY = 0.0f;
        float baseLineJitterX = 0.0f;
        {
            const float minY = std::min(opts.lineJitterYMin, opts.lineJitterYMax);
            const float maxY = std::max(opts.lineJitterYMin, opts.lineJitterYMax);
            if (minY != 0.0f || maxY != 0.0f) {
                const std::uint32_t h = EdgeNoiseHash(seed ^ 0x5Fu, lineIndex * 0x9E3779B9u);
                const float u01 = HashToUnitFloat(h);
                baseLineJitterY = (minY + (maxY - minY) * u01) * intensity;
            }
        }
        {
            const float minX = std::min(opts.lineJitterXMin, opts.lineJitterXMax);
            const float maxX = std::max(opts.lineJitterXMin, opts.lineJitterXMax);
            if (minX != 0.0f || maxX != 0.0f) {
                const std::uint32_t h = EdgeNoiseHash(seed ^ 0x8Bu, lineIndex * 0x7F4A7C15u);
                const float u01 = HashToUnitFloat(h);
                baseLineJitterX = (minX + (maxX - minX) * u01) * intensity;
            }
        }

        const float lineDy = JitterInRange(seed, lineIndex, 0xA5u, lineRange);
        const float lineLenF = std::max(1.0f, static_cast<float>(lineLen - 1));
        const float phase = HashToUnitFloat(EdgeNoiseHash(seed ^ 0x9E3779B9u, lineIndex * 0x85u)) * 6.28318530718f;
        const float waveCount = 1.0f + HashToUnitFloat(EdgeNoiseHash(seed ^ 0xC3u, lineIndex * 0x7F4A7C15u)) * 2.0f;
        const DWRITE_TEXT_RANGE lineRangeInfo{ textPos, lineLen };
        auto lineEffect = MakeJitterEffect(baseLineJitterX, baseLineJitterY + lineDy);
        if (lineEffect) {
            (void)layout->SetDrawingEffect(lineEffect.Get(), lineRangeInfo);
            effects.push_back(lineEffect);
        }

        UINT32 i = textPos;
        const UINT32 end = textPos + lineLen;
        while (i < end) {
            wchar_t ch = text[i];
            if (std::iswspace(ch)) {
                ++i;
                continue;
            }

            const UINT32 start = i;
            const float t = (static_cast<float>(start - textPos)) / lineLenF;
            const float wave = std::sin((t * waveCount * 6.28318530718f) + phase);
            const float dy = wave * glyphRangeY;
            const float dx = JitterInRange(seed, start, 0x11u, glyphRangeX);
            const DWRITE_TEXT_RANGE range{ start, 1u };
            auto eff = MakeJitterEffect(baseLineJitterX + dx, baseLineJitterY + lineDy + dy);
            if (eff) {
                (void)layout->SetDrawingEffect(eff.Get(), range);
                effects.push_back(eff);
            }

            ++i;
        }

        textPos += lineLen;
    }

    return effects;
}

struct ContentRect {
    float x{};
    float y{};
    float width{};
    float height{};
};

struct TextLayoutStyle {
    float fontSize{};
    float lineSpacing{};
    float baseline{};
    float tabStopPx{};
    float characterSpacing{};
    float wordSpacing{};
};

static void ApplyWordSpacingOverride(IDWriteTextLayout* layout, std::wstring_view text, float totalSpaceCharSpacing);

static void DrawTextLayoutLineByLine(
    IDWriteFactory* dwrite,
    IDWriteTextFormat* format,
    IDWriteTextLayout* layout,
    const std::wstring& text,
    const ContentRect& content,
    const TextLayoutStyle& style,
    ID2D1RenderTarget* rt,
    ID2D1Brush* brush,
    const RenderOptions& opts)
{
    if (!dwrite || !format || !layout || !rt || !brush || text.empty()) {
        return;
    }

    UINT32 lineCount = 0;
    HRESULT hr = layout->GetLineMetrics(nullptr, 0, &lineCount);
    if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER) {
        return;
    }

    std::vector<DWRITE_LINE_METRICS> lines;
    lines.resize(lineCount);
    if (lineCount > 0) {
        hr = layout->GetLineMetrics(lines.data(), lineCount, &lineCount);
        if (FAILED(hr)) {
            return;
        }
    }

    const std::uint32_t baseSeed = opts.handwriteSeed ^ (opts.pageIndex * 131u) ^ 0xD1u;
    float y = 0.0f;
    UINT32 textPos = 0;

    for (UINT32 lineIndex = 0; lineIndex < lineCount; ++lineIndex) {
        const DWRITE_LINE_METRICS& lm = lines[lineIndex];
        const UINT32 lineLen = lm.length;
        if (lineLen == 0) {
            y += lm.height;
            textPos += lineLen;
            continue;
        }

        Microsoft::WRL::ComPtr<IDWriteTextLayout> lineLayout;
        hr = dwrite->CreateTextLayout(
            text.c_str() + textPos,
            lineLen,
            format,
            content.width,
            lm.height,
            &lineLayout);
        if (FAILED(hr) || !lineLayout) {
            y += lm.height;
            textPos += lineLen;
            continue;
        }

        if (style.characterSpacing != 0.0f) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout1> layout1;
            if (SUCCEEDED(lineLayout.As(&layout1)) && layout1) {
                const DWRITE_TEXT_RANGE all{0u, lineLen};
                const float half = style.characterSpacing * 0.5f;
                (void)layout1->SetCharacterSpacing(half, half, 0.0f, all);
            }
        }

        if (style.wordSpacing != 0.0f) {
            const float total = style.characterSpacing + style.wordSpacing;
            ApplyWordSpacingOverride(lineLayout.Get(), std::wstring_view(text).substr(textPos, lineLen), total);
        }

        lineLayout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.lineSpacing, style.baseline);

        float jitterY = 0.0f;
        float jitterX = 0.0f;
        {
            const float minY = std::min(opts.lineJitterYMin, opts.lineJitterYMax);
            const float maxY = std::max(opts.lineJitterYMin, opts.lineJitterYMax);
            if (minY != 0.0f || maxY != 0.0f) {
                const std::uint32_t h = EdgeNoiseHash(baseSeed, lineIndex * 0x9E3779B9u);
                const float u01 = HashToUnitFloat(h);
                jitterY = minY + (maxY - minY) * u01;
            }
        }
        {
            const float minX = std::min(opts.lineJitterXMin, opts.lineJitterXMax);
            const float maxX = std::max(opts.lineJitterXMin, opts.lineJitterXMax);
            if (minX != 0.0f || maxX != 0.0f) {
                const std::uint32_t h = EdgeNoiseHash(baseSeed ^ 0x5Fu, lineIndex * 0x7F4A7C15u);
                const float u01 = HashToUnitFloat(h);
                jitterX = minX + (maxX - minX) * u01;
            }
        }

        if (!opts.handwriteEnable) {
            // Clamp jitter so the line glyph bounds stay inside the content rect.
            DWRITE_TEXT_METRICS tm{};
            DWRITE_OVERHANG_METRICS om{};
            if (SUCCEEDED(lineLayout->GetMetrics(&tm)) && SUCCEEDED(lineLayout->GetOverhangMetrics(&om))) {
                const float left = tm.left - om.left;
                const float right = tm.left + tm.width + om.right;
                const float top = tm.top - om.top;
                const float bottom = tm.top + tm.height + om.bottom;

                const float minJitterX = -left;
                const float maxJitterX = content.width - right;
                jitterX = std::clamp(jitterX, minJitterX, maxJitterX);

                const float minJitterY = -(y + top);
                const float maxJitterY = content.height - (y + bottom);
                jitterY = std::clamp(jitterY, minJitterY, maxJitterY);
            } else {
                const float minJitterY = -y;
                const float maxJitterY = content.height - (y + lm.height);
                jitterY = std::clamp(jitterY, minJitterY, maxJitterY);
            }
        }

        const float boldSim = std::max(0.0f, opts.fontBoldSim);
        if (boldSim <= 0.0f) {
            rt->DrawTextLayout(
                D2D1::Point2F(content.x + jitterX, content.y + y + jitterY),
                lineLayout.Get(),
                brush,
                D2D1_DRAW_TEXT_OPTIONS_NONE);
        } else {
            const float maxRadius = 2.0f;
            const float radius = std::min(maxRadius, boldSim * 0.35f);
            constexpr int kSamples = 6;
            static const float kAngles[kSamples] = {
                0.0f,
                1.0471976f,
                2.0943951f,
                3.1415927f,
                4.1887903f,
                5.2359878f
            };
            for (int i = 0; i < kSamples; ++i) {
                const float dx = std::cos(kAngles[i]) * radius;
                const float dy = std::sin(kAngles[i]) * radius;
                rt->DrawTextLayout(
                    D2D1::Point2F(content.x + jitterX + dx, content.y + y + jitterY + dy),
                    lineLayout.Get(),
                    brush,
                    D2D1_DRAW_TEXT_OPTIONS_NONE);
            }
            rt->DrawTextLayout(
                D2D1::Point2F(content.x + jitterX, content.y + y + jitterY),
                lineLayout.Get(),
                brush,
                D2D1_DRAW_TEXT_OPTIONS_NONE);
        }

        y += lm.height;
        textPos += lineLen;
    }
}

static ContentRect GetContentRect(PageSide side, const PageLayoutPreset& p)
{
    const float pageX = 0.0f;
    const float pageY = 0.0f;
    const float pageWidth = p.pageWidth;
    const float pageHeight = p.pageHeight;

    const float marginLeft = (side == PageSide::Left) ? p.marginL_L : p.marginL_R;
    const float marginRight = (side == PageSide::Left) ? p.marginR_L : p.marginR_R;
    const float marginTop = p.marginTop;
    const float marginBottom = p.marginBottom;

    ContentRect r;
    r.x = pageX + marginLeft;
    r.y = pageY + marginTop;
    r.width = pageWidth - marginLeft - marginRight;
    r.height = pageHeight - marginTop - marginBottom;
    return r;
}

static TextLayoutStyle GetBodyStyle(const PageLayoutPreset& p)
{
    TextLayoutStyle s;
    const float mul = (p.fontSizeMultiplier > 0.0f) ? p.fontSizeMultiplier : 1.0f;
    s.fontSize = p.fontSize * mul;
    s.lineSpacing = s.fontSize * p.lineSpacingMul;
    s.baseline = (p.baselineMul > 0.0f) ? (s.fontSize * p.baselineMul) : (s.lineSpacing * 0.8f);
    s.tabStopPx = p.tabStopPx;
    s.characterSpacing = p.characterSpacing;
    s.wordSpacing = p.wordSpacing;
    return s;
}

static void ApplyWordSpacingOverride(IDWriteTextLayout* layout, std::wstring_view text, float totalSpaceCharSpacing)
{
    if (!layout || text.empty() || totalSpaceCharSpacing == 0.0f) {
        return;
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout1> layout1;
    if (FAILED(layout->QueryInterface(__uuidof(IDWriteTextLayout1), reinterpret_cast<void**>(layout1.GetAddressOf()))) || !layout1) {
        return;
    }

    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (!(ch == L' ' || ch == L'\t')) {
            continue;
        }
        const DWRITE_TEXT_RANGE r{ static_cast<UINT32>(i), 1u };
        const float half = totalSpaceCharSpacing * 0.5f;
        (void)layout1->SetCharacterSpacing(half, half, 0.0f, r);
    }
}

static float GetBlockFontSize(const RichTextBlock& block, const TextLayoutStyle& bodyStyle)
{
    float fontSize = bodyStyle.fontSize;
    for (const auto& run : block.fontRuns) {
        if (run.fontSize > 0.0f) {
            fontSize = std::max(fontSize, run.fontSize);
        }
    }
    return fontSize;
}

static TextLayoutStyle GetBlockStyle(const TextLayoutStyle& bodyStyle, const RichTextBlock& block)
{
    TextLayoutStyle style = bodyStyle;
    const float blockFontSize = GetBlockFontSize(block, bodyStyle);

    if (block.hasLineSpacingMulOverride && block.lineSpacingMulOverride > 0.0f) {
        style.lineSpacing = blockFontSize * block.lineSpacingMulOverride;
    }
    if (block.hasBaselineMulOverride) {
        style.baseline = (block.baselineMulOverride > 0.0f)
            ? (blockFontSize * block.baselineMulOverride)
            : (style.lineSpacing * 0.8f);
    }
    if (block.hasCharacterSpacingOverride) {
        style.characterSpacing = block.characterSpacingOverride;
    }
    if (block.hasWordSpacingOverride) {
        style.wordSpacing = block.wordSpacingOverride;
    }

    return style;
}

static DWRITE_TEXT_ALIGNMENT ToDWriteTextAlignment(PageAlignment a)
{
    switch (a) {
    case PageAlignment::Center:
        return DWRITE_TEXT_ALIGNMENT_CENTER;
    case PageAlignment::Right:
        return DWRITE_TEXT_ALIGNMENT_TRAILING;
    case PageAlignment::Left:
    default:
        return DWRITE_TEXT_ALIGNMENT_LEADING;
    }
}

static Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateBodyTextFormat(
    IDWriteFactory* dwrite,
    const std::wstring& family,
    PageAlignment alignment,
    const TextLayoutStyle& style,
    IDWriteFontCollection* fontCollection = nullptr)
{
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
    HRESULT hr = dwrite->CreateTextFormat(
        family.c_str(), fontCollection,
        DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        style.fontSize, L"ru-ru", &format);
    if (FAILED(hr)) {
        return nullptr;
    }

    format->SetTextAlignment(ToDWriteTextAlignment(alignment));
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    if (style.tabStopPx > 0.0f) {
        (void)format->SetIncrementalTabStop(style.tabStopPx);
    }
    return format;
}

struct RichTextSlice {
    std::wstring text;
    std::vector<FontRun> fontRuns;
    std::vector<InlineImage> images;
};

static RichTextSlice SliceBlock(const RichTextBlock& block, size_t offset, size_t length)
{
    RichTextSlice slice;
    if (offset >= block.text.size()) {
        return slice;
    }

    const size_t maxLen = std::min(length, block.text.size() - offset);
    slice.text = block.text.substr(offset, maxLen);

    for (const auto& run : block.fontRuns) {
        const size_t runStart = run.start;
        const size_t runEnd = run.start + run.length;
        const size_t sliceStart = offset;
        const size_t sliceEnd = offset + maxLen;
        if (runEnd <= sliceStart || runStart >= sliceEnd) {
            continue;
        }
        const size_t newStart = (runStart < sliceStart) ? 0 : (runStart - sliceStart);
        const size_t newEnd = std::min(runEnd, sliceEnd) - sliceStart;
        if (newEnd > newStart) {
            FontRun adj = run;
            adj.start = newStart;
            adj.length = newEnd - newStart;
            slice.fontRuns.push_back(std::move(adj));
        }
    }

    for (const auto& img : block.images) {
        if (img.index < offset || img.index >= offset + maxLen) {
            continue;
        }
        InlineImage adj = img;
        adj.index = img.index - offset;
        slice.images.push_back(std::move(adj));
    }

    return slice;
}

static void ApplyFontRuns(IDWriteTextLayout* layout, const std::vector<FontRun>& runs)
{
    if (!layout) {
        return;
    }

    for (const auto& run : runs) {
        if (run.length == 0) {
            continue;
        }
        const DWRITE_TEXT_RANGE range{ static_cast<UINT32>(run.start), static_cast<UINT32>(run.length) };
        if (run.fontSize > 0.0f) {
            (void)layout->SetFontSize(run.fontSize, range);
        }
        if (!run.fontFamily.empty()) {
            (void)layout->SetFontFamilyName(run.fontFamily.c_str(), range);
        }
    }
}

struct InlineObjectEntry {
    size_t index = 0;
    Microsoft::WRL::ComPtr<IDWriteInlineObject> object;
};

static void ApplyInlineObjects(IDWriteTextLayout* layout, const std::vector<InlineObjectEntry>& entries)
{
    if (!layout) {
        return;
    }

    for (const auto& entry : entries) {
        const DWRITE_TEXT_RANGE range{ static_cast<UINT32>(entry.index), 1u };
        if (entry.object) {
            (void)layout->SetInlineObject(entry.object.Get(), range);
        }
    }
}

static std::vector<InlineObjectEntry> BuildInlineObjects(
    ID2D1RenderTarget* rt,
    const std::vector<InlineImage>& images,
    const PageLayoutPreset& preset,
    float lineHeight,
    float contentWidth,
    float contentHeight,
    std::unordered_map<std::wstring, ImageRGBA>& imageCache,
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>>& bitmapCache)
{
    std::vector<InlineObjectEntry> out;
    out.reserve(images.size());

    for (const auto& img : images) {
        std::wstringstream buildMsg;
        buildMsg << L"build inline object src='" << img.src << L"' index=" << img.index;
        log::DebugW("PAGEGEN_IMG", buildMsg.str());

        float width = 0.0f;
        float height = 0.0f;
        if (!ResolveInlineImageSize(img, preset, imageCache, width, height)) {
            std::wstringstream skipMsg;
            skipMsg << L"skip inline object src='" << img.src << L"' because image size resolution failed";
            log::WarnW("PAGEGEN_IMG", skipMsg.str());
            continue;
        }

        if (lineHeight > 0.0f && width > 0.0f && height > 0.0f) {
            const float targetHeight = lineHeight * 2.0f;
            const float scale = targetHeight / height;
            width *= scale;
            height = targetHeight;
        }

        if (contentWidth > 0.0f && width > contentWidth) {
            const float scale = contentWidth / width;
            height *= scale;
            width = contentWidth;
        }
        if (contentHeight > 0.0f && height > contentHeight) {
            const float scale = contentHeight / height;
            width *= scale;
            height = contentHeight;
        }

        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        if (rt) {
            const std::wstring key = NormalizeResourcePathWide(img.src);
            auto it = bitmapCache.find(key);
            if (it != bitmapCache.end()) {
                bitmap = it->second;
            } else {
                auto imgIt = imageCache.find(key);
                if (imgIt != imageCache.end()) {
                    bitmap = CreateBitmapFromRGBA(rt, imgIt->second);
                    bitmapCache.emplace(key, bitmap);
                }
            }
        }

        const float baseline = (lineHeight > 0.0f) ? lineHeight * 0.8f : 0.0f;

        InlineObjectEntry entry;
        entry.index = img.index;
        entry.object.Attach(new InlineBitmapObject(width, height, baseline, bitmap,
            preset.pageWidth, preset.pageHeight, preset.illuminatedLetterBottomPadding));
        out.push_back(std::move(entry));

        std::wstringstream okMsg;
        okMsg << L"inline object ready src='" << img.src << L"' draw=" << width << L"x" << height;
        log::DebugW("PAGEGEN_IMG", okMsg.str());

        if (rt && !bitmap) {
            std::wstringstream msg;
            msg << L"inline img bitmap missing, using placeholder: src='" << img.src << L"'";
            log::WarnW("PAGEGEN_IMG", msg.str());
        }
    }

    return out;
}

static UINT32 MeasureFittingTextLengthRich(
    IDWriteFactory* dwrite,
    IDWriteTextFormat* format,
    const RichTextSlice& slice,
    const std::vector<InlineObjectEntry>& inlineObjects,
    float maxWidth,
    float maxHeight,
    const TextLayoutStyle& style,
    float& outUsedHeight)
{
    outUsedHeight = 0.0f;
    if (!dwrite || !format || slice.text.empty()) {
        return 0;
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    HRESULT hr = dwrite->CreateTextLayout(slice.text.c_str(), static_cast<UINT32>(slice.text.size()),
        format, maxWidth, maxHeight, &layout);
    if (FAILED(hr) || !layout) {
        return 0;
    }

    if (style.characterSpacing != 0.0f) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout1> layout1;
        if (SUCCEEDED(layout.As(&layout1)) && layout1) {
            const DWRITE_TEXT_RANGE all{0u, static_cast<UINT32>(slice.text.size())};
            const float half = style.characterSpacing * 0.5f;
            (void)layout1->SetCharacterSpacing(half, half, 0.0f, all);
        }
    }

    if (style.wordSpacing != 0.0f) {
        const float total = style.characterSpacing + style.wordSpacing;
        ApplyWordSpacingOverride(layout.Get(), slice.text, total);
    }

    layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.lineSpacing, style.baseline);
    ApplyFontRuns(layout.Get(), slice.fontRuns);
    ApplyInlineObjects(layout.Get(), inlineObjects);

    UINT32 lineCount = 0;
    hr = layout->GetLineMetrics(nullptr, 0, &lineCount);
    if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER) {
        return 0;
    }

    std::vector<DWRITE_LINE_METRICS> lines;
    lines.resize(lineCount);
    if (lineCount > 0) {
        hr = layout->GetLineMetrics(lines.data(), lineCount, &lineCount);
        if (FAILED(hr)) {
            return 0;
        }
    }

    float usedHeight = 0.0f;
    UINT32 usedChars = 0;
    for (UINT32 i = 0; i < lineCount; ++i) {
        const float h = lines[i].height;
        if (usedHeight + h > (maxHeight + 0.01f)) {
            break;
        }
        usedHeight += h;
        usedChars += lines[i].length;
        if (usedChars >= slice.text.size()) {
            usedChars = static_cast<UINT32>(slice.text.size());
            break;
        }
    }

    if (usedChars == 0 && !slice.text.empty()) {
        usedChars = 1;
    }

    outUsedHeight = usedHeight;
    return usedChars;
}

static UINT32 MeasureFittingTextLength(
    IDWriteFactory* dwrite,
    IDWriteTextFormat* format,
    const wchar_t* text,
    UINT32 textLen,
    float maxWidth,
    float maxHeight,
    const TextLayoutStyle& style)
{
    if (!dwrite || !format || !text || textLen == 0) {
        return 0;
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    HRESULT hr = dwrite->CreateTextLayout(text, textLen, format, maxWidth, maxHeight, &layout);
    if (FAILED(hr)) {
        return 0;
    }

    if (style.characterSpacing != 0.0f) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout1> layout1;
        if (SUCCEEDED(layout.As(&layout1)) && layout1) {
            const DWRITE_TEXT_RANGE all{0u, textLen};
            const float half = style.characterSpacing * 0.5f;
            (void)layout1->SetCharacterSpacing(half, half, 0.0f, all);
        }
    }

    if (style.wordSpacing != 0.0f) {
        const float total = style.characterSpacing + style.wordSpacing;
        ApplyWordSpacingOverride(layout.Get(), std::wstring_view(text, textLen), total);
    }

    layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.lineSpacing, style.baseline);

    UINT32 lineCount = 0;
    hr = layout->GetLineMetrics(nullptr, 0, &lineCount);
    if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER) {
        return 0;
    }

    std::vector<DWRITE_LINE_METRICS> lines;
    lines.resize(lineCount);
    if (lineCount > 0) {
        hr = layout->GetLineMetrics(lines.data(), lineCount, &lineCount);
        if (FAILED(hr)) {
            return 0;
        }
    }

    float usedHeight = 0.0f;
    UINT32 usedChars = 0;
    for (UINT32 i = 0; i < lineCount; ++i) {
        const float h = lines[i].height;
        if (usedHeight + h > (maxHeight + 0.01f)) {
            break;
        }
        usedHeight += h;
        usedChars += lines[i].length;
        if (usedChars >= textLen) {
            usedChars = textLen;
            break;
        }
    }

    if (usedChars == 0 && textLen > 0) {
        usedChars = 1;
    }
    if (usedChars > textLen) {
        usedChars = textLen;
    }
    return usedChars;
}

std::vector<PageSpec> PaginateSectionsToPages(const std::vector<SectionSpec>& sections, const PageLayoutPreset& preset)
{
    PageLayoutPreset normalizedPreset = preset;
    NormalizeFontFamilies(normalizedPreset);
    CustomFontCollection customFonts;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite = CreateDWriteFactory();
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts = GetSystemFontCollection(dwrite.Get());

    const std::vector<std::wstring> fontFiles = CollectFontFilePaths(normalizedPreset);
    IDWriteFontCollection* activeCollection = nullptr;
    if (!fontFiles.empty()) {
        customFonts = LoadFontCollectionFromFiles(fontFiles);
        if (!customFonts.collection) {
            throw std::runtime_error("LoadFontCollectionFromFiles failed");
        }
        dwrite = customFonts.factory3;
        fonts = customFonts.collection;
        activeCollection = customFonts.collection.Get();
    }

    const std::wstring family = GetDefaultFontFamilyName(normalizedPreset, customFonts);
    if (family.empty()) {
        throw std::runtime_error("default font family is required");
    }
    if (!FontFamilyExists(fonts.Get(), family)) {
        throw std::runtime_error("Requested default font family not found");
    }
    const TextLayoutStyle bodyStyle = GetBodyStyle(normalizedPreset);

    std::vector<PageSpec> out;
    out.reserve(sections.size());

    std::unordered_map<std::wstring, ImageRGBA> imageCache;

    {
        std::size_t imageBlocks = 0;
        std::size_t inlineImages = 0;
        for (const auto& sec : sections) {
            for (const auto& block : sec.blocks) {
                if (block.type == BlockType::Image) {
                    ++imageBlocks;
                }
                inlineImages += block.images.size();
            }
        }
        std::ostringstream msg;
        msg << "PaginateSectionsToPages start: sections=" << sections.size()
            << " imageBlocks=" << imageBlocks
            << " inlineImages=" << inlineImages;
        log::Debug("PAGEGEN", msg.str());
    }

    for (const SectionSpec& sec : sections) {
        bool hasContent = false;
        for (const auto& block : sec.blocks) {
            if (block.type == BlockType::Image || !block.text.empty() || !block.images.empty()) {
                hasContent = true;
                break;
            }
        }

        if (!hasContent) {
            PageSpec p;
            p.hasDropCap = (normalizedPreset.enableDropCap && sec.hasDropCap);
            p.dropCapPath = sec.dropCapPath;
            p.blocks = sec.blocks;
            p.isTitlePage = sec.isTitlePage;
            out.push_back(std::move(p));
            continue;
        }

        if (sec.isTitlePage) {
            PageSpec p;
            p.hasDropCap = (normalizedPreset.enableDropCap && sec.hasDropCap);
            p.dropCapPath = sec.dropCapPath;
            p.blocks = sec.blocks;
            p.isTitlePage = true;
            out.push_back(std::move(p));
            continue;
        }

        bool firstPageOfSection = true;
        float usedHeight = 0.0f;

        auto beginPage = [&]() -> PageSpec& {
            out.push_back(PageSpec{});
            PageSpec& page = out.back();
            page.hasDropCap = (normalizedPreset.enableDropCap && firstPageOfSection && sec.hasDropCap);
            if (page.hasDropCap) {
                page.dropCapPath = sec.dropCapPath;
            }
            firstPageOfSection = false;
            usedHeight = 0.0f;
            return page;
        };

        PageSpec* currentPage = nullptr;

        for (const auto& block : sec.blocks) {
            if (block.type == BlockType::Image) {
                std::wstringstream msg;
                msg << L"Paginate image block src='" << block.imageSrc
                    << L"' size=" << block.imageWidth << L"x" << block.imageHeight;
                log::InfoW("PAGEGEN", msg.str());

                if (!currentPage) {
                    currentPage = &beginPage();
                }
                const size_t pageIndex = out.size() - 1;
                const PageSide side = (pageIndex % 2 == 0) ? PageSide::Left : PageSide::Right;
                const ContentRect rect = GetContentRect(side, normalizedPreset);

                const float imgH = MeasureImageBlockHeight(block, rect.width, rect.height, normalizedPreset, imageCache);
                if (imgH <= 0.0f) {
                    std::wstringstream skipMsg;
                    skipMsg << L"Paginate skipped image block src='" << block.imageSrc << L"' because imgH<=0";
                    log::WarnW("PAGEGEN", skipMsg.str());
                    continue;
                }

                if (usedHeight + imgH > rect.height && usedHeight > 0.0f) {
                    currentPage = &beginPage();
                }

                currentPage->blocks.push_back(block);
                usedHeight += imgH;
                continue;
            }

            size_t offset = 0;
            const size_t totalLen = block.text.size();

            while (offset < totalLen) {
                if (!currentPage) {
                    currentPage = &beginPage();
                }

                const size_t pageIndex = out.size() - 1;
                const PageSide side = (pageIndex % 2 == 0) ? PageSide::Left : PageSide::Right;
                const ContentRect rect = GetContentRect(side, normalizedPreset);

                float remainingHeight = rect.height - usedHeight;
                if (remainingHeight <= 0.0f) {
                    currentPage = &beginPage();
                    continue;
                }

                RichTextSlice slice = SliceBlock(block, offset, totalLen - offset);
                const TextLayoutStyle blockStyle = GetBlockStyle(bodyStyle, block);
                Microsoft::WRL::ComPtr<IDWriteTextFormat> format = CreateBodyTextFormat(
                    dwrite.Get(), family, block.alignment, blockStyle, activeCollection);
                if (!format) {
                    throw std::runtime_error("CreateTextFormat failed");
                }

                std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> dummyBitmaps;
                const auto inlineObjects = BuildInlineObjects(nullptr, slice.images, normalizedPreset, blockStyle.lineSpacing, rect.width, rect.height, imageCache, dummyBitmaps);

                float usedBlockHeight = 0.0f;
                UINT32 fit = MeasureFittingTextLengthRich(
                    dwrite.Get(), format.Get(), slice, inlineObjects,
                    rect.width, remainingHeight, blockStyle, usedBlockHeight);

                if (fit == 0) {
                    fit = std::min<UINT32>(static_cast<UINT32>(totalLen - offset), 1u);
                    usedBlockHeight = blockStyle.lineSpacing;
                }

                RichTextSlice pageSlice = SliceBlock(block, offset, fit);
                RichTextBlock pageBlock;
                pageBlock.alignment = block.alignment;
                pageBlock.text = std::move(pageSlice.text);
                pageBlock.fontRuns = std::move(pageSlice.fontRuns);
                pageBlock.images = std::move(pageSlice.images);
                pageBlock.anchorY = block.anchorY;
                pageBlock.hasLineSpacingMulOverride = block.hasLineSpacingMulOverride;
                pageBlock.lineSpacingMulOverride = block.lineSpacingMulOverride;
                pageBlock.hasBaselineMulOverride = block.hasBaselineMulOverride;
                pageBlock.baselineMulOverride = block.baselineMulOverride;
                pageBlock.hasCharacterSpacingOverride = block.hasCharacterSpacingOverride;
                pageBlock.characterSpacingOverride = block.characterSpacingOverride;
                pageBlock.hasWordSpacingOverride = block.hasWordSpacingOverride;
                pageBlock.wordSpacingOverride = block.wordSpacingOverride;
                pageBlock.hasTextColorOverride = block.hasTextColorOverride;
                pageBlock.textR = block.textR;
                pageBlock.textG = block.textG;
                pageBlock.textB = block.textB;
                pageBlock.textA = block.textA;
                pageBlock.hasFontBoldSimOverride = block.hasFontBoldSimOverride;
                pageBlock.fontBoldSim = block.fontBoldSim;
                currentPage->blocks.push_back(std::move(pageBlock));

                usedHeight += usedBlockHeight;
                offset += static_cast<size_t>(fit);

                if (offset < totalLen) {
                    currentPage = nullptr;
                }
            }
        }
    }

    return out;
}

static bool RenderBlocksOverSurface(ImageRGBA& image, const std::vector<RichTextBlock>& blocks, PageSide side, const RenderOptions& opts, const PageLayoutPreset& preset);

bool RenderPageOverSurface(ImageRGBA& image, const PageSpec& page, PageSide side, const RenderOptions& opts, const PageLayoutPreset& preset)
{
    if (page.blocks.empty()) {
        return true;
    }
    PageLayoutPreset normalizedPreset = preset;
    NormalizeFontFamilies(normalizedPreset);
    return RenderBlocksOverSurface(image, page.blocks, side, opts, normalizedPreset);
}

static bool RenderBlocksOverSurface(ImageRGBA& image, const std::vector<RichTextBlock>& blocks, PageSide side, const RenderOptions& opts, const PageLayoutPreset& preset)
{
    if (image.empty()) {
        return false;
    }

    if (blocks.empty()) {
        return true;
    }

    {
        std::size_t imageBlocks = 0;
        std::size_t inlineImages = 0;
        for (const auto& block : blocks) {
            if (block.type == BlockType::Image) {
                ++imageBlocks;
            }
            inlineImages += block.images.size();
        }
        std::ostringstream msg;
        msg << "RenderBlocksOverSurface start: blocks=" << blocks.size()
            << " imageBlocks=" << imageBlocks
            << " inlineImages=" << inlineImages;
        log::Debug("PAGEGEN", msg.str());
    }

    auto wic = CreateWicFactory();
    auto d2d = CreateD2DFactory();

    CustomFontCollection customFonts;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite = CreateDWriteFactory();
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts = GetSystemFontCollection(dwrite.Get());

    const UINT texW = static_cast<UINT>(image.width);
    const UINT texH = static_cast<UINT>(image.height);
    const UINT stride = texW * 4u;

    const ContentRect content = GetContentRect(side, preset);
    const TextLayoutStyle bodyStyle = GetBodyStyle(preset);

    const D2D1_COLOR_F textColor = D2D1::ColorF(opts.textR, opts.textG, opts.textB, opts.textA);

    // --- Convert input RGBA -> PBGRA (Direct2D expects) ---
    std::vector<std::uint8_t> pbgra;
    pbgra.resize(static_cast<size_t>(stride) * static_cast<size_t>(texH));

    for (UINT y = 0; y < texH; ++y) {
        const std::uint8_t* src = image.pixels.data() + static_cast<size_t>(y) * stride;
        std::uint8_t* dst = pbgra.data() + static_cast<size_t>(y) * stride;
        for (UINT x = 0; x < texW; ++x) {
            const std::uint8_t r = src[x * 4u + 0];
            const std::uint8_t g = src[x * 4u + 1];
            const std::uint8_t b = src[x * 4u + 2];
            const std::uint8_t a = src[x * 4u + 3];

            dst[x * 4u + 0] = Premul(b, a); // B
            dst[x * 4u + 1] = Premul(g, a); // G
            dst[x * 4u + 2] = Premul(r, a); // R
            dst[x * 4u + 3] = a;            // A
        }
    }

    Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap;
    HRESULT hr = wic->CreateBitmapFromMemory(
        texW, texH, GUID_WICPixelFormat32bppPBGRA, stride, static_cast<UINT>(pbgra.size()), pbgra.data(),
        &wicBitmap);
    if (FAILED(hr)) {
        return false;
    }

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

    Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt;
    hr = d2d->CreateWicBitmapRenderTarget(wicBitmap.Get(), rtProps, &rt);
    if (FAILED(hr)) {
        return false;
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
    hr = rt->CreateSolidColorBrush(textColor, &textBrush);
    if (FAILED(hr)) {
        return false;
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dbgContentBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dbgTextBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dbgImageBrush;
    if (opts.debugBorders) {
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.0f, 0.0f, 0.6f), &dbgContentBrush);
        rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 1.0f, 0.0f, 0.5f), &dbgTextBrush);
        rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.4f, 1.0f, 0.5f), &dbgImageBrush);
    }

    const std::vector<std::wstring> fontFiles = CollectFontFilePaths(preset);
    IDWriteFontCollection* activeCollection = nullptr;
    if (!fontFiles.empty()) {
        customFonts = LoadFontCollectionFromFiles(fontFiles);
        if (!customFonts.collection) {
            return false;
        }
        dwrite = customFonts.factory3;
        fonts = customFonts.collection;
        activeCollection = customFonts.collection.Get();
    }

    const std::wstring family = GetDefaultFontFamilyName(preset, customFonts);
    if (family.empty()) {
        return false;
    }
    if (!FontFamilyExists(fonts.Get(), family)) {
        return false;
    }

    std::unordered_map<std::wstring, ImageRGBA> imageCache;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> bitmapCache;
    std::vector<WordRect> wordRects;

    // Draw
    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());

    const D2D1_RECT_F clipRect = D2D1::RectF(0.0f, 0.0f, static_cast<float>(texW), static_cast<float>(texH));
    rt->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (opts.debugBorders && dbgContentBrush) {
        const D2D1_RECT_F contentDbg = D2D1::RectF(content.x, content.y,
            content.x + content.width, content.y + content.height);
        rt->DrawRectangle(contentDbg, dbgContentBrush.Get(), 2.0f);
    }

    bool imageOnlyPage = false;
    {
        bool anyImage = false;
        bool anyRealText = false;
        for (const auto& block : blocks) {
            if (block.type == BlockType::Image) {
                anyImage = true;
                continue;
            }
            if (!block.images.empty()) {
                anyRealText = true;
                break;
            }
            for (wchar_t ch : block.text) {
                if (ch != L' ' && ch != L'\t' && ch != L'\r' && ch != L'\n') {
                    anyRealText = true;
                    break;
                }
            }
            if (anyRealText) break;
        }
        imageOnlyPage = anyImage && !anyRealText;
    }

    float yOffset = 0.0f;
    for (const auto& block : blocks) {
        const bool anchored = (block.anchorY >= 0.0f);
        if (anchored) {
            yOffset = block.anchorY * content.height;
        }
        const float yOffsetBeforeBlock = yOffset;
        const float remainingHeight = content.height - yOffset;
        if (remainingHeight <= 0.0f && !anchored) {
            break;
        }

        if (block.type == BlockType::Image) {
            std::wstringstream msg;
            msg << L"Render image block src='" << block.imageSrc
                << L"' requested=" << block.imageWidth << L"x" << block.imageHeight;
            log::InfoW("PAGEGEN", msg.str());

            InlineImage tmp;
            tmp.src = block.imageSrc;
            tmp.width = block.imageWidth;
            tmp.height = block.imageHeight;

            float w = 0.0f;
            float h = 0.0f;
            if (!ResolveInlineImageSize(tmp, preset, imageCache, w, h)) {
                std::wstringstream skipMsg;
                skipMsg << L"Render skipped image block src='" << block.imageSrc << L"' because size resolution failed";
                log::WarnW("PAGEGEN", skipMsg.str());
                continue;
            }

            const float scaleX = (content.width > 0.0f && w > 0.0f) ? content.width / w : 1.0f;
            const float scaleY = (content.height > 0.0f && h > 0.0f) ? content.height / h : 1.0f;

            if (imageOnlyPage) {
                const float scale = std::min(scaleX, scaleY);
                w *= scale;
                h *= scale;
            } else {
                if (scaleX < 1.0f) {
                    h *= scaleX;
                    w = content.width;
                }
                if (anchored && preset.titlePageImageScale > 0.0f) {
                    w *= preset.titlePageImageScale;
                    h *= preset.titlePageImageScale;
                } else if (remainingHeight > 0.0f && h > remainingHeight) {
                    const float s = remainingHeight / h;
                    w *= s;
                    h = remainingHeight;
                }
            }

            const std::wstring key = NormalizeResourcePathWide(block.imageSrc);

            {
                std::wstringstream keyMsg;
                keyMsg << L"image block bitmap lookup key='" << key
                       << L"' cacheEntries=" << imageCache.size();
                log::DebugW("PAGEGEN_IMG", keyMsg.str());
            }

            Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
            auto bIt = bitmapCache.find(key);
            if (bIt != bitmapCache.end()) {
                bitmap = bIt->second;
            } else {
                auto iIt = imageCache.find(key);
                if (iIt != imageCache.end()) {
                    bitmap = CreateBitmapFromRGBA(rt.Get(), iIt->second);
                    bitmapCache.emplace(key, bitmap);
                } else {
                    std::wstringstream missMsg;
                    missMsg << L"image block cache miss key='" << key << L"' available=[";
                    bool first = true;
                    for (const auto& kv : imageCache) {
                        if (!first) missMsg << L", ";
                        missMsg << L"'" << kv.first << L"'";
                        first = false;
                    }
                    missMsg << L"]";
                    log::WarnW("PAGEGEN_IMG", missMsg.str());
                }
            }

            if (!bitmap) {
                std::wstringstream skipMsg;
                skipMsg << L"image block skipped (no bitmap) src='" << block.imageSrc
                        << L"' key='" << key << L"'";
                log::WarnW("PAGEGEN_IMG", skipMsg.str());
                continue;
            }

            float drawX = content.x;
            float drawY = content.y + yOffset;

            if (imageOnlyPage) {
                drawX = content.x + (content.width - w) * 0.5f;
                drawY = content.y + (content.height - h) * 0.5f;
            } else if (block.alignment == PageAlignment::Center) {
                drawX = content.x + (content.width - w) * 0.5f;
            } else if (block.alignment == PageAlignment::Right) {
                drawX = content.x + content.width - w;
            }

            if (drawX < 0.0f) drawX = 0.0f;
            if (drawY < 0.0f) drawY = 0.0f;
            if (drawX + w > static_cast<float>(texW)) drawX = static_cast<float>(texW) - w;
            if (drawY + h > static_cast<float>(texH)) drawY = static_cast<float>(texH) - h;

            const D2D1_RECT_F dest = D2D1::RectF(drawX, drawY, drawX + w, drawY + h);
            rt->DrawBitmap(bitmap.Get(), dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

            if (opts.debugBorders && dbgImageBrush) {
                rt->DrawRectangle(dest, dbgImageBrush.Get(), 2.0f);
            }

            yOffset += h;
            continue;
        }

        if (block.text.empty() && block.images.empty()) {
            continue;
        }

        const TextLayoutStyle style = GetBlockStyle(bodyStyle, block);

        if (yOffset == 0.0f && !block.images.empty()) {
            const float ilBaseline = style.lineSpacing * 0.8f;
            yOffset += std::max(0.0f, ilBaseline - style.baseline);
        }

        const float blockBoldSim = block.hasFontBoldSimOverride ? block.fontBoldSim : opts.fontBoldSim;

        D2D1_COLOR_F blockTextColor = textColor;
        if (block.hasTextColorOverride) {
            blockTextColor = D2D1::ColorF(
                std::clamp(block.textR, 0.0f, 1.0f),
                std::clamp(block.textG, 0.0f, 1.0f),
                std::clamp(block.textB, 0.0f, 1.0f),
                std::clamp(block.textA, 0.0f, 1.0f));
        }
        textBrush->SetColor(blockTextColor);

        Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat = CreateBodyTextFormat(
            dwrite.Get(), family, block.alignment, style, activeCollection);
        if (!bodyFormat) {
            return false;
        }

        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        hr = dwrite->CreateTextLayout(
            block.text.c_str(), static_cast<UINT32>(block.text.size()),
            bodyFormat.Get(),
            content.width, remainingHeight,
            &layout);
        if (FAILED(hr)) {
            return false;
        }

        if (style.characterSpacing != 0.0f) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout1> layout1;
            if (SUCCEEDED(layout.As(&layout1)) && layout1) {
                const DWRITE_TEXT_RANGE all{0u, static_cast<UINT32>(block.text.size())};
                const float half = style.characterSpacing * 0.5f;
                (void)layout1->SetCharacterSpacing(half, half, 0.0f, all);
            }
        }

        if (style.wordSpacing != 0.0f) {
            const float total = style.characterSpacing + style.wordSpacing;
            ApplyWordSpacingOverride(layout.Get(), block.text, total);
        }

        layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.lineSpacing, style.baseline);
        ApplyFontRuns(layout.Get(), block.fontRuns);

        const auto inlineObjects = BuildInlineObjects(rt.Get(), block.images, preset, style.lineSpacing, content.width, content.height, imageCache, bitmapCache);
        ApplyInlineObjects(layout.Get(), inlineObjects);

        if (opts.edgeNoiseMax > 0.0f && opts.edgeNoiseWordVar > 0.0f) {
            BuildWordRects(layout.Get(), block.text, content.x, content.y + yOffset, wordRects);
        }

        const bool useHandwrite = (opts.handwriteEnable && opts.handwriteIntensity > 0.0f);
        const bool needsInlineRenderer = !block.images.empty();
        if (useHandwrite || needsInlineRenderer) {
            std::vector<Microsoft::WRL::ComPtr<IUnknown>> effects;
            if (useHandwrite) {
                effects = ApplyHandwriteJitter(layout.Get(), block.text, opts);
            }
            Microsoft::WRL::ComPtr<IDWriteTextRenderer> renderer;
            renderer.Attach(new DWriteJitterRenderer(rt.Get(), textBrush.Get()));
            const float boldSim = std::max(0.0f, blockBoldSim);
            if (boldSim <= 0.0f) {
                (void)layout->Draw(rt.Get(), renderer.Get(), content.x, content.y + yOffset);
            } else {
                const float maxRadius = 2.0f;
                const float radius = std::min(maxRadius, boldSim * 0.35f);
                constexpr int kSamples = 6;
                static const float kAngles[kSamples] = {
                    0.0f,
                    1.0471976f,
                    2.0943951f,
                    3.1415927f,
                    4.1887903f,
                    5.2359878f
                };
                for (int i = 0; i < kSamples; ++i) {
                    const float dx = std::cos(kAngles[i]) * radius;
                    const float dy = std::sin(kAngles[i]) * radius;
                    (void)layout->Draw(rt.Get(), renderer.Get(), content.x + dx, content.y + yOffset + dy);
                }
                (void)layout->Draw(rt.Get(), renderer.Get(), content.x, content.y + yOffset);
            }
        } else {
            const float boldSim = std::max(0.0f, blockBoldSim);
            if (boldSim <= 0.0f) {
                rt->DrawTextLayout(D2D1::Point2F(content.x, content.y + yOffset), layout.Get(),
                                   textBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
            } else {
                const float maxRadius = 2.0f;
                const float radius = std::min(maxRadius, boldSim * 0.35f);
                constexpr int kSamples = 6;
                static const float kAngles[kSamples] = {
                    0.0f,
                    1.0471976f,
                    2.0943951f,
                    3.1415927f,
                    4.1887903f,
                    5.2359878f
                };
                for (int i = 0; i < kSamples; ++i) {
                    const float dx = std::cos(kAngles[i]) * radius;
                    const float dy = std::sin(kAngles[i]) * radius;
                    rt->DrawTextLayout(
                        D2D1::Point2F(content.x + dx, content.y + yOffset + dy),
                        layout.Get(),
                        textBrush.Get(),
                        D2D1_DRAW_TEXT_OPTIONS_NONE);
                }
                rt->DrawTextLayout(D2D1::Point2F(content.x, content.y + yOffset), layout.Get(),
                                   textBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
            }
        }

        {
            UINT32 lc = 0;
            HRESULT lhr = layout->GetLineMetrics(nullptr, 0, &lc);
            if ((SUCCEEDED(lhr) || lhr == E_NOT_SUFFICIENT_BUFFER) && lc > 0) {
                std::vector<DWRITE_LINE_METRICS> lms(lc);
                if (SUCCEEDED(layout->GetLineMetrics(lms.data(), lc, &lc))) {
                    float blockH = 0.0f;
                    for (UINT32 li = 0; li < lc; ++li) {
                        blockH += lms[li].height;
                    }
                    yOffset += blockH;
                } else {
                    yOffset += style.lineSpacing;
                }
            } else {
                yOffset += style.lineSpacing;
            }
        }

        if (opts.debugBorders && dbgTextBrush) {
            const float blockHeight = yOffset - yOffsetBeforeBlock;
            const D2D1_RECT_F textDbg = D2D1::RectF(
                content.x, content.y + yOffsetBeforeBlock,
                content.x + content.width, content.y + yOffsetBeforeBlock + blockHeight);
            rt->DrawRectangle(textDbg, dbgTextBrush.Get(), 1.5f);
        }
    }

    rt->PopAxisAlignedClip();

    hr = rt->EndDraw();
    if (FAILED(hr)) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapLock> lock;
    WICRect rect{0, 0, static_cast<INT>(texW), static_cast<INT>(texH)};
    hr = wicBitmap->Lock(&rect, WICBitmapLockRead, &lock);
    if (FAILED(hr)) {
        return false;
    }

    UINT cb = 0;
    BYTE* data = nullptr;
    hr = lock->GetDataPointer(&cb, &data);
    if (FAILED(hr) || !data) {
        return false;
    }

    UINT lockedStride = 0;
    hr = lock->GetStride(&lockedStride);
    if (FAILED(hr) || lockedStride == 0) {
        return false;
    }

    for (UINT y = 0; y < texH; ++y) {
        const std::uint8_t* src = reinterpret_cast<const std::uint8_t*>(data) + static_cast<size_t>(y) * lockedStride;
        std::uint8_t* dst = image.pixels.data() + static_cast<size_t>(y) * stride;
        for (UINT x = 0; x < texW; ++x) {
            const std::uint8_t b = src[x * 4u + 0];
            const std::uint8_t g = src[x * 4u + 1];
            const std::uint8_t r = src[x * 4u + 2];
            const std::uint8_t a = src[x * 4u + 3];

            dst[x * 4u + 0] = Unpremul(r, a);
            dst[x * 4u + 1] = Unpremul(g, a);
            dst[x * 4u + 2] = Unpremul(b, a);
            dst[x * 4u + 3] = a;
        }
    }

    ApplyEdgeNoiseToAlpha(image, opts.edgeNoiseMax, opts, wordRects);

    return true;
}

bool RenderTextOverSurface(ImageRGBA& image, const std::wstring& text, PageAlignment alignment, PageSide side, const RenderOptions& opts, const PageLayoutPreset& preset)
{
    RichTextBlock block;
    block.alignment = alignment;
    block.text = text;
    std::vector<RichTextBlock> blocks{ std::move(block) };
    return RenderBlocksOverSurface(image, blocks, side, opts, preset);
}

}
