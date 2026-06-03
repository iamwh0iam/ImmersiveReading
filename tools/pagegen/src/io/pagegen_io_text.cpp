#include "pagegen_io_text.h"

#include "pagegen_io_utf8.h"

#include <stdexcept>

namespace ir::pagegen {

std::wstring LoadRawBookTextFromFileUTF8(const std::wstring& path)
{
    return ir::pagegen::LoadUtf8FileToWide(path, true, true);
}

}
