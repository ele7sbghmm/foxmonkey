#include "ui/world_window.h"
#include "bridge/affinity_bridge.h"
#include "bridge/avatar_bridge.h"
#include "bridge/world_bridge.h"

#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>

namespace Srr2Tools::UI
{
    namespace
    {
        using Bridge::AffinityMode;
        using Bridge::CpuAffinitySnapshot;
        using Bridge::HitnRunSnapshot;
        using Bridge::LogicalCoreInfo;
        using Bridge::MissionTimerSnapshot;
        using Bridge::TrafficAndPedsSnapshot;
        using Bridge::VehicleSummary;

        struct WorldWindowState
        {
            bool decay_frozen = false;
            std::string status_message = "Ready";
        };

        WorldWindowState g_State;

        [[nodiscard]] const char* affinity_mode_label(AffinityMode mode) noexcept
        {
            switch (mode)
            {
            case AffinityMode::HardSingleBestPCore:
                return "1 Best P-Core (Hard)";
            case AffinityMode::HardCpu0:
                return "CPU 0 (Mask=1)";
            case AffinityMode::CpuSetSingleBestPCore:
                return "1 Best P-Core (CPU Set)";
            case AffinityMode::CpuSetPCoresNoSmt:
                return "P-Cores No-SMT (CPU Set)";
            case AffinityMode::HardCustomMask:
                return "Custom Bitmask";
            case AffinityMode::Unrestricted:
            default:
                return "All Cores";
            }
        }

        void render_affinity_section()
        {
            if (!ImGui::CollapsingHeader("CPU Affinity & Win32 Scheduling", ImGuiTreeNodeFlags_DefaultOpen))
            {
                return;
            }

            const CpuAffinitySnapshot cpu = Bridge::ReadCpuAffinitySnapshot();
            const int active_count = (!cpu.active_cpu_set_ids.empty())
                ? static_cast<int>(cpu.active_cpu_set_ids.size())
                : cpu.active_mask_core_count;

            ImGui::Text("Mode: %s | Active:", affinity_mode_label(cpu.mode));
            ImGui::SameLine();
            if (active_count == 1)
            {
                ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "1 core");
            }
            else
            {
                ImGui::TextColored(ImVec4{ 1.0f, 0.80f, 0.28f, 1.0f }, "%d core(s)", active_count);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("| Mask: 0x%X | Now: CPU #%u | %s",
                cpu.process_affinity_mask,
                cpu.current_processor,
                cpu.hybrid_cpu_detected ? "Hybrid P+E" : "Uniform");

            const auto apply_btn = [](const char* label, AffinityMode target_mode) {
                if (ImGui::SmallButton(label))
                {
                    const bool ok = Bridge::ApplyAffinityMode(target_mode);
                    g_State.status_message = ok
                        ? std::format("Applied CPU scheduling: {}", affinity_mode_label(target_mode))
                        : std::format("Failed to apply: {}", affinity_mode_label(target_mode));
                }
            };

            apply_btn("1 Best P-Core (Hard)", AffinityMode::HardSingleBestPCore);
            ImGui::SetItemTooltip("Hard SetProcessAffinityMask to best non-SMT P-core (CPU #%d). Prevents multi-core radFile/radLoad stalls.",
                cpu.preferred_pcore_logical_index);
            ImGui::SameLine();
            apply_btn("CPU 0 (Mask=1)", AffinityMode::HardCpu0);
            ImGui::SameLine();
            if (!cpu.cpu_sets_supported)
            {
                ImGui::BeginDisabled();
            }
            apply_btn("1 P-Core (CPU Set)", AffinityMode::CpuSetSingleBestPCore);
            ImGui::SetItemTooltip("Win10/11 SetProcessDefaultCpuSets soft hint to 1 P-core (allows overflow if needed)");
            if (!cpu.cpu_sets_supported)
            {
                ImGui::EndDisabled();
            }

            if (!cpu.cpu_sets_supported)
            {
                ImGui::BeginDisabled();
            }
            apply_btn("P-Cores No-SMT", AffinityMode::CpuSetPCoresNoSmt);
            ImGui::SetItemTooltip("Pin process CPU Set to physical Performance Cores only (excludes E-cores & SMT siblings)");
            if (!cpu.cpu_sets_supported)
            {
                ImGui::EndDisabled();
            }
            ImGui::SameLine();
            apply_btn("All Cores", AffinityMode::Unrestricted);

            bool disable_throttle = cpu.power_throttling_disabled;
            if (ImGui::Checkbox("Disable Win11 EcoQoS & Timer Throttling", &disable_throttle))
            {
                const bool ok = Bridge::SetPowerThrottlingDisabled(disable_throttle);
                g_State.status_message = ok
                    ? (disable_throttle ? "Disabled ProcessPowerThrottling (High QoS)" : "Restored default OS power throttling")
                    : "SetProcessInformation(ProcessPowerThrottling) unavailable";
            }
            ImGui::SetItemTooltip("Uses SetProcessInformation(ProcessPowerThrottling) to prevent E-core EcoQoS and background timer resolution throttling");

            if (ImGui::TreeNode("Core Topology & Mask Picker"))
            {
                constexpr ImGuiTableFlags kFlags =
                    ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_BordersOuter |
                    ImGuiTableFlags_BordersInnerV |
                    ImGuiTableFlags_ScrollY |
                    ImGuiTableFlags_SizingStretchProp;

                const float height = (std::min)(180.0f, static_cast<float>(cpu.cores.size() + 2) * ImGui::GetTextLineHeightWithSpacing());
                if (ImGui::BeginTable("cpu_topology_table", 6, kFlags, ImVec2{ 0.0f, height }))
                {
                    ImGui::TableSetupScrollFreeze(0, 1);
                    ImGui::TableSetupColumn("Mask", ImGuiTableColumnFlags_WidthFixed, 42.0f);
                    ImGui::TableSetupColumn("CPU", ImGuiTableColumnFlags_WidthFixed, 38.0f);
                    ImGui::TableSetupColumn("Core", ImGuiTableColumnFlags_WidthFixed, 38.0f);
                    ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                    ImGui::TableSetupColumn("Eff", ImGuiTableColumnFlags_WidthFixed, 34.0f);
                    ImGui::TableSetupColumn("CpuSet", ImGuiTableColumnFlags_WidthFixed, 68.0f);
                    ImGui::TableHeadersRow();

                    for (const LogicalCoreInfo& core : cpu.cores)
                    {
                        ImGui::PushID(static_cast<int>(core.cpu_set_id));
                        ImGui::TableNextRow();

                        ImGui::TableNextColumn();
                        const bool addressable = (core.group == 0 && core.logical_index < 32);
                        bool checked = core.in_process_mask;
                        if (!addressable)
                        {
                            ImGui::BeginDisabled();
                        }
                        if (ImGui::Checkbox("##mask_bit", &checked))
                        {
                            const std::uint32_t bit = 1u << core.logical_index;
                            const std::uint32_t next_mask = checked
                                ? (cpu.process_affinity_mask | bit)
                                : (cpu.process_affinity_mask & ~bit);
                            if (next_mask != 0u)
                            {
                                [[maybe_unused]] const bool ok = Bridge::SetHardAffinityMask(next_mask);
                            }
                            else
                            {
                                g_State.status_message = "Affinity mask cannot be empty";
                            }
                        }
                        if (!addressable)
                        {
                            ImGui::EndDisabled();
                        }

                        ImGui::TableNextColumn();
                        ImGui::Text("%u", core.logical_index);

                        ImGui::TableNextColumn();
                        ImGui::Text("%u", core.core_index);

                        ImGui::TableNextColumn();
                        const char* const kind_label = !core.is_p_core
                            ? "E-Core"
                            : (core.is_smt_sibling ? "P-SMT" : "P-Core");
                        if (!core.is_p_core)
                        {
                            ImGui::TextDisabled("%s%s", kind_label, core.parked ? " [Parked]" : "");
                        }
                        else if (core.is_smt_sibling)
                        {
                            ImGui::TextColored(ImVec4{ 0.65f, 0.85f, 1.0f, 1.0f }, "%s", kind_label);
                        }
                        else
                        {
                            ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "%s", kind_label);
                        }

                        ImGui::TableNextColumn();
                        ImGui::Text("%u", core.efficiency_class);

                        ImGui::TableNextColumn();
                        ImGui::Text("%#x%s", core.cpu_set_id, core.in_cpu_set ? "*" : "");

                        ImGui::PopID();
                    }

                    ImGui::EndTable();
                }
                ImGui::TreePop();
            }
        }

        [[nodiscard]] std::string format_countdown(int time_ms)
        {
            if (time_ms < 0)
            {
                return "Untimed";
            }

            const int total_tenths = time_ms / 100;
            const int tenths = total_tenths % 10;
            const int total_seconds = total_tenths / 10;
            const int minutes = total_seconds / 60;
            const int seconds = total_seconds % 60;
            return std::format("{:02}:{:02}.{}", minutes, seconds, tenths);
        }
    }

    void RenderWorldWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 400.0f, 0.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("World & Sandbox"))
        {
            ImGui::End();
            return;
        }

        render_affinity_section();

        if (!Bridge::IsAvatarWorldActive())
        {
            ImGui::TextDisabled("World tools unavailable (enter gameplay first)");
            ImGui::Separator();
            ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());
            ImGui::End();
            return;
        }

        ImGui::SeparatorText("Mission Timer");
        bool timer_disabled = Bridge::IsMissionTimerDisabled();
        if (ImGui::Checkbox("Disable Mission Timer", &timer_disabled))
        {
            Bridge::SetMissionTimerDisabled(timer_disabled);
            g_State.status_message = timer_disabled
                ? "Mission timer disabled (frozen across stages)"
                : "Mission timer re-enabled";
        }
        ImGui::SetItemTooltip("Freezes active mission countdowns across stages, even when the overlay menu is hidden");

        if (const std::optional<MissionTimerSnapshot> mission = Bridge::ReadMissionTimerSnapshot(); mission.has_value())
        {
            const char* const name = mission->mission_name.empty() ? "<unnamed>" : mission->mission_name.c_str();
            const std::string countdown = mission->sunday_drive
                ? "Sunday Drive"
                : format_countdown(mission->time_left_ms);

            ImGui::Text("%s | Stage %d/%d | %s%s",
                name,
                mission->stage_index + 1,
                mission->num_stages,
                countdown.c_str(),
                (mission->has_timer && mission->timer_disabled) ? " [LOCKED]" : "");

            if (!mission->has_timer)
            {
                ImGui::BeginDisabled();
            }
            if (ImGui::Button("+30s"))
            {
                if (Bridge::AddMissionTimeSeconds(30)) g_State.status_message = "Added 30s to mission timer";
            }
            ImGui::SameLine();
            if (ImGui::Button("+1m"))
            {
                if (Bridge::AddMissionTimeSeconds(60)) g_State.status_message = "Added 1m to mission timer";
            }
            ImGui::SameLine();
            if (ImGui::Button("+5m"))
            {
                if (Bridge::AddMissionTimeSeconds(300)) g_State.status_message = "Added 5m to mission timer";
            }
            if (!mission->has_timer)
            {
                ImGui::EndDisabled();
            }
        }
        else
        {
            ImGui::TextDisabled("No active mission");
        }

        ImGui::SeparatorText("Hit & Run");
        if (const std::optional<HitnRunSnapshot> hnr = Bridge::ReadHitnRunSnapshot(); hnr.has_value())
        {
            float slider_val = hnr->value;
            if (ImGui::SliderFloat("Meter", &slider_val, 0.0f, 100.0f, "%.1f%%"))
            {
                if (Bridge::SetHitnRunValue(slider_val))
                {
                    g_State.status_message = std::format("Set Hit & Run to {:.1f}%", slider_val);
                }
            }

            if (ImGui::Button("Clear (0%)"))
            {
                if (Bridge::ResetHitnRun())
                {
                    g_State.decay_frozen = false;
                    g_State.status_message = "Cleared Hit & Run state";
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Max Chase (100%)"))
            {
                if (Bridge::TriggerMaxHitnRun())
                {
                    g_State.status_message = "Triggered max Hit & Run";
                }
            }

            bool disabled = hnr->disabled;
            if (ImGui::Checkbox("Disable Hit & Run", &disabled))
            {
                if (Bridge::SetHitnRunDisabled(disabled))
                {
                    g_State.status_message = disabled ? "Hit & Run disabled" : "Hit & Run enabled";
                }
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Freeze Decay", &g_State.decay_frozen))
            {
                if (Bridge::SetHitnRunDecayDisabled(g_State.decay_frozen))
                {
                    g_State.status_message = g_State.decay_frozen ? "Hit & Run decay frozen" : "Hit & Run decay active";
                }
            }

            const char* state_text = hnr->disabled
                ? "Disabled"
                : (hnr->busting ? "BUSTING" : (hnr->chase_active ? "CHASE ACTIVE" : "Idle"));
            ImGui::TextDisabled("State: %s | Threshold: %.0f%% | Decay: %.2f/s",
                state_text, hnr->warning_threshold, hnr->decay_rate);
        }
        else
        {
            ImGui::TextDisabled("Hit & Run manager unavailable");
        }

        ImGui::SeparatorText("Traffic & Pedestrians");
        const TrafficAndPedsSnapshot tp = Bridge::ReadTrafficAndPedsSnapshot();

        if (tp.traffic_available)
        {
            bool traffic_on = tp.traffic_enabled;
            if (ImGui::Checkbox("Traffic Spawning", &traffic_on))
            {
                if (Bridge::SetTrafficSpawningEnabled(traffic_on))
                {
                    g_State.status_message = traffic_on ? "Enabled traffic spawning" : "Disabled traffic spawning";
                }
            }
            ImGui::SameLine();
            ImGui::TextColored(
                tp.traffic_enabled ? ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f } : ImVec4{ 0.65f, 0.65f, 0.65f, 1.0f },
                "Active: %d / %d",
                tp.active_traffic,
                tp.max_traffic);

            int max_traffic = tp.max_traffic;
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::SliderInt("Max Traffic", &max_traffic, 0, tp.max_traffic_cap))
            {
                if (Bridge::SetMaxTrafficCount(max_traffic))
                {
                    g_State.status_message = std::format("Set max traffic to {}", max_traffic);
                }
            }
            if (ImGui::Button("Clear Traffic"))
            {
                if (Bridge::ClearAllTraffic())
                {
                    g_State.status_message = "Cleared active traffic vehicles";
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Stop & Clear Traffic"))
            {
                const bool ok1 = Bridge::SetTrafficSpawningEnabled(false);
                const bool ok2 = Bridge::ClearAllTraffic();
                if (ok1 || ok2)
                {
                    g_State.status_message = "Disabled traffic spawning and cleared active traffic";
                }
            }
        }
        else
        {
            ImGui::TextDisabled("Traffic manager unavailable");
        }

        if (tp.peds_available)
        {
            bool peds_on = tp.peds_enabled;
            if (ImGui::Checkbox("Pedestrian Spawning", &peds_on))
            {
                if (Bridge::SetPedSpawningEnabled(peds_on))
                {
                    g_State.status_message = peds_on ? "Enabled pedestrian spawning" : "Disabled pedestrian spawning";
                }
            }
            ImGui::SameLine();
            ImGui::TextColored(
                tp.peds_enabled ? ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f } : ImVec4{ 0.65f, 0.65f, 0.65f, 1.0f },
                "Active: %d / %d",
                tp.active_peds,
                tp.max_peds);

            if (ImGui::Button("Remove All Peds"))
            {
                if (Bridge::RemoveAllPeds())
                {
                    g_State.status_message = "Removed all active pedestrians";
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Stop & Clear Peds"))
            {
                const bool ok1 = Bridge::SetPedSpawningEnabled(false);
                const bool ok2 = Bridge::RemoveAllPeds();
                if (ok1 || ok2)
                {
                    g_State.status_message = "Disabled pedestrian spawning and removed all peds";
                }
            }
        }
        else
        {
            ImGui::TextDisabled("Pedestrian manager unavailable");
        }

        ImGui::SeparatorText("Vehicles");
        const VehicleSummary veh = Bridge::ReadVehicleSummary();
        ImGui::Text("Active: %d | Other Alive: %d", veh.total_active, veh.other_alive);

        if (veh.has_player_vehicle)
        {
            ImGui::Text("My Vehicle: %s%s",
                veh.player_vehicle_name.c_str(),
                veh.player_vehicle_destroyed ? " [DESTROYED]" : "");
            ImGui::ProgressBar(veh.player_vehicle_health_pct, ImVec2{ -1.0f, 0.0f },
                std::format("{:.0f}% HP", veh.player_vehicle_health_pct * 100.0f).c_str());
        }
        else
        {
            ImGui::TextDisabled("My Vehicle: none active");
        }

        if (ImGui::Button("Blow Up All Vehicles (Except Mine)"))
        {
            const int count = Bridge::BlowUpAllVehiclesExceptMine();
            g_State.status_message = std::format("Destroyed {} other vehicle(s)", count);
        }

        if (!veh.has_player_vehicle)
        {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button("Repair My Vehicle"))
        {
            g_State.status_message = Bridge::RepairMyVehicle()
                ? "Repaired player vehicle"
                : "Failed to repair vehicle";
        }
        ImGui::SameLine();
        if (ImGui::Button("Unstuck / Flip"))
        {
            g_State.status_message = Bridge::ResetMyVehicleOnSpot(false)
                ? "Reset player vehicle upright"
                : "Failed to reset vehicle";
        }
        ImGui::SameLine();
        if (ImGui::Button("Blow Up Mine"))
        {
            g_State.status_message = Bridge::BlowUpMyVehicle()
                ? "Destroyed player vehicle"
                : "Could not destroy player vehicle";
        }
        if (!veh.has_player_vehicle)
        {
            ImGui::EndDisabled();
        }

        ImGui::SeparatorText("Coins");
        if (const std::optional<int> coins = Bridge::ReadCoins(); coins.has_value())
        {
            ImGui::Text("Bank: %d", *coins);
            if (ImGui::Button("+100"))
            {
                if (Bridge::AddCoins(100)) g_State.status_message = "Added 100 coins";
            }
            ImGui::SameLine();
            if (ImGui::Button("+1,000"))
            {
                if (Bridge::AddCoins(1000)) g_State.status_message = "Added 1,000 coins";
            }
            ImGui::SameLine();
            if (ImGui::Button("+10,000"))
            {
                if (Bridge::AddCoins(10000)) g_State.status_message = "Added 10,000 coins";
            }
            ImGui::SameLine();
            if (ImGui::Button("Zero"))
            {
                if (Bridge::AddCoins(-*coins)) g_State.status_message = "Zeroed coin bank";
            }
        }
        else
        {
            ImGui::TextDisabled("Coin manager unavailable");
        }

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
