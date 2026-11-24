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

    int CountSpatialRenderables(const SpatialNode& node) {
        return node.mSEntityElems.mUseSize
             + node.mAnimCollElems.mUseSize
             + node.mAnimElems.mUseSize
             + node.mDPhysElems.mUseSize
             + node.mSPhysElems.mUseSize;
    }

    int CountOccluderSpatialNodes(const WorldScene* ws, OcclusionLocator* occLoc, int& outMarkHits) {
        outMarkHits = 0;
        if (!ws || !ws->mpStaticTree || !ws->mpStaticTree->mTreeNodes.mpData ||
            !ws->mStaticTreeWalker.mNodeMarks.mpData || !occLoc) {
            return 0;
        }
        const auto& binNodes = ws->mpStaticTree->mTreeNodes;
        const int nodeCount = (binNodes.mSize < ws->mStaticTreeWalker.mNodeMarks.mSize)
            ? binNodes.mSize : ws->mStaticTreeWalker.mNodeMarks.mSize;
        int numOcc = static_cast<int>(occLoc->GetNumOccTriggers());
        int total = static_cast<int>(occLoc->GetNumTriggers());
        int stop = (numOcc + 1 < total) ? (numOcc + 1) : total;

        int coveredRoots = 0;
        for (int n = 0; n < nodeCount; ++n) {
            const Bounds3f& bounds = binNodes.mpData[n].mData.mBBox.mBounds;
            bool enclosed = false;
            for (int sub = 1; sub < stop; ++sub) {
                TriggerVolume* subVol = occLoc->GetTriggerVolume(sub);
                if (!subVol) continue;
                if (subVol->GetType() == TriggerVolume::SPHERE) {
                    rmt::Sphere s;
                    subVol->GetBoundingSphere(&s);
                    SphereSP occSphere;
                    occSphere.SetTo(s.centre, s.radius);
                    if (occSphere.CompareToXZ(bounds.mMin) <= 0.0f &&
                        occSphere.CompareToXZ(bounds.mMax) <= 0.0f) {
                        enclosed = true;
                        break;
                    }
                } else {
                    rmt::Box3D b;
                    subVol->GetBoundingBox(&b);
                    BoxPts occBox;
                    occBox.mBounds.mMin.SetTo(b.low);
                    occBox.mBounds.mMax.SetTo(b.high);
                    if (occBox.CompareToXZ(bounds.mMin) <= 0.0f &&
                        occBox.CompareToXZ(bounds.mMax) <= 0.0f) {
                        enclosed = true;
                        break;
                    }
                }
            }
            if (enclosed) {
                ++coveredRoots;
                if ((ws->mStaticTreeWalker.mNodeMarks.mpData[n] & SpatialTreeIter::msFilterInvisible) != 0) {
                    ++outMarkHits;
                }
                n += binNodes.mpData[n].GetSubTreeSize();
            }
        }
        return coveredRoots;
    }

    bool IsNodeOwnedByAnyOccluder(const Bounds3f& bounds, const std::vector<OcclusionLocator*>& activeOccs) {
        for (OcclusionLocator* occLoc : activeOccs) {
            int numOcc = static_cast<int>(occLoc->GetNumOccTriggers());
            int total = static_cast<int>(occLoc->GetNumTriggers());
            int stop = (numOcc + 1 < total) ? (numOcc + 1) : total;
            for (int sub = 1; sub < stop; ++sub) {
                TriggerVolume* subVol = occLoc->GetTriggerVolume(sub);
                if (!subVol) continue;
                if (subVol->GetType() == TriggerVolume::SPHERE) {
                    rmt::Sphere s;
                    subVol->GetBoundingSphere(&s);
                    SphereSP occSphere;
                    occSphere.SetTo(s.centre, s.radius);
                    if (occSphere.CompareToXZ(bounds.mMin) <= 0.0f &&
                        occSphere.CompareToXZ(bounds.mMax) <= 0.0f) {
                        return true;
                    }
                } else {
                    rmt::Box3D b;
                    subVol->GetBoundingBox(&b);
                    BoxPts occBox;
                    occBox.mBounds.mMin.SetTo(b.low);
                    occBox.mBounds.mMax.SetTo(b.high);
                    if (occBox.CompareToXZ(bounds.mMin) <= 0.0f &&
                        occBox.CompareToXZ(bounds.mMax) <= 0.0f) {
                        return true;
                    }
                }
            }
        }
        return false;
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
    ImGui::SameLine();
    ImGui::Checkbox("TriggerVolumes", &g_DrawTriggerVolumes);
    ImGui::SameLine();
    ImGui::Checkbox("Fences", &g_DrawFences);
    ImGui::Checkbox("Coin WorldToView Singularity (L947)", &g_DrawCoinSingularity);
    ImGui::Checkbox("HudMap WorldToView & HudMapCam", &g_DrawHudMapSingularity);
    ImGui::Checkbox("Camera Alignment / FillHeading", &g_DrawCameraAlignment);
    ImGui::Checkbox("Other WorldToDevice/Heading Bugs", &g_DrawOtherSingularities);
    ImGui::Checkbox("2D Screen Overlay", &g_Draw2DOverlay);

    ImGui::Separator();
    if (ImGui::CollapsingHeader("TriggerVolumes & Occlusion Spatial-Tree Investigator", ImGuiTreeNodeFlags_DefaultOpen)) {
        RenderManager* rm = RenderManager::GetInstance();
        WorldScene* ws = (rm && (unsigned)rm->mCurWorldLayer < RenderEnums::LayerEnum::numLayers &&  rm->mpRenderLayers[rm->mCurWorldLayer]) ? rm->pWorldScene() : nullptr;
        TriggerVolumeTracker* tvt = TriggerVolumeTracker::GetInstance();

        Avatar* av = GetAvatarManager() ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        bool hasAv = av && (av->IsInCar() ? (av->GetVehicle() != nullptr) : (av->GetCharacter() != nullptr));
        rmt::Vector avPos(0.0f, 0.0f, 0.0f);
        if (hasAv) {
            av->GetPosition(avPos);
        }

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

        int invRoots = 0, invSubNodes = 0, invRenderables = 0;
        int staleRoots = 0, staleSubNodes = 0, staleRenderables = 0;
        int visRoots = 0, alwaysVisCount = 0;
        if (ws && ws->mpStaticTree && ws->mpStaticTree->mTreeNodes.mpData &&
            ws->mStaticTreeWalker.mNodeMarks.mpData && ws->mStaticTreeWalker.mpRootNode) {
            const auto& binNodes = ws->mpStaticTree->mTreeNodes;
            const int nodeCount = (binNodes.mSize < ws->mStaticTreeWalker.mNodeMarks.mSize)
                ? binNodes.mSize : ws->mStaticTreeWalker.mNodeMarks.mSize;
            alwaysVisCount = ws->mStaticTreeWalker.mCurAlwaysVisNodes.mUseSize;

            int invEnd = -1;
            int staleEnd = -1;
            for (int n = 0; n < nodeCount; ++n) {
                auto& bn = binNodes.mpData[n];
                const tMark mark = ws->mStaticTreeWalker.mNodeMarks.mpData[n];
                const int rc = CountSpatialRenderables(bn.mData);

                if ((mark & SpatialTreeIter::msFilterVisible) != 0) {
                    ++visRoots;
                }
                if ((mark & SpatialTreeIter::msFilterInvisible) != 0) {
                    ++invRoots;
                    int end = n + bn.GetSubTreeSize();
                    if (end >= nodeCount) end = nodeCount - 1;
                    if (end > invEnd) invEnd = end;

                    if (!IsNodeOwnedByAnyOccluder(bn.mData.mBBox.mBounds, activeOccLocs)) {
                        ++staleRoots;
                        if (end > staleEnd) staleEnd = end;
                    }
                }
                if (n <= invEnd) {
                    ++invSubNodes;
                    invRenderables += rc;
                }
                if (n <= staleEnd) {
                    ++staleSubNodes;
                    staleRenderables += rc;
                }
            }
        }

        if (rm) {
            bool stateMismatch = rm->mbInVsibilityVolume && activeOccLocs.empty();
            ImGui::Text("RenderManager Occlusion Flags:");
            ImGui::SameLine();
            ImGui::TextColored(stateMismatch ? ImVec4(1.0f, 0.3f, 0.3f, 1.0f) : ImVec4(0.8f, 0.9f, 1.0f, 1.0f),
                "mbInVsibilityVolume=%s", rm->mbInVsibilityVolume ? "TRUE" : "false");
            ImGui::SameLine();
            ImGui::TextColored(rm->mbIgnoreVisibilityClear ? ImVec4(1.0f, 0.25f, 0.25f, 1.0f) : ImVec4(0.8f, 0.9f, 1.0f, 1.0f),
                "| mbIgnoreVisibilityClear=%s", rm->mbIgnoreVisibilityClear ? "TRUE" : "false");
        }

        unsigned int p0ActiveCount = tvt ? tvt->mActiveCount[0] : 0;
        ImGui::Text("Player 0 Tracked Occlusion Triggers: %d (Total Active: %u) | Spatial Inv Roots: %d (Nodes: %d, DSG: %d) | Vis Roots: %d (List: %d)",
            static_cast<int>(activeOccLocs.size()), p0ActiveCount,
            invRoots, invSubNodes, invRenderables, visRoots, alwaysVisCount);

        if (staleRoots > 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f),
                "STALE INVISIBLE DETECTED: %d root(s), %d node(s), %d DSG elems culled by msFilterInvisible with NO active owning occluder!",
                staleRoots, staleSubNodes, staleRenderables);
        } else if (rm && rm->mbIgnoreVisibilityClear) {
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.1f, 1.0f),
                "WARNING: mbIgnoreVisibilityClear==TRUE -> next Occlusion Exit will swallow AndTree(0) and leave msFilterInvisible stale!");
        }

        if (ws && rm) {
            if (ImGui::Button("Clear SpatialTree Visibility (AndTree(0))")) {
                ws->mStaticTreeWalker.AndTree(0x00000000);
                rm->mbInVsibilityVolume = false;
                rm->mbIgnoreVisibilityClear = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Arm mbIgnoreVisibilityClear=true")) {
                rm->mbIgnoreVisibilityClear = true;
            }
        }

        ImGui::Separator();
        ImGui::Text("Trigger Filter & Sort by LocatorType:");
        if (ImGui::Button("All Types")) {
            for (int k = 0; k < 17; ++k) g_DrawLocatorTypes[k] = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("None")) {
            for (int k = 0; k < 17; ++k) g_DrawLocatorTypes[k] = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Occlusion Only")) {
            for (int k = 0; k < 17; ++k) g_DrawLocatorTypes[k] = (k == LocatorType::OCCLUSION);
        }
        ImGui::SameLine();
        if (ImGui::Button("Occlusion + Dynamic Zone")) {
            for (int k = 0; k < 17; ++k) g_DrawLocatorTypes[k] = (k == LocatorType::OCCLUSION || k == LocatorType::DYNAMIC_ZONE);
        }

        ImGui::Checkbox("Active Triggers", &g_DrawActiveTriggers);
        ImGui::SameLine();
        ImGui::Checkbox("Inactive Triggers", &g_DrawInactiveTriggers);
        ImGui::SameLine();
        ImGui::Checkbox("Occlusion Sub-Volumes (1..N)", &g_DrawOcclusionSubVolumes);
        ImGui::SameLine();
        ImGui::Checkbox("Depth Test", &g_DrawTriggerDepthTest);

        ImGui::Checkbox("Unique Color per Trigger/Locator", &g_ColorTriggersUniquely);
        ImGui::SameLine();
        ImGui::Checkbox("Show Sub-Volumes in Table", &g_ShowSubVolumeRows);

        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputText("Filter Name", g_TriggerNameFilter, sizeof(g_TriggerNameFilter));
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear##namefilter")) {
            g_TriggerNameFilter[0] = '\0';
        }
        ImGui::SameLine();
        ImGui::Checkbox("Filter 3D", &g_Filter3DTriggersByName);

        ImGui::SliderFloat("Max Draw Dist", &g_TriggerMaxDrawDist, 0.0f, 1500.0f, "%.0f m (0=All)");

        if (tvt) {
            int typeCounts[17]{};
            struct TrigEntry {
                int typeIdx;
                unsigned int rawIdx;
                TriggerVolume* vol;
                TriggerLocator* loc;
                bool isActive;
                bool isTracking;
                float dist;
            };
            std::vector<TrigEntry> entries;
            entries.reserve(tvt->mTriggerCount);

            for (unsigned int i = 0; i < tvt->mTriggerCount; ++i) {
                TriggerVolume* vol = tvt->mTriggerVolumes[i];
                if (!vol) continue;
                TriggerLocator* loc = vol->GetLocator();
                int typeIdx = loc ? static_cast<int>(loc->GetDataType()) : 16;
                if (typeIdx < 0 || typeIdx > 16) typeIdx = 16;
                ++typeCounts[typeIdx];

                bool isActive = !loc || loc->GetFlag(Locator::ACTIVE);
                bool isTracking = vol->IsPlayerTracking(0);
                rmt::Vector dp;
                dp.Sub(vol->GetPosition(), avPos);
                float dist = hasAv ? dp.Magnitude() : 0.0f;

                entries.push_back({ typeIdx, i, vol, loc, isActive, isTracking, dist });
            }

            if (ImGui::BeginTable("LocatorTypeCheckboxes", 4, ImGuiTableFlags_SizingStretchSame)) {
                for (int k = 0; k < 17; ++k) {
                    ImGui::TableNextColumn();
                    char label[64];
                    const char* typeName = (k < LocatorType::NUM_TYPES) ? LocatorType::Name[k] : "No Locator";
                    sprintf_s(label, sizeof(label), "%s (%d)###ltype_%d", typeName, typeCounts[k], k);
                    ImVec4 typeCol = ToImVec4(Draw::GetLocatorTypeColor(k, true));
                    ImGui::PushStyleColor(ImGuiCol_Text, typeCol);
                    ImGui::Checkbox(label, &g_DrawLocatorTypes[k]);
                    ImGui::PopStyleColor();
                }
                ImGui::EndTable();
            }

            std::sort(entries.begin(), entries.end(), [](const TrigEntry& a, const TrigEntry& b) {
                if (a.typeIdx != b.typeIdx) return a.typeIdx < b.typeIdx;
                if (a.isTracking != b.isTracking) return a.isTracking > b.isTracking;
                if (a.dist != b.dist) return a.dist < b.dist;
                return a.rawIdx < b.rawIdx;
            });

            if (g_SelectedTriggerIndex >= static_cast<int>(tvt->mTriggerCount)) {
                g_SelectedTriggerIndex = -1;
            }
            if (g_SelectedTriggerIndex >= 0) {
                ImGui::Text("Selected Trigger Idx: %d", g_SelectedTriggerIndex);
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear Sel")) {
                    g_SelectedTriggerIndex = -1;
                }
            }

            if (ImGui::BeginTable("TriggerVolumesSortedTable", 8,
                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                ImVec2(0.0f, 280.0f))) {
                ImGui::TableSetupColumn("Col", ImGuiTableColumnFlags_WidthFixed, 24.0f);
                ImGui::TableSetupColumn("Idx", ImGuiTableColumnFlags_WidthFixed, 34.0f);
                ImGui::TableSetupColumn("LocatorType", ImGuiTableColumnFlags_WidthFixed, 105.0f);
                ImGui::TableSetupColumn("Locator Name", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("TriggerVolume Name", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Shape / Extents", ImGuiTableColumnFlags_WidthFixed, 130.0f);
                ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 52.0f);
                ImGui::TableSetupColumn("State / Actions", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableHeadersRow();

                for (const TrigEntry& e : entries) {
                    if (!g_DrawLocatorTypes[e.typeIdx]) continue;
                    if (!Draw::TriggerMatchesNameFilter(e.vol, e.loc)) continue;
                    bool isSelected = (static_cast<int>(e.rawIdx) == g_SelectedTriggerIndex);
                    if (!isSelected && !e.isTracking) {
                        if (e.isActive && !g_DrawActiveTriggers) continue;
                        if (!e.isActive && !g_DrawInactiveTriggers) continue;
                    }

                    uint32_t col32 = Draw::GetTriggerDisplayColor(e.typeIdx, e.rawIdx, 0, e.isActive, e.isTracking, isSelected);
                    ImVec4 rowCol = ToImVec4(col32);
                    ImVec4 typeCol = ToImVec4(Draw::GetLocatorTypeColor(e.typeIdx, e.isActive));

                    ImGui::PushID(static_cast<int>(e.rawIdx));
                    ImGui::TableNextRow();

                    ImGui::TableNextColumn();
                    ImGui::ColorButton("##swatch", rowCol,
                        ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoDragDrop,
                        ImVec2(14.0f, 14.0f));

                    ImGui::TableNextColumn();
                    char selBuf[16];
                    sprintf_s(selBuf, sizeof(selBuf), "%u", e.rawIdx);
                    if (ImGui::Selectable(selBuf, isSelected)) {
                        g_SelectedTriggerIndex = isSelected ? -1 : static_cast<int>(e.rawIdx);
                    }

                    ImGui::TableNextColumn();
                    const char* tname = (e.typeIdx < LocatorType::NUM_TYPES) ? LocatorType::Name[e.typeIdx] : "No Locator";
                    ImGui::TextColored(e.isTracking ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : typeCol, "%s", tname);

                    ImGui::TableNextColumn();
                    char locBuf[32];
                    const char* locName = e.loc ? FormatEntityName(e.loc->GetName(), locBuf, sizeof(locBuf)) : "<No Locator>";
                    ImGui::TextColored(rowCol, "%s", locName);

                    ImGui::TableNextColumn();
                    char volBuf[32];
                    const char* volName = FormatEntityName(e.vol->GetName(), volBuf, sizeof(volBuf));
                    ImGui::TextColored(rowCol, "%s", volName);

                    ImGui::TableNextColumn();
                    if (e.vol->GetType() == TriggerVolume::SPHERE) {
                        SphereTriggerVolume* s = static_cast<SphereTriggerVolume*>(e.vol);
                        ImGui::Text("Sphere r=%.1f", s->GetSphereRadius());
                    } else {
                        RectTriggerVolume* r = static_cast<RectTriggerVolume*>(e.vol);
                        ImGui::Text("Box %.1fx%.1fx%.1f", r->GetExtentX() * 2.0f, r->GetExtentY() * 2.0f, r->GetExtentZ() * 2.0f);
                    }

                    ImGui::TableNextColumn();
                    ImGui::Text("%.1f", e.dist);

                    ImGui::TableNextColumn();
                    if (e.typeIdx == LocatorType::OCCLUSION && e.loc) {
                        OcclusionLocator* occLoc = static_cast<OcclusionLocator*>(e.loc);
                        int numOcc = static_cast<int>(occLoc->GetNumOccTriggers());
                        int total = static_cast<int>(occLoc->GetNumTriggers());
                        int visCnt = (total - 1 - numOcc > 0) ? (total - 1 - numOcc) : 0;
                        int markedNow = 0;
                        int coveredRoots = CountOccluderSpatialNodes(ws, occLoc, markedNow);
                        if (ImGui::SmallButton("In")) {
                            occLoc->Trigger(0, true);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Out")) {
                            occLoc->Trigger(0, false);
                        }
                        ImGui::SameLine();
                        if (e.isTracking) {
                            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f),
                                "IN %d/%d", markedNow, coveredRoots);
                        } else if (markedNow > 0) {
                            ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f),
                                "STALE %d/%d", markedNow, coveredRoots);
                        } else {
                            ImGui::Text("O:%d V:%d T:%d", numOcc, visCnt, coveredRoots);
                        }
                    } else if (e.typeIdx == LocatorType::DYNAMIC_ZONE && e.loc) {
                        ZoneEventLocator* zel = static_cast<ZoneEventLocator*>(e.loc);
                        ImGui::Text("%s | %s", e.isTracking ? "IN" : (e.isActive ? "Act" : "Off"),
                            zel->GetZone() ? zel->GetZone() : "");
                    } else if (e.typeIdx == LocatorType::EVENT && e.loc) {
                        EventLocator* ev = static_cast<EventLocator*>(e.loc);
                        ImGui::Text("%s | Evt:%d d=%u", e.isTracking ? "IN" : (e.isActive ? "Act" : "Off"),
                            static_cast<int>(ev->GetEventType()), ev->GetData());
                    } else {
                        ImGui::Text("%s (%d,%d,%d)",
                            e.isTracking ? "IN" : (e.isActive ? "Act" : "Off"),
                            static_cast<int>(e.vol->GetPosition().x),
                            static_cast<int>(e.vol->GetPosition().y),
                            static_cast<int>(e.vol->GetPosition().z));
                    }

                    // Show child sub-volumes (1..N) under multi-volume locators (OcclusionLocator, etc.)
                    if (g_ShowSubVolumeRows && e.loc && e.loc->GetNumTriggers() > 1) {
                        int numSubs = static_cast<int>(e.loc->GetNumTriggers());
                        int numOcc = (e.typeIdx == LocatorType::OCCLUSION)
                            ? static_cast<int>(static_cast<OcclusionLocator*>(e.loc)->GetNumOccTriggers())
                            : 0;
                        for (int sub = 1; sub < numSubs; ++sub) {
                            TriggerVolume* subVol = e.loc->GetTriggerVolume(sub);
                            if (!subVol) continue;
                            bool isOccSub = (e.typeIdx == LocatorType::OCCLUSION) && (sub <= numOcc);
                            ImVec4 subCol = (e.typeIdx == LocatorType::OCCLUSION)
                                ? (isOccSub
                                    ? (e.isTracking ? ImVec4(1.0f, 0.25f, 0.25f, 1.0f) : ImVec4(1.0f, 0.35f, 1.0f, 1.0f))
                                    : ImVec4(0.25f, 0.9f, 1.0f, 1.0f))
                                : rowCol;

                            ImGui::PushID(10000 + sub);
                            ImGui::TableNextRow();

                            ImGui::TableNextColumn();
                            ImGui::ColorButton("##subswatch", subCol,
                                ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoDragDrop,
                                ImVec2(10.0f, 10.0f));

                            ImGui::TableNextColumn();
                            ImGui::TextDisabled(" .%d", sub);

                            ImGui::TableNextColumn();
                            if (e.typeIdx == LocatorType::OCCLUSION) {
                                ImGui::TextColored(subCol, isOccSub ? "Occ (Invis)" : "Vis (Keep)");
                            } else {
                                ImGui::TextDisabled("SubVol");
                            }

                            ImGui::TableNextColumn();
                            ImGui::TextDisabled("  -> %s", locName);

                            ImGui::TableNextColumn();
                            char subBuf[32];
                            const char* subName = FormatEntityName(subVol->GetName(), subBuf, sizeof(subBuf));
                            ImGui::TextColored(subCol, "  %s", subName);

                            ImGui::TableNextColumn();
                            if (subVol->GetType() == TriggerVolume::SPHERE) {
                                SphereTriggerVolume* ss = static_cast<SphereTriggerVolume*>(subVol);
                                ImGui::Text("Sphere r=%.1f", ss->GetSphereRadius());
                            } else {
                                RectTriggerVolume* sr = static_cast<RectTriggerVolume*>(subVol);
                                ImGui::Text("Box %.1fx%.1fx%.1f", sr->GetExtentX() * 2.0f, sr->GetExtentY() * 2.0f, sr->GetExtentZ() * 2.0f);
                            }

                            ImGui::TableNextColumn();
                            rmt::Vector sdp;
                            sdp.Sub(subVol->GetPosition(), avPos);
                            ImGui::Text("%.1f", hasAv ? sdp.Magnitude() : 0.0f);

                            ImGui::TableNextColumn();
                            ImGui::Text("(%d,%d,%d)",
                                static_cast<int>(subVol->GetPosition().x),
                                static_cast<int>(subVol->GetPosition().y),
                                static_cast<int>(subVol->GetPosition().z));

                            ImGui::PopID();
                        }
                    }

                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        }
    }

    if (ImGui::CollapsingHeader("CoinManager::Render (Line 947) Singularity")) {
        ImGui::Checkbox("Simulate Pickups in Last 10 Slots (190..199) [No Mesh/HUD]", &g_SimulateCoinPickups);
        ImGui::SameLine();
        if (ImGui::Button("Reset Hits")) {
            for (int i = 0; i < NUM_SIM_COIN_SLOTS; ++i) {
                g_simCoinSlots[i].recollectHitCount = 0;
            }
        }
        ImGui::Checkbox("Draw CheckCollection Volumes at Teleported (vx, vy, camZ)", &g_DrawSimCollectionBoxes);
        ImGui::Checkbox("Draw Teleport Lines (Avatar -> Teleported World Pos)", &g_DrawSimTeleportLines);

        tPointCamera* cam = nullptr;
        if (GetSuperCamManager() && GetSuperCamManager()->GetSCC(0)) {
            cam = GetSuperCamManager()->GetSCC(0)->GetCamera();
        }
        Avatar* av = GetAvatarManager() ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        bool hasAv = av && (av->IsInCar() ? (av->GetVehicle() != nullptr) : (av->GetCharacter() != nullptr));
        rmt::Vector avPos(0.0f, 0.0f, 0.0f);

        if (cam && hasAv) {
            av->GetPosition(avPos);
            rmt::Vector camSpace(0, 0, 0);
            cam->WorldToCamera(avPos, &camSpace);
            float nearP = cam->GetNearPlane();
            float ooz = (camSpace.z != 0.0f) ? (1.0f / camSpace.z) : 0.0f;

            ImGui::Text("Avatar World: (%.2f, %.2f, %.2f) | cam.z=%.4f (near=%.3f) 1/z=%.3f",
                avPos.x, avPos.y, avPos.z, camSpace.z, nearP, ooz);
            ImGui::Text("Predicted WorldToView(avatar+0.6y) -> Teleported Pos:");
            rmt::Vector landingAv(avPos.x, avPos.y + 0.6f, avPos.z);
            rmt::Vector landingView(0, 0, 0);
            bool landingOk = cam->WorldToView(landingAv, &landingView);
            ImGui::Text("  World(av.y+0.6): (%.2f, %.2f, %.2f) -> (vx=%.3f, vy=%.3f, camZ=%.3f) [%s]",
                landingAv.x, landingAv.y, landingAv.z,
                landingView.x, landingView.y, landingView.z,
                landingOk ? "OK" : "FAIL(cam.z==0)");

            if (camSpace.z <= 0.0f) {
                ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f),
                    "WARNING: BEHIND CAMERA (cam.z <= 0) -> inverted/exploded WorldToView!");
            } else if (std::fabs(camSpace.z) < nearP) {
                ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.1f, 1.0f),
                    "WARNING: 1/z SINGULARITY ZONE (|cam.z| < nearPlane) -> y can teleport above map!");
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
            ImGui::Text("Last CS_Collected->FlyingToHUD: ok=%s cam.z=%.4f ooz=%.3f",
                s.worldToViewOk ? "true" : "false", s.camPos.z, ooz);
            ImGui::Text("  Pre-W2V World: (%.2f, %.2f, %.2f) | Teleported: (%.3f, %.3f, %.3f)",
                s.worldPos.x, s.worldPos.y, s.worldPos.z,
                s.viewPos.x, s.viewPos.y, s.viewPos.z);
        }

        if (g_SimulateCoinPickups) {
            if (ImGui::BeginTable("SimCoinsTable", 6,
                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                ImGui::TableSetupColumn("Slot");
                ImGui::TableSetupColumn("State");
                ImGui::TableSetupColumn("Age");
                ImGui::TableSetupColumn("Pre-W2V Pos (+dy)");
                ImGui::TableSetupColumn("Teleported (vx, vy, camZ)");
                ImGui::TableSetupColumn("Status / Hits");
                ImGui::TableHeadersRow();

                for (int i = 0; i < NUM_SIM_COIN_SLOTS; ++i) {
                    const SimCoinSlotSnapshot& s = g_simCoinSlots[i];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", 190 + i);

                    if (!s.valid) {
                        ImGui::TableNextColumn(); ImGui::TextUnformatted("Inactive");
                        ImGui::TableNextColumn(); ImGui::TextUnformatted("-");
                        ImGui::TableNextColumn(); ImGui::TextUnformatted("-");
                        ImGui::TableNextColumn(); ImGui::TextUnformatted("-");
                        ImGui::TableNextColumn(); ImGui::TextUnformatted("-");
                        continue;
                    }

                    bool isFlying = (s.state == CoinManager::CS_FlyingToHUD);
                    const char* stateStr = "Other";
                    if (s.state == CoinManager::CS_Inactive) stateStr = "Wait";
                    else if (s.state == CoinManager::CS_Collecting) stateStr = "Collecting";
                    else if (s.state == CoinManager::CS_Collected) stateStr = "Collected";
                    else if (s.state == CoinManager::CS_FlyingToHUD) stateStr = "FlyToHUD";

                    ImGui::TableNextColumn();
                    if (s.inCollectRangeNow) {
                        ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "%s", stateStr);
                    } else if (isFlying) {
                        ImGui::TextColored(ImVec4(0.3f, 1.0f, 1.0f, 1.0f), "%s", stateStr);
                    } else {
                        ImGui::TextUnformatted(stateStr);
                    }

                    ImGui::TableNextColumn();
                    ImGui::Text("%.3f", s.age);

                    ImGui::TableNextColumn();
                    ImGui::Text("%.2f, %.2f, %.2f (%+.2f)",
                        s.preViewWorldPos.x, s.preViewWorldPos.y, s.preViewWorldPos.z,
                        s.preViewHeightAboveAvatar);

                    ImGui::TableNextColumn();
                    if (isFlying && s.postViewPos.y > 0.0f) {
                        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%.3f, %.3f, %.3f",
                            s.postViewPos.x, s.postViewPos.y, s.postViewPos.z);
                    } else {
                        ImGui::Text("%.3f, %.3f, %.3f",
                            s.postViewPos.x, s.postViewPos.y, s.postViewPos.z);
                    }

                    ImGui::TableNextColumn();
                    if (s.inCollectRangeNow) {
                        ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "COLLECTABLE! (%d)", s.recollectHitCount);
                    } else if (isFlying && s.postViewPos.y > 0.0f) {
                        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "ABOVE Y=0 (%d)", s.recollectHitCount);
                    } else {
                        ImGui::Text("hits=%d", s.recollectHitCount);
                    }
                }
                ImGui::EndTable();
            }
        }

        if (g_realFlyingCoinCount > 0) {
            ImGui::Text("Real World CS_FlyingToHUD Coins (%d):", g_realFlyingCoinCount);
            for (int r = 0; r < g_realFlyingCoinCount; ++r) {
                const RealFlyingCoinSnapshot& rf = g_realFlyingCoins[r];
                ImVec4 col = rf.inCollectRangeNow ? ImVec4(1.0f, 0.25f, 0.25f, 1.0f)
                                                  : ImVec4(1.0f, 0.4f, 1.0f, 1.0f);
                ImGui::TextColored(col, "  Slot %d (age=%.3f): (%.3f, %.3f, %.3f)%s",
                    rf.slotIndex, rf.age, rf.pos.x, rf.pos.y, rf.pos.z,
                    rf.inCollectRangeNow ? " [RE-COLLECTABLE!]" : "");
            }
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