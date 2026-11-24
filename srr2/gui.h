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

    inline bool g_DrawFences = false;
    inline bool g_DrawSpatialTree = true;
    inline bool g_DrawTriggerVolumes = true;
    inline bool g_DrawCoinSingularity = false;
    inline bool g_DrawHudMapSingularity = false;
    inline bool g_DrawCameraAlignment = false;
    inline bool g_DrawOtherSingularities = false;
    inline bool g_Draw2DOverlay = false;

    inline bool g_SimulateCoinPickups = false;
    inline bool g_DrawSimTeleportLines = true;
    inline bool g_DrawSimCollectionBoxes = true;

    inline bool g_DrawActiveTriggers = true;
    inline bool g_DrawInactiveTriggers = false;
    inline bool g_DrawOcclusionSubVolumes = true;
    inline bool g_DrawTriggerDepthTest = false;
    inline float g_TriggerMaxDrawDist = 400.0f;
    inline int g_SelectedTriggerIndex = -1;
    inline bool g_ColorTriggersUniquely = true;
    inline bool g_ShowSubVolumeRows = true;
    inline bool g_Filter3DTriggersByName = true;
    inline char g_TriggerNameFilter[128] = "";

    // Indexed by LocatorType::Type (0..15) plus [16] for NULL-locator ambient triggers.
    inline bool g_DrawLocatorTypes[17] = {
        true, true, true, true, true, true, true, true,
        true, true, true, true, true, true, true, true,
        true
    };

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

    struct SimCoinSlotSnapshot {
        bool valid = false;
        int slotIndex = 0;
        int state = 0;
        float age = 0.0f;
        bool worldToViewOk = false;
        bool inCollectRangeNow = false;
        bool wasInCollectRange = false;
        int recollectHitCount = 0;
        float preViewHeightAboveAvatar = 0.0f;
        rmt::Vector avatarPosAtCollect{};
        rmt::Vector preViewWorldPos{}; // world pos when CS_Collected triggered (~avatar.y + 0.6)
        rmt::Vector camSpacePos{};     // camera-space pos (cam.x, cam.y, cam.z)
        rmt::Vector postViewPos{};     // teleported c.Position = (view.x, view.y, cam.z) during CS_FlyingToHUD
        rmt::Vector currentPos{};      // live c.Position
    };

    inline constexpr int NUM_SIM_COIN_SLOTS = 10;
    inline SimCoinSlotSnapshot g_simCoinSlots[NUM_SIM_COIN_SLOTS]{};

    struct RealFlyingCoinSnapshot {
        int slotIndex = 0;
        int state = 0;
        float age = 0.0f;
        rmt::Vector pos{};
        bool inCollectRangeNow = false;
    };
    inline constexpr int MAX_REAL_FLYING_TRACKED = 16;
    inline int g_realFlyingCoinCount = 0;
    inline RealFlyingCoinSnapshot g_realFlyingCoins[MAX_REAL_FLYING_TRACKED]{};

    bool Init(HWND hWnd, IDirect3DDevice8* device);
    bool WndProc(void* hWnd, UINT msg, WPARAM wParama, LPARAM lParam);
    void OnPreReset();
    void OnPostReset();
    void Render();
    void Shutdown();
}