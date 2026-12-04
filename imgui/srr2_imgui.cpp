#include "srr2_imgui.h"
#include "srr2_debug3d.h"
#include "imgui.h"
#include "imgui_impl_dx8.h"
#include "imgui_impl_win32.h"

#include <d3d8.h>

#include <array>
#include <string_view>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{
    struct PddiOverlayCallbacks
    {
        void (*OnInit)(void* hwnd, void* d3dDevice);
        void (*OnPreReset)();
        void (*OnPostReset)();
        void (*OnPresent)(void* d3dDevice);
        void (*OnShutdown)();
    };

    using PddiSetOverlayCallbacksFn = void (*)(const PddiOverlayCallbacks* callbacks);

    inline constexpr UINT kToggleKey = VK_INSERT;
    inline constexpr LPARAM kPreviousKeyStateMask = LPARAM{ 1 } << 30;
    inline constexpr std::array<std::string_view, 3> kPddiModules = {
        "pddidx8d.dll",
        "pddidx8t.dll",
        "pddidx8r.dll",
    };

    bool g_Initialized = false;
    bool g_MenuVisible = true;
    bool g_MenuWasVisible = true;
    bool g_ShowDemoWindow = false;
    IDirect3DDevice8* g_Device = nullptr;
    Srr2ImGui::DrawCallback g_DrawCallback = nullptr;
    Srr2ImGui::DrawCallback g_OverlayCallback = nullptr;
    Srr2ImGui::DrawCallback g_World3DCallback = nullptr;

    void ensure_cursor_visible() noexcept
    {
        ::ClipCursor(nullptr);
        while (::ShowCursor(TRUE) < 0)
        {
        }
    }

    [[nodiscard]] PddiSetOverlayCallbacksFn resolve_pddi_setter() noexcept
    {
        for (const std::string_view module_name : kPddiModules)
        {
            if (HMODULE mod = ::GetModuleHandleA(module_name.data()))
            {
                if (auto fn = reinterpret_cast<PddiSetOverlayCallbacksFn>(
                        ::GetProcAddress(mod, "pddiSetOverlayCallbacks")))
                {
                    return fn;
                }
            }
        }
        return nullptr;
    }

    void render_ui()
    {
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowSize(ImVec2{ 320.0f, 0.0f }, ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Simpsons Hit & Run - ImGui", &g_MenuVisible))
        {
            const float frame_ms = io.Framerate > 0.0f ? (1000.0f / io.Framerate) : 0.0f;
            ImGui::Text("FPS: %.1f (%.3f ms/frame)", io.Framerate, frame_ms);
            ImGui::Checkbox("Show ImGui Demo Window", &g_ShowDemoWindow);
            ImGui::Separator();
            ImGui::TextDisabled("Press INSERT to toggle menu");
        }
        ImGui::End();

        if (g_DrawCallback != nullptr)
        {
            g_DrawCallback();
        }

        if (g_ShowDemoWindow)
        {
            ImGui::ShowDemoWindow(&g_ShowDemoWindow);
        }
    }

    void on_init(void* hwnd, void* d3d_device) noexcept
    {
        if (g_Initialized || !hwnd || !d3d_device)
            return;

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();

        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = "imgui.ini";
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_ViewportsEnable;
        ImGui::StyleColorsDark();
        if ((io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0)
        {
            ImGuiStyle& style = ImGui::GetStyle();
            style.WindowRounding = 0.0f;
            style.Colors[ImGuiCol_WindowBg].w = 1.0f;
        }

        if (!ImGui_ImplWin32_Init(hwnd) || !ImGui_ImplDX8_Init(static_cast<IDirect3DDevice8*>(d3d_device)))
        {
            ImGui::DestroyContext();
            return;
        }

        g_Device = static_cast<IDirect3DDevice8*>(d3d_device);
        g_Initialized = true;
        if (g_MenuVisible)
        {
            ensure_cursor_visible();
        }
    }

    void on_pre_reset() noexcept
    {
        if (g_Initialized)
        {
            Srr2ImGui::Debug3D::Internal::InvalidateDeviceObjects();
            ImGui_ImplDX8_InvalidateDeviceObjects();
        }
    }

    void on_post_reset() noexcept
    {
        if (g_Initialized)
        {
            [[maybe_unused]] const bool ok = ImGui_ImplDX8_CreateDeviceObjects();
        }
    }

    void on_present(void* d3d_device) noexcept
    {
        if (!g_Initialized || !d3d_device)
            return;

        const bool menu_just_hidden = g_MenuWasVisible && !g_MenuVisible;
        g_MenuWasVisible = g_MenuVisible;

        if (!g_MenuVisible && !menu_just_hidden && g_OverlayCallback == nullptr)
            return;

        if (g_MenuVisible)
        {
            ::ClipCursor(nullptr);
        }

        auto* device = static_cast<IDirect3DDevice8*>(d3d_device);

        ImGui_ImplDX8_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (g_OverlayCallback != nullptr)
        {
            g_OverlayCallback();
        }

        if (g_MenuVisible)
        {
            render_ui();
        }

        ImGui::EndFrame();
        ImGui::Render();

        ImDrawData* const draw_data = ImGui::GetDrawData();
        const bool has_imgui = (draw_data != nullptr && draw_data->TotalVtxCount > 0);
        if (has_imgui && SUCCEEDED(device->BeginScene()))
        {
            ImGui_ImplDX8_RenderDrawData(draw_data);
            device->EndScene();
        }

        if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0)
        {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }
    }

    void on_shutdown() noexcept
    {
        if (!g_Initialized)
            return;

        Srr2ImGui::Debug3D::Internal::InvalidateDeviceObjects();
        ImGui_ImplDX8_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_Device = nullptr;
        g_Initialized = false;
    }

    [[nodiscard]] constexpr bool is_lifecycle_message(UINT msg) noexcept
    {
        switch (msg)
        {
        case WM_ACTIVATE:
        case WM_ACTIVATEAPP:
        case WM_SIZE:
        case WM_MOVE:
        case WM_DISPLAYCHANGE:
        case WM_DESTROY:
        case WM_CLOSE:
        case WM_PAINT:
        case WM_SYSCOMMAND:
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] constexpr bool is_mouse_message(UINT msg) noexcept
    {
        switch (msg)
        {
        case WM_MOUSEMOVE:
        case WM_NCMOUSEMOVE:
        case WM_MOUSELEAVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] constexpr bool is_keyboard_message(UINT msg) noexcept
    {
        switch (msg)
        {
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_CHAR:
        case WM_SYSCHAR:
            return true;
        default:
            return false;
        }
    }
}

namespace Srr2ImGui
{
    void SetDrawCallback(DrawCallback callback) noexcept
    {
        g_DrawCallback = callback;
    }

    void SetOverlayCallback(DrawCallback callback) noexcept
    {
        g_OverlayCallback = callback;
    }

    void SetWorld3DCallback(DrawCallback callback) noexcept
    {
        g_World3DCallback = callback;
    }

    void RenderWorldDebug3D() noexcept
    {
        if (!g_Initialized || g_Device == nullptr)
        {
            return;
        }

        Debug3D::Internal::ResetFrame();
        if (g_World3DCallback == nullptr)
        {
            return;
        }

        g_World3DCallback();
        if (Debug3D::Internal::HasPendingGeometry())
        {
            Debug3D::Internal::Flush(g_Device);
        }
    }

    void Attach() noexcept
    {
        if (const auto set_callbacks = resolve_pddi_setter())
        {
            static constexpr PddiOverlayCallbacks kCallbacks{
                .OnInit = &on_init,
                .OnPreReset = &on_pre_reset,
                .OnPostReset = &on_post_reset,
                .OnPresent = &on_present,
                .OnShutdown = &on_shutdown,
            };
            set_callbacks(&kCallbacks);
        }
    }

    void Detach() noexcept
    {
        if (const auto set_callbacks = resolve_pddi_setter())
        {
            set_callbacks(nullptr);
        }
        on_shutdown();
    }

    bool HandleWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* outResult) noexcept
    {
        if (msg == WM_KEYDOWN && wParam == kToggleKey && (lParam & kPreviousKeyStateMask) == 0)
        {
            g_MenuVisible = !g_MenuVisible;
            if (g_MenuVisible)
            {
                ensure_cursor_visible();
            }
            if (outResult)
                *outResult = 0;
            return true;
        }

        if (!g_Initialized)
            return false;

        const LRESULT imgui_handled = ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);

        if (is_lifecycle_message(msg) || !g_MenuVisible)
            return false;

        ImGuiIO& io = ImGui::GetIO();
        io.MouseDrawCursor = false;

        if (msg == WM_SETCURSOR)
        {
            if (outResult)
                *outResult = imgui_handled ? imgui_handled : TRUE;
            return true;
        }

        if (is_mouse_message(msg))
        {
            ensure_cursor_visible();
            if (outResult)
                *outResult = 0;
            return true;
        }

        if (is_keyboard_message(msg) && io.WantCaptureKeyboard)
        {
            if (outResult)
                *outResult = 0;
            return true;
        }

        return false;
    }
}
