#include "srr2_tools.h"
#include "ui/avatar_window.h"
#include "ui/characters_window.h"
#include "ui/triggers_window.h"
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
            UI::RenderTriggersWindow();
            UI::RenderWorldWindow();
        }

        void render_overlays()
        {
            UI::RenderTriggersOverlay();
        }
    }

    void Register() noexcept
    {
        Srr2ImGui::SetDrawCallback(&render_tools);
        Srr2ImGui::SetOverlayCallback(&render_overlays);
    }

    void Unregister() noexcept
    {
        Srr2ImGui::SetOverlayCallback(nullptr);
        Srr2ImGui::SetDrawCallback(nullptr);
    }
}
