#include "ui/collision_areas_window.h"
#include "bridge/avatar_bridge.h"
#include "bridge/collision_area_bridge.h"
#include "bridge/world_bridge.h"

#include <imgui.h>
#include <srr2_debug3d.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Srr2Tools::UI
{
    namespace
    {
        namespace Debug3D = Srr2ImGui::Debug3D;

        using Bridge::AvatarSnapshot;
        using Bridge::CameraSnapshot;
        using Bridge::CollisionAreaInfo;
        using Bridge::CollisionAreaObjectSnapshot;
        using Bridge::CollisionAreaSlotKind;
        using Bridge::CollisionAreasOverview;
        using Bridge::CollisionObjectId;
        using Bridge::CollisionObjectRole;
        using Bridge::CollisionVolumeKind;
        using Bridge::CollisionVolumeSnapshot;
        using Bridge::Vec3;
        using Bridge::VehicleWheelGroundPlanesSnapshot;
        using Bridge::WheelGroundPlaneSnapshot;

        constexpr std::size_t kSphereSegments = 18;
        constexpr std::size_t kCylinderSegments = 14;

        struct TrigSample
        {
            float cos_a;
            float sin_a;
        };

        template <std::size_t N>
        [[nodiscard]] const std::array<TrigSample, N>& make_circle_lut() noexcept
        {
            static const std::array<TrigSample, N> lut = []() {
                std::array<TrigSample, N> table{};
                constexpr float kStep = (2.0f * std::numbers::pi_v<float>) / static_cast<float>(N);
                for (std::size_t i = 0; i < N; ++i)
                {
                    const float angle = kStep * static_cast<float>(i);
                    table[i] = TrigSample{ std::cos(angle), std::sin(angle) };
                }
                return table;
            }();
            return lut;
        }

        enum class DrawScope : int
        {
            PlayerActiveArea = 0,
            PlayerCharAndVeh,
            SelectedArea,
            AllActiveAreas
        };

        constexpr std::array<const char*, 4> kDrawScopeLabels{
            "Player Active Area",
            "Player Char + Veh",
            "Selected Area",
            "All Active Areas"
        };

        struct PendingLabel
        {
            Vec3 world_pos{};
            std::string text;
            ImU32 color = IM_COL32_WHITE;
        };

        struct RoleFilterFlags
        {
            bool fence = true;
            bool ground_plane = true;
            bool statics = true;
            bool moveable = true;
            bool vehicle = true;
            bool character = true;
            bool other = true;
        };

        struct CollisionAreasWindowState
        {
            bool draw_local_objects = false;
            bool draw_wheel_ground_planes = false;
            bool draw_area_labels = true;
            DrawScope draw_scope = DrawScope::PlayerActiveArea;
            bool include_camera_area = false;
            bool depth_test = true;
            bool fill_quads = true;
            bool draw_wireframe = true;
            bool show_labels = true;
            bool label_include_index = true;
            bool label_include_role = true;
            float fill_opacity = 0.24f;
            float max_draw_distance = 160.0f;
            RoleFilterFlags role_filter{};

            bool follow_player_area = true;
            int selected_area = -1;
            bool show_empty_areas = false;
            std::array<char, 64> search_text{};
            CollisionObjectId selected_object_id = 0;
            std::unordered_set<CollisionObjectId> pinned_ids;

            int drawn_areas = 0;
            int drawn_objects = 0;
            int drawn_wheel_planes = 0;
            int drawn_area_labels = 0;
            std::string status_message = "Ready";
            std::optional<CameraSnapshot> last_camera;
            std::vector<PendingLabel> pending_labels;
        };

        CollisionAreasWindowState g_State;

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

        [[nodiscard]] Vec3 normalize_or(const Vec3& v, const Vec3& fallback) noexcept
        {
            const float len = length_vec3(v);
            if (len < 1e-5f)
            {
                return fallback;
            }
            const float inv = 1.0f / len;
            return Vec3{ v.x * inv, v.y * inv, v.z * inv };
        }

        [[nodiscard]] constexpr Vec3 cross_vec3(const Vec3& a, const Vec3& b) noexcept
        {
            return Vec3{
                a.y * b.z - a.z * b.y,
                a.z * b.x - a.x * b.z,
                a.x * b.y - a.y * b.x
            };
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

        [[nodiscard]] constexpr ImU32 with_alpha(ImU32 color, std::uint8_t alpha) noexcept
        {
            return (color & 0x00FFFFFFu) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT);
        }

        [[nodiscard]] constexpr ImU32 role_color_u32(CollisionObjectRole role, bool highlighted = false) noexcept
        {
            if (highlighted)
            {
                return IM_COL32(255, 235, 70, 245);
            }

            switch (role)
            {
            case CollisionObjectRole::Fence:
                return IM_COL32(255, 110, 45, 240);
            case CollisionObjectRole::VehicleGroundPlane:
            case CollisionObjectRole::MoveableGroundPlane:
                return IM_COL32(60, 210, 180, 215);
            case CollisionObjectRole::Static:
                return IM_COL32(100, 185, 255, 225);
            case CollisionObjectRole::Moveable:
            case CollisionObjectRole::MoveableAnim:
            case CollisionObjectRole::StateProp:
            case CollisionObjectRole::ActorStateProp:
                return IM_COL32(255, 200, 65, 230);
            case CollisionObjectRole::Vehicle:
                return IM_COL32(250, 95, 180, 235);
            case CollisionObjectRole::PlayerCharacter:
            case CollisionObjectRole::NPCharacter:
                return IM_COL32(90, 245, 145, 235);
            case CollisionObjectRole::CameraSphere:
            case CollisionObjectRole::Default:
            case CollisionObjectRole::Unknown:
            default:
                return IM_COL32(190, 155, 255, 220);
            }
        }

        [[nodiscard]] constexpr ImVec4 role_color_ui(CollisionObjectRole role) noexcept
        {
            switch (role)
            {
            case CollisionObjectRole::Fence:
                return ImVec4{ 1.00f, 0.43f, 0.18f, 1.0f };
            case CollisionObjectRole::VehicleGroundPlane:
            case CollisionObjectRole::MoveableGroundPlane:
                return ImVec4{ 0.24f, 0.84f, 0.72f, 1.0f };
            case CollisionObjectRole::Static:
                return ImVec4{ 0.40f, 0.74f, 1.00f, 1.0f };
            case CollisionObjectRole::Moveable:
            case CollisionObjectRole::MoveableAnim:
            case CollisionObjectRole::StateProp:
            case CollisionObjectRole::ActorStateProp:
                return ImVec4{ 1.00f, 0.78f, 0.25f, 1.0f };
            case CollisionObjectRole::Vehicle:
                return ImVec4{ 0.98f, 0.38f, 0.72f, 1.0f };
            case CollisionObjectRole::PlayerCharacter:
            case CollisionObjectRole::NPCharacter:
                return ImVec4{ 0.35f, 0.96f, 0.56f, 1.0f };
            case CollisionObjectRole::CameraSphere:
            case CollisionObjectRole::Default:
            case CollisionObjectRole::Unknown:
            default:
                return ImVec4{ 0.76f, 0.62f, 1.00f, 1.0f };
            }
        }

        [[nodiscard]] constexpr bool passes_role_filter(CollisionObjectRole role, const RoleFilterFlags& filter) noexcept
        {
            switch (role)
            {
            case CollisionObjectRole::Fence:
                return filter.fence;
            case CollisionObjectRole::VehicleGroundPlane:
            case CollisionObjectRole::MoveableGroundPlane:
                return filter.ground_plane;
            case CollisionObjectRole::Static:
                return filter.statics;
            case CollisionObjectRole::Moveable:
            case CollisionObjectRole::MoveableAnim:
            case CollisionObjectRole::StateProp:
            case CollisionObjectRole::ActorStateProp:
                return filter.moveable;
            case CollisionObjectRole::Vehicle:
                return filter.vehicle;
            case CollisionObjectRole::PlayerCharacter:
            case CollisionObjectRole::NPCharacter:
                return filter.character;
            case CollisionObjectRole::CameraSphere:
            case CollisionObjectRole::Default:
            case CollisionObjectRole::Unknown:
            default:
                return filter.other;
            }
        }

        bool color_checkbox(const char* label, bool& v, ImU32 col)
        {
            ImGui::PushStyleColor(ImGuiCol_CheckMark, col);
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            const bool changed = ImGui::Checkbox(label, &v);
            ImGui::PopStyleColor(2);
            return changed;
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

        void submit_oriented_box(
            const Vec3& center,
            const Vec3& axis_x,
            const Vec3& axis_y,
            const Vec3& axis_z,
            const Vec3& half_extents,
            ImU32 wire_color,
            bool emit_fill,
            std::uint8_t fill_alpha,
            bool emit_wire)
        {
            const Vec3 ex = scale_vec3(axis_x, half_extents.x);
            const Vec3 ey = scale_vec3(axis_y, half_extents.y);
            const Vec3 ez = scale_vec3(axis_z, half_extents.z);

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

            if (emit_fill && fill_alpha > 0)
            {
                const ImU32 fill_color = with_alpha(wire_color, fill_alpha);
                constexpr std::array<std::array<int, 4>, 6> kFaces{ {
                    { 0, 2, 6, 4 },
                    { 1, 5, 7, 3 },
                    { 0, 4, 5, 1 },
                    { 2, 3, 7, 6 },
                    { 0, 1, 3, 2 },
                    { 4, 6, 7, 5 }
                } };

                for (const auto& f : kFaces)
                {
                    Debug3D::AddQuad(
                        corners[static_cast<std::size_t>(f[0])],
                        corners[static_cast<std::size_t>(f[1])],
                        corners[static_cast<std::size_t>(f[2])],
                        corners[static_cast<std::size_t>(f[3])],
                        fill_color);
                }
            }

            if (emit_wire)
            {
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
        }

        void submit_sphere(const Vec3& center, float radius, ImU32 wire_color)
        {
            if (radius <= 0.001f)
            {
                return;
            }

            const auto& lut = make_circle_lut<kSphereSegments>();
            auto emit_ring = [&](const Vec3& u_axis, const Vec3& v_axis) {
                std::array<Debug3D::Vec3, kSphereSegments> pts{};
                for (std::size_t i = 0; i < kSphereSegments; ++i)
                {
                    pts[i] = Debug3D::Vec3{
                        center.x + radius * (u_axis.x * lut[i].cos_a + v_axis.x * lut[i].sin_a),
                        center.y + radius * (u_axis.y * lut[i].cos_a + v_axis.y * lut[i].sin_a),
                        center.z + radius * (u_axis.z * lut[i].cos_a + v_axis.z * lut[i].sin_a)
                    };
                }
                for (std::size_t i = 0; i < kSphereSegments; ++i)
                {
                    Debug3D::AddLine(pts[i], pts[(i + 1) % kSphereSegments], wire_color);
                }
            };

            emit_ring(Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f });
            emit_ring(Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f });
            emit_ring(Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 1.0f, 0.0f });
        }

        void submit_cylinder(
            const Vec3& center,
            const Vec3& axis,
            float half_length,
            float radius,
            ImU32 wire_color,
            bool emit_fill,
            std::uint8_t fill_alpha,
            bool emit_wire)
        {
            if (radius <= 0.001f)
            {
                return;
            }

            const Vec3 dir = normalize_or(axis, Vec3{ 0.0f, 1.0f, 0.0f });
            const Vec3 ref = (std::abs(dir.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
            const Vec3 u = normalize_or(cross_vec3(ref, dir), Vec3{ 1.0f, 0.0f, 0.0f });
            const Vec3 v = normalize_or(cross_vec3(dir, u), Vec3{ 0.0f, 0.0f, 1.0f });

            const Vec3 top_c = add_vec3(center, scale_vec3(dir, half_length));
            const Vec3 bot_c = add_vec3(center, scale_vec3(dir, -half_length));

            const auto& lut = make_circle_lut<kCylinderSegments>();
            std::array<Debug3D::Vec3, kCylinderSegments> top_pts{};
            std::array<Debug3D::Vec3, kCylinderSegments> bot_pts{};

            for (std::size_t i = 0; i < kCylinderSegments; ++i)
            {
                const Vec3 radial{
                    radius * (u.x * lut[i].cos_a + v.x * lut[i].sin_a),
                    radius * (u.y * lut[i].cos_a + v.y * lut[i].sin_a),
                    radius * (u.z * lut[i].cos_a + v.z * lut[i].sin_a)
                };
                top_pts[i] = to_debug3d(add_vec3(top_c, radial));
                bot_pts[i] = to_debug3d(add_vec3(bot_c, radial));
            }

            if (emit_fill && fill_alpha > 0)
            {
                const ImU32 fill_color = with_alpha(wire_color, fill_alpha);
                for (std::size_t i = 0; i < kCylinderSegments; ++i)
                {
                    const std::size_t next = (i + 1) % kCylinderSegments;
                    Debug3D::AddQuad(bot_pts[i], top_pts[i], top_pts[next], bot_pts[next], fill_color);
                }
            }

            if (emit_wire)
            {
                for (std::size_t i = 0; i < kCylinderSegments; ++i)
                {
                    const std::size_t next = (i + 1) % kCylinderSegments;
                    Debug3D::AddLine(top_pts[i], top_pts[next], wire_color);
                    Debug3D::AddLine(bot_pts[i], bot_pts[next], wire_color);
                    if ((i % 2) == 0)
                    {
                        Debug3D::AddLine(bot_pts[i], top_pts[i], wire_color);
                    }
                }
                submit_sphere(top_c, radius, wire_color);
                submit_sphere(bot_c, radius, wire_color);
            }
        }

        void submit_wall(
            const Vec3& center,
            const Vec3& normal,
            const Vec3& box_size,
            ImU32 wire_color,
            bool emit_fill,
            std::uint8_t fill_alpha,
            bool emit_wire)
        {
            const Vec3 n = normalize_or(normal, Vec3{ 0.0f, 1.0f, 0.0f });
            const Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
            const Vec3 u = normalize_or(cross_vec3(ref, n), Vec3{ 1.0f, 0.0f, 0.0f });
            const Vec3 v = normalize_or(cross_vec3(n, u), Vec3{ 0.0f, 0.0f, 1.0f });

            // WallVolume (ground planes) has infinite plane semantics or small box_size; draw a clear 2.5m tangent patch.
            const float hx = (box_size.x > 0.2f && box_size.x < 50.0f) ? box_size.x : 2.5f;
            const float hy = (box_size.z > 0.2f && box_size.z < 50.0f) ? box_size.z : 2.5f;

            const Debug3D::Vec3 p0 = to_debug3d(add_vec3(center, add_vec3(scale_vec3(u, -hx), scale_vec3(v, -hy))));
            const Debug3D::Vec3 p1 = to_debug3d(add_vec3(center, add_vec3(scale_vec3(u, hx), scale_vec3(v, -hy))));
            const Debug3D::Vec3 p2 = to_debug3d(add_vec3(center, add_vec3(scale_vec3(u, hx), scale_vec3(v, hy))));
            const Debug3D::Vec3 p3 = to_debug3d(add_vec3(center, add_vec3(scale_vec3(u, -hx), scale_vec3(v, hy))));

            if (emit_fill && fill_alpha > 0)
            {
                Debug3D::AddQuad(p0, p1, p2, p3, with_alpha(wire_color, fill_alpha));
            }
            if (emit_wire)
            {
                Debug3D::AddLine(p0, p1, wire_color);
                Debug3D::AddLine(p1, p2, wire_color);
                Debug3D::AddLine(p2, p3, wire_color);
                Debug3D::AddLine(p3, p0, wire_color);
                Debug3D::AddLine(p0, p2, with_alpha(wire_color, 130));
                Debug3D::AddLine(p1, p3, with_alpha(wire_color, 130));
                Debug3D::AddLine(to_debug3d(center), to_debug3d(add_vec3(center, scale_vec3(n, 1.5f))), wire_color);
            }
        }

        void submit_object_volumes(const CollisionAreaObjectSnapshot& obj, ImU32 wire_color, std::uint8_t fill_alpha)
        {
            const std::size_t total = obj.volumes.size();
            for (const CollisionVolumeSnapshot& vol : obj.volumes)
            {
                if (!vol.visible)
                {
                    continue;
                }

                // Skip internal hierarchy wrapper BBoxes when leaf volumes exist.
                if (vol.kind == CollisionVolumeKind::BBox && !vol.is_leaf && total > 1)
                {
                    continue;
                }

                switch (vol.kind)
                {
                case CollisionVolumeKind::OBBox:
                    submit_oriented_box(
                        vol.position,
                        vol.axis_x,
                        vol.axis_y,
                        vol.axis_z,
                        vol.half_extents,
                        wire_color,
                        g_State.fill_quads,
                        fill_alpha,
                        g_State.draw_wireframe);
                    break;
                case CollisionVolumeKind::Sphere:
                    if (g_State.draw_wireframe)
                    {
                        submit_sphere(vol.position, vol.sphere_radius, wire_color);
                    }
                    break;
                case CollisionVolumeKind::Cylinder:
                    submit_cylinder(
                        vol.position,
                        vol.axis_y,
                        vol.cylinder_half_length,
                        vol.cylinder_radius,
                        wire_color,
                        g_State.fill_quads,
                        fill_alpha,
                        g_State.draw_wireframe);
                    break;
                case CollisionVolumeKind::Wall:
                    submit_wall(
                        vol.position,
                        vol.axis_z,
                        vol.half_extents,
                        wire_color,
                        g_State.fill_quads,
                        fill_alpha,
                        g_State.draw_wireframe);
                    break;
                case CollisionVolumeKind::BBox:
                    submit_oriented_box(
                        vol.position,
                        Vec3{ 1.0f, 0.0f, 0.0f },
                        Vec3{ 0.0f, 1.0f, 0.0f },
                        Vec3{ 0.0f, 0.0f, 1.0f },
                        vol.half_extents,
                        wire_color,
                        g_State.fill_quads,
                        fill_alpha,
                        g_State.draw_wireframe);
                    break;
                case CollisionVolumeKind::Unknown:
                default:
                    if (g_State.draw_wireframe)
                    {
                        submit_sphere(vol.position, (std::max)(vol.sphere_radius, 0.35f), wire_color);
                    }
                    break;
                }
            }
        }

        [[nodiscard]] std::string format_world_label(const CollisionAreaObjectSnapshot& obj)
        {
            const std::string_view name = obj.name.empty() ? "<unnamed>" : std::string_view{ obj.name };
            const std::string_view role_str = Bridge::CollisionObjectRoleToString(obj.role);

            if (g_State.label_include_index && g_State.label_include_role)
            {
                return std::format("[a{}:#{}] {} ({})", obj.area_index, obj.list_index, name, role_str);
            }
            if (g_State.label_include_index)
            {
                return std::format("[a{}:#{}] {}", obj.area_index, obj.list_index, name);
            }
            if (g_State.label_include_role)
            {
                return std::format("{} ({})", name, role_str);
            }
            return std::string{ name };
        }

        void collect_target_areas(const CollisionAreasOverview& overview, std::vector<int>& out_areas)
        {
            out_areas.clear();
            auto push_unique = [&out_areas](int idx) {
                if (idx >= 0 && std::ranges::find(out_areas, idx) == out_areas.end())
                {
                    out_areas.push_back(idx);
                }
            };

            if (!g_State.draw_local_objects)
            {
                return;
            }

            switch (g_State.draw_scope)
            {
            case DrawScope::PlayerActiveArea:
                push_unique(overview.active_local_area);
                if (g_State.include_camera_area)
                {
                    push_unique(overview.player_camera_area);
                }
                break;
            case DrawScope::PlayerCharAndVeh:
                push_unique(overview.player_char_area);
                push_unique(overview.player_vehicle_area);
                if (g_State.include_camera_area)
                {
                    push_unique(overview.player_camera_area);
                }
                break;
            case DrawScope::SelectedArea:
                push_unique(g_State.selected_area);
                break;
            case DrawScope::AllActiveAreas:
                for (const CollisionAreaInfo& area : overview.areas)
                {
                    if ((area.active || area.allocated) && area.object_count > 0)
                    {
                        push_unique(area.area_index);
                    }
                }
                break;
            }
        }

        void collect_wheel_target_areas(const CollisionAreasOverview& overview, std::vector<int>& out_areas)
        {
            out_areas.clear();
            auto push_unique = [&out_areas](int idx) {
                if (idx >= 0 && std::ranges::find(out_areas, idx) == out_areas.end())
                {
                    out_areas.push_back(idx);
                }
            };

            if (!g_State.draw_wheel_ground_planes)
            {
                return;
            }

            switch (g_State.draw_scope)
            {
            case DrawScope::PlayerActiveArea:
            case DrawScope::PlayerCharAndVeh:
                push_unique(overview.player_vehicle_area);
                push_unique(overview.active_local_area);
                break;
            case DrawScope::SelectedArea:
                push_unique(g_State.selected_area);
                break;
            case DrawScope::AllActiveAreas:
                for (const CollisionAreaInfo& area : overview.areas)
                {
                    if ((area.active || area.allocated) && area.slot_kind == CollisionAreaSlotKind::Vehicle)
                    {
                        push_unique(area.area_index);
                    }
                }
                break;
            }
        }

        [[nodiscard]] constexpr ImU32 wheel_plane_color_u32(const WheelGroundPlaneSnapshot& wheel) noexcept
        {
            if (wheel.bottomed_out)
            {
                return IM_COL32(255, 70, 70, 245);
            }
            if (!wheel.found_plane)
            {
                return IM_COL32(255, 165, 70, 220);
            }
            if (wheel.wheel_in_collision)
            {
                return IM_COL32(130, 255, 95, 240);
            }
            return IM_COL32(95, 195, 255, 220);
        }

        void submit_wheel_ground_plane(const WheelGroundPlaneSnapshot& wheel, ImU32 color, std::uint8_t fill_alpha)
        {
            const Vec3 n = normalize_or(wheel.plane_normal, Vec3{ 0.0f, 1.0f, 0.0f });
            const Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
            const Vec3 u = normalize_or(cross_vec3(ref, n), Vec3{ 1.0f, 0.0f, 0.0f });
            const Vec3 v = normalize_or(cross_vec3(n, u), Vec3{ 0.0f, 0.0f, 1.0f });

            constexpr float kHalf = 0.40f;
            const Debug3D::Vec3 p0 = to_debug3d(add_vec3(wheel.plane_pos, add_vec3(scale_vec3(u, -kHalf), scale_vec3(v, -kHalf))));
            const Debug3D::Vec3 p1 = to_debug3d(add_vec3(wheel.plane_pos, add_vec3(scale_vec3(u, kHalf), scale_vec3(v, -kHalf))));
            const Debug3D::Vec3 p2 = to_debug3d(add_vec3(wheel.plane_pos, add_vec3(scale_vec3(u, kHalf), scale_vec3(v, kHalf))));
            const Debug3D::Vec3 p3 = to_debug3d(add_vec3(wheel.plane_pos, add_vec3(scale_vec3(u, -kHalf), scale_vec3(v, kHalf))));

            if (g_State.fill_quads && fill_alpha > 0)
            {
                Debug3D::AddQuad(p0, p1, p2, p3, with_alpha(color, fill_alpha));
            }

            if (g_State.draw_wireframe)
            {
                Debug3D::AddLine(p0, p1, color);
                Debug3D::AddLine(p1, p2, color);
                Debug3D::AddLine(p2, p3, color);
                Debug3D::AddLine(p3, p0, color);
                Debug3D::AddLine(p0, p2, with_alpha(color, 135));
                Debug3D::AddLine(p1, p3, with_alpha(color, 135));

                // Drop line from wheel center to cached terrain plane point + normal arrow.
                Debug3D::AddLine(to_debug3d(wheel.wheel_world_pos), to_debug3d(wheel.plane_pos), with_alpha(color, 165));
                Debug3D::AddLine(to_debug3d(wheel.plane_pos), to_debug3d(add_vec3(wheel.plane_pos, scale_vec3(n, 0.9f))), color);

                if (wheel.normal_overridden)
                {
                    const Vec3 un = normalize_or(wheel.used_normal, n);
                    Debug3D::AddLine(
                        to_debug3d(wheel.plane_pos),
                        to_debug3d(add_vec3(wheel.plane_pos, scale_vec3(un, 1.15f))),
                        IM_COL32(255, 240, 60, 250));
                }
            }
        }

        [[nodiscard]] std::string format_wheel_label(const WheelGroundPlaneSnapshot& wheel)
        {
            const char* const state = wheel.bottomed_out
                ? "BOTTOM"
                : (wheel.wheel_in_collision ? "HIT" : "AIR");
            const char* const driver = (wheel.is_lowest_y_driver && wheel.is_most_upright_driver)
                ? " [MinY+MaxUp]"
                : (wheel.is_lowest_y_driver ? " [MinY]" : (wheel.is_most_upright_driver ? " [MaxUp]" : ""));
            return std::format("{} {} {}{}{}",
                wheel.wheel_label,
                wheel.terrain_type,
                state,
                wheel.found_plane ? "" : "*",
                driver);
        }

        [[nodiscard]] constexpr ImU32 area_label_color_u32(const CollisionAreaInfo& area, bool is_selected) noexcept
        {
            if (is_selected)
            {
                return IM_COL32(255, 240, 75, 250);
            }
            if (area.is_player_character || area.is_player_vehicle || area.is_player_camera)
            {
                return IM_COL32(85, 255, 165, 245);
            }
            switch (area.slot_kind)
            {
            case CollisionAreaSlotKind::Vehicle:
                return IM_COL32(250, 120, 200, 235);
            case CollisionAreaSlotKind::Character:
                return IM_COL32(140, 245, 130, 235);
            case CollisionAreaSlotKind::Camera:
            case CollisionAreaSlotKind::Reserved:
            case CollisionAreaSlotKind::Unknown:
            default:
                return IM_COL32(195, 165, 255, 235);
            }
        }

        [[nodiscard]] std::string format_area_world_label(const CollisionAreaInfo& area, bool is_active_local)
        {
            const std::string_view owner = !area.owner_label.empty()
                ? std::string_view{ area.owner_label }
                : Bridge::CollisionAreaSlotKindToString(area.slot_kind);

            if (area.active_fence_pool_count > 0)
            {
                return std::format("Area #{}{} {} [{}o, {}f]",
                    area.area_index,
                    is_active_local ? "*" : "",
                    owner,
                    area.object_count,
                    area.active_fence_pool_count);
            }
            return std::format("Area #{}{} {} [{}o]",
                area.area_index,
                is_active_local ? "*" : "",
                owner,
                area.object_count);
        }

        void render_wheel_ground_planes_section(const CollisionAreasOverview& overview)
        {
            std::optional<VehicleWheelGroundPlanesSnapshot> wgp = Bridge::ReadVehicleWheelGroundPlanesForArea(g_State.selected_area);
            bool showing_player_fallback = false;
            if (!wgp.has_value() && overview.player_vehicle_area >= 0 && overview.player_vehicle_area != g_State.selected_area)
            {
                wgp = Bridge::ReadVehicleWheelGroundPlanesForArea(overview.player_vehicle_area);
                showing_player_fallback = wgp.has_value();
            }

            if (!wgp.has_value())
            {
                return;
            }

            const std::string header = std::format("Wheel Ground Planes: {} (Area #{}{})###wheel_gp_header",
                wgp->vehicle_name.empty() ? "Vehicle" : wgp->vehicle_name.c_str(),
                wgp->area_index,
                showing_player_fallback ? ", Player Veh" : "");
            if (!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            {
                return;
            }

            if (wgp->has_vehicle_ground_plane)
            {
                ImGui::Text("Body WallVolume GP: pos(%.2f, %.2f, %.2f) norm(%.2f, %.2f, %.2f) | Loco: %s",
                    wgp->vehicle_ground_plane_pos.x,
                    wgp->vehicle_ground_plane_pos.y,
                    wgp->vehicle_ground_plane_pos.z,
                    wgp->vehicle_ground_plane_normal.x,
                    wgp->vehicle_ground_plane_normal.y,
                    wgp->vehicle_ground_plane_normal.z,
                    wgp->using_physics_loco ? "Physics" : "AI/Traffic");
            }
            else
            {
                ImGui::TextDisabled("Body WallVolume GP: none | Loco: %s",
                    wgp->using_physics_loco ? "Physics" : "AI/Traffic");
            }

            constexpr ImGuiTableFlags kWheelTableFlags =
                ImGuiTableFlags_RowBg |
                ImGuiTableFlags_BordersOuter |
                ImGuiTableFlags_BordersInnerV |
                ImGuiTableFlags_SizingStretchProp;

            if (ImGui::BeginTable("wheel_ground_planes_table", 6, kWheelTableFlags))
            {
                ImGui::TableSetupColumn("Wheel", ImGuiTableColumnFlags_WidthFixed, 72.0f);
                ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 76.0f);
                ImGui::TableSetupColumn("Terrain", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Plane Pos", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("Plane Norm", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("Car GP", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableHeadersRow();

                for (const WheelGroundPlaneSnapshot& ws : wgp->wheels)
                {
                    ImGui::TableNextRow();

                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(ws.wheel_label.c_str());

                    ImGui::TableNextColumn();
                    if (ws.bottomed_out)
                    {
                        ImGui::TextColored(ImVec4{ 1.0f, 0.30f, 0.30f, 1.0f }, "BOTTOM%s", ws.found_plane ? "" : "*");
                    }
                    else if (ws.wheel_in_collision)
                    {
                        ImGui::TextColored(ImVec4{ 0.45f, 1.0f, 0.45f, 1.0f }, "HIT%s", ws.found_plane ? "" : "*");
                    }
                    else
                    {
                        ImGui::TextDisabled("AIR%s", ws.found_plane ? "" : "*");
                    }

                    ImGui::TableNextColumn();
                    ImGui::Text("%s%s", ws.terrain_type.c_str(), ws.interior_terrain ? " [I]" : "");

                    ImGui::TableNextColumn();
                    ImGui::Text("(%.2f, %.2f, %.2f)", ws.plane_pos.x, ws.plane_pos.y, ws.plane_pos.z);

                    ImGui::TableNextColumn();
                    if (ws.normal_overridden)
                    {
                        ImGui::TextColored(ImVec4{ 1.0f, 0.88f, 0.30f, 1.0f }, "(%.2f, %.2f, %.2f)*",
                            ws.plane_normal.x, ws.plane_normal.y, ws.plane_normal.z);
                        ImGui::SetItemTooltip("Solver overrode mIntersectNormalUsed to (%.2f, %.2f, %.2f)",
                            ws.used_normal.x, ws.used_normal.y, ws.used_normal.z);
                    }
                    else
                    {
                        ImGui::Text("(%.2f, %.2f, %.2f)", ws.plane_normal.x, ws.plane_normal.y, ws.plane_normal.z);
                    }

                    ImGui::TableNextColumn();
                    if (ws.is_lowest_y_driver && ws.is_most_upright_driver)
                    {
                        ImGui::TextColored(ImVec4{ 0.35f, 0.95f, 0.90f, 1.0f }, "MinY+MaxUp");
                    }
                    else if (ws.is_lowest_y_driver)
                    {
                        ImGui::TextColored(ImVec4{ 0.45f, 0.85f, 1.0f, 1.0f }, "MinY");
                    }
                    else if (ws.is_most_upright_driver)
                    {
                        ImGui::TextColored(ImVec4{ 0.65f, 1.0f, 0.55f, 1.0f }, "MaxUp");
                    }
                    else
                    {
                        ImGui::TextDisabled("--");
                    }
                }

                ImGui::EndTable();
            }
        }
    }

    void RenderCollisionAreas3D()
    {
        g_State.drawn_areas = 0;
        g_State.drawn_objects = 0;
        g_State.drawn_wheel_planes = 0;
        g_State.drawn_area_labels = 0;
        g_State.last_camera.reset();
        g_State.pending_labels.clear();

        if (!Bridge::IsAvatarWorldActive())
        {
            return;
        }

        const bool want_pinned = !g_State.pinned_ids.empty();
        if (!g_State.draw_local_objects && !g_State.draw_wheel_ground_planes && !g_State.draw_area_labels && !want_pinned)
        {
            return;
        }

        const std::optional<CameraSnapshot> cam = Bridge::ReadActiveCamera();
        if (!cam.has_value() || cam->fov_rad <= 0.01f)
        {
            return;
        }

        const CollisionAreasOverview overview = Bridge::ReadCollisionAreasOverview();
        if (overview.num_areas <= 0)
        {
            return;
        }

        if (g_State.follow_player_area && overview.active_local_area >= 0)
        {
            g_State.selected_area = overview.active_local_area;
        }

        std::vector<int> target_areas;
        collect_target_areas(overview, target_areas);
        if (want_pinned)
        {
            for (const CollisionAreaInfo& area : overview.areas)
            {
                if (area.object_count > 0 && std::ranges::find(target_areas, area.area_index) == target_areas.end())
                {
                    target_areas.push_back(area.area_index);
                }
            }
        }

        std::vector<int> wheel_areas;
        collect_wheel_target_areas(overview, wheel_areas);

        if (target_areas.empty() && wheel_areas.empty() && !g_State.draw_area_labels)
        {
            return;
        }

        g_State.last_camera = *cam;
        const float z_clip = (std::max)(cam->near_plane, 0.15f);

        if (g_State.draw_area_labels)
        {
            for (const CollisionAreaInfo& area : overview.areas)
            {
                if (!area.has_world_position || (!area.allocated && area.object_count == 0))
                {
                    continue;
                }

                const bool is_selected = (area.area_index == g_State.selected_area);
                const bool is_player_area = area.is_player_character || area.is_player_vehicle || area.is_player_camera;
                const float dist = distance_between(area.world_position, cam->world_position);
                if (!is_selected && !is_player_area && dist > g_State.max_draw_distance)
                {
                    continue;
                }

                const float y_lift = (area.slot_kind == CollisionAreaSlotKind::Vehicle)
                    ? 2.4f
                    : ((area.slot_kind == CollisionAreaSlotKind::Character) ? 2.1f : 0.6f);
                const Vec3 label_pos{ area.world_position.x, area.world_position.y + y_lift, area.world_position.z };
                const Vec3 cam_pos = to_camera_space(*cam, label_pos);
                if (cam_pos.z < z_clip)
                {
                    continue;
                }

                g_State.pending_labels.push_back(PendingLabel{
                    .world_pos = label_pos,
                    .text = format_area_world_label(area, area.area_index == overview.active_local_area),
                    .color = area_label_color_u32(area, is_selected),
                });
                ++g_State.drawn_area_labels;
            }
        }

        if (target_areas.empty() && wheel_areas.empty())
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

        const auto fill_alpha = static_cast<std::uint8_t>(std::clamp(g_State.fill_opacity, 0.0f, 1.0f) * 255.0f);

        std::unordered_set<CollisionObjectId> drawn_ids;
        drawn_ids.reserve(128);

        const std::size_t scope_area_count = [&]() {
            if (!g_State.draw_local_objects)
            {
                return std::size_t{ 0 };
            }
            std::vector<int> scoped;
            collect_target_areas(overview, scoped);
            return scoped.size();
        }();

        for (std::size_t idx = 0; idx < target_areas.size(); ++idx)
        {
            const int area_index = target_areas[idx];
            const bool from_scope = (idx < scope_area_count);
            const std::vector<CollisionAreaObjectSnapshot> objects = Bridge::ReadCollisionAreaObjects(area_index);
            if (objects.empty())
            {
                continue;
            }

            if (from_scope)
            {
                ++g_State.drawn_areas;
            }

            for (const CollisionAreaObjectSnapshot& obj : objects)
            {
                const bool is_pinned = g_State.pinned_ids.contains(obj.id);
                if (!from_scope && !is_pinned)
                {
                    continue;
                }
                if (from_scope && !is_pinned && !passes_role_filter(obj.role, g_State.role_filter))
                {
                    continue;
                }
                if (!drawn_ids.insert(obj.id).second)
                {
                    continue;
                }

                const float dist = distance_between(obj.position, cam->world_position);
                if (!is_pinned && obj.id != g_State.selected_object_id && dist > g_State.max_draw_distance)
                {
                    continue;
                }

                const Vec3 center_cam = to_camera_space(*cam, obj.position);
                if (center_cam.z + (std::max)(obj.bounding_radius, 2.0f) < z_clip)
                {
                    continue;
                }

                const bool highlighted = is_pinned || (obj.id == g_State.selected_object_id);
                const ImU32 color = role_color_u32(obj.role, highlighted);
                const ImU32 draw_color = obj.collision_enabled ? color : with_alpha(color, 110);

                submit_object_volumes(obj, draw_color, fill_alpha);

                if (g_State.show_labels && center_cam.z >= z_clip)
                {
                    const float y_lift = (obj.role == CollisionObjectRole::VehicleGroundPlane ||
                                          obj.role == CollisionObjectRole::MoveableGroundPlane ||
                                          obj.role == CollisionObjectRole::Fence)
                        ? 0.25f
                        : (std::min)(obj.bounding_radius * 0.35f, 1.4f);
                    g_State.pending_labels.push_back(PendingLabel{
                        .world_pos = Vec3{ obj.position.x, obj.position.y + y_lift, obj.position.z },
                        .text = format_world_label(obj),
                        .color = obj.collision_enabled ? color : IM_COL32(180, 180, 185, 190),
                    });
                }

                ++g_State.drawn_objects;
            }
        }

        for (const int area_index : wheel_areas)
        {
            const std::optional<VehicleWheelGroundPlanesSnapshot> wgp = Bridge::ReadVehicleWheelGroundPlanesForArea(area_index);
            if (!wgp.has_value())
            {
                continue;
            }

            for (const WheelGroundPlaneSnapshot& wheel : wgp->wheels)
            {
                const float dist = distance_between(wheel.plane_pos, cam->world_position);
                if (dist > g_State.max_draw_distance)
                {
                    continue;
                }

                const Vec3 center_cam = to_camera_space(*cam, wheel.plane_pos);
                if (center_cam.z + 1.0f < z_clip)
                {
                    continue;
                }

                const ImU32 color = wheel_plane_color_u32(wheel);
                submit_wheel_ground_plane(wheel, color, fill_alpha);

                if (g_State.show_labels && center_cam.z >= z_clip)
                {
                    g_State.pending_labels.push_back(PendingLabel{
                        .world_pos = Vec3{ wheel.plane_pos.x, wheel.plane_pos.y + 0.15f, wheel.plane_pos.z },
                        .text = format_wheel_label(wheel),
                        .color = color,
                    });
                }

                ++g_State.drawn_wheel_planes;
            }
        }
    }

    void RenderCollisionAreasOverlay()
    {
        if ((!g_State.show_labels && !g_State.draw_area_labels) || !g_State.last_camera.has_value() || g_State.pending_labels.empty())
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

    void RenderCollisionAreasWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 760.0f, 580.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Collision Areas"))
        {
            ImGui::End();
            return;
        }

        if (!Bridge::IsAvatarWorldActive())
        {
            ImGui::TextDisabled("Collision areas unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        const CollisionAreasOverview overview = Bridge::ReadCollisionAreasOverview();
        if (g_State.selected_area < 0 || g_State.selected_area >= overview.num_areas ||
            (g_State.follow_player_area && overview.active_local_area >= 0))
        {
            g_State.selected_area = (overview.active_local_area >= 0) ? overview.active_local_area : 0;
        }

        ImGui::SeparatorText("3D Local Collision Objects (Owned sim::CollisionObject List)");
        ImGui::Checkbox("Draw Local Collision Objects", &g_State.draw_local_objects);
        ImGui::SetItemTooltip("Renders the converted/owned sim::CollisionObjects registered in sim::CollisionManager (not raw FenceEntityDSG nodes)");
        ImGui::SameLine();
        color_checkbox("Draw Wheel Ground Planes", g_State.draw_wheel_ground_planes, IM_COL32(150, 255, 90, 240));
        ImGui::SetItemTooltip("Renders each vehicle wheel's PhysicsLocomotion::mTerrainIntersectCache[0..3] ground plane and normal");
        ImGui::SameLine();
        color_checkbox("Draw Area Labels", g_State.draw_area_labels, IM_COL32(85, 255, 165, 245));
        ImGui::SetItemTooltip("Draws a 3D world label for every active/allocated collision area showing its area #, owner, and object/fence counts");

        ImGui::Checkbox("3D Object Labels", &g_State.show_labels);
        ImGui::SameLine();
        ImGui::Checkbox("Depth Test (Z)", &g_State.depth_test);
        ImGui::SameLine();
        ImGui::Checkbox("Fill", &g_State.fill_quads);
        ImGui::SameLine();
        ImGui::Checkbox("Wireframe", &g_State.draw_wireframe);
        ImGui::SameLine();

        int scope_idx = static_cast<int>(g_State.draw_scope);
        ImGui::SetNextItemWidth(175.0f);
        if (ImGui::Combo("Draw Scope", &scope_idx, kDrawScopeLabels.data(), static_cast<int>(kDrawScopeLabels.size())))
        {
            g_State.draw_scope = static_cast<DrawScope>(scope_idx);
        }
        if (g_State.draw_scope == DrawScope::PlayerActiveArea || g_State.draw_scope == DrawScope::PlayerCharAndVeh)
        {
            ImGui::SameLine();
            ImGui::Checkbox("Include Cam Area", &g_State.include_camera_area);
        }
        ImGui::TextDisabled("AreasLbl: %d | Objs: %d (%d areas) | WheelGP: %d | Pins: %zu",
            g_State.drawn_area_labels,
            g_State.drawn_objects,
            g_State.drawn_areas,
            g_State.drawn_wheel_planes,
            g_State.pinned_ids.size());

        color_checkbox("Fence", g_State.role_filter.fence, role_color_u32(CollisionObjectRole::Fence));
        ImGui::SameLine();
        color_checkbox("GroundPlane", g_State.role_filter.ground_plane, role_color_u32(CollisionObjectRole::VehicleGroundPlane));
        ImGui::SameLine();
        color_checkbox("Static", g_State.role_filter.statics, role_color_u32(CollisionObjectRole::Static));
        ImGui::SameLine();
        color_checkbox("Moveable", g_State.role_filter.moveable, role_color_u32(CollisionObjectRole::Moveable));
        ImGui::SameLine();
        color_checkbox("Vehicle", g_State.role_filter.vehicle, role_color_u32(CollisionObjectRole::Vehicle));
        ImGui::SameLine();
        color_checkbox("Char", g_State.role_filter.character, role_color_u32(CollisionObjectRole::PlayerCharacter));
        ImGui::SameLine();
        color_checkbox("Other", g_State.role_filter.other, role_color_u32(CollisionObjectRole::CameraSphere));

        if (ImGui::TreeNode("Draw & Label Settings"))
        {
            ImGui::SliderFloat("Fill Opacity", &g_State.fill_opacity, 0.0f, 0.85f, "%.2f");
            ImGui::SliderFloat("Max Draw Distance", &g_State.max_draw_distance, 15.0f, 400.0f, "%.0f m");
            ImGui::Checkbox("Label: [area:#idx]", &g_State.label_include_index);
            ImGui::SameLine();
            ImGui::Checkbox("Label: (Role)", &g_State.label_include_role);
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear Pins"))
            {
                g_State.pinned_ids.clear();
                g_State.status_message = "Cleared all pinned objects";
            }
            ImGui::TreePop();
        }

        ImGui::SeparatorText("Collision Areas");
        ImGui::Text("Player: Char #%d | Veh #%d | Cam #%d | Active: #%d (%s)",
            overview.player_char_area,
            overview.player_vehicle_area,
            overview.player_camera_area,
            overview.active_local_area,
            overview.player_in_vehicle ? "In Car" : "On Foot");

        ImGui::Checkbox("Follow Player Area", &g_State.follow_player_area);
        ImGui::SameLine();
        ImGui::Checkbox("Show Free/Empty Areas", &g_State.show_empty_areas);
        ImGui::SameLine();
        if (ImGui::SmallButton("Player Active"))
        {
            if (overview.active_local_area >= 0)
            {
                g_State.selected_area = overview.active_local_area;
                g_State.follow_player_area = true;
            }
        }
        if (overview.player_char_area >= 0)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Char"))
            {
                g_State.follow_player_area = false;
                g_State.selected_area = overview.player_char_area;
            }
        }
        if (overview.player_vehicle_area >= 0)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Veh"))
            {
                g_State.follow_player_area = false;
                g_State.selected_area = overview.player_vehicle_area;
            }
        }
        if (overview.player_camera_area >= 0)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Cam"))
            {
                g_State.follow_player_area = false;
                g_State.selected_area = overview.player_camera_area;
            }
        }

        constexpr ImGuiTableFlags kTableFlags =
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersOuter |
            ImGuiTableFlags_BordersInnerV |
            ImGuiTableFlags_Resizable |
            ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_SizingStretchProp;

        if (ImGui::BeginTable("collision_areas_table", 7, kTableFlags, ImVec2{ 0.0f, 155.0f }))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Area", ImGuiTableColumnFlags_WidthFixed, 46.0f);
            ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 68.0f);
            ImGui::TableSetupColumn("Owner", ImGuiTableColumnFlags_WidthStretch, 1.5f);
            ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 86.0f);
            ImGui::TableSetupColumn("Objs", ImGuiTableColumnFlags_WidthFixed, 44.0f);
            ImGui::TableSetupColumn("Pairs", ImGuiTableColumnFlags_WidthFixed, 46.0f);
            ImGui::TableSetupColumn("Fences", ImGuiTableColumnFlags_WidthFixed, 54.0f);
            ImGui::TableHeadersRow();

            for (const CollisionAreaInfo& area : overview.areas)
            {
                if (!g_State.show_empty_areas && !area.allocated && area.object_count == 0)
                {
                    continue;
                }

                ImGui::PushID(area.area_index);
                ImGui::TableNextRow();

                const bool is_selected = (area.area_index == g_State.selected_area);
                const bool is_player_area = area.is_player_character || area.is_player_vehicle || area.is_player_camera;

                ImGui::TableNextColumn();
                const std::string area_lbl = std::format("#{}{}",
                    area.area_index,
                    (area.area_index == overview.active_local_area) ? "*" : "");
                if (ImGui::Selectable(area_lbl.c_str(), is_selected, ImGuiSelectableFlags_SpanAllColumns))
                {
                    g_State.follow_player_area = false;
                    g_State.selected_area = area.area_index;
                    g_State.selected_object_id = 0;
                }

                ImGui::TableNextColumn();
                const std::string_view slot_str = Bridge::CollisionAreaSlotKindToString(area.slot_kind);
                ImGui::TextUnformatted(slot_str.data(), slot_str.data() + slot_str.size());

                ImGui::TableNextColumn();
                if (!area.owner_label.empty())
                {
                    if (is_player_area)
                    {
                        ImGui::TextColored(ImVec4{ 0.45f, 1.0f, 0.55f, 1.0f }, "%s", area.owner_label.c_str());
                    }
                    else
                    {
                        ImGui::TextUnformatted(area.owner_label.c_str());
                    }
                }
                else
                {
                    ImGui::TextDisabled(area.allocated ? "<allocated>" : "<free>");
                }

                ImGui::TableNextColumn();
                if (area.active && area.cm_activated)
                {
                    ImGui::TextColored(ImVec4{ 0.40f, 0.95f, 0.55f, 1.0f }, "Active");
                }
                else if (area.allocated)
                {
                    ImGui::TextColored(ImVec4{ 1.00f, 0.78f, 0.30f, 1.0f }, "Alloc");
                }
                else
                {
                    ImGui::TextDisabled("Free");
                }

                ImGui::TableNextColumn();
                ImGui::Text("%d", area.object_count);

                ImGui::TableNextColumn();
                ImGui::Text("%d", area.pair_count);

                ImGui::TableNextColumn();
                ImGui::Text("%d", area.active_fence_pool_count);

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        render_wheel_ground_planes_section(overview);

        const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot();
        const std::vector<CollisionAreaObjectSnapshot> objects = Bridge::ReadCollisionAreaObjects(g_State.selected_area);

        ImGui::SeparatorText(std::format("Owned Objects in Area #{} ({} total)", g_State.selected_area, objects.size()).c_str());
        ImGui::SetNextItemWidth(240.0f);
        ImGui::InputTextWithHint("##col_area_search", "Filter object name or role...", g_State.search_text.data(), g_State.search_text.size());

        std::vector<const CollisionAreaObjectSnapshot*> filtered;
        filtered.reserve(objects.size());
        const std::string_view search_sv{ g_State.search_text.data() };
        for (const CollisionAreaObjectSnapshot& obj : objects)
        {
            if (!passes_role_filter(obj.role, g_State.role_filter))
            {
                continue;
            }
            if (!search_sv.empty() &&
                !contains_icase(obj.name, search_sv) &&
                !contains_icase(Bridge::CollisionObjectRoleToString(obj.role), search_sv))
            {
                continue;
            }
            filtered.push_back(&obj);
        }

        ImGui::SameLine();
        ImGui::TextDisabled("Showing %zu of %zu", filtered.size(), objects.size());

        const float obj_table_height = (g_State.selected_object_id != 0) ? 190.0f : -ImGui::GetFrameHeightWithSpacing() - 8.0f;
        if (ImGui::BeginTable("collision_area_objects_table", 7, kTableFlags, ImVec2{ 0.0f, obj_table_height }))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34.0f);
            ImGui::TableSetupColumn("Role", ImGuiTableColumnFlags_WidthFixed, 82.0f);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.5f);
            ImGui::TableSetupColumn("Vols", ImGuiTableColumnFlags_WidthFixed, 76.0f);
            ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            ImGui::TableSetupColumn("Flags", ImGuiTableColumnFlags_WidthFixed, 72.0f);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, 132.0f);
            ImGui::TableHeadersRow();

            for (const CollisionAreaObjectSnapshot* const ptr : filtered)
            {
                const CollisionAreaObjectSnapshot& obj = *ptr;
                const char* const name = obj.name.empty() ? "<unnamed>" : obj.name.c_str();
                const std::string_view role_str = Bridge::CollisionObjectRoleToString(obj.role);
                const bool selected = (g_State.selected_object_id == obj.id);
                const bool pinned = g_State.pinned_ids.contains(obj.id);

                ImGui::PushID(reinterpret_cast<const void*>(obj.id));
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                ImGui::Text("%d", obj.list_index);

                ImGui::TableNextColumn();
                ImGui::TextColored(role_color_ui(obj.role), "%.*s",
                    static_cast<int>(role_str.size()), role_str.data());

                ImGui::TableNextColumn();
                if (ImGui::Selectable(name, selected))
                {
                    g_State.selected_object_id = selected ? CollisionObjectId{ 0 } : obj.id;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    ImGui::SetTooltip("CO: %#x | SimState: %#x | AIRef: %d | Slot: %d\nPos: (%.2f, %.2f, %.2f)",
                        static_cast<unsigned>(obj.id),
                        static_cast<unsigned>(obj.sim_state_ptr),
                        obj.raw_ai_ref_index,
                        obj.fence_pool_slot,
                        obj.position.x, obj.position.y, obj.position.z);
                }

                ImGui::TableNextColumn();
                const std::string_view root_vol = obj.volumes.empty()
                    ? std::string_view{ "-" }
                    : Bridge::CollisionVolumeKindToString(obj.volumes.front().kind);
                ImGui::Text("%zu %.*s", obj.volumes.size(), static_cast<int>(root_vol.size()), root_vol.data());

                ImGui::TableNextColumn();
                if (avatar.has_value())
                {
                    ImGui::Text("%.1fm", distance_between(obj.position, avatar->position));
                }
                else
                {
                    ImGui::TextDisabled("--");
                }

                ImGui::TableNextColumn();
                ImGui::TextDisabled("%c%c%c%c",
                    obj.is_static ? 'S' : '-',
                    obj.is_manual_update ? 'M' : '-',
                    obj.auto_pair ? 'A' : '-',
                    obj.collision_enabled ? 'C' : '-');
                ImGui::SetItemTooltip("S=Static, M=ManualUpdate, A=AutoPair, C=CollisionEnabled");

                ImGui::TableNextColumn();
                if (ImGui::SmallButton(pinned ? "Unpin" : "Pin"))
                {
                    if (!g_State.pinned_ids.erase(obj.id))
                    {
                        g_State.pinned_ids.insert(obj.id);
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(obj.collision_enabled ? "ColOff" : "ColOn"))
                {
                    if (Bridge::SetCollisionAreaObjectCollisionEnabled(obj.area_index, obj.id, !obj.collision_enabled))
                    {
                        g_State.status_message = std::format("{} collision on '{}'", obj.collision_enabled ? "Disabled" : "Enabled", name);
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Goto"))
                {
                    const Vec3 dest{ obj.position.x, obj.position.y + 2.0f, obj.position.z };
                    const bool ok = Bridge::TeleportAvatar(dest, true);
                    g_State.status_message = ok
                        ? std::format("Teleported to '{}'", name)
                        : "Teleport failed";
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if (g_State.selected_object_id != 0)
        {
            const auto it = std::ranges::find_if(objects, [](const CollisionAreaObjectSnapshot& o) noexcept {
                return o.id == g_State.selected_object_id;
            });
            if (it != objects.end())
            {
                const CollisionAreaObjectSnapshot& obj = *it;
                ImGui::SeparatorText(std::format("Selected: {} (#{})",
                    obj.name.empty() ? "<unnamed>" : obj.name.c_str(),
                    obj.list_index).c_str());
                ImGui::Text("CO: %#x | SimState: %#x | AIRefIdx: %d | DefaultArea: %d | FenceSlot: %d",
                    static_cast<unsigned>(obj.id),
                    static_cast<unsigned>(obj.sim_state_ptr),
                    obj.raw_ai_ref_index,
                    obj.default_area,
                    obj.fence_pool_slot);

                bool col_on = obj.collision_enabled;
                if (ImGui::Checkbox("Collision Enabled", &col_on))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetCollisionAreaObjectCollisionEnabled(obj.area_index, obj.id, col_on);
                }
                ImGui::SameLine();
                bool ray_on = obj.raycast_enabled;
                if (ImGui::Checkbox("Raycast Enabled", &ray_on))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetCollisionAreaObjectRaycastEnabled(obj.area_index, obj.id, ray_on);
                }

                for (const CollisionVolumeSnapshot& vol : obj.volumes)
                {
                    const std::string_view vk = Bridge::CollisionVolumeKindToString(vol.kind);
                    if (vol.kind == CollisionVolumeKind::OBBox)
                    {
                        ImGui::Text("  Vol[%d] OBBox pos(%.2f, %.2f, %.2f) half(%.2f, %.2f, %.2f)",
                            vol.sub_index, vol.position.x, vol.position.y, vol.position.z,
                            vol.half_extents.x, vol.half_extents.y, vol.half_extents.z);
                    }
                    else if (vol.kind == CollisionVolumeKind::Wall)
                    {
                        ImGui::Text("  Vol[%d] Wall pos(%.2f, %.2f, %.2f) norm(%.2f, %.2f, %.2f)",
                            vol.sub_index, vol.position.x, vol.position.y, vol.position.z,
                            vol.axis_z.x, vol.axis_z.y, vol.axis_z.z);
                    }
                    else if (vol.kind == CollisionVolumeKind::Sphere)
                    {
                        ImGui::Text("  Vol[%d] Sphere pos(%.2f, %.2f, %.2f) r=%.2f",
                            vol.sub_index, vol.position.x, vol.position.y, vol.position.z, vol.sphere_radius);
                    }
                    else if (vol.kind == CollisionVolumeKind::Cylinder)
                    {
                        ImGui::Text("  Vol[%d] Cyl pos(%.2f, %.2f, %.2f) r=%.2f h=%.2f",
                            vol.sub_index, vol.position.x, vol.position.y, vol.position.z,
                            vol.cylinder_radius, vol.cylinder_half_length);
                    }
                    else
                    {
                        ImGui::Text("  Vol[%d] %.*s pos(%.2f, %.2f, %.2f) r=%.2f",
                            vol.sub_index, static_cast<int>(vk.size()), vk.data(),
                            vol.position.x, vol.position.y, vol.position.z, vol.sphere_radius);
                    }
                }
            }
            else
            {
                ImGui::TextDisabled("Selected object removed from area #%d", g_State.selected_area);
            }
        }

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
