#pragma once

#include "PCH.h"

#include <filesystem>
#include <string>

namespace immersive_reading
{
    struct ActiveBookInfo;
    struct PageGenSettings;

    class BookTextProvider
    {
    public:
        std::string GetBookTextUtf8(const RE::TESObjectBOOK& book,
            const ActiveBookInfo* info,
            const PageGenSettings& settings,
            const std::filesystem::path& dataDir);

    };
}