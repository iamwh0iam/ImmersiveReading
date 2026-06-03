#pragma once

#include "PCH.h"

#include <atomic>
#include <filesystem>
#include <string>

namespace immersive_reading
{
    struct BookState
    {
        std::atomic_bool bookOpen{ false };
        std::atomic_bool pagePairsSwapped{ false };
        std::atomic_size_t currentSpreadIndex{ 0 };
        std::atomic_bool flipInProgress{ false };
        std::atomic_size_t totalPages{ 0 };
        std::atomic_bool noteMode{ false };
    };

    class IPageTextureApplier
    {
    public:
        virtual ~IPageTextureApplier() = default;
        virtual bool ApplyPageTexture(const char* pageShapeName, const char* texturePath) = 0;
        virtual bool HasReady3D() const = 0;
    };

    class BookPageTextureManager
    {
    public:
        BookPageTextureManager(BookState& state,
            std::string basePagePath,
            std::string pagesDirPath);

        void RefreshPageCount();
        std::size_t GetTotalPages() const;

        bool ApplySpreadToPairByState(IPageTextureApplier& applier, bool pair34, std::size_t spreadIndex) const;
        std::string GetPageTexturePath(std::size_t pageNum) const;

        void SetPagesDirPath(std::string pagesDirPath);
        void SetBasePagePath(std::string basePagePath);

    private:
        std::filesystem::path GetDataDirectory() const;
        std::size_t CountAvailablePagesInData() const;
        std::string MakePagePath(int pageNum) const;

        BookState& state_;
        std::string basePagePath_;
        std::string pagesDirPath_;
    };
}