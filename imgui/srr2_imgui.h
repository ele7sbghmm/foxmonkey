#pragma once
#include <windows.h>

namespace Srr2ImGui
{
    using DrawCallback = void (*)();

    void Attach() noexcept;
    void Detach() noexcept;
    void SetDrawCallback(DrawCallback callback) noexcept;
    void SetOverlayCallback(DrawCallback callback) noexcept;
    [[nodiscard]] bool HandleWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* outResult) noexcept;
}
