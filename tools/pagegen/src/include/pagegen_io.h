#pragma once

#include <string>

#include "pagegen_core.h"
#include "pagegen_dds.h"
#include "pagegen_types.h"

namespace ir::pagegen {

bool WriteDDS(const std::wstring& path, const PageSurface& surface);

bool WriteDDS(const std::wstring& path,
	const PageSurface& surface,
	DdsCompression compression,
	bool enableAlpha,
	bool generateMips);

bool WritePNG(const std::wstring& path, const PageSurface& surface, bool enableAlpha);

bool AlphaBlendOver(ImageRGBA& base, const PageSurface& overlay);

bool AlphaBlendOver(ImageRGBA& base, const PageSurface& overlay, int offsetX, int offsetY);

}