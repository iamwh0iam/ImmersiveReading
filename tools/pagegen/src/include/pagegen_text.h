#pragma once

#include <string>
#include <vector>

#include "pagegen_types.h"
#include "pagegen_preset.h"

namespace ir::pagegen {

std::vector<SectionSpec> ParseVanillaBookSections(const std::wstring& rawBookText, const PageLayoutPreset& preset);

}
