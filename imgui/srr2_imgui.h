#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace Srr2ImGui
{
    using DrawCallback = void (*)();

    void Attach() noexcept;
    void Detach() noexcept;
    void SetDrawCallback(DrawCallback callback) noexcept;
    void SetOverlayCallback(DrawCallback callback) noexcept;
    void SetWorld3DCallback(DrawCallback callback) noexcept;
    void RenderWorldDebug3D() noexcept;
    [[nodiscard]] bool HandleWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* outResult) noexcept;
}
