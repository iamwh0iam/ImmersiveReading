#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "pagegen_types.h"

namespace ir::pagegen {

ImageRGBA LoadImageRGBA(const std::wstring& path);

ImageRGBA LoadImageRGBAFromMemory(const std::uint8_t* data, std::size_t size);

ImageRGBA LoadImageRGBAFromFile(const std::wstring& path);

ImageRGBA LoadImageRGBAFromMemoryFile(const std::uint8_t* data, std::size_t size);

}
