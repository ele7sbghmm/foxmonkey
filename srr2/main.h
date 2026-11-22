#pragma once

#ifndef WIN32_MEAN_AND_LEAN
#define WIN32_MEAN_AND_LEAN
#endif
#include <windows.h>

#include "render/enums/RenderEnums.h"

namespace Main {
	void Init(HWND hWnd);
	void Render(RenderEnums::LayerEnum);
}