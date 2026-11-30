#include "ui/world_window.h"
#include "bridge/avatar_bridge.h"
#include "bridge/world_bridge.h"

#include <imgui.h>

#include <format>
#include <optional>
#include <string>

namespace Srr2Tools::UI
{
    namespace
    {
        using Bridge::HitnRunSnapshot;
        using Bridge::MissionTimerSnapshot;
        using Bridge::VehicleSummary;

        struct WorldWindowState
        {
            bool decay_frozen = false;
            std::string status_message = "Ready";
        };

        WorldWindowState g_State;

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

        if (!Bridge::IsAvatarWorldActive())
        {
            ImGui::TextDisabled("World tools unavailable (enter gameplay first)");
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
