#pragma once

#include <string>

#include "pagegen_types.h"

namespace ir::pagegen {

enum class DdsCompression {
	BC7,
	BC3,
	BC1,
	RGBA8
};

bool WriteDDS_BC7(const std::wstring& path, const ImageRGBA& image, bool generateMips = true);

bool WriteDDS_Encoded(const std::wstring& path,
	const ImageRGBA& image,
	DdsCompression compression,
	bool enableAlpha,
	bool generateMips);

bool WriteDDS_RGBA8(const std::wstring& path, const ImageRGBA& image);

}
