#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx8.h>

#include <p3d/utility.hpp>
#include <p3d/view.hpp>
#include <p3d/camera.hpp>
#include <p3d/pointcamera.hpp>
#include <worldsim/avatarmanager.h>
#include <worldsim/avatar.h>
#include <worldsim/coins/coinmanager.h>
#include <worldsim/redbrick/vehicle.h>
#include <camera/supercammanager.h>
#include <camera/supercamcentral.h>
#include <camera/supercam.h>
#include <presentation/gui/ingame/guimanageringame.h>
#include <presentation/gui/ingame/guiscreenhud.h>
#include <presentation/gui/utility/hudmap.h>
#include <presentation/gui/utility/hudmapcam.h>
#include <pure3dobject.h>
#include <meta/triggervolumetracker.h>
#include <meta/triggervolume.h>
#include <meta/recttriggervolume.h>
#include <meta/spheretriggervolume.h>
#include <meta/triggerlocator.h>
#include <meta/locator.h>
#include <meta/locatortypes.h>
#include <meta/occlusionlocator.h>
#include <meta/eventlocator.h>
#include <meta/zoneeventlocator.h>
#include <render/RenderManager/RenderManager.h>
#include <render/Culling/WorldScene.h>
#include <render/Culling/SpatialTree.h>
#include <render/Culling/SpatialTreeIter.h>
#include <render/Culling/SpatialNode.h>
#include <render/Culling/SphereSP.h>
#include <render/Culling/BoxPts.h>

#include "draw.h"
#include "gui.h"
#include <cstring>

namespace {
    ImVec4 ToImVec4(uint32_t argb) {
        float a = static_cast<float>((argb >> 24) & 0xFF) / 255.0f;
        float r = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
        float g = static_cast<float>((argb >>  8) & 0xFF) / 255.0f;
        float b = static_cast<float>( argb        & 0xFF) / 255.0f;
        return ImVec4(r, g, b, (a > 0.1f) ? a : 1.0f);
    }

    const char* FormatEntityName(const char* rawName, char* buf, size_t bufSize) {
        if (rawName && rawName[0] != '\0' && std::strcmp(rawName, "NO_NAME_TEXT") != 0) {
            return rawName;
        }
        return "<unnamed>";
    }
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

bool Gui::Init(HWND hWnd, IDirect3DDevice8* device) {
    if (g_Inited || !hWnd || !device) return false;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.MouseDrawCursor = true;

    if (!ImGui_ImplWin32_Init(hWnd)) {
        ImGui::DestroyContext();
        return false;
    }
    if (!ImGui_ImplDX8_Init(device)) {
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        return false;
    }
    g_Inited = true;
    return true;
}
bool Gui::WndProc(void* hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_Inited && ImGui_ImplWin32_WndProcHandler(static_cast<HWND>(hWnd), msg, wParam, lParam))
        return true;
    return false;
}
void Gui::OnPreReset() {
    if (!g_Inited) return;
    ImGui_ImplDX8_InvalidateDeviceObjects();
}
void Gui::OnPostReset() {
    if (!g_Inited) return;
    ImGui_ImplDX8_CreateDeviceObjects();
}
void Gui::Shutdown() {
    if (!g_Inited) return;
    ImGui_ImplDX8_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    g_Inited = false;
}
void Gui::Render() {
    if (!g_Inited) return;

    ImGui_ImplWin32_NewFrame();
    ImGui_ImplDX8_NewFrame();
    ImGui::NewFrame();

    ImGuiIO& io = ImGui::GetIO();
    char buf[64]{};
    sprintf_s(buf, sizeof(buf), "fps: %.1f###begin", io.Framerate);
    ImGui::Begin(buf);

    ImGui::Text("Draw Tools:");
    ImGui::Checkbox("Spatial Tree (WorldScene)", &g_DrawSpatialTree);
    ImGui::SameLine(); ImGui::Checkbox("TriggerVolumes", &g_DrawTriggerVolumes);
    ImGui::SameLine(); ImGui::Checkbox("Fences", &g_DrawFences);
    ImGui::Checkbox("Draw Lines", &g_DrawLines);
    ImGui::SameLine(); ImGui::Checkbox("Draw Quads", &g_DrawQuads);

    ImGui::Checkbox("Orthographic Camera", &g_OrthoCamera);
    if (g_OrthoCamera) {
        ImGui::Indent();
        ImGui::Checkbox("Top-Down", &g_OrthoTopDown);
        ImGui::SameLine(); ImGui::Checkbox("Disable Frustum Cull", &g_OrthoDisableCull);
        ImGui::SliderFloat("Ortho Size", &g_OrthoSize, 1.0f, 400.0f, "%.1f m", ImGuiSliderFlags_Logarithmic);
        if (g_OrthoTopDown) {
            ImGui::SliderFloat("Height", &g_OrthoHeight, 5.0f, 500.0f, "%.1f m");
            ImGui::SliderFloat("Yaw", &g_OrthoYaw, -180.0f, 180.0f, "%.1f deg");
            ImGui::DragFloat("Pan X", &g_OrthoPanX, 1.0f, -2000.0f, 2000.0f, "%.1f");
            ImGui::DragFloat("Pan Z", &g_OrthoPanZ, 1.0f, -2000.0f, 2000.0f, "%.1f");
            if (ImGui::Button("Reset Pan/Yaw")) {
                g_OrthoPanX = 0.0f;
                g_OrthoPanZ = 0.0f;
                g_OrthoYaw = 0.0f;
            }
        }
        ImGui::DragFloat("Ortho Near", &g_OrthoNear, 1.0f, -2000.0f, 500.0f, "%.1f");
        ImGui::DragFloat("Ortho Far", &g_OrthoFar, 1.0f, 50.0f, 5000.0f, "%.1f");
        ImGui::Unindent();
    }


    ImGui::Separator();
    if (ImGui::CollapsingHeader("Occlusion")) {
        RenderManager* rm = RenderManager::GetInstance();
        WorldScene* ws = (rm && (unsigned)rm->mCurWorldLayer < RenderEnums::LayerEnum::numLayers &&  rm->mpRenderLayers[rm->mCurWorldLayer]) ? rm->pWorldScene() : nullptr;
        TriggerVolumeTracker* tvt = TriggerVolumeTracker::GetInstance();

        Avatar* av = GetAvatarManager() ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        bool hasAv = av && (av->IsInCar() ? (av->GetVehicle() != nullptr) : (av->GetCharacter() != nullptr));
        rmt::Vector avPos(0.0f, 0.0f, 0.0f);
        if (hasAv) av->GetPosition(avPos);

        // Gather active Player 0 OcclusionLocators and count spatial tree marks.
        std::vector<OcclusionLocator*> activeOccLocs;
        if (tvt) {
            for (unsigned int i = 0; i < tvt->mTriggerCount; ++i) {
                TriggerVolume* tv = tvt->mTriggerVolumes[i];
                if (!tv || !tv->IsPlayerTracking(0)) continue;
                TriggerLocator* loc = tv->GetLocator();
                if (loc && loc->GetDataType() == LocatorType::OCCLUSION) {
                    activeOccLocs.push_back(static_cast<OcclusionLocator*>(loc));
                }
            }
        }

        if (rm) {
            ImGui::Checkbox("mbIgnoreVisibilityClear", &rm->mbIgnoreVisibilityClear);
            ImGui::Checkbox("mbInVsibilityVolume", &rm->mbInVsibilityVolume);
            if (ImGui::Button("AndTree( 0 );")) {
                ws->mStaticTreeWalker.AndTree(0x00000000);
            }
        }

        ImGui::Separator();

        ImGui::Checkbox("Active Triggers", &g_DrawActiveTriggers);
        ImGui::SameLine(); ImGui::Checkbox("Inactive Triggers", &g_DrawInactiveTriggers);
        ImGui::SameLine(); ImGui::Checkbox("Occlusion Sub-Volumes (1..N)", &g_DrawOcclusionSubVolumes);
        ImGui::SameLine(); ImGui::Checkbox("Depth Test", &g_DrawTriggerDepthTest);

        ImGui::Checkbox("Unique Color per Trigger/Locator", &g_ColorTriggersUniquely);
        ImGui::SameLine(); ImGui::Checkbox("Show Sub-Volumes in Table", &g_ShowSubVolumeRows);

        ImGui::Checkbox("g_DrawNodes_NeverVis", &g_DrawNodes_NeverVis);
        ImGui::Checkbox("g_DrawNodes_AlwaysVis", &g_DrawNodes_AlwaysVis);
        ImGui::Checkbox("g_DrawNodes_CamMarked", &g_DrawNodes_CamMarked);
        ImGui::Checkbox("g_DrawNodes_PhysMarked", &g_DrawNodes_PhysMarked);
        ImGui::Checkbox("g_DrawNodes_Leaf", &g_DrawNodes_Leaf);
    }

    ImGui::End();

    ImGui::EndFrame();
    ImGui::Render();
    ImGui_ImplDX8_RenderDrawData(ImGui::GetDrawData());
}