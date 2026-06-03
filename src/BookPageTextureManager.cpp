#include "PCH.h"

#include "BookPageTextureManager.h"

#include "Logging.h"

#include <Windows.h>

namespace immersive_reading
{
    BookPageTextureManager::BookPageTextureManager(BookState& state,
        std::string basePagePath,
        std::string pagesDirPath)
        : state_(state)
        , basePagePath_(std::move(basePagePath))
        , pagesDirPath_(std::move(pagesDirPath))
    {}

    std::filesystem::path BookPageTextureManager::GetDataDirectory() const
    {
        wchar_t buf[MAX_PATH]{};
        const auto len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return {};
        }
        std::filesystem::path p(buf);
        return p.parent_path() / L"Data";
    }

    std::size_t BookPageTextureManager::CountAvailablePagesInData() const
    {
        const auto dataDir = GetDataDirectory();
        if (dataDir.empty()) {
            return 0;
        }

        std::error_code ec;
        std::size_t count = 0;
        const auto relDir = std::filesystem::path(pagesDirPath_);

        for (int i = 1; i <= 999; ++i) {
            const auto filename = std::filesystem::path(L"page" + std::to_wstring(i) + L".dds");
            const auto full = dataDir / relDir / filename;
            if (std::filesystem::exists(full, ec) && !ec) {
                count = static_cast<std::size_t>(i);
            } else {
                break;
            }
        }

        return count;
    }

    void BookPageTextureManager::RefreshPageCount()
    {
        const auto count = CountAvailablePagesInData();
        const auto prev = state_.totalPages.exchange(count);
        const bool noteMode = state_.noteMode.load();
        if (prev != count) {
            if (prev != 0) {
                log::Debug("SWAP", "Detected {} page DDS files (was {})", count, prev);
            }
            if (count == 0) {
                state_.currentSpreadIndex.store(0);
            } else if (noteMode) {
                auto current = state_.currentSpreadIndex.load();
                if (current >= count) {
                    state_.currentSpreadIndex.store(count - 1);
                }
            } else {
                const auto spreadCount = (count + 1) / 2;
                const auto maxIndex = (spreadCount - 1) * 2;
                auto current = state_.currentSpreadIndex.load();
                if (current > maxIndex) {
                    state_.currentSpreadIndex.store(maxIndex);
                }
            }
        }
    }

    std::size_t BookPageTextureManager::GetTotalPages() const
    {
        return state_.totalPages.load();
    }

    void BookPageTextureManager::SetPagesDirPath(std::string pagesDirPath)
    {
        pagesDirPath_ = std::move(pagesDirPath);
    }

    void BookPageTextureManager::SetBasePagePath(std::string basePagePath)
    {
        basePagePath_ = std::move(basePagePath);
    }

    std::string BookPageTextureManager::MakePagePath(int pageNum) const
    {
        return pagesDirPath_ + "page" + std::to_string(pageNum) + ".dds";
    }

    std::string BookPageTextureManager::GetPageTexturePath(std::size_t pageNum) const
    {
        if (pageNum == 0) {
            log::Debug("SWAP", "Page texture fallback: page=0 -> base page '{}'",
                log::RelativePathForLog(basePagePath_));
            return basePagePath_;
        }

        const auto dataDir = GetDataDirectory();
        if (dataDir.empty()) {
            log::Warn("SWAP", "Page texture fallback: data dir missing, page={} -> base page '{}'",
                pageNum,
                log::RelativePathForLog(basePagePath_));
            return basePagePath_;
        }

        const auto relPath = std::filesystem::path(pagesDirPath_) /
            std::filesystem::path(L"page" + std::to_wstring(pageNum) + L".dds");
        std::error_code ec;
        if (!std::filesystem::exists(dataDir / relPath, ec) || ec) {
            log::Debug("SWAP", "Page texture fallback: missing generated page page={} path='{}' -> base page '{}'",
                pageNum,
                log::RelativePathForLog(relPath),
                log::RelativePathForLog(basePagePath_));
            return basePagePath_;
        }

        return MakePagePath(static_cast<int>(pageNum));
    }

    namespace
    {
        struct PagePairNames
        {
            const char* left{};
            const char* right{};
        };

        PagePairNames GetPairNames(bool pair34)
        {
            return pair34 ? PagePairNames{ "Base Page3", "Base Page4" }
                          : PagePairNames{ "Base Page1", "Base Page2" };
        }
    }

    bool BookPageTextureManager::ApplySpreadToPairByState(IPageTextureApplier& applier, bool pair34, std::size_t spreadIndex) const
    {
        if (state_.noteMode.load()) {
            const auto pageNum = spreadIndex + 1;
            const auto pagePath = GetPageTexturePath(pageNum);
            return applier.ApplyPageTexture("Base Page1", pagePath.c_str());
        }

        const auto pair = GetPairNames(pair34);
        const auto leftPageNum = spreadIndex + 1;
        const auto rightPageNum = spreadIndex + 2;

        const auto leftPath = GetPageTexturePath(leftPageNum);
        const auto rightPath = GetPageTexturePath(rightPageNum);

        bool ok = false;
        ok |= applier.ApplyPageTexture(pair.left, leftPath.c_str());
        ok |= applier.ApplyPageTexture(pair.right, rightPath.c_str());
        return ok;
    }
}
