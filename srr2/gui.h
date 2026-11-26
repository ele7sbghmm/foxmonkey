#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3dx8.h>
#include <radmath/radmath.hpp>

namespace Gui {
    static float g_Fps = 0.f;
    static bool g_Inited = false;
    static bool g_ShowWindow = true;
    static bool g_ShowDemoWindow = false;
    inline bool g_DrawQuads = false;
    inline bool g_DrawLines = false;

    inline bool g_DrawFences = true;
    inline bool g_DrawTriggerVolumes = true;
    inline bool g_DrawActiveTriggers = true;
    inline bool g_DrawInactiveTriggers = false;
    inline bool g_ColorTriggersUniquely = true;
    inline bool g_ShowSubVolumeRows = true;
    inline bool g_DrawOcclusionSubVolumes = true;
    inline bool g_DrawTriggerDepthTest = false;

    inline bool g_DrawSpatialTree = true;
    inline bool g_DrawNodes_NeverVis = false;
    inline bool g_DrawNodes_AlwaysVis = false;
    inline bool g_DrawNodes_CamMarked = false;
    inline bool g_DrawNodes_PhysMarked = false;
    inline bool g_DrawNodes_Leaf = false;
    inline bool g_DrawNodes_NonLeaf = true;

    inline bool  g_OrthoCamera = false;
    inline bool  g_OrthoTopDown = false;
    inline bool  g_OrthoDisableCull = true;
    inline float g_OrthoSize = 25.0f;
    inline float g_OrthoHeight = 150.0f;
    inline float g_OrthoYaw = 0.0f;
    inline float g_OrthoPanX = 0.0f;
    inline float g_OrthoPanZ = 0.0f;
    inline float g_OrthoNear = -200.0f;
    inline float g_OrthoFar = 1000.0f;

    inline int g_PrevHitCount = 16;

    inline bool g_DrawLocatorTypes[17] = {
        false, false, false, false, false,  false, true, false, false, false,
        false, false, false, false, false,  false, false
    };

    bool Init(HWND hWnd, IDirect3DDevice8* device);
    bool WndProc(void* hWnd, UINT msg, WPARAM wParama, LPARAM lParam);
    void OnPreReset();
    void OnPostReset();
    void Render();
    void Shutdown();
}