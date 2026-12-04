#include "ui/vehicles_window.h"
#include "bridge/avatar_bridge.h"
#include "bridge/vehicle_bridge.h"
#include "bridge/world_bridge.h"

#include <imgui.h>
#include <srr2_debug3d.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Srr2Tools::UI
{
    namespace
    {
        namespace Debug3D = Srr2ImGui::Debug3D;

        using Bridge::AvatarSnapshot;
        using Bridge::CameraSnapshot;
        using Bridge::Vec3;
        using Bridge::VehicleHandleId;
        using Bridge::VehicleKind;
        using Bridge::VehicleLocoKind;
        using Bridge::VehicleSnapshot;
        using Bridge::VehiclesGlobalState;

        enum class ColumnId : ImGuiID
        {
            Index = 0,
            Name = 1,
            Type = 2,
            LocoAI = 3,
            Health = 4,
            Speed = 5,
            Distance = 6,
            Area = 7,
            Actions = 8
        };

        enum class VehicleFilter : int
        {
            All = 0,
            Player,
            User,
            AI,
            Traffic,
            Husk
        };

        constexpr std::array<const char*, 6> kVehicleFilterLabels{
            "All",
            "Player",
            "User",
            "AI",
            "Traffic",
            "Husk / Wreck"
        };

        constexpr std::array<const char*, 3> kVehicleKindLabels{
            "User (VT_USER)",
            "AI (VT_AI)",
            "Traffic (VT_TRAFFIC)"
        };

        constexpr std::array<const char*, 2> kVehicleLocoLabels{
            "Physics (VL_PHYSICS)",
            "Traffic (VL_TRAFFIC)"
        };

        struct VehicleRow
        {
            VehicleSnapshot data{};
            float distance_to_player = 0.0f;
            bool has_distance = false;
        };

        struct PendingLabel
        {
            Vec3 world_pos{};
            std::string text;
            ImU32 color = IM_COL32_WHITE;
        };

        struct VehiclesWindowState
        {
            std::array<char, 64> search_text{};
            VehicleFilter filter = VehicleFilter::All;
            bool bring_detaches_traffic = true;
            float bring_distance = 6.0f;
            float launch_up_velocity = 15.0f;

            bool show_labels = true;
            bool draw_extents = false;
            bool draw_vectors = false;
            bool draw_ai_dest = true;
            bool depth_test = true;
            bool include_traffic_3d = true;
            bool include_husks_3d = true;
            float max_draw_distance = 250.0f;

            VehicleHandleId selected_id = 0;
            std::vector<VehicleRow> rows;
            std::string status_message = "Ready";

            int drawn_vehicles = 0;
            std::optional<CameraSnapshot> last_camera;
            std::vector<PendingLabel> pending_labels;
        };

        VehiclesWindowState g_State;

        [[nodiscard]] constexpr Debug3D::Vec3 to_debug3d(const Vec3& v) noexcept
        {
            return Debug3D::Vec3{ v.x, v.y, v.z };
        }

        [[nodiscard]] constexpr Vec3 add_vec3(const Vec3& a, const Vec3& b) noexcept
        {
            return Vec3{ a.x + b.x, a.y + b.y, a.z + b.z };
        }

        [[nodiscard]] constexpr Vec3 scale_vec3(const Vec3& v, float s) noexcept
        {
            return Vec3{ v.x * s, v.y * s, v.z * s };
        }

        [[nodiscard]] float length_vec3(const Vec3& v) noexcept
        {
            return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        }

        [[nodiscard]] float distance_between(const Vec3& a, const Vec3& b) noexcept
        {
            return length_vec3(Vec3{ a.x - b.x, a.y - b.y, a.z - b.z });
        }

        [[nodiscard]] constexpr char to_lower_ascii(char ch) noexcept
        {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }

        [[nodiscard]] bool contains_icase(std::string_view haystack, std::string_view needle) noexcept
        {
            if (needle.empty())
            {
                return true;
            }

            const auto match = std::ranges::search(
                haystack,
                needle,
                [](char a, char b) noexcept { return to_lower_ascii(a) == to_lower_ascii(b); });
            return !match.empty();
        }

        [[nodiscard]] int compare_icase(std::string_view lhs, std::string_view rhs) noexcept
        {
            const std::size_t common_len = (std::min)(lhs.size(), rhs.size());
            for (std::size_t i = 0; i < common_len; ++i)
            {
                const char a = to_lower_ascii(lhs[i]);
                const char b = to_lower_ascii(rhs[i]);
                if (a != b)
                {
                    return (a < b) ? -1 : 1;
                }
            }
            if (lhs.size() == rhs.size())
            {
                return 0;
            }
            return (lhs.size() < rhs.size()) ? -1 : 1;
        }

        [[nodiscard]] ImVec4 vehicle_ui_color(const VehicleSnapshot& v) noexcept
        {
            if (v.is_husk || v.is_destroyed)
            {
                return ImVec4{ 0.90f, 0.42f, 0.42f, 1.0f };
            }
            if (v.is_player_current || v.is_user_driving)
            {
                return ImVec4{ 0.38f, 0.96f, 0.72f, 1.0f };
            }
            switch (v.kind)
            {
            case VehicleKind::User:
                return ImVec4{ 0.48f, 0.80f, 1.00f, 1.0f };
            case VehicleKind::AI:
                return ImVec4{ 1.00f, 0.78f, 0.30f, 1.0f };
            case VehicleKind::Traffic:
                return ImVec4{ 0.78f, 0.62f, 1.00f, 1.0f };
            default:
                return ImVec4{ 0.82f, 0.82f, 0.85f, 1.0f };
            }
        }

        [[nodiscard]] constexpr ImU32 vehicle_color_u32(const VehicleSnapshot& v, bool selected) noexcept
        {
            if (selected)
            {
                return IM_COL32(255, 240, 75, 245);
            }
            if (v.is_husk || v.is_destroyed)
            {
                return IM_COL32(235, 95, 95, 225);
            }
            if (v.is_player_current || v.is_user_driving)
            {
                return IM_COL32(90, 245, 180, 240);
            }
            switch (v.kind)
            {
            case VehicleKind::User:
                return IM_COL32(115, 200, 255, 235);
            case VehicleKind::AI:
                return IM_COL32(255, 195, 65, 235);
            case VehicleKind::Traffic:
                return IM_COL32(195, 155, 255, 220);
            default:
                return IM_COL32(210, 210, 215, 210);
            }
        }

        [[nodiscard]] bool matches_filter(const VehicleSnapshot& v, VehicleFilter filter) noexcept
        {
            switch (filter)
            {
            case VehicleFilter::All:
                return true;
            case VehicleFilter::Player:
                return v.is_player_current || v.is_user_driving;
            case VehicleFilter::User:
                return v.kind == VehicleKind::User;
            case VehicleFilter::AI:
                return v.kind == VehicleKind::AI;
            case VehicleFilter::Traffic:
                return v.kind == VehicleKind::Traffic;
            case VehicleFilter::Husk:
                return v.is_husk || v.is_destroyed;
            default:
                return true;
            }
        }

        [[nodiscard]] std::string format_loco_ai(const VehicleSnapshot& v)
        {
            if (v.has_ai)
            {
                return std::format("{}:{}", v.ai_type, v.ai_state);
            }
            return std::string{ Bridge::VehicleLocoKindToString(v.loco) };
        }

        [[nodiscard]] int compare_rows(const VehicleRow& lhs, const VehicleRow& rhs, const ImGuiTableColumnSortSpecs& spec)
        {
            int delta = 0;
            switch (static_cast<ColumnId>(spec.ColumnUserID))
            {
            case ColumnId::Index:
                delta = (lhs.data.central_index < rhs.data.central_index) ? -1 : ((lhs.data.central_index > rhs.data.central_index) ? 1 : 0);
                break;
            case ColumnId::Name:
                delta = compare_icase(lhs.data.name, rhs.data.name);
                break;
            case ColumnId::Type:
                delta = compare_icase(Bridge::VehicleKindToString(lhs.data.kind), Bridge::VehicleKindToString(rhs.data.kind));
                break;
            case ColumnId::LocoAI:
                delta = compare_icase(format_loco_ai(lhs.data), format_loco_ai(rhs.data));
                break;
            case ColumnId::Health:
                delta = (lhs.data.health_pct < rhs.data.health_pct) ? -1 : ((lhs.data.health_pct > rhs.data.health_pct) ? 1 : 0);
                break;
            case ColumnId::Speed:
                delta = (lhs.data.speed_kmh < rhs.data.speed_kmh) ? -1 : ((lhs.data.speed_kmh > rhs.data.speed_kmh) ? 1 : 0);
                break;
            case ColumnId::Distance:
                if (lhs.has_distance != rhs.has_distance)
                {
                    delta = lhs.has_distance ? -1 : 1;
                }
                else
                {
                    delta = (lhs.distance_to_player < rhs.distance_to_player) ? -1 : ((lhs.distance_to_player > rhs.distance_to_player) ? 1 : 0);
                }
                break;
            case ColumnId::Area:
                delta = (lhs.data.collision_area_index < rhs.data.collision_area_index) ? -1 : ((lhs.data.collision_area_index > rhs.data.collision_area_index) ? 1 : 0);
                break;
            case ColumnId::Actions:
            default:
                delta = 0;
                break;
            }

            if (delta == 0)
            {
                delta = (lhs.data.central_index < rhs.data.central_index) ? -1 : ((lhs.data.central_index > rhs.data.central_index) ? 1 : 0);
            }

            return (spec.SortDirection == ImGuiSortDirection_Descending) ? -delta : delta;
        }

        void sort_rows(std::vector<VehicleRow>& rows, const ImGuiTableSortSpecs* sort_specs)
        {
            if (sort_specs == nullptr || sort_specs->SpecsCount <= 0)
            {
                return;
            }

            std::ranges::sort(rows, [sort_specs](const VehicleRow& lhs, const VehicleRow& rhs) {
                for (int i = 0; i < sort_specs->SpecsCount; ++i)
                {
                    const int cmp = compare_rows(lhs, rhs, sort_specs->Specs[i]);
                    if (cmp != 0)
                    {
                        return cmp < 0;
                    }
                }
                return lhs.data.central_index < rhs.data.central_index;
            });
        }

        [[nodiscard]] Vec3 to_camera_space(const CameraSnapshot& cam, const Vec3& world) noexcept
        {
            const auto& m = cam.world_to_camera;
            return Vec3{
                world.x * m[0] + world.y * m[4] + world.z * m[8] + m[12],
                world.x * m[1] + world.y * m[5] + world.z * m[9] + m[13],
                world.x * m[2] + world.y * m[6] + world.z * m[10] + m[14]
            };
        }

        struct ScreenProjection
        {
            float fov_scale = 1.0f;
            float z_clip = 0.2f;
            ImVec2 viewport_pos{ 0.0f, 0.0f };
            ImVec2 viewport_size{ 1.0f, 1.0f };
        };

        [[nodiscard]] ImVec2 project_cam_point(const CameraSnapshot& cam, const ScreenProjection& proj, const Vec3& cam_pt) noexcept
        {
            const float inv_z = 1.0f / cam_pt.z;
            const float view_x = cam_pt.x * inv_z * proj.fov_scale * 0.5f;
            const float view_y = cam_pt.y * inv_z * proj.fov_scale * 0.5f * cam.aspect;
            const float u = cam.view_l + (0.5f + view_x) * (cam.view_r - cam.view_l);
            const float v = cam.view_t + (0.5f - view_y) * (cam.view_b - cam.view_t);
            return ImVec2{
                proj.viewport_pos.x + u * proj.viewport_size.x,
                proj.viewport_pos.y + v * proj.viewport_size.y
            };
        }

        void submit_oriented_wire_box(
            const Vec3& center,
            const Vec3& axis_x,
            const Vec3& axis_y,
            const Vec3& axis_z,
            const Vec3& half_extents,
            ImU32 wire_color)
        {
            const Vec3 ex = scale_vec3(axis_x, (std::max)(half_extents.x, 0.2f));
            const Vec3 ey = scale_vec3(axis_y, (std::max)(half_extents.y, 0.2f));
            const Vec3 ez = scale_vec3(axis_z, (std::max)(half_extents.z, 0.2f));

            std::array<Debug3D::Vec3, 8> corners{};
            for (int i = 0; i < 8; ++i)
            {
                const float sx = (i & 1) ? 1.0f : -1.0f;
                const float sy = (i & 2) ? 1.0f : -1.0f;
                const float sz = (i & 4) ? 1.0f : -1.0f;
                corners[static_cast<std::size_t>(i)] = to_debug3d(add_vec3(
                    center,
                    Vec3{
                        ex.x * sx + ey.x * sy + ez.x * sz,
                        ex.y * sx + ey.y * sy + ez.y * sz,
                        ex.z * sx + ey.z * sy + ez.z * sz
                    }));
            }

            constexpr std::array<std::pair<int, int>, 12> kEdges{ {
                { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 },
                { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 },
                { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
            } };

            for (const auto& [a, b] : kEdges)
            {
                Debug3D::AddLine(
                    corners[static_cast<std::size_t>(a)],
                    corners[static_cast<std::size_t>(b)],
                    wire_color);
            }
        }

        void render_selected_inspector(const VehicleSnapshot& v)
        {
            const char* const name = v.name.empty() ? "<unnamed>" : v.name.c_str();
            ImGui::SeparatorText(std::format("Selected: [#{}] {} | Area #{}", v.central_index, name, v.collision_area_index).c_str());

            ImGui::TextColored(vehicle_ui_color(v), "%.*s | %.*s | Driver: %s | %.0f km/h | %.0f/%.0f HP (%.0f%%)",
                static_cast<int>(Bridge::VehicleKindToString(v.kind).size()),
                Bridge::VehicleKindToString(v.kind).data(),
                static_cast<int>(Bridge::VehicleLocoKindToString(v.loco).size()),
                Bridge::VehicleLocoKindToString(v.loco).data(),
                v.driver_name.empty() ? (v.has_driver ? "<present>" : "<none>") : v.driver_name.c_str(),
                v.speed_kmh,
                v.hit_points,
                v.max_hit_points,
                v.health_pct * 100.0f);

            ImGui::TextDisabled("Flags:%s%s%s%s%s%s%s%s%s",
                v.is_player_current ? " [PLAYER_CUR]" : "",
                v.is_user_driving ? " [USER_DRV]" : "",
                v.is_husk ? " [HUSK]" : "",
                v.is_destroyed ? " [DESTROYED]" : "",
                v.airborne ? " [AIRBORN]" : "",
                v.bottomed_out ? " [BOTTOMED]" : "",
                v.wheel_interior_flag ? " [INTERIOR]" : "",
                v.at_rest_for_triggers ? " [AT_REST]" : "",
                v.has_attached_collectible ? " [COLLECTIBLE]" : "");

            if (ImGui::Button("TP To"))
            {
                g_State.status_message = Bridge::TeleportPlayerToVehicle(v.id)
                    ? std::format("Teleported to '{}'", name)
                    : "Teleport failed";
            }
            ImGui::SameLine();
            if (ImGui::Button("Bring Here"))
            {
                g_State.status_message = Bridge::BringVehicleToPlayer(v.id, g_State.bring_detaches_traffic, g_State.bring_distance)
                    ? std::format("Brought '{}' in front of player", name)
                    : "Bring failed";
            }
            ImGui::SameLine();
            if (v.is_husk || v.is_destroyed)
            {
                ImGui::BeginDisabled();
            }
            if (ImGui::Button("Force Enter"))
            {
                g_State.status_message = Bridge::ForcePlayerEnterVehicle(v.id)
                    ? std::format("Put player into '{}'", name)
                    : "Force enter failed";
            }
            if (v.is_husk || v.is_destroyed)
            {
                ImGui::EndDisabled();
            }
            ImGui::SameLine();
            if (ImGui::Button("Stop Vel"))
            {
                if (Bridge::ZeroVehicleVelocity(v.id)) g_State.status_message = "Zeroed vehicle velocity";
            }
            ImGui::SameLine();
            if (ImGui::Button("Repair"))
            {
                if (Bridge::RepairVehicle(v.id)) g_State.status_message = std::format("Repaired '{}'", name);
            }
            ImGui::SameLine();
            if (ImGui::Button("Unstuck"))
            {
                if (Bridge::ResetVehicleOnSpot(v.id, false, false)) g_State.status_message = "Reset vehicle upright on spot";
            }
            ImGui::SameLine();
            if (ImGui::Button("Snap Road"))
            {
                if (Bridge::ResetVehicleOnSpot(v.id, false, true)) g_State.status_message = "Reset vehicle to nearest road";
            }
            ImGui::SameLine();
            if (ImGui::Button("Blow Up"))
            {
                if (Bridge::BlowUpVehicle(v.id)) g_State.status_message = std::format("Destroyed '{}'", name);
            }

            if (ImGui::Button("Jump"))
            {
                if (Bridge::TriggerVehicleJump(v.id, 1.0f)) g_State.status_message = "Triggered JumpOnHorn(1.0)";
            }
            ImGui::SameLine();
            if (ImGui::Button("Turbo"))
            {
                if (Bridge::TriggerVehicleTurbo(v.id)) g_State.status_message = "Triggered TurboOnHorn()";
            }
            ImGui::SameLine();
            if (ImGui::Button(std::format("Launch +{:.0f}Y", g_State.launch_up_velocity).c_str()))
            {
                if (Bridge::LaunchVehicle(v.id, Vec3{ 0.0f, g_State.launch_up_velocity, 0.0f }))
                {
                    g_State.status_message = std::format("Applied +{:.0f} Y impulse to '{}'", g_State.launch_up_velocity, name);
                }
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90.0f);
            ImGui::DragFloat("##launch_y", &g_State.launch_up_velocity, 0.5f, 1.0f, 120.0f, "%.0f m/s");
            ImGui::SameLine();
            if (ImGui::Button("TransitToAI"))
            {
                if (Bridge::TransitVehicleToAI(v.id)) g_State.status_message = "Called TransitToAI()";
            }
            ImGui::SetItemTooltip("Switches mVehicleType=VT_AI, disables door triggers, and fires EVENT_USER_VEHICLE_REMOVED_FROM_WORLD");

            if (ImGui::CollapsingHeader("State & Glitch Doodads", ImGuiTreeNodeFlags_DefaultOpen))
            {
                int kind_idx = (v.kind == VehicleKind::User) ? 0 : ((v.kind == VehicleKind::AI) ? 1 : 2);
                ImGui::SetNextItemWidth(165.0f);
                if (ImGui::Combo("VehicleType", &kind_idx, kVehicleKindLabels.data(), static_cast<int>(kVehicleKindLabels.size())))
                {
                    const VehicleKind next_kind = (kind_idx == 0) ? VehicleKind::User : ((kind_idx == 1) ? VehicleKind::AI : VehicleKind::Traffic);
                    if (Bridge::SetVehicleKind(v.id, next_kind))
                    {
                        g_State.status_message = std::format("Set mVehicleType = {}", Bridge::VehicleKindToString(next_kind));
                    }
                }
                ImGui::SetItemTooltip("Switch an AI/Traffic car to VT_USER and enable Door Trigger to test hijacking mission/AI vehicles");

                ImGui::SameLine();
                int loco_idx = (v.loco == VehicleLocoKind::Physics) ? 0 : 1;
                if (!v.can_switch_to_traffic_loco && v.loco == VehicleLocoKind::Physics)
                {
                    ImGui::BeginDisabled();
                }
                ImGui::SetNextItemWidth(175.0f);
                if (ImGui::Combo("Locomotion", &loco_idx, kVehicleLocoLabels.data(), static_cast<int>(kVehicleLocoLabels.size())))
                {
                    const VehicleLocoKind next_loco = (loco_idx == 0) ? VehicleLocoKind::Physics : VehicleLocoKind::Traffic;
                    if (Bridge::SetVehicleLocoKind(v.id, next_loco))
                    {
                        g_State.status_message = std::format("Set locomotion = {}", Bridge::VehicleLocoKindToString(next_loco));
                    }
                }
                if (!v.can_switch_to_traffic_loco && v.loco == VehicleLocoKind::Physics)
                {
                    ImGui::EndDisabled();
                }

                float hp = v.hit_points;
                ImGui::SetNextItemWidth(220.0f);
                if (ImGui::SliderFloat("HitPoints", &hp, 0.0f, v.max_hit_points, "%.1f"))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleHitPoints(v.id, hp);
                }
                ImGui::SameLine();
                bool sustain_dmg = v.can_sustain_damage;
                if (ImGui::Checkbox("Can Sustain Damage", &sustain_dmg))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleCanSustainDamage(v.id, sustain_dmg);
                }

                if (!v.has_out_of_car_sim)
                {
                    ImGui::BeginDisabled();
                }
                bool in_car_phys = v.using_in_car_physics;
                if (ImGui::Checkbox("In-Car SimState", &in_car_phys))
                {
                    if (Bridge::SetVehicleInCarPhysics(v.id, in_car_phys))
                    {
                        g_State.status_message = in_car_phys ? "Switched to InCar SimState" : "Switched to OutOfCar SimState";
                    }
                }
                if (!v.has_out_of_car_sim)
                {
                    ImGui::EndDisabled();
                }
                ImGui::SetItemTooltip("Swaps articulated collision model & wheel ground-plane abort behavior (SetInCarSimState / SetOutOfCarSimState)");

                ImGui::SameLine();
                bool sim_ctrl = v.sim_controlled;
                if (ImGui::Checkbox("SimCtrl", &sim_ctrl))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleSimControlled(v.id, sim_ctrl);
                }
                ImGui::SetItemTooltip("Toggle simSimulationCtrl vs simAICtrl (freezes rigid-body physics integration)");

                ImGui::SameLine();
                bool trig_active = v.trigger_active;
                if (ImGui::Checkbox("Door Trigger", &trig_active))
                {
                    if (Bridge::SetVehicleTriggerActive(v.id, trig_active))
                    {
                        g_State.status_message = trig_active ? "Activated vehicle door trigger" : "Deactivated vehicle door trigger";
                    }
                }
                ImGui::SetItemTooltip("Note: ActivateTriggers(true) ignores VT_AI cars unless you switch VehicleType to VT_USER first");

                ImGui::SameLine();
                bool visible = v.visible;
                if (ImGui::Checkbox("Visible", &visible))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleVisible(v.id, visible);
                }

                bool gb_dis = v.gas_brake_disabled;
                if (ImGui::Checkbox("Gas/Brake Disabled", &gb_dis))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleGasBrakeDisabled(v.id, gb_dis);
                }
                ImGui::SameLine();
                bool jump_boost = v.doing_jump_boost;
                if (ImGui::Checkbox("DoingJumpBoost", &jump_boost))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleDoingJumpBoost(v.id, jump_boost);
                }
                ImGui::SameLine();
                bool ooc = v.out_of_control;
                if (ImGui::Checkbox("OutOfControl", &ooc))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleOutOfControl(v.id, ooc);
                }
                ImGui::SameLine();
                bool hijacked = v.hijacked_by_user;
                if (ImGui::Checkbox("Hijacked", &hijacked))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleHijackedFlag(v.id, hijacked);
                }
                ImGui::SameLine();
                bool iris = v.iris_transition;
                if (ImGui::Checkbox("IrisTransition", &iris))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetVehicleIrisTransitionFlag(v.id, iris);
                }
            }

            if (v.has_ai && ImGui::CollapsingHeader("Vehicle AI", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Text("AI: %s | State: %s | Target Speed: %.1f km/h",
                    v.ai_type.c_str(),
                    v.ai_state.c_str(),
                    v.ai_desired_speed_kmh);
                ImGui::TextDisabled("Dest: (%.1f, %.1f, %.1f) | Next: (%.1f, %.1f, %.1f)",
                    v.ai_destination.x, v.ai_destination.y, v.ai_destination.z,
                    v.ai_next_destination.x, v.ai_next_destination.y, v.ai_next_destination.z);

                if (ImGui::SmallButton("AI Active On"))
                {
                    if (Bridge::SetVehicleAIActive(v.id, true)) g_State.status_message = "Enabled VehicleAI";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("AI Active Off"))
                {
                    if (Bridge::SetVehicleAIActive(v.id, false)) g_State.status_message = "Disabled VehicleAI";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Enter Limbo"))
                {
                    if (Bridge::SetVehicleAILimbo(v.id, true)) g_State.status_message = "Put VehicleAI into Limbo";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Exit Limbo"))
                {
                    if (Bridge::SetVehicleAILimbo(v.id, false)) g_State.status_message = "Exited VehicleAI Limbo";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Reset AI"))
                {
                    if (Bridge::ResetVehicleAI(v.id)) g_State.status_message = "Reset VehicleAI";
                }
            }

            ImGui::TextDisabled("Pos: (%.2f, %.2f, %.2f) | Vel: (%.2f, %.2f, %.2f) | StuckT: %.2fs | NoDmgT: %.2fs | DmgResetT: %.2fs",
                v.position.x, v.position.y, v.position.z,
                v.velocity.x, v.velocity.y, v.velocity.z,
                v.stuck_on_side_timer, v.no_damage_timer, v.damage_out_reset_timer);
        }
    }

    void RenderVehicles3D()
    {
        g_State.drawn_vehicles = 0;
        g_State.last_camera.reset();
        g_State.pending_labels.clear();

        if (!Bridge::IsAvatarWorldActive())
        {
            return;
        }

        if (!g_State.show_labels && !g_State.draw_extents && !g_State.draw_vectors && !g_State.draw_ai_dest)
        {
            return;
        }

        const std::optional<CameraSnapshot> cam = Bridge::ReadActiveCamera();
        if (!cam.has_value() || cam->fov_rad <= 0.01f)
        {
            return;
        }

        const std::vector<VehicleSnapshot> vehicles = Bridge::ReadAllVehicles();
        if (vehicles.empty())
        {
            return;
        }

        const Debug3D::CameraParams cam_params{
            .world_to_camera = cam->world_to_camera,
            .fov_rad = cam->fov_rad,
            .aspect = cam->aspect,
            .near_plane = cam->near_plane,
            .far_plane = cam->far_plane,
            .view_l = cam->view_l,
            .view_t = cam->view_t,
            .view_r = cam->view_r,
            .view_b = cam->view_b,
        };
        Debug3D::BeginBatch(cam_params, g_State.depth_test);
        g_State.last_camera = *cam;

        const float z_clip = (std::max)(cam->near_plane, 0.15f);

        for (const VehicleSnapshot& v : vehicles)
        {
            const bool is_selected = (v.id == g_State.selected_id);
            if (!is_selected)
            {
                if (!g_State.include_traffic_3d && v.kind == VehicleKind::Traffic)
                {
                    continue;
                }
                if (!g_State.include_husks_3d && (v.is_husk || v.is_destroyed))
                {
                    continue;
                }
            }

            const float dist = distance_between(v.position, cam->world_position);
            if (!is_selected && dist > g_State.max_draw_distance)
            {
                continue;
            }

            const ImU32 color = vehicle_color_u32(v, is_selected);
            const Vec3 center_cam = to_camera_space(*cam, v.position);
            const bool in_front = (center_cam.z + 4.0f >= z_clip);

            if (in_front && g_State.draw_extents)
            {
                submit_oriented_wire_box(v.position, v.transverse, v.up, v.facing, v.extents, color);
            }

            if (in_front && g_State.draw_vectors)
            {
                const Vec3 fwd_tip = add_vec3(v.position, scale_vec3(v.facing, 3.0f));
                Debug3D::AddLine(to_debug3d(v.position), to_debug3d(fwd_tip), IM_COL32(255, 255, 255, 230));

                const Vec3 vel_tip = add_vec3(v.position, scale_vec3(v.velocity, 0.35f));
                Debug3D::AddLine(to_debug3d(v.position), to_debug3d(vel_tip), IM_COL32(75, 235, 255, 235));
            }

            if (g_State.draw_ai_dest && v.has_ai)
            {
                Debug3D::AddLine(to_debug3d(v.position), to_debug3d(v.ai_destination), IM_COL32(255, 210, 60, 220));
                Debug3D::AddLine(to_debug3d(v.ai_destination), to_debug3d(v.ai_next_destination), IM_COL32(255, 130, 50, 180));
                if (g_State.show_labels && is_selected)
                {
                    g_State.pending_labels.push_back(PendingLabel{
                        .world_pos = add_vec3(v.ai_destination, Vec3{ 0.0f, 1.0f, 0.0f }),
                        .text = std::format("[#{}] AI Dest", v.central_index),
                        .color = IM_COL32(255, 210, 60, 240),
                    });
                }
            }

            if (g_State.show_labels && center_cam.z >= z_clip)
            {
                const char* const name = v.name.empty() ? "<unnamed>" : v.name.c_str();
                const std::string tag = v.has_ai
                    ? std::format("AI:{}", v.ai_state)
                    : std::string{ v.is_husk ? "HUSK" : Bridge::VehicleKindToString(v.kind) };

                g_State.pending_labels.push_back(PendingLabel{
                    .world_pos = Vec3{ v.position.x, v.position.y + (std::max)(v.extents.y, 0.8f) + 0.85f, v.position.z },
                    .text = std::format("[#{}] {} ({}) {:.0f}km/h {:.0f}m",
                        v.central_index,
                        name,
                        tag,
                        v.speed_kmh,
                        dist),
                    .color = color,
                });
            }

            ++g_State.drawn_vehicles;
        }
    }

    void RenderVehiclesOverlay()
    {
        if (!g_State.show_labels || !g_State.last_camera.has_value() || g_State.pending_labels.empty())
        {
            return;
        }

        ImGuiViewport* const main_vp = ImGui::GetMainViewport();
        if (main_vp == nullptr || main_vp->Size.x <= 1.0f || main_vp->Size.y <= 1.0f)
        {
            return;
        }

        const CameraSnapshot& cam = *g_State.last_camera;
        if (cam.fov_rad <= 0.01f)
        {
            return;
        }

        ImDrawList* const draw_list = ImGui::GetBackgroundDrawList(main_vp);
        const ScreenProjection proj{
            .fov_scale = 1.0f / std::tan(cam.fov_rad * 0.5f),
            .z_clip = (std::max)(cam.near_plane, 0.15f),
            .viewport_pos = main_vp->Pos,
            .viewport_size = main_vp->Size,
        };

        for (const PendingLabel& lbl : g_State.pending_labels)
        {
            const Vec3 center_cam = to_camera_space(cam, lbl.world_pos);
            if (center_cam.z < proj.z_clip)
            {
                continue;
            }

            const ImVec2 center_px = project_cam_point(cam, proj, center_cam);
            draw_list->AddCircleFilled(center_px, 3.0f, lbl.color);

            const ImVec2 text_size = ImGui::CalcTextSize(lbl.text.c_str());
            const ImVec2 pill_min{ center_px.x - text_size.x * 0.5f - 4.0f, center_px.y - text_size.y - 10.0f };
            const ImVec2 pill_max{ center_px.x + text_size.x * 0.5f + 4.0f, center_px.y - 6.0f };
            draw_list->AddRectFilled(pill_min, pill_max, IM_COL32(12, 14, 18, 200), 3.0f);
            draw_list->AddText(ImVec2{ pill_min.x + 4.0f, pill_min.y + 1.0f }, lbl.color, lbl.text.c_str());
        }
    }

    void RenderVehiclesWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 780.0f, 560.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Vehicles"))
        {
            ImGui::End();
            return;
        }

        if (!Bridge::IsAvatarWorldActive())
        {
            ImGui::TextDisabled("Vehicles unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot();
        const VehiclesGlobalState global = Bridge::ReadVehiclesGlobalState();
        const std::vector<VehicleSnapshot> vehicles = Bridge::ReadAllVehicles();

        ImGui::SeparatorText("3D Overlay & World Tools");
        ImGui::Checkbox("3D World Labels", &g_State.show_labels);
        ImGui::SameLine();
        ImGui::Checkbox("Extents Box", &g_State.draw_extents);
        ImGui::SameLine();
        ImGui::Checkbox("Vel & Heading", &g_State.draw_vectors);
        ImGui::SameLine();
        ImGui::Checkbox("AI Dest Lines", &g_State.draw_ai_dest);
        ImGui::SameLine();
        ImGui::Checkbox("Depth Test (Z)", &g_State.depth_test);

        ImGui::Checkbox("3D Traffic", &g_State.include_traffic_3d);
        ImGui::SameLine();
        ImGui::Checkbox("3D Husks", &g_State.include_husks_3d);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130.0f);
        ImGui::SliderFloat("Max Dist", &g_State.max_draw_distance, 25.0f, 500.0f, "%.0f m");
        ImGui::SameLine();
        ImGui::TextDisabled("| Drawn: %d / %d", g_State.drawn_vehicles, global.total_active);

        bool global_trigs = global.global_triggers_active;
        if (ImGui::Checkbox("Global Door Triggers", &global_trigs))
        {
            if (Bridge::SetGlobalVehicleTriggersActive(global_trigs))
            {
                g_State.status_message = global_trigs ? "Enabled global vehicle triggers" : "Disabled global vehicle triggers";
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear 15m Spot"))
        {
            if (Bridge::ClearVehiclesAroundPlayer(15.0f)) g_State.status_message = "Cleared vehicles within 15m of player";
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Detach Collectibles"))
        {
            if (Bridge::DetachAllVehicleCollectibles()) g_State.status_message = "Detached all vehicle collectibles";
        }
        if (avatar.has_value() && avatar->in_car)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Exit Car Now"))
            {
                if (Bridge::ForcePlayerExitVehicle()) g_State.status_message = "Forced player out of vehicle";
            }
        }

        ImGui::Separator();
        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputTextWithHint("##veh_search", "Search name / driver / AI...", g_State.search_text.data(), g_State.search_text.size());
        ImGui::SameLine();
        int filter_idx = static_cast<int>(g_State.filter);
        ImGui::SetNextItemWidth(135.0f);
        if (ImGui::Combo("Type", &filter_idx, kVehicleFilterLabels.data(), static_cast<int>(kVehicleFilterLabels.size())))
        {
            g_State.filter = static_cast<VehicleFilter>(filter_idx);
        }
        ImGui::SameLine();
        ImGui::Checkbox("Bring Detaches Traffic", &g_State.bring_detaches_traffic);

        const std::string_view needle{ g_State.search_text.data() };
        g_State.rows.clear();
        g_State.rows.reserve(vehicles.size());

        const VehicleSnapshot* selected_ptr = nullptr;
        const VehicleSnapshot* player_cur_ptr = nullptr;

        for (const VehicleSnapshot& v : vehicles)
        {
            if (v.id == g_State.selected_id)
            {
                selected_ptr = &v;
            }
            if (v.is_player_current)
            {
                player_cur_ptr = &v;
            }

            if (!matches_filter(v, g_State.filter))
            {
                continue;
            }
            if (!needle.empty() &&
                !contains_icase(v.name, needle) &&
                !contains_icase(v.driver_name, needle) &&
                !contains_icase(v.ai_state, needle))
            {
                continue;
            }

            VehicleRow row{};
            row.data = v;
            if (avatar.has_value())
            {
                row.distance_to_player = distance_between(v.position, avatar->position);
                row.has_distance = true;
            }
            g_State.rows.push_back(std::move(row));
        }

        if (selected_ptr == nullptr && player_cur_ptr != nullptr)
        {
            g_State.selected_id = player_cur_ptr->id;
            selected_ptr = player_cur_ptr;
        }

        ImGui::SameLine();
        ImGui::TextDisabled("Showing %zu of %zu", g_State.rows.size(), vehicles.size());

        constexpr ImGuiTableFlags kTableFlags =
            ImGuiTableFlags_Sortable |
            ImGuiTableFlags_SortMulti |
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersOuter |
            ImGuiTableFlags_BordersInnerV |
            ImGuiTableFlags_Resizable |
            ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingStretchProp;

        const float table_height = (selected_ptr != nullptr) ? 195.0f : -ImGui::GetFrameHeightWithSpacing() - 8.0f;
        if (ImGui::BeginTable("vehicles_table", 9, kTableFlags, ImVec2{ 0.0f, table_height }))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Idx", ImGuiTableColumnFlags_WidthFixed, 34.0f, static_cast<ImGuiID>(ColumnId::Index));
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.3f, static_cast<ImGuiID>(ColumnId::Name));
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 68.0f, static_cast<ImGuiID>(ColumnId::Type));
            ImGui::TableSetupColumn("Loco / AI", ImGuiTableColumnFlags_WidthFixed, 108.0f, static_cast<ImGuiID>(ColumnId::LocoAI));
            ImGui::TableSetupColumn("HP", ImGuiTableColumnFlags_WidthFixed, 46.0f, static_cast<ImGuiID>(ColumnId::Health));
            ImGui::TableSetupColumn("Speed", ImGuiTableColumnFlags_WidthFixed, 56.0f, static_cast<ImGuiID>(ColumnId::Speed));
            ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortAscending, 58.0f, static_cast<ImGuiID>(ColumnId::Distance));
            ImGui::TableSetupColumn("Area", ImGuiTableColumnFlags_WidthFixed, 40.0f, static_cast<ImGuiID>(ColumnId::Area));
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, 134.0f, static_cast<ImGuiID>(ColumnId::Actions));
            ImGui::TableHeadersRow();

            if (ImGuiTableSortSpecs* const sort_specs = ImGui::TableGetSortSpecs())
            {
                sort_rows(g_State.rows, sort_specs);
                sort_specs->SpecsDirty = false;
            }

            for (const VehicleRow& row : g_State.rows)
            {
                const VehicleSnapshot& v = row.data;
                const char* const name = v.name.empty() ? "<unnamed>" : v.name.c_str();
                const bool is_selected = (v.id == g_State.selected_id);
                const std::string_view type_sv = v.is_husk ? std::string_view{ "Husk" } : Bridge::VehicleKindToString(v.kind);

                ImGui::PushID(reinterpret_cast<const void*>(v.id));
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                ImGui::Text("%d", v.central_index);

                ImGui::TableNextColumn();
                if (ImGui::Selectable(name, is_selected))
                {
                    g_State.selected_id = v.id;
                    selected_ptr = &v;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    ImGui::SetTooltip("Ptr: %#x | Driver: %s | Pos: (%.1f, %.1f, %.1f)%s",
                        static_cast<unsigned>(v.id),
                        v.driver_name.empty() ? "<none>" : v.driver_name.c_str(),
                        v.position.x, v.position.y, v.position.z,
                        v.is_player_current ? "\n[Player Current Vehicle]" : "");
                }

                ImGui::TableNextColumn();
                ImGui::TextColored(vehicle_ui_color(v), "%.*s%s",
                    static_cast<int>(type_sv.size()), type_sv.data(),
                    v.is_player_current ? "*" : "");

                ImGui::TableNextColumn();
                const std::string loco_ai = format_loco_ai(v);
                ImGui::TextUnformatted(loco_ai.c_str());

                ImGui::TableNextColumn();
                ImGui::Text("%.0f%%", v.health_pct * 100.0f);

                ImGui::TableNextColumn();
                ImGui::Text("%.0f", v.speed_kmh);

                ImGui::TableNextColumn();
                if (row.has_distance)
                {
                    ImGui::Text("%.1fm", row.distance_to_player);
                }
                else
                {
                    ImGui::TextDisabled("--");
                }

                ImGui::TableNextColumn();
                ImGui::Text("%d", v.collision_area_index);

                ImGui::TableNextColumn();
                if (ImGui::SmallButton("TP"))
                {
                    g_State.status_message = Bridge::TeleportPlayerToVehicle(v.id)
                        ? std::format("Teleported to '{}'", name)
                        : "Teleport failed";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Bring"))
                {
                    g_State.status_message = Bridge::BringVehicleToPlayer(v.id, g_State.bring_detaches_traffic, g_State.bring_distance)
                        ? std::format("Brought '{}'", name)
                        : "Bring failed";
                }
                ImGui::SameLine();
                if (v.is_husk || v.is_destroyed)
                {
                    ImGui::BeginDisabled();
                }
                if (ImGui::SmallButton("Enter"))
                {
                    g_State.status_message = Bridge::ForcePlayerEnterVehicle(v.id)
                        ? std::format("Entered '{}'", name)
                        : "Enter failed";
                }
                if (v.is_husk || v.is_destroyed)
                {
                    ImGui::EndDisabled();
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if (selected_ptr != nullptr)
        {
            render_selected_inspector(*selected_ptr);
        }

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
