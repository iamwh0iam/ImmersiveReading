#pragma once

#include <string>

namespace ir::pagegen {

inline void NormalizeNewlinesInPlace(std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());

    for (size_t i = 0; i < s.size(); ++i) {
        const wchar_t c = s[i];
        if (c == L'\r') {
            if (i + 1 < s.size() && s[i + 1] == L'\n') {
                ++i;
            }
            out.push_back(L'\n');
            continue;
        }
        out.push_back(c);
    }

    s.swap(out);
}

}
