#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3dx8.h>
#include <radmath/radmath.hpp>

namespace Gui {
    static bool g_Inited = false;
    static bool g_ShowWindow = true;
    static bool g_ShowDemoWindow = false;
    static bool g_ShowConsole = false;
    static float g_Fps = 0.f;

    inline bool g_DrawSpatialTree = false;
    inline bool g_DrawCoinSingularity = true;
    inline bool g_DrawHudMapSingularity = true;
    inline bool g_DrawCameraAlignment = true;
    inline bool g_DrawOtherSingularities = false;
    inline bool g_Draw2DOverlay = true;

    inline rmt::Vector g_hudMapVector{};
    inline rmt::Vector g_hudMapVector2{};

    struct CollectedCoinSnapshot {
        bool valid = false;
        bool worldToViewOk = false;
        rmt::Vector worldPos{};
        rmt::Vector camPos{};
        rmt::Vector viewPos{};
        rmt::Vector velocity{};
        float nearPlane = 0.0f;
        float camNearDot = 0.0f;
    };
    inline CollectedCoinSnapshot g_lastCollectedCoin{};

    bool Init(HWND hWnd, IDirect3DDevice8* device);
    bool WndProc(void* hWnd, UINT msg, WPARAM wParama, LPARAM lParam);
    void OnPreReset();
    void OnPostReset();
    void Render();
    void Shutdown();
}