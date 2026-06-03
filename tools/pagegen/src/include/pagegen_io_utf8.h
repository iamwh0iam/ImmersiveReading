#pragma once

#include <string>

namespace ir::pagegen {

std::wstring LoadUtf8FileToWide(
    const std::wstring& path,
    bool strictUtf8,
    bool normalizeNewlines);

}
