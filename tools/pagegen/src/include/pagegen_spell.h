#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

#include "pagegen_title.h"

namespace ir::pagegen {

struct SpellText {
    std::wstring incantationText;
    std::wstring incantationScript;
};

struct SpellTextStyles {
    SpellTextOverride title{};
    SpellTextOverride incantation{};
    SpellTextOverride script{};
};

struct SpellTemplateOptions {
    bool prependPageBreak = false;
    bool insertPageBreakBetween = true;
};

struct SpellTemplate {
    std::wstring title;
    std::wstring incantation;
    std::wstring script;
    std::wstring templateText;
};

class SpellIncantationDb {
public:
    void EnsureInitialized(const std::filesystem::path& dataDir);
    bool IsModAvailable() const;
    std::size_t GetFilesCount() const;

    std::optional<SpellText> FindSpellText(std::wstring_view spellEditorId) const;

private:
    void LoadSpellIncantationFiles(const std::filesystem::path& dataDir);

    bool initialized_ = false;
    bool modAvailable_ = false;
    std::size_t filesLoaded_ = 0;
    std::unordered_map<std::wstring, SpellText> incantations_;
};

SpellTemplate BuildSpellTemplateFromIncantation(std::wstring_view title,
    const SpellText& incantation,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options = {});

SpellTemplate BuildSpellTemplateFallbackTitle(std::wstring_view title,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options = {});

SpellTemplate BuildSpellTemplateFallbackFromDescription(std::wstring_view rawDescription,
    std::wstring_view fallbackTitle,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options = {});

SpellTemplate BuildSpellTemplateFromRawLine(std::wstring_view rawLine,
    const SpellTextStyles& styles,
    const SpellTemplateOptions& options = {});

bool ContainsSpellMarkers(std::wstring_view text);

}