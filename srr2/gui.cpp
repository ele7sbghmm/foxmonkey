#include <windows.h>
#include <cmath>
#include <cstdio>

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

#include "gui.h"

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

    ImGui::NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui_ImplDX8_NewFrame();

    ImGuiIO& io = ImGui::GetIO();
    char buf[64]{};
    sprintf_s(buf, sizeof(buf), "fps: %.1f###begin", io.Framerate);
    ImGui::Begin(buf);

    ImGui::Text("Draw Tools:");
    ImGui::Checkbox("Spatial Tree (WorldScene)", &g_DrawSpatialTree);
    ImGui::Checkbox("Coin WorldToView Singularity (L947)", &g_DrawCoinSingularity);
    ImGui::Checkbox("HudMap WorldToView & HudMapCam", &g_DrawHudMapSingularity);
    ImGui::Checkbox("Camera Alignment / FillHeading", &g_DrawCameraAlignment);
    ImGui::Checkbox("Other WorldToDevice/Heading Bugs", &g_DrawOtherSingularities);
    ImGui::Checkbox("2D Screen Overlay", &g_Draw2DOverlay);

    ImGui::Separator();
    if (ImGui::CollapsingHeader("CoinManager::Render (Line 947) Singularity", ImGuiTreeNodeFlags_DefaultOpen)) {
        tPointCamera* cam = nullptr;
        if (GetSuperCamManager() && GetSuperCamManager()->GetSCC(0)) {
            cam = GetSuperCamManager()->GetSCC(0)->GetCamera();
        }
        Avatar* av = GetAvatarManager() ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        bool hasAv = av && (av->IsInCar() ? (av->GetVehicle() != nullptr) : (av->GetCharacter() != nullptr));

        if (cam && hasAv) {
            rmt::Vector avPos;
            av->GetPosition(avPos);
            rmt::Vector camSpace(0, 0, 0), viewSpace(0, 0, 0);
            cam->WorldToCamera(avPos, &camSpace);
            bool ok = cam->WorldToView(avPos, &viewSpace);
            float nearP = cam->GetNearPlane();
            float ooz = (camSpace.z != 0.0f) ? (1.0f / camSpace.z) : 0.0f;

            ImGui::Text("Avatar cam.z: %.4f (near: %.3f) ooz: %.3f", camSpace.z, nearP, ooz);
            ImGui::Text("Sim WorldToView(avatar): (%.3f, %.3f, %.3f) [%s]",
                viewSpace.x, viewSpace.y, viewSpace.z, ok ? "OK" : "FAIL(cam.z==0)");

            if (camSpace.z <= 0.0f) {
                ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f),
                    "WARNING: BEHIND CAMERA (cam.z <= 0) -> inverted/exploded WorldToView!");
            } else if (std::fabs(camSpace.z) < nearP) {
                ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.1f, 1.0f),
                    "WARNING: 1/z SINGULARITY ZONE (|cam.z| < nearPlane)");
            }

            if (ImGui::Button("Spawn Coin @ Avatar")) {
                GetCoinManager()->SpawnCoins(1, avPos, avPos.y, nullptr, false);
            }
            ImGui::SameLine();
            if (ImGui::Button("Spawn @ z=0.02")) {
                const rmt::Matrix& c2w = cam->GetCameraToWorldMatrix();
                rmt::Vector p = avPos;
                rmt::Vector camP;
                cam->WorldToCamera(avPos, &camP);
                p.ScaleAdd(-camP.z + 0.02f, c2w.Row(2));
                GetCoinManager()->SpawnCoins(1, p, p.y, nullptr, true);
            }
            ImGui::SameLine();
            if (ImGui::Button("Spawn @ z=-0.05")) {
                const rmt::Matrix& c2w = cam->GetCameraToWorldMatrix();
                rmt::Vector p = avPos;
                rmt::Vector camP;
                cam->WorldToCamera(avPos, &camP);
                p.ScaleAdd(-camP.z - 0.05f, c2w.Row(2));
                GetCoinManager()->SpawnCoins(1, p, p.y, nullptr, true);
            }
        }

        if (g_lastCollectedCoin.valid) {
            const auto& s = g_lastCollectedCoin;
            float ooz = (s.camPos.z != 0.0f) ? (1.0f / s.camPos.z) : 0.0f;
            ImGui::Text("Last CS_Collected: ok=%s cam.z=%.4f ooz=%.3f",
                s.worldToViewOk ? "true" : "false", s.camPos.z, ooz);
            ImGui::Text("  World: (%.2f, %.2f, %.2f)", s.worldPos.x, s.worldPos.y, s.worldPos.z);
            ImGui::Text("  View:  (%.3f, %.3f, %.3f)", s.viewPos.x, s.viewPos.y, s.viewPos.z);
            ImGui::Text("  Vel:   (%.3f, %.3f, %.3f)", s.velocity.x, s.velocity.y, s.velocity.z);
        }
    }

    if (ImGui::CollapsingHeader("HudMap::Update / HudMapCam Singularity")) {
        ImGui::Text("Icon World (L578): "); ImGui::SameLine();
        ImGui::InputFloat3("###icon", (float*)&g_hudMapVector, "%.3f");
        ImGui::Text("Icon View  (L579): "); ImGui::SameLine();
        ImGui::InputFloat3("###icon2", (float*)&g_hudMapVector2, "%.3f");

        CGuiScreenHud* hud = CGuiManagerInGame::s_currentHUD;
        CHudMap* hm = hud ? hud->GetHudMap(0) : nullptr;
        HudMapCam* hc = hm ? hm->GetHudMapCam() : nullptr;
        if (hc && hc->m_camera) {
            rmt::Vector hPos = hc->m_camera->GetPosition();
            rmt::Vector hTarg = hc->m_camera->GetTarget();
            rmt::Vector hVup = hc->m_camera->GetUpVector();
            rmt::Vector hHead;
            hHead.Sub(hTarg, hPos);
            float hMag = hHead.Magnitude();
            rmt::Vector cross(0, 0, 0);
            float dotHV = 0.0f;
            if (hMag > 1e-6f) {
                rmt::Vector hn = hHead / hMag;
                rmt::Vector vn = hVup;
                vn.NormalizeSafe();
                dotHV = hn.DotProduct(vn);
                cross.CrossProduct(vn, hn);
            }
            ImGui::Text("HudCam.y=%.2f Target.y=%.2f |dot(h,vup)|=%.6f |vx h|=%.6f",
                hPos.y, hTarg.y, std::fabs(dotHV), cross.Magnitude());
        }
    }

    if (ImGui::CollapsingHeader("SuperCam / FillHeading Alignment")) {
        if (GetSuperCamManager() && GetSuperCamManager()->GetSCC(0)) {
            SuperCam* sc = GetSuperCamManager()->GetSCC(0)->GetActiveSuperCam();
            if (sc) {
                rmt::Vector pos(0, 0, 0), targ(0, 0, 0), vup(0, 1, 0);
                sc->GetPosition(&pos);
                sc->GetTarget(&targ);
                sc->GetCameraUp(&vup);
                rmt::Vector h;
                h.Sub(targ, pos);
                float xz = std::sqrt(h.x * h.x + h.z * h.z);
                float dist = h.Magnitude();
                float dotHV = (dist > 1e-6f) ? (h.DotProduct(vup) / dist) : 0.0f;
                ImGui::Text("Active: %s dist=%.3f xz=%.4f dot(h,vup)=%.5f",
                    sc->GetName(), dist, xz, dotHV);
            }
        }
        Avatar* av = GetAvatarManager() ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        if (av && av->IsInCar() && av->GetVehicle()) {
            rmt::Vector vh, vu;
            av->GetVehicle()->GetHeading(&vh);
            av->GetVehicle()->GetVUP(&vu);
            rmt::Vector fudge(vu.x, std::fabs(vu.y), vu.z);
            rmt::Vector cr;
            cr.CrossProduct(fudge, vh);
            ImGui::Text("Car vup.y=%.3f |fudgeVUP x head|=%.4f", vu.y, cr.Magnitude());
        }
    }

    ImGui::End();

    ImGui::EndFrame();
    ImGui::Render();
    ImGui_ImplDX8_RenderDrawData(ImGui::GetDrawData());
}