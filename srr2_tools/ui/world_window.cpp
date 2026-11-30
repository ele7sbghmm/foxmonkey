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
        using Bridge::VehicleSummary;

        struct WorldWindowState
        {
            bool decay_frozen = false;
            std::string status_message = "Ready";
        };

        WorldWindowState g_State;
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
