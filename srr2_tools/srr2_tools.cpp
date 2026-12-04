#include "srr2_tools.h"
#include "bridge/affinity_bridge.h"
#include "bridge/mission_bridge.h"
#include "bridge/world_bridge.h"
#include "ui/avatar_window.h"
#include "ui/characters_window.h"
#include "ui/collision_areas_window.h"
#include "ui/mission_window.h"
#include "ui/phys_window.h"
#include "ui/triggers_window.h"
#include "ui/vehicles_window.h"
#include "ui/world_window.h"

#include <srr2_imgui.h>

namespace Srr2Tools
{
    namespace
    {
        void render_tools()
        {
            UI::RenderAvatarWindow();
            UI::RenderCharactersWindow();
            UI::RenderCollisionAreasWindow();
            UI::RenderMissionWindow();
            UI::RenderPhysWindow();
            UI::RenderTriggersWindow();
            UI::RenderVehiclesWindow();
            UI::RenderWorldWindow();
        }

        void render_world_3d()
        {
            UI::RenderTriggers3D();
            UI::RenderPhys3D();
            UI::RenderCollisionAreas3D();
            UI::RenderVehicles3D();
        }

        void render_overlays()
        {
            Bridge::TickMissionTimerLock();
            Bridge::TickCutsceneDoodads();
            UI::RenderTriggersOverlay();
            UI::RenderPhysOverlay();
            UI::RenderCollisionAreasOverlay();
            UI::RenderVehiclesOverlay();
        }
    }

    void InitializeProcessScheduling() noexcept
    {
        Bridge::InitializeProcessAffinity();
    }

    void Register() noexcept
    {
        Srr2ImGui::SetWorld3DCallback(&render_world_3d);
        Srr2ImGui::SetDrawCallback(&render_tools);
        Srr2ImGui::SetOverlayCallback(&render_overlays);
    }

    void Unregister() noexcept
    {
        Srr2ImGui::SetOverlayCallback(nullptr);
        Srr2ImGui::SetDrawCallback(nullptr);
        Srr2ImGui::SetWorld3DCallback(nullptr);
    }
}
