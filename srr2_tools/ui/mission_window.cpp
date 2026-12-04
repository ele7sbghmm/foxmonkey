#include "ui/mission_window.h"
#include "bridge/avatar_bridge.h"
#include "bridge/mission_bridge.h"

#include <imgui.h>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::UI
{
    namespace
    {
        using Bridge::BonusMissionSnapshot;
        using Bridge::CheckpointSnapshot;
        using Bridge::ConditionSnapshot;
        using Bridge::CutsceneDoodadsSnapshot;
        using Bridge::MissionSummary;
        using Bridge::MissionSystemSnapshot;
        using Bridge::StageSnapshot;
        using Bridge::Vec3;

        struct MissionWindowState
        {
            std::optional<bool> expand_all_request;
            std::string status_message = "Ready";
        };

        MissionWindowState g_State;

        [[nodiscard]] ImVec4 stage_state_color(std::string_view state, bool is_current) noexcept
        {
            if (is_current)
            {
                return ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f };
            }
            if (state == "Complete" || state == "All Complete" || state == "Success")
            {
                return ImVec4{ 0.45f, 0.85f, 1.0f, 1.0f };
            }
            if (state == "Failed")
            {
                return ImVec4{ 1.0f, 0.35f, 0.35f, 1.0f };
            }
            if (state == "Backup")
            {
                return ImVec4{ 1.0f, 0.72f, 0.25f, 1.0f };
            }
            return ImVec4{ 0.72f, 0.76f, 0.82f, 1.0f };
        }

        [[nodiscard]] const MissionSummary* find_current_mission(const MissionSystemSnapshot& sys) noexcept
        {
            for (const MissionSummary& m : sys.story_missions)
            {
                if (m.is_current)
                {
                    return &m;
                }
            }
            for (const MissionSummary& m : sys.bonus_missions)
            {
                if (m.is_current)
                {
                    return &m;
                }
            }
            return nullptr;
        }

        void append_badge(std::string& dst, std::string_view badge)
        {
            if (!dst.empty())
            {
                dst += ", ";
            }
            dst += badge;
        }

        [[nodiscard]] std::string format_mission_flags(const MissionSummary& m)
        {
            std::string flags;
            if (m.is_sunday_drive) append_badge(flags, "Sunday");
            if (m.is_bonus) append_badge(flags, "Bonus");
            if (m.is_race) append_badge(flags, "Race");
            if (m.is_wager) append_badge(flags, "Wager");
            if (m.is_forced_car) append_badge(flags, "ForcedCar");
            if (m.is_complete) append_badge(flags, "Complete");
            if (m.is_changing_stages) append_badge(flags, "Changing");
            return flags.empty() ? std::string("Story") : flags;
        }

        void render_checkpoints_table(int stage_index, const std::vector<CheckpointSnapshot>& checkpoints)
        {
            constexpr ImGuiTableFlags kFlags =
                ImGuiTableFlags_RowBg |
                ImGuiTableFlags_BordersOuter |
                ImGuiTableFlags_BordersInnerV |
                ImGuiTableFlags_SizingStretchProp;

            const std::string table_id = std::format("##cp_table_{}", stage_index);
            if (!ImGui::BeginTable(table_id.c_str(), 5, kFlags))
            {
                return;
            }

            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 28.0f);
            ImGui::TableSetupColumn("Locator / Target", ImGuiTableColumnFlags_WidthStretch, 1.4f);
            ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 76.0f);
            ImGui::TableSetupColumn("Position", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 54.0f);
            ImGui::TableHeadersRow();

            for (const CheckpointSnapshot& cp : checkpoints)
            {
                ImGui::PushID(cp.index);
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                ImGui::Text("%d", cp.index);

                ImGui::TableNextColumn();
                ImGui::TextUnformatted(cp.name.c_str());

                ImGui::TableNextColumn();
                if (cp.triggered)
                {
                    ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "Collected");
                }
                else if (cp.active)
                {
                    ImGui::TextColored(ImVec4{ 0.35f, 0.88f, 1.0f, 1.0f }, "Active");
                }
                else
                {
                    ImGui::TextDisabled("Pending");
                }

                ImGui::TableNextColumn();
                if (cp.has_position)
                {
                    ImGui::Text("%.1f, %.1f, %.1f", cp.position.x, cp.position.y, cp.position.z);
                }
                else
                {
                    ImGui::TextDisabled("--");
                }

                ImGui::TableNextColumn();
                if (!cp.has_position)
                {
                    ImGui::BeginDisabled();
                }
                if (ImGui::SmallButton("Goto"))
                {
                    const Vec3 dest{ cp.position.x, cp.position.y + 1.0f, cp.position.z };
                    const bool ok = Bridge::TeleportAvatar(dest, true);
                    g_State.status_message = ok
                        ? std::format("Teleported to checkpoint '{}' (#{})", cp.name, cp.index)
                        : "Teleport failed";
                }
                if (!cp.has_position)
                {
                    ImGui::EndDisabled();
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        void render_conditions_list(const std::vector<ConditionSnapshot>& conditions)
        {
            ImGui::TextDisabled("Conditions (%zu):", conditions.size());
            for (const ConditionSnapshot& cond : conditions)
            {
                ImGui::Bullet();
                ImGui::TextUnformatted(cond.type_name.c_str());
                ImGui::SameLine();
                if (cond.violated)
                {
                    ImGui::TextColored(ImVec4{ 1.0f, 0.30f, 0.30f, 1.0f }, "[VIOLATED]");
                }
                else if (cond.leave_interior)
                {
                    ImGui::TextColored(ImVec4{ 1.0f, 0.65f, 0.25f, 1.0f }, "[LeaveInterior]");
                }
                else if (cond.is_close)
                {
                    ImGui::TextColored(ImVec4{ 1.0f, 0.85f, 0.25f, 1.0f }, "[CLOSE]");
                }
                else
                {
                    ImGui::TextDisabled("[OK]");
                }
            }
        }

        void render_stage_node(
            const StageSnapshot& stage,
            bool allow_jump,
            std::optional<bool> expand_request)
        {
            ImGui::PushID(stage.stage_index);

            if (allow_jump)
            {
                if (ImGui::SmallButton("Jump"))
                {
                    const bool ok = Bridge::JumpToStage(stage.stage_index);
                    g_State.status_message = ok
                        ? std::format("Jumped to stage {}", stage.stage_index)
                        : "Stage jump failed";
                }
                ImGui::SameLine();
            }

            if (expand_request.has_value())
            {
                ImGui::SetNextItemOpen(*expand_request, ImGuiCond_Always);
            }
            else if (stage.is_current)
            {
                ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
            }

            std::string label = std::format("[{}] {} | {}",
                stage.stage_index, stage.objective_type, stage.stage_state);
            if (stage.num_collectibles > 0)
            {
                label += std::format(" ({}/{})", stage.num_collected, stage.num_collectibles);
            }
            if (stage.is_current)
            {
                label += " [CURRENT]";
            }
            if (stage.objective_finished)
            {
                label += " [FINISHED]";
            }
            if (stage.is_final)
            {
                label += " [FINAL]";
            }
            if (stage.is_locked)
            {
                label += " [LOCKED]";
            }

            ImGui::PushStyleColor(ImGuiCol_Text, stage_state_color(stage.stage_state, stage.is_current));
            const bool opened = ImGui::TreeNodeEx("##stage_node", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", label.c_str());
            ImGui::PopStyleColor();

            if (opened)
            {
                if (!stage.target_summary.empty())
                {
                    ImGui::Text("Target: %s", stage.target_summary.c_str());
                    if (stage.has_target_position)
                    {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Goto Target"))
                        {
                            const Vec3 dest{
                                stage.target_position.x,
                                stage.target_position.y + 1.0f,
                                stage.target_position.z
                            };
                            const bool ok = Bridge::TeleportAvatar(dest, true);
                            g_State.status_message = ok
                                ? std::format("Teleported to stage {} target", stage.stage_index)
                                : "Teleport failed";
                        }
                    }
                }

                if (!stage.checkpoints.empty())
                {
                    render_checkpoints_table(stage.stage_index, stage.checkpoints);
                }

                if (!stage.conditions.empty())
                {
                    render_conditions_list(stage.conditions);
                }

                if (stage.checkpoints.empty() && stage.conditions.empty() && stage.target_summary.empty())
                {
                    ImGui::TextDisabled("No checkpoints or failure conditions on this stage.");
                }

                ImGui::TreePop();
            }

            ImGui::PopID();
        }

        void render_active_mission_tab(const MissionSummary* active_mission)
        {
            if (active_mission == nullptr)
            {
                ImGui::TextDisabled("No active mission loaded.");
                return;
            }

            if (ImGui::SmallButton("Expand All"))
            {
                g_State.expand_all_request = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Collapse All"))
            {
                g_State.expand_all_request = false;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%zu stage(s) loaded on active mission", active_mission->stages.size());

            const std::optional<bool> expand_req = g_State.expand_all_request;
            g_State.expand_all_request.reset();

            const float footer_reserve = ImGui::GetFrameHeightWithSpacing() + 4.0f;
            if (ImGui::BeginChild("##active_mission_tree_scroll", ImVec2{ 0.0f, -footer_reserve }, ImGuiChildFlags_Borders))
            {
                if (active_mission->stages.empty())
                {
                    ImGui::TextDisabled("Active mission has 0 stages (Sunday Drive or uninitialized).");
                }
                else
                {
                    for (const StageSnapshot& stage : active_mission->stages)
                    {
                        render_stage_node(stage, true, expand_req);
                    }
                }
            }
            ImGui::EndChild();
        }

        void render_mission_list(const char* section_id, const std::vector<MissionSummary>& missions)
        {
            for (const MissionSummary& m : missions)
            {
                ImGui::PushID(section_id);
                ImGui::PushID(m.mission_index);

                const char* const name = m.name.empty() ? "<unnamed>" : m.name.c_str();
                const std::string flags = format_mission_flags(m);
                const std::string header = std::format("[{}] {} | {} | Stage {}/{} | {}",
                    m.mission_index, name, m.state, m.current_stage, m.num_stages, flags);

                const ImVec4 color = stage_state_color(m.state, m.is_current);
                ImGui::PushStyleColor(ImGuiCol_Text, color);
                if (m.is_current)
                {
                    ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
                }
                const bool open = ImGui::TreeNodeEx("##mission_node", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", header.c_str());
                ImGui::PopStyleColor();

                if (open)
                {
                    if (m.stages.empty())
                    {
                        ImGui::TextDisabled("Stages not populated (story missions load stages on mission selection).");
                    }
                    else
                    {
                        for (const StageSnapshot& stage : m.stages)
                        {
                            render_stage_node(stage, m.is_current, std::nullopt);
                        }
                    }
                    ImGui::TreePop();
                }

                ImGui::PopID();
                ImGui::PopID();
            }
        }

        void render_loaded_missions_tab(const MissionSystemSnapshot& sys)
        {
            const float footer_reserve = ImGui::GetFrameHeightWithSpacing() + 4.0f;
            if (!ImGui::BeginChild("##loaded_missions_scroll", ImVec2{ 0.0f, -footer_reserve }, ImGuiChildFlags_Borders))
            {
                ImGui::EndChild();
                return;
            }

            ImGui::SeparatorText("Main Story Missions");
            if (sys.story_missions.empty())
            {
                ImGui::TextDisabled("No main story missions loaded.");
            }
            else
            {
                render_mission_list("story", sys.story_missions);
            }

            ImGui::SeparatorText("Bonus & Street Race Missions");
            if (!sys.bonus_missions.empty())
            {
                render_mission_list("bonus", sys.bonus_missions);
            }

            if (!sys.bonus_mission_infos.empty())
            {
                constexpr ImGuiTableFlags kFlags =
                    ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_BordersOuter |
                    ImGuiTableFlags_BordersInnerV |
                    ImGuiTableFlags_SizingStretchProp;

                if (ImGui::BeginTable("bonus_infos_table", 5, kFlags))
                {
                    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 28.0f);
                    ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 44.0f);
                    ImGui::TableSetupColumn("NPC", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 54.0f);
                    ImGui::TableHeadersRow();

                    for (const BonusMissionSnapshot& b : sys.bonus_mission_infos)
                    {
                        ImGui::PushID(b.bonus_index);
                        ImGui::TableNextRow();

                        ImGui::TableNextColumn();
                        ImGui::Text("%d", b.bonus_index);

                        ImGui::TableNextColumn();
                        ImGui::Text("%d", b.mission_num);

                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(b.npc_name.empty() ? "<none>" : b.npc_name.c_str());

                        ImGui::TableNextColumn();
                        ImGui::Text("%s | %s",
                            b.completed ? "Done" : "Open",
                            b.trigger_active ? "Trig On" : "Trig Off");

                        ImGui::TableNextColumn();
                        if (!b.has_position)
                        {
                            ImGui::BeginDisabled();
                        }
                        if (ImGui::SmallButton("Goto"))
                        {
                            const Vec3 dest{ b.position.x, b.position.y + 1.0f, b.position.z };
                            const bool ok = Bridge::TeleportAvatar(dest, true);
                            g_State.status_message = ok
                                ? std::format("Teleported to bonus NPC '{}'", b.npc_name)
                                : "Teleport failed";
                        }
                        if (!b.has_position)
                        {
                            ImGui::EndDisabled();
                        }

                        ImGui::PopID();
                    }

                    ImGui::EndTable();
                }
            }
            else if (sys.bonus_missions.empty())
            {
                ImGui::TextDisabled("No bonus missions registered.");
            }

            ImGui::EndChild();
        }

        void render_cutscene_doodads()
        {
            if (!ImGui::CollapsingHeader("Letterbox, Cutscene & Context Doodads", ImGuiTreeNodeFlags_DefaultOpen))
            {
                return;
            }

            const std::optional<CutsceneDoodadsSnapshot> d = Bridge::ReadCutsceneDoodads();
            if (!d.has_value())
            {
                return;
            }

            const char* const screen_str = d->gui_screen_name.empty() ? "<unknown>" : d->gui_screen_name.c_str();
            const char* const input_str = d->input_game_state_name.empty() ? "<unknown>" : d->input_game_state_name.c_str();
            ImGui::Text("Screen: %s (#%d) | Input: %s | AnimCam:",
                screen_str, d->gui_screen_id, input_str);
            ImGui::SameLine();
            if (d->anim_cam_playing)
            {
                ImGui::TextColored(ImVec4{ 1.0f, 0.80f, 0.25f, 1.0f }, "Playing");
            }
            else
            {
                ImGui::TextDisabled("Idle");
            }

            if (d->camera_switch_pending || d->triggered_next_camera || d->iris_closed || d->fade_in_progress)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{ 0.35f, 0.88f, 1.0f, 1.0f }, "| Flags:%s%s%s%s",
                    d->camera_switch_pending ? " CamSwitch" : "",
                    d->triggered_next_camera ? " TrigNext" : "",
                    d->iris_closed ? " IrisClosed" : "",
                    d->fade_in_progress ? " Fading" : "");
            }

            bool suppress_lb = d->suppress_next_letterbox;
            if (ImGui::Checkbox("g_SurpressNextLetterbox", &suppress_lb))
            {
                Bridge::SetSuppressNextLetterbox(suppress_lb);
                g_State.status_message = suppress_lb
                    ? "g_SurpressNextLetterbox = true"
                    : "g_SurpressNextLetterbox = false";
            }
            ImGui::SetItemTooltip("Skips AnimatedCam::LetterBoxStart() and LetterBoxStop() (which normally resets g_SurpressNextLetterbox back to false and calls GotoScreen(HUD))");
            ImGui::SameLine();
            bool lock_lb = d->lock_suppress_letterbox;
            if (ImGui::Checkbox("Lock True##lock_surpress_lb", &lock_lb))
            {
                Bridge::SetLockSuppressLetterbox(lock_lb);
                g_State.status_message = lock_lb
                    ? "Locked g_SurpressNextLetterbox = true every frame"
                    : "Unlocked g_SurpressNextLetterbox";
            }
            ImGui::SetItemTooltip("Keeps g_SurpressNextLetterbox = true even after AnimatedCam::LetterBoxStop() resets it");
            ImGui::SameLine();
            bool allow_skip = d->allow_skipping;
            if (ImGui::Checkbox("Allow AnimCam Skip", &allow_skip))
            {
                Bridge::SetAnimCamAllowSkipping(allow_skip);
                g_State.status_message = allow_skip ? "AnimatedCam skipping allowed" : "AnimatedCam skipping disallowed";
            }

            bool suppress_skip_btn = d->suppress_skip_button;
            if (ImGui::Checkbox("Suppress Skip Btn", &suppress_skip_btn))
            {
                Bridge::SetLetterboxSuppressSkip(suppress_skip_btn);
            }
            ImGui::SameLine();
            bool force_open = d->letterbox_force_open;
            if (ImGui::Checkbox("ForceOpen", &force_open))
            {
                Bridge::SetLetterboxForceOpen(force_open);
            }
            ImGui::SameLine();
            bool enable_reopen = d->letterbox_enable_reopen;
            if (ImGui::Checkbox("EnableReopen", &enable_reopen))
            {
                Bridge::SetLetterboxEnableReopen(enable_reopen);
            }
            ImGui::SameLine();
            bool suppress_ac = d->suppress_accept_cancel;
            if (ImGui::Checkbox("Suppress Accept/Cancel", &suppress_ac))
            {
                Bridge::SetLetterboxSuppressAcceptCancel(suppress_ac);
            }

            bool pause_pres = d->paused_all_but_presentation;
            if (ImGui::Checkbox("Pause All But Presentation", &pause_pres))
            {
                Bridge::SetPauseAllButPresentation(pause_pres);
                g_State.status_message = pause_pres ? "Paused simulation (Presentation active)" : "Resumed simulation";
            }
            ImGui::SameLine();
            bool slow_mo = d->slow_mo_hack;
            if (ImGui::Checkbox("Slow-Mo Hack (2ms/f)", &slow_mo))
            {
                Bridge::SetGameplaySlowMo(slow_mo);
                g_State.status_message = slow_mo ? "Enabled 2ms slow-mo hack" : "Disabled slow-mo hack";
            }

            if (ImGui::SmallButton("Input: Gameplay"))
            {
                Bridge::SetInputGameState(1u);
                g_State.status_message = "Set InputManager state = ACTIVE_GAMEPLAY";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Input: All"))
            {
                Bridge::SetInputGameState(0xFFFFFFFFu);
                g_State.status_message = "Set InputManager state = ACTIVE_ALL";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Input: None"))
            {
                Bridge::SetInputGameState(0u);
                g_State.status_message = "Set InputManager state = ACTIVE_NONE";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Skip AnimCam"))
            {
                Bridge::SkipAnimatedCam();
                g_State.status_message = "Called AnimatedCam::Skip()";
            }

            if (ImGui::SmallButton("Fire CONV_SKIP"))
            {
                Bridge::FireConversationSkip();
                g_State.status_message = "Triggered EVENT_CONVERSATION_SKIP";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Fire LETTERBOX_CLOSED"))
            {
                Bridge::FireLetterboxClosed();
                g_State.status_message = "Triggered EVENT_LETTERBOX_CLOSED";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Goto HUD"))
            {
                Bridge::ForceGotoHudScreen();
                g_State.status_message = "Switched GUI screen to HUD";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Abort Fade"))
            {
                Bridge::AbortScreenFade();
                g_State.status_message = "Aborted active screen fade";
            }
        }
    }

    void RenderMissionWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 660.0f, 580.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Mission State"))
        {
            ImGui::End();
            return;
        }

        const std::optional<MissionSystemSnapshot> sys = Bridge::ReadMissionSystemSnapshot();
        if (!sys.has_value())
        {
            ImGui::TextDisabled("Mission state unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        const MissionSummary* const active = find_current_mission(*sys);
        const char* const active_name = (active != nullptr && !active->name.empty())
            ? active->name.c_str()
            : "<none>";

        ImGui::Text("Level %d | Active: %s (slot %d)",
            sys->level_index + 1,
            active_name,
            sys->current_mission_index);
        if (active != nullptr)
        {
            ImGui::SameLine();
            ImGui::TextColored(stage_state_color(active->state, false), "| %s", active->state.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("| Stage %d/%d | Flags: %s",
                active->current_stage,
                active->num_stages,
                format_mission_flags(*active).c_str());
        }

        ImGui::AlignTextToFramePadding();
        ImGui::Text("GameplayContext:");
        ImGui::SameLine();
        if (sys->gameplay_context_suspended)
        {
            ImGui::TextColored(ImVec4{ 1.0f, 0.72f, 0.25f, 1.0f }, "SUSPENDED");
            ImGui::SameLine();
            if (ImGui::SmallButton("Resume Context"))
            {
                const bool ok = Bridge::SetGameplayContextSuspended(false);
                g_State.status_message = ok ? "Resumed GameplayContext" : "Resume failed";
            }
        }
        else
        {
            ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "ACTIVE");
            ImGui::SameLine();
            if (ImGui::SmallButton("Suspend Context"))
            {
                const bool ok = Bridge::SetGameplayContextSuspended(true);
                g_State.status_message = ok ? "Suspended GameplayContext" : "Suspend failed";
            }
        }

        if (sys->fire_bonus_dialogue_pending || sys->jump_to_bonus_pending ||
            (active != nullptr && active->is_changing_stages))
        {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4{ 1.0f, 0.85f, 0.25f, 1.0f },
                "| Pending:%s%s%s",
                sys->fire_bonus_dialogue_pending ? " BonusDlg" : "",
                sys->jump_to_bonus_pending ? " JumpBonus" : "",
                (active != nullptr && active->is_changing_stages) ? " StageChange" : "");
        }

        if (active == nullptr)
        {
            ImGui::BeginDisabled();
        }
        if (ImGui::SmallButton("Prev Stage"))
        {
            const bool ok = Bridge::RewindStage();
            g_State.status_message = ok ? "Moved to previous stage" : "Cannot rewind stage";
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset Stage"))
        {
            const bool ok = Bridge::ResetCurrentStage();
            g_State.status_message = ok ? "Reset current stage" : "Reset stage failed";
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Next Stage"))
        {
            const bool ok = Bridge::AdvanceStage();
            g_State.status_message = ok ? "Advanced to next stage" : "Cannot advance stage";
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset Mission"))
        {
            const bool ok = Bridge::ResetCurrentMission();
            g_State.status_message = ok ? "Reset current mission" : "Reset mission failed";
        }
        if (active == nullptr)
        {
            ImGui::EndDisabled();
        }

        render_cutscene_doodads();

        if (ImGui::BeginTabBar("mission_state_tabs"))
        {
            if (ImGui::BeginTabItem("Active Mission Tree"))
            {
                render_active_mission_tab(active);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Loaded Missions"))
            {
                render_loaded_missions_tab(*sys);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
