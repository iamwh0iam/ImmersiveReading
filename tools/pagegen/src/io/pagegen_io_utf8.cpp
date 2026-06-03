#include "pagegen_io_utf8.h"

#include "pagegen_string.h"

#include <Windows.h>

#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace ir::pagegen {

static std::wstring Utf8ToUtf16(const std::string& s, bool strictUtf8)
{
    if (s.empty()) {
        return {};
    }

    const DWORD flags = strictUtf8 ? MB_ERR_INVALID_CHARS : 0;
    int needed = MultiByteToWideChar(CP_UTF8, flags, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        throw std::runtime_error("UTF-8 decode failed");
    }

    std::wstring out;
    out.resize(static_cast<size_t>(needed));
    int written = MultiByteToWideChar(CP_UTF8, flags, s.data(), static_cast<int>(s.size()), out.data(), needed);
    if (written != needed) {
        throw std::runtime_error("UTF-8 decode failed (written mismatch)");
    }

    return out;
}

std::wstring LoadUtf8FileToWide(
    const std::wstring& path,
    bool strictUtf8,
    bool normalizeNewlines)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open UTF-8 text file");
    }

    std::ostringstream ss;
    ss << in.rdbuf();
    std::string bytes = ss.str();

    if (bytes.size() >= 3 &&
        static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }

    std::wstring w = Utf8ToUtf16(bytes, strictUtf8);
    if (normalizeNewlines) {
        NormalizeNewlinesInPlace(w);
    }
    return w;
}

}
