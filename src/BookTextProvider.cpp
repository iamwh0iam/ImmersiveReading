#include "PCH.h"

#include "BookTextProvider.h"

#include "ActiveBookDetector.h"
#include "Logging.h"

namespace immersive_reading
{
    namespace
    {
        std::string GetBookDescriptionUtf8(const RE::TESObjectBOOK& book)
        {
            RE::BSString desc;
            auto* mutableBook = const_cast<RE::TESObjectBOOK*>(&book);
            mutableBook->GetDescription(desc, mutableBook, 'CSED');
            if (const auto* raw = desc.c_str(); raw && raw[0] != '\0') {
                return raw;
            }
            return {};
        }
    }

    std::string BookTextProvider::GetBookTextUtf8(const RE::TESObjectBOOK& book,
        const ActiveBookInfo* info,
        const PageGenSettings& settings,
        const std::filesystem::path& dataDir)
    {
        (void)info;
        (void)settings;
        (void)dataDir;

        std::string text = GetBookDescriptionUtf8(book);

        log::Info("BOOKTEXT",
            "BookText: form=0x{:08X} textLen={}",
            book.GetFormID(),
            text.size());

        if (!text.empty()) {
            size_t imgCount = 0;
            size_t pos = 0;
            while (true) {
                pos = text.find("img://", pos);
                if (pos == std::string::npos) {
                    break;
                }
                ++imgCount;
                pos += 6;
            }
            log::Info("BOOKTEXT",
                "BookText: imgTags={} form=0x{:08X}",
                imgCount,
                book.GetFormID());
        }

        if (text.empty()) {
            log::Debug("BOOKTEXT", "BookText: empty text for form=0x{:08X}", book.GetFormID());
        }

        return text;
    }
}
