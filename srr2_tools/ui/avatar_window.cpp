#include "ui/avatar_window.h"
#include "bridge/avatar_bridge.h"

#include <imgui.h>

#include <array>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>

namespace Srr2Tools::UI
{
    namespace
    {
        using Bridge::AvatarExtendedState;
        using Bridge::AvatarSnapshot;
        using Bridge::InteriorStateSnapshot;
        using Bridge::Vec3;

        struct BookmarkSlot
        {
            std::string_view label;
            std::optional<Vec3> saved_pos;
        };

        struct AvatarWindowState
        {
            std::array<float, 3> target_xyz{ 0.0f, 0.0f, 0.0f };
            bool target_initialized = false;
            bool snap_to_ground = true;
            std::string status_message = "Ready";
            std::array<BookmarkSlot, 3> bookmarks{ {
                { "Slot 1", std::nullopt },
                { "Slot 2", std::nullopt },
                { "Slot 3", std::nullopt },
            } };
        };

        AvatarWindowState g_State;

        constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;
        constexpr float kMpsToKmh = 3.6f;

        constexpr std::array<const char*, 4> kInteriorStateLabels{
            "NONE (0)",
            "ENTER (1)",
            "EXIT (2)",
            "INSIDE (3)"
        };

        void sync_target_from_pos(const Vec3& pos) noexcept
        {
            g_State.target_xyz = { pos.x, pos.y, pos.z };
            g_State.target_initialized = true;
        }

        void render_interior_section(const AvatarExtendedState& ext)
        {
            if (!ImGui::CollapsingHeader("Interior / Exterior State", ImGuiTreeNodeFlags_DefaultOpen))
            {
                return;
            }

            const InteriorStateSnapshot& in = ext.interior;
            if (!in.available)
            {
                ImGui::TextDisabled("InteriorManager unavailable");
                return;
            }

            if (in.is_inside)
            {
                ImGui::TextColored(ImVec4{ 1.00f, 0.78f, 0.28f, 1.0f }, "INSIDE (%s)", in.current_interior_name.c_str());
            }
            else
            {
                ImGui::TextColored(ImVec4{ 0.42f, 0.96f, 0.56f, 1.0f }, "OUTSIDE");
            }

            if (in.is_entering)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{ 0.45f, 0.85f, 1.0f, 1.0f }, "[ENTERING]");
            }
            else if (in.is_exiting)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{ 0.45f, 0.85f, 1.0f, 1.0f }, "[EXITING]");
            }

            if (in.desync_detected)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{ 1.00f, 0.30f, 0.30f, 1.0f }, "[DESYNC!]");
                ImGui::SetItemTooltip("IsInside() disagrees with ClassifyPoint(pos), mIn disagrees with IsInside(), or LevelSlot is frozen");
            }

            if (in.level_slot_frozen)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{ 1.00f, 0.35f, 0.35f, 1.0f }, "[LEVEL FROZEN]");
            }

            const int state_clamped = (in.raw_state >= 0 && in.raw_state < 4) ? in.raw_state : 0;
            ImGui::Text("mState: %s | IsInside: %s | mIn: %d | mEntryReq: %d",
                kInteriorStateLabels[static_cast<std::size_t>(state_clamped)],
                in.is_inside ? "Yes" : "No",
                in.raw_in ? 1 : 0,
                in.entry_requested ? 1 : 0);

            ImGui::Text("Loaded: %s (%s) | Gags: %s | ISDialog: %d",
                in.interior_loaded ? "Yes" : "No",
                in.loaded_interior_name.c_str(),
                in.gags_loaded ? "Yes" : "No",
                in.playing_is_movie_dialog ? 1 : 0);

            ImGui::Text("Current: %s | ClassifyPoint: %s | GroundTriInt: %s",
                in.current_interior_name.c_str(),
                in.classified_point_name.empty() ? "Exterior" : in.classified_point_name.c_str(),
                ext.terrain_is_interior ? "Yes" : "No");

            ImGui::TextDisabled("Saved ExitPos: (%.1f, %.1f, %.1f) yaw %.0f deg",
                in.exit_pos.x,
                in.exit_pos.y,
                in.exit_pos.z,
                in.exit_facing_rad * kRadToDeg);
            ImGui::SameLine();
            if (ImGui::SmallButton("TP Exit"))
            {
                const bool ok = Bridge::TeleportToInteriorExitPos();
                g_State.status_message = ok ? "Teleported to saved mExitPos" : "Teleport failed";
                if (ok)
                {
                    sync_target_from_pos(in.exit_pos);
                }
            }

            int raw_state = state_clamped;
            ImGui::SetNextItemWidth(135.0f);
            if (ImGui::Combo("mState", &raw_state, kInteriorStateLabels.data(), static_cast<int>(kInteriorStateLabels.size())))
            {
                if (Bridge::SetInteriorRawState(raw_state))
                {
                    g_State.status_message = std::format("Set InteriorManager::mState = {}", kInteriorStateLabels[static_cast<std::size_t>(raw_state)]);
                }
            }
            ImGui::SameLine();
            bool raw_in = in.raw_in;
            if (ImGui::Checkbox("mIn", &raw_in))
            {
                if (Bridge::SetInteriorRawInFlag(raw_in))
                {
                    g_State.status_message = raw_in ? "Set InteriorManager::mIn = true" : "Set InteriorManager::mIn = false";
                }
            }
            ImGui::SameLine();
            bool entry_req = in.entry_requested;
            if (ImGui::Checkbox("mEntryReq", &entry_req))
            {
                if (Bridge::SetInteriorEntryRequested(entry_req))
                {
                    g_State.status_message = entry_req ? "Set mEntryRequested = true (IsInside() now true)" : "Cleared mEntryRequested";
                }
            }
            ImGui::SameLine();
            bool lvl_frozen = in.level_slot_frozen;
            if (ImGui::Checkbox("Freeze Level", &lvl_frozen))
            {
                if (Bridge::SetLevelSlotFrozen(lvl_frozen))
                {
                    g_State.status_message = lvl_frozen ? "Froze RenderEnums::LevelSlot" : "Thawed RenderEnums::LevelSlot";
                }
            }

            if (ImGui::SmallButton("SwitchToInterior"))
            {
                if (Bridge::ForceSwitchToInterior())
                {
                    g_State.status_message = "Forced SwitchToInterior() + mState=INSIDE";
                }
            }
            ImGui::SetItemTooltip("Sets mState=INSIDE, switches lights/anims/mirror, sets mIn=true, and fires EVENT_INTERIOR_SWITCH(1)");
            ImGui::SameLine();
            if (ImGui::SmallButton("SwitchToExterior"))
            {
                if (Bridge::ForceSwitchToExterior())
                {
                    g_State.status_message = "Forced SwitchToExterior() + mState=NONE";
                }
            }
            ImGui::SetItemTooltip("Sets mState=NONE, restores sun lights, clears gags/mirror, and fires EVENT_INTERIOR_SWITCH(0)");
            ImGui::SameLine();
            if (ImGui::SmallButton("Fire POS_RESET"))
            {
                if (Bridge::TriggerCharacterPosResetEvent())
                {
                    g_State.status_message = "Triggered EVENT_CHARACTER_POS_RESET (runs LoadLevelGags)";
                }
            }
            ImGui::SetItemTooltip("Triggers EVENT_CHARACTER_POS_RESET so InteriorManager::LoadLevelGags re-classifies your position");
        }

        void render_character_state_section(const AvatarExtendedState& ext)
        {
            if (!ImGui::CollapsingHeader("Character & Physics States", ImGuiTreeNodeFlags_DefaultOpen))
            {
                return;
            }

            if (!ext.has_character)
            {
                ImGui::TextDisabled("Character object unavailable");
                return;
            }

            if (ext.next_ai_state.empty())
            {
                ImGui::Text("AI State: %s | Area: #%d%s",
                    ext.ai_state.c_str(),
                    ext.collision_area_index,
                    ext.getting_in_or_out ? " [GETTING IN/OUT]" : "");
            }
            else
            {
                ImGui::Text("AI State: %s -> %s | Area: #%d%s",
                    ext.ai_state.c_str(),
                    ext.next_ai_state.c_str(),
                    ext.collision_area_index,
                    ext.getting_in_or_out ? " [GETTING IN/OUT]" : "");
            }

            if (!ext.target_vehicle_name.empty())
            {
                ImGui::TextDisabled("TargetVeh: %s | DesSpd: %.1f / Max: %.1f m/s",
                    ext.target_vehicle_name.c_str(),
                    ext.desired_speed,
                    ext.max_speed);
            }
            else
            {
                ImGui::TextDisabled("TargetVeh: <none> | DesSpd: %.1f / Max: %.1f m/s",
                    ext.desired_speed,
                    ext.max_speed);
            }

            ImGui::Text("Ctrl:");
            ImGui::SameLine();
            if (ext.controller_active)
            {
                ImGui::TextColored(ImVec4{ 0.40f, 0.96f, 0.56f, 1.0f }, "Active");
            }
            else
            {
                ImGui::TextColored(ImVec4{ 1.00f, 0.35f, 0.35f, 1.0f }, "LOCKED");
            }
            ImGui::SameLine();
            ImGui::Text("| Intent: %s | Preserve: %s | ActBtn: %s",
                ext.controller_intention.c_str(),
                ext.preserve_intention.c_str(),
                ext.has_action_handler ? "Yes" : "No");

            ImGui::Text("Ground: %s%s | %s | %s | YVel: %.2f | YAdj: %.2f",
                ext.terrain_type.c_str(),
                ext.terrain_is_interior ? " [Int]" : "",
                ext.standing ? "Standing" : "Air",
                ext.in_collision ? "InCol" : "NoCol",
                ext.ground_y_vel,
                ext.y_adjust);

            ImGui::TextDisabled("Flags:%s%s%s%s%s | SimCtrl: %d | Vis: %d",
                ext.shocked ? " [SHOCKED]" : "",
                ext.jumping ? " [JUMPING]" : "",
                ext.surfing ? " [SURFING]" : "",
                ext.collided_this_frame ? " [HIT_FRAME]" : "",
                ext.collided_with_vehicle ? " [HIT_VEH]" : "",
                ext.sim_controlled ? 1 : 0,
                ext.visible ? 1 : 0);

            bool ctrl_active = ext.controller_active;
            if (ImGui::Checkbox("Ctrl Active", &ctrl_active))
            {
                if (Bridge::SetAvatarControllerActive(ctrl_active))
                {
                    g_State.status_message = ctrl_active ? "Unlocked character controller" : "Locked character controller";
                }
            }
            ImGui::SameLine();
            bool solve_col = ext.solve_collisions;
            if (ImGui::Checkbox("Solve Coll", &solve_col))
            {
                if (Bridge::SetAvatarSolveCollisions(solve_col))
                {
                    g_State.status_message = solve_col ? "Enabled character collision solving" : "Disabled character collision solving (ghost)";
                }
            }
            ImGui::SetItemTooltip("Disabling Solve Collisions lets your character walk through walls and static geometry");
            ImGui::SameLine();
            bool ground_hit = ext.do_ground_intersect;
            if (ImGui::Checkbox("Ground Hit", &ground_hit))
            {
                [[maybe_unused]] const bool ok = Bridge::SetAvatarGroundIntersect(ground_hit);
            }
            ImGui::SameLine();
            bool turbo = ext.turbo;
            if (ImGui::Checkbox("Turbo", &turbo))
            {
                if (Bridge::SetAvatarTurbo(turbo))
                {
                    g_State.status_message = turbo ? "Enabled sprint turbo flag" : "Cleared sprint turbo flag";
                }
            }

            bool busy = ext.busy;
            if (ImGui::Checkbox("Busy", &busy))
            {
                [[maybe_unused]] const bool ok = Bridge::SetAvatarBusy(busy);
            }
            ImGui::SameLine();
            bool simple_loco = ext.simple_loco;
            if (ImGui::Checkbox("SimpleLoco", &simple_loco))
            {
                [[maybe_unused]] const bool ok = Bridge::SetAvatarSimpleLoco(simple_loco);
            }
            ImGui::SameLine();
            bool jumping = ext.jumping;
            if (ImGui::Checkbox("Jumping", &jumping))
            {
                [[maybe_unused]] const bool ok = Bridge::SetAvatarJumping(jumping);
            }

            if (ImGui::SmallButton("Reset StateMgr"))
            {
                if (Bridge::ResetAvatarStateManager()) g_State.status_message = "Reset character StateManager";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear Actions"))
            {
                if (Bridge::ClearAvatarActionController()) g_State.status_message = "Cleared character ActionController";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear Handlers"))
            {
                if (Bridge::ClearAvatarActionHandlers()) g_State.status_message = "Cleared all ActionButtonHandlers";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Snap Ground"))
            {
                if (Bridge::SnapAvatarToGround()) g_State.status_message = "Snapped character to ground";
            }

            if (ImGui::SmallButton("Kick"))
            {
                if (Bridge::KickAvatar()) g_State.status_message = "Called Character::Kick()";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Slam"))
            {
                if (Bridge::SlamAvatar()) g_State.status_message = "Called Character::Slam()";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Shock 1.5s"))
            {
                if (Bridge::ShockAvatar(1.5f)) g_State.status_message = "Shocked character for 1.5s";
            }
        }

        void render_bookmarks(const AvatarSnapshot& snapshot)
        {
            ImGui::SeparatorText("Bookmarks");
            for (std::size_t i = 0; i < g_State.bookmarks.size(); ++i)
            {
                auto& slot = g_State.bookmarks[i];
                ImGui::PushID(static_cast<int>(i));

                if (ImGui::Button("Save"))
                {
                    slot.saved_pos = snapshot.position;
                    g_State.status_message = "Saved bookmark";
                }

                ImGui::SameLine();
                const bool has_saved = slot.saved_pos.has_value();
                if (!has_saved)
                {
                    ImGui::BeginDisabled();
                }
                if (ImGui::Button("TP"))
                {
                    if (slot.saved_pos.has_value())
                    {
                        const bool ok = Bridge::TeleportAvatar(*slot.saved_pos, g_State.snap_to_ground);
                        g_State.status_message = ok ? "Teleported to bookmark" : "Teleport unavailable";
                        if (ok)
                        {
                            sync_target_from_pos(*slot.saved_pos);
                        }
                    }
                }
                if (!has_saved)
                {
                    ImGui::EndDisabled();
                }

                ImGui::SameLine();
                if (slot.saved_pos.has_value())
                {
                    const auto& p = *slot.saved_pos;
                    ImGui::Text("%.*s: (%.1f, %.1f, %.1f)",
                        static_cast<int>(slot.label.size()), slot.label.data(),
                        p.x, p.y, p.z);
                }
                else
                {
                    ImGui::TextDisabled("%.*s: (empty)",
                        static_cast<int>(slot.label.size()), slot.label.data());
                }

                ImGui::PopID();
            }
        }
    }

    void RenderAvatarWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 440.0f, 0.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Avatar Debug & Teleport"))
        {
            ImGui::End();
            return;
        }

        const std::optional<AvatarExtendedState> ext = Bridge::ReadAvatarExtendedState();
        if (!ext.has_value())
        {
            ImGui::TextDisabled("Avatar unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        const AvatarSnapshot& snapshot = ext->base;
        if (!g_State.target_initialized)
        {
            sync_target_from_pos(snapshot.position);
        }

        ImGui::SeparatorText("Live State");
        if (snapshot.in_car)
        {
            const char* veh_name = snapshot.vehicle_name.empty() ? "<unnamed>" : snapshot.vehicle_name.c_str();
            ImGui::Text("Mode: In Vehicle (%s)", veh_name);
        }
        else
        {
            ImGui::Text("Mode: On Foot (%s)", ext->character_name.empty() ? "Player" : ext->character_name.c_str());
        }

        ImGui::Text("Pos: (%.2f, %.2f, %.2f) | Speed: %.2f m/s (%.1f km/h)",
            snapshot.position.x, snapshot.position.y, snapshot.position.z,
            snapshot.speed_mps, snapshot.speed_mps * kMpsToKmh);
        ImGui::Text("Facing: %.1f deg (%.2f rad) | Vel: (%.2f, %.2f, %.2f)",
            snapshot.facing_rad * kRadToDeg, snapshot.facing_rad,
            snapshot.velocity.x, snapshot.velocity.y, snapshot.velocity.z);

        render_interior_section(*ext);
        render_character_state_section(*ext);

        ImGui::SeparatorText("Teleport");
        ImGui::InputFloat3("Target XYZ", g_State.target_xyz.data(), "%.2f");
        ImGui::Checkbox("Snap To Ground (On Foot)", &g_State.snap_to_ground);

        if (ImGui::Button("Teleport"))
        {
            const Vec3 target{ g_State.target_xyz[0], g_State.target_xyz[1], g_State.target_xyz[2] };
            const bool ok = Bridge::TeleportAvatar(target, g_State.snap_to_ground);
            g_State.status_message = ok ? "Teleported" : "Teleport failed";
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy Current"))
        {
            sync_target_from_pos(snapshot.position);
            g_State.status_message = "Copied current position";
        }
        ImGui::SameLine();
        if (ImGui::Button("+10m Up"))
        {
            const Vec3 lifted{ snapshot.position.x, snapshot.position.y + 10.0f, snapshot.position.z };
            const bool ok = Bridge::TeleportAvatar(lifted, false);
            g_State.status_message = ok ? "Lifted +10m" : "Teleport failed";
            if (ok)
            {
                sync_target_from_pos(lifted);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("+25m Fwd"))
        {
            const Vec3 forward{
                snapshot.position.x + snapshot.heading.x * 25.0f,
                snapshot.position.y + 1.0f,
                snapshot.position.z + snapshot.heading.z * 25.0f
            };
            const bool ok = Bridge::TeleportAvatar(forward, g_State.snap_to_ground);
            g_State.status_message = ok ? "Nudged +25m forward" : "Teleport failed";
            if (ok)
            {
                sync_target_from_pos(forward);
            }
        }

        render_bookmarks(snapshot);

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
