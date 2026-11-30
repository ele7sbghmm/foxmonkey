// dear imgui: Renderer Backend for DirectX8 (C++latest)
// Modeled after imgui_impl_dx9 for Dear ImGui v1.93.1

#pragma once
#include "imgui.h"
#ifndef IMGUI_DISABLE

struct IDirect3DDevice8;

[[nodiscard]] IMGUI_IMPL_API bool ImGui_ImplDX8_Init(IDirect3DDevice8* device) noexcept;
IMGUI_IMPL_API void ImGui_ImplDX8_Shutdown() noexcept;
IMGUI_IMPL_API void ImGui_ImplDX8_NewFrame() noexcept;
IMGUI_IMPL_API void ImGui_ImplDX8_RenderDrawData(ImDrawData* draw_data);

// Use if you want to reset your rendering device without losing Dear ImGui state.
[[nodiscard]] IMGUI_IMPL_API bool ImGui_ImplDX8_CreateDeviceObjects() noexcept;
IMGUI_IMPL_API void ImGui_ImplDX8_InvalidateDeviceObjects() noexcept;

// Advanced: update a single texture manually.
IMGUI_IMPL_API void ImGui_ImplDX8_UpdateTexture(ImTextureData* tex) noexcept;

#endif // #ifndef IMGUI_DISABLE
