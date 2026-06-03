#pragma once

#include "BookPageGen.h"
#include "SwipeDetector.h"

namespace immersive_reading
{
    struct PageGenRuntimeSettings
    {
        int spreadBlockSize = 3;
        int cacheBooks = 4;
    };

    void LoadPageGenConfig(PageGenSettings& bookSettings,
        PageGenSettings& noteSettings,
        PageGenRuntimeSettings& runtimeSettings,
        const std::filesystem::path& dataDir);

    void LoadGestureConfig(GestureSettings& out,
        const std::filesystem::path& dataDir);

    struct ReadingSettings
    {
        bool questEvents = false;
        bool poseHotkeysEnabled = false;
        bool autoReadDroppedBooks = true;
        bool dropReadingHandLeft = false;
    };

    void LoadReadingConfig(ReadingSettings& out,
        const std::filesystem::path& dataDir);
}
