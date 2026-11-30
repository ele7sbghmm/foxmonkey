#include "ui/avatar_window.h"
#include "bridge/avatar_bridge.h"

#include <imgui.h>

#include <array>
#include <numbers>
#include <optional>
#include <string_view>

namespace Srr2Tools::UI
{
    namespace
    {
        using Bridge::AvatarSnapshot;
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
            std::string_view status_message = "Ready";
            std::array<BookmarkSlot, 3> bookmarks{ {
                { "Slot 1", std::nullopt },
                { "Slot 2", std::nullopt },
                { "Slot 3", std::nullopt },
            } };
        };

        AvatarWindowState g_State;

        constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;
        constexpr float kMpsToKmh = 3.6f;

        void sync_target_from_pos(const Vec3& pos) noexcept
        {
            g_State.target_xyz = { pos.x, pos.y, pos.z };
            g_State.target_initialized = true;
        }

        void render_bookmarks(const std::optional<AvatarSnapshot>& snapshot)
        {
            ImGui::SeparatorText("Bookmarks");
            for (std::size_t i = 0; i < g_State.bookmarks.size(); ++i)
            {
                auto& slot = g_State.bookmarks[i];
                ImGui::PushID(static_cast<int>(i));

                if (ImGui::Button("Save"))
                {
                    if (snapshot.has_value())
                    {
                        slot.saved_pos = snapshot->position;
                        g_State.status_message = "Saved bookmark";
                    }
                    else
                    {
                        g_State.status_message = "No active avatar to save";
                    }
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
        ImGui::SetNextWindowSize(ImVec2{ 380.0f, 0.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Avatar Debug & Teleport"))
        {
            ImGui::End();
            return;
        }

        const std::optional<AvatarSnapshot> snapshot = Bridge::ReadAvatarSnapshot();
        if (!snapshot.has_value())
        {
            ImGui::TextDisabled("Avatar unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        if (!g_State.target_initialized)
        {
            sync_target_from_pos(snapshot->position);
        }

        ImGui::SeparatorText("Live State");
        if (snapshot->in_car)
        {
            const char* veh_name = snapshot->vehicle_name.empty() ? "<unnamed>" : snapshot->vehicle_name.c_str();
            ImGui::Text("Mode: In Vehicle (%s)", veh_name);
        }
        else
        {
            ImGui::TextUnformatted("Mode: On Foot");
        }

        ImGui::Text("Pos: (%.2f, %.2f, %.2f)",
            snapshot->position.x, snapshot->position.y, snapshot->position.z);
        ImGui::Text("Speed: %.2f m/s (%.1f km/h)",
            snapshot->speed_mps, snapshot->speed_mps * kMpsToKmh);
        ImGui::Text("Facing: %.1f deg (%.2f rad)",
            snapshot->facing_rad * kRadToDeg, snapshot->facing_rad);
        ImGui::Text("Vel: (%.2f, %.2f, %.2f)",
            snapshot->velocity.x, snapshot->velocity.y, snapshot->velocity.z);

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
            sync_target_from_pos(snapshot->position);
            g_State.status_message = "Copied current position";
        }
        ImGui::SameLine();
        if (ImGui::Button("+10m Up"))
        {
            const Vec3 lifted{ snapshot->position.x, snapshot->position.y + 10.0f, snapshot->position.z };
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
                snapshot->position.x + snapshot->heading.x * 25.0f,
                snapshot->position.y + 1.0f,
                snapshot->position.z + snapshot->heading.z * 25.0f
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
        ImGui::TextDisabled("Status: %.*s",
            static_cast<int>(g_State.status_message.size()),
            g_State.status_message.data());

        ImGui::End();
    }
}
