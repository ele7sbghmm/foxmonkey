#include "ui/phys_window.h"
#include "bridge/avatar_bridge.h"
#include "bridge/phys_bridge.h"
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
        using Bridge::CollisionVolumeKind;
        using Bridge::CollisionVolumeSnapshot;
        using Bridge::PhysEntityDetail;
        using Bridge::PhysEntityId;
        using Bridge::PhysEntityKind;
        using Bridge::PhysEntitySummary;
        using Bridge::Vec3;

        constexpr std::size_t kSphereSegments = 20;
        constexpr std::size_t kCylinderSegments = 16;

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

        enum class ColumnId : ImGuiID
        {
            Kind = 0,
            Name = 1,
            Distance = 2,
            Radius = 3,
            Volumes = 4,
            Collision = 5,
            Actions = 6
        };

        enum class SubtypeFilter : int
        {
            All = 0,
            StaticPhys,
            InstStatPhys,
            DynaPhys,
            InstDynaPhys,
            Vehicle,
            Character
        };

        constexpr std::array<const char*, 7> kSubtypeLabels{
            "All",
            "StaticPhys",
            "InstStatPhys",
            "DynaPhys",
            "InstDynaPhys",
            "Vehicle",
            "Character"
        };

        struct PhysRow
        {
            PhysEntitySummary summary{};
            float distance_to_player = 0.0f;
            bool has_distance = false;
        };

        struct PendingLabel
        {
            Vec3 world_pos{};
            std::string text;
            ImU32 color = IM_COL32_WHITE;
        };

        struct PhysWindowState
        {
            bool include_static = true;
            bool include_dynamic = true;
            SubtypeFilter subtype_filter = SubtypeFilter::All;
            std::array<char, 64> search_text{};
            float max_list_distance = 120.0f;

            bool draw_inspected = true;
            bool draw_pinned = true;
            bool draw_all_filtered = false;
            bool depth_test = true;
            bool fill_quads = true;
            bool draw_wireframe = true;
            bool show_labels = true;
            float fill_opacity = 0.26f;
            float max_draw_distance = 160.0f;

            std::vector<PhysEntityId> open_inspectors;
            std::optional<PhysEntityId> focus_inspector;
            std::unordered_set<PhysEntityId> pinned_draw_ids;
            std::vector<PhysRow> table_rows;

            int drawn_entities = 0;
            std::string status_message = "Ready";
            std::optional<CameraSnapshot> last_camera;
            std::vector<PendingLabel> pending_labels;
        };

        PhysWindowState g_State;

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

        [[nodiscard]] constexpr ImU32 with_alpha(ImU32 color, std::uint8_t alpha) noexcept
        {
            return (color & 0x00FFFFFFu) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT);
        }

        [[nodiscard]] ImVec4 kind_ui_color(PhysEntityKind kind) noexcept
        {
            switch (kind)
            {
            case PhysEntityKind::StaticPhys:
                return ImVec4{ 0.55f, 0.78f, 1.00f, 1.0f };
            case PhysEntityKind::InstStatPhys:
                return ImVec4{ 0.35f, 0.90f, 0.96f, 1.0f };
            case PhysEntityKind::DynaPhys:
                return ImVec4{ 1.00f, 0.76f, 0.32f, 1.0f };
            case PhysEntityKind::InstDynaPhys:
                return ImVec4{ 1.00f, 0.54f, 0.28f, 1.0f };
            case PhysEntityKind::Vehicle:
                return ImVec4{ 0.98f, 0.42f, 0.72f, 1.0f };
            case PhysEntityKind::Character:
                return ImVec4{ 0.45f, 0.96f, 0.62f, 1.0f };
            default:
                return ImVec4{ 0.85f, 0.85f, 0.85f, 1.0f };
            }
        }

        [[nodiscard]] constexpr ImU32 entity_wire_color(const PhysEntitySummary& summary, bool highlighted) noexcept
        {
            if (highlighted)
            {
                return IM_COL32(255, 235, 70, 245);
            }

            switch (summary.kind)
            {
            case PhysEntityKind::StaticPhys:
                return IM_COL32(110, 185, 255, 220);
            case PhysEntityKind::InstStatPhys:
                return IM_COL32(70, 225, 245, 225);
            case PhysEntityKind::DynaPhys:
                return IM_COL32(255, 190, 65, 230);
            case PhysEntityKind::InstDynaPhys:
                return IM_COL32(255, 130, 60, 235);
            case PhysEntityKind::Vehicle:
                return IM_COL32(250, 95, 180, 235);
            case PhysEntityKind::Character:
                return IM_COL32(90, 245, 145, 235);
            default:
                return IM_COL32(210, 210, 210, 200);
            }
        }

        [[nodiscard]] bool matches_subtype_filter(PhysEntityKind kind, SubtypeFilter filter) noexcept
        {
            switch (filter)
            {
            case SubtypeFilter::All:
                return true;
            case SubtypeFilter::StaticPhys:
                return kind == PhysEntityKind::StaticPhys;
            case SubtypeFilter::InstStatPhys:
                return kind == PhysEntityKind::InstStatPhys;
            case SubtypeFilter::DynaPhys:
                return kind == PhysEntityKind::DynaPhys;
            case SubtypeFilter::InstDynaPhys:
                return kind == PhysEntityKind::InstDynaPhys;
            case SubtypeFilter::Vehicle:
                return kind == PhysEntityKind::Vehicle;
            case SubtypeFilter::Character:
                return kind == PhysEntityKind::Character;
            default:
                return true;
            }
        }

        void open_inspector(PhysEntityId id)
        {
            if (std::ranges::find(g_State.open_inspectors, id) == g_State.open_inspectors.end())
            {
                g_State.open_inspectors.push_back(id);
            }
            g_State.focus_inspector = id;
        }

        [[nodiscard]] bool is_inspector_open(PhysEntityId id) noexcept
        {
            return std::ranges::find(g_State.open_inspectors, id) != g_State.open_inspectors.end();
        }

        void toggle_pinned_draw(PhysEntityId id)
        {
            if (!g_State.pinned_draw_ids.erase(id))
            {
                g_State.pinned_draw_ids.insert(id);
            }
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
            const Vec3 n = normalize_or(normal, Vec3{ 0.0f, 0.0f, 1.0f });
            const Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
            const Vec3 u = normalize_or(cross_vec3(ref, n), Vec3{ 1.0f, 0.0f, 0.0f });
            const Vec3 v = normalize_or(cross_vec3(n, u), Vec3{ 0.0f, 1.0f, 0.0f });

            const float hx = (std::max)(box_size.x, 1.0f);
            const float hy = (std::max)(box_size.y, 1.0f);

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
                Debug3D::AddLine(to_debug3d(center), to_debug3d(add_vec3(center, scale_vec3(n, 1.5f))), wire_color);
            }
        }

        void submit_entity_volumes(const PhysEntityDetail& detail, ImU32 wire_color, std::uint8_t fill_alpha)
        {
            const std::size_t total = detail.volumes.size();
            bool submitted_any = false;

            for (const CollisionVolumeSnapshot& vol : detail.volumes)
            {
                if (!vol.visible)
                {
                    continue;
                }

                // Skip internal hierarchy wrapper BBoxes when leaf volumes exist to avoid clutter.
                if (vol.kind == CollisionVolumeKind::BBox && !vol.is_leaf && total > 1)
                {
                    continue;
                }

                submitted_any = true;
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

            if (!submitted_any)
            {
                const Vec3 center{
                    (detail.bbox_min.x + detail.bbox_max.x) * 0.5f,
                    (detail.bbox_min.y + detail.bbox_max.y) * 0.5f,
                    (detail.bbox_min.z + detail.bbox_max.z) * 0.5f
                };
                const Vec3 half{
                    (std::max)(std::abs(detail.bbox_max.x - detail.bbox_min.x) * 0.5f, 0.25f),
                    (std::max)(std::abs(detail.bbox_max.y - detail.bbox_min.y) * 0.5f, 0.25f),
                    (std::max)(std::abs(detail.bbox_max.z - detail.bbox_min.z) * 0.5f, 0.25f)
                };
                submit_oriented_box(
                    center,
                    Vec3{ 1.0f, 0.0f, 0.0f },
                    Vec3{ 0.0f, 1.0f, 0.0f },
                    Vec3{ 0.0f, 0.0f, 1.0f },
                    half,
                    wire_color,
                    g_State.fill_quads,
                    fill_alpha,
                    g_State.draw_wireframe);
            }
        }

        [[nodiscard]] int compare_rows(const PhysRow& lhs, const PhysRow& rhs, const ImGuiTableColumnSortSpecs& spec) noexcept
        {
            int delta = 0;
            switch (static_cast<ColumnId>(spec.ColumnUserID))
            {
            case ColumnId::Kind:
                delta = compare_icase(
                    Bridge::PhysEntityKindToString(lhs.summary.kind),
                    Bridge::PhysEntityKindToString(rhs.summary.kind));
                break;
            case ColumnId::Name:
                delta = compare_icase(lhs.summary.name, rhs.summary.name);
                break;
            case ColumnId::Distance:
                if (lhs.has_distance != rhs.has_distance)
                {
                    delta = lhs.has_distance ? -1 : 1;
                }
                else
                {
                    delta = (lhs.distance_to_player < rhs.distance_to_player)
                        ? -1
                        : ((lhs.distance_to_player > rhs.distance_to_player) ? 1 : 0);
                }
                break;
            case ColumnId::Radius:
                delta = (lhs.summary.bounding_radius < rhs.summary.bounding_radius)
                    ? -1
                    : ((lhs.summary.bounding_radius > rhs.summary.bounding_radius) ? 1 : 0);
                break;
            case ColumnId::Volumes:
                delta = (lhs.summary.volume_count < rhs.summary.volume_count)
                    ? -1
                    : ((lhs.summary.volume_count > rhs.summary.volume_count) ? 1 : 0);
                break;
            case ColumnId::Collision:
                delta = (lhs.summary.collision_enabled == rhs.summary.collision_enabled)
                    ? 0
                    : (lhs.summary.collision_enabled ? -1 : 1);
                break;
            case ColumnId::Actions:
            default:
                delta = 0;
                break;
            }

            if (delta == 0)
            {
                delta = (lhs.summary.id < rhs.summary.id) ? -1 : ((lhs.summary.id > rhs.summary.id) ? 1 : 0);
            }

            return (spec.SortDirection == ImGuiSortDirection_Descending) ? -delta : delta;
        }

        void sort_rows(std::vector<PhysRow>& rows, const ImGuiTableSortSpecs* sort_specs)
        {
            if (sort_specs == nullptr || sort_specs->SpecsCount <= 0)
            {
                return;
            }

            std::ranges::sort(rows, [sort_specs](const PhysRow& lhs, const PhysRow& rhs) noexcept {
                for (int i = 0; i < sort_specs->SpecsCount; ++i)
                {
                    const int cmp = compare_rows(lhs, rhs, sort_specs->Specs[i]);
                    if (cmp != 0)
                    {
                        return cmp < 0;
                    }
                }
                return lhs.summary.id < rhs.summary.id;
            });
        }

        void render_single_inspector(PhysEntityId id, bool& keep_open)
        {
            const std::optional<PhysEntityDetail> detail = Bridge::ReadPhysEntityDetail(id);
            const char* const raw_name = (detail.has_value() && !detail->summary.name.empty())
                ? detail->summary.name.c_str()
                : "<unloaded>";

            const std::string title = std::format("Phys: {}###phys_entity_{:#x}", raw_name, id);
            ImGui::SetNextWindowSize(ImVec2{ 410.0f, 0.0f }, ImGuiCond_FirstUseEver);
            if (g_State.focus_inspector == id)
            {
                ImGui::SetNextWindowFocus();
                g_State.focus_inspector.reset();
            }

            if (!ImGui::Begin(title.c_str(), &keep_open))
            {
                ImGui::End();
                return;
            }

            if (!detail.has_value())
            {
                ImGui::TextDisabled("Entity is no longer loaded in WorldScene.");
                if (ImGui::Button("Unpin Draw"))
                {
                    g_State.pinned_draw_ids.erase(id);
                }
                ImGui::End();
                return;
            }

            const PhysEntitySummary& summary = detail->summary;
            const std::string_view kind_str = Bridge::PhysEntityKindToString(summary.kind);

            ImGui::TextColored(kind_ui_color(summary.kind), "%.*s",
                static_cast<int>(kind_str.size()), kind_str.data());
            ImGui::SameLine();
            ImGui::TextDisabled("| Ptr %#x | Scale %.2f", static_cast<std::uint32_t>(summary.id), detail->sim_scale);

            bool pinned = g_State.pinned_draw_ids.contains(id);
            if (ImGui::Checkbox("Pin 3D Draw", &pinned))
            {
                toggle_pinned_draw(id);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Goto"))
            {
                const Vec3 dest{ summary.position.x, summary.position.y + 2.0f, summary.position.z };
                const bool ok = Bridge::TeleportAvatar(dest, true);
                g_State.status_message = ok
                    ? std::format("Teleported to '{}'", raw_name)
                    : "Teleport failed";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Bring Here"))
            {
                if (const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot(); avatar.has_value())
                {
                    const Vec3 dest{
                        avatar->position.x + avatar->heading.x * 3.5f,
                        avatar->position.y + 1.0f,
                        avatar->position.z + avatar->heading.z * 3.5f
                    };
                    const bool ok = Bridge::SetPhysEntityPosition(id, dest);
                    g_State.status_message = ok
                        ? std::format("Moved '{}' in front of player", raw_name)
                        : "Move failed";
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy Pos"))
            {
                const std::string coords = std::format("{:.2f}, {:.2f}, {:.2f}",
                    summary.position.x, summary.position.y, summary.position.z);
                ImGui::SetClipboardText(coords.c_str());
                g_State.status_message = std::format("Copied position for '{}': {}", raw_name, coords);
            }

            ImGui::SeparatorText("Transform & Physics");
            std::array<float, 3> pos_edit{ summary.position.x, summary.position.y, summary.position.z };
            if (ImGui::DragFloat3("Position", pos_edit.data(), 0.1f, -5000.0f, 5000.0f, "%.2f"))
            {
                const bool ok = Bridge::SetPhysEntityPosition(id, Vec3{ pos_edit[0], pos_edit[1], pos_edit[2] });
                if (!ok)
                {
                    g_State.status_message = "Failed to move entity";
                }
            }

            ImGui::Text("BBox Min: (%.2f, %.2f, %.2f) | Max: (%.2f, %.2f, %.2f)",
                detail->bbox_min.x, detail->bbox_min.y, detail->bbox_min.z,
                detail->bbox_max.x, detail->bbox_max.y, detail->bbox_max.z);
            ImGui::Text("Bounding Radius: %.2f m", summary.bounding_radius);

            bool col_enabled = summary.collision_enabled;
            if (ImGui::Checkbox("Collision Enabled", &col_enabled))
            {
                [[maybe_unused]] const bool ok = Bridge::SetPhysCollisionEnabled(id, col_enabled);
            }
            ImGui::SameLine();
            bool ray_enabled = detail->raycast_enabled;
            if (ImGui::Checkbox("Raycast Enabled", &ray_enabled))
            {
                [[maybe_unused]] const bool ok = Bridge::SetPhysRaycastEnabled(id, ray_enabled);
            }

            if (summary.is_dynamic)
            {
                ImGui::Text("LinVel: (%.2f, %.2f, %.2f) | %s",
                    detail->linear_velocity.x, detail->linear_velocity.y, detail->linear_velocity.z,
                    summary.at_rest ? "At Rest" : "Active");
                ImGui::Text("AngVel: (%.2f, %.2f, %.2f) | Ctrl: %s",
                    detail->angular_velocity.x, detail->angular_velocity.y, detail->angular_velocity.z,
                    detail->sim_controlled ? "Sim" : "AI");

                if (ImGui::SmallButton("Zero Vel"))
                {
                    [[maybe_unused]] const bool ok = Bridge::ResetPhysVelocities(id);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Launch +Y"))
                {
                    [[maybe_unused]] const bool ok = Bridge::ApplyPhysImpulse(id, Vec3{ 0.0f, 1.0f, 0.0f }, 800.0f);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Push Fwd"))
                {
                    Vec3 dir{ 0.0f, 0.25f, 1.0f };
                    if (const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot(); avatar.has_value())
                    {
                        dir = Vec3{ avatar->heading.x, 0.2f, avatar->heading.z };
                    }
                    [[maybe_unused]] const bool ok = Bridge::ApplyPhysImpulse(id, dir, 900.0f);
                }
                if (detail->can_break)
                {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Break"))
                    {
                        const bool broke = Bridge::BreakPhysEntity(id);
                        g_State.status_message = broke
                            ? std::format("Broke '{}'", raw_name)
                            : std::format("'{}' has no break animation", raw_name);
                    }
                }
            }

            ImGui::SeparatorText("Collision Volumes");
            if (detail->volumes.empty())
            {
                ImGui::TextDisabled("No collision volumes on this entity.");
            }
            else
            {
                for (const CollisionVolumeSnapshot& vol : detail->volumes)
                {
                    const std::string_view vkind = Bridge::CollisionVolumeKindToString(vol.kind);
                    ImGui::PushID(vol.sub_index);

                    const ImGuiTreeNodeFlags node_flags = (vol.is_leaf || detail->volumes.size() == 1)
                        ? ImGuiTreeNodeFlags_DefaultOpen
                        : ImGuiTreeNodeFlags_None;

                    const std::string node_label = std::format("[{}] {} (depth {}){}",
                        vol.sub_index, vkind, vol.depth, vol.visible ? "" : " [Hidden]");

                    if (ImGui::TreeNodeEx("##vol_node", node_flags, "%s", node_label.c_str()))
                    {
                        ImGui::TextDisabled("World Pos: (%.2f, %.2f, %.2f) | Bounding r: %.2f m",
                            vol.position.x, vol.position.y, vol.position.z, vol.sphere_radius);

                        if (vol.kind == CollisionVolumeKind::Sphere)
                        {
                            float radius = vol.sphere_radius;
                            if (ImGui::DragFloat("Radius", &radius, 0.05f, 0.05f, 200.0f, "%.2f m"))
                            {
                                [[maybe_unused]] const bool ok = Bridge::SetVolumeRadius(id, vol.sub_index, radius);
                            }
                        }
                        else if (vol.kind == CollisionVolumeKind::Cylinder)
                        {
                            float radius = vol.cylinder_radius;
                            if (ImGui::DragFloat("Radius", &radius, 0.05f, 0.05f, 200.0f, "%.2f m"))
                            {
                                [[maybe_unused]] const bool ok = Bridge::SetVolumeRadius(id, vol.sub_index, radius);
                            }

                            float half_len = vol.cylinder_half_length;
                            if (ImGui::DragFloat("Half Length", &half_len, 0.05f, 0.05f, 200.0f, "%.2f m"))
                            {
                                [[maybe_unused]] const bool ok = Bridge::SetCylinderHalfLength(id, vol.sub_index, half_len);
                            }
                        }
                        else if (vol.kind == CollisionVolumeKind::OBBox)
                        {
                            std::array<float, 3> ext{ vol.half_extents.x, vol.half_extents.y, vol.half_extents.z };
                            if (ImGui::DragFloat3("Half Extents", ext.data(), 0.05f, 0.05f, 200.0f, "%.2f m"))
                            {
                                [[maybe_unused]] const bool ok = Bridge::SetOBBoxHalfExtents(
                                    id, vol.sub_index, Vec3{ ext[0], ext[1], ext[2] });
                            }
                        }
                        else
                        {
                            ImGui::TextDisabled("BoxSize: (%.2f, %.2f, %.2f)",
                                vol.box_size.x, vol.box_size.y, vol.box_size.z);
                        }

                        if (ImGui::SmallButton("0.5x"))
                        {
                            [[maybe_unused]] const bool ok = Bridge::ScaleCollisionVolume(id, vol.sub_index, 0.5f);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("1.25x"))
                        {
                            [[maybe_unused]] const bool ok = Bridge::ScaleCollisionVolume(id, vol.sub_index, 1.25f);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("2.0x"))
                        {
                            [[maybe_unused]] const bool ok = Bridge::ScaleCollisionVolume(id, vol.sub_index, 2.0f);
                        }

                        ImGui::TreePop();
                    }

                    ImGui::PopID();
                }
            }

            ImGui::End();
        }
    }

    void RenderPhys3D()
    {
        g_State.drawn_entities = 0;
        g_State.last_camera.reset();
        g_State.pending_labels.clear();

        if (!Bridge::IsAvatarWorldActive())
        {
            return;
        }

        const bool want_inspected = g_State.draw_inspected && !g_State.open_inspectors.empty();
        const bool want_pinned = g_State.draw_pinned && !g_State.pinned_draw_ids.empty();
        if (!want_inspected && !want_pinned && !g_State.draw_all_filtered)
        {
            return;
        }

        const std::optional<CameraSnapshot> cam = Bridge::ReadActiveCamera();
        if (!cam.has_value() || cam->fov_rad <= 0.01f)
        {
            return;
        }

        std::unordered_set<PhysEntityId> targets;
        targets.reserve(g_State.open_inspectors.size() + g_State.pinned_draw_ids.size() + (g_State.draw_all_filtered ? g_State.table_rows.size() : 0));

        if (want_inspected)
        {
            for (const PhysEntityId id : g_State.open_inspectors)
            {
                targets.insert(id);
            }
        }
        if (want_pinned)
        {
            for (const PhysEntityId id : g_State.pinned_draw_ids)
            {
                targets.insert(id);
            }
        }
        if (g_State.draw_all_filtered)
        {
            for (const PhysRow& row : g_State.table_rows)
            {
                targets.insert(row.summary.id);
            }
        }

        if (targets.empty())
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
        const auto fill_alpha = static_cast<std::uint8_t>(std::clamp(g_State.fill_opacity, 0.0f, 1.0f) * 255.0f);

        for (const PhysEntityId id : targets)
        {
            const std::optional<PhysEntityDetail> detail = Bridge::ReadPhysEntityDetail(id);
            if (!detail.has_value())
            {
                continue;
            }

            const PhysEntitySummary& summary = detail->summary;
            const float dist = distance_between(summary.position, cam->world_position);
            const bool is_pinned_or_open = is_inspector_open(id) || g_State.pinned_draw_ids.contains(id);
            if (!is_pinned_or_open && dist > g_State.max_draw_distance)
            {
                continue;
            }

            const Vec3 center_cam = to_camera_space(*cam, summary.position);
            if (center_cam.z + (std::max)(summary.bounding_radius, 1.0f) < z_clip)
            {
                continue;
            }

            const bool highlighted = is_inspector_open(id);
            const ImU32 color = entity_wire_color(summary, highlighted);

            submit_entity_volumes(*detail, color, fill_alpha);

            if (g_State.show_labels && center_cam.z >= z_clip)
            {
                const char* const name = summary.name.empty() ? "<unnamed>" : summary.name.c_str();
                const std::string_view kind_str = Bridge::PhysEntityKindToString(summary.kind);
                g_State.pending_labels.push_back(PendingLabel{
                    .world_pos = summary.position,
                    .text = std::format("{}: {} ({:.1f}m)", kind_str, name, dist),
                    .color = color,
                });
            }

            ++g_State.drawn_entities;
        }
    }

    void RenderPhysOverlay()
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
            draw_list->AddRectFilled(pill_min, pill_max, IM_COL32(12, 14, 18, 195), 3.0f);
            draw_list->AddText(ImVec2{ pill_min.x + 4.0f, pill_min.y + 1.0f }, lbl.color, lbl.text.c_str());
        }
    }

    void RenderPhysWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 720.0f, 520.0f }, ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Physics Entities"))
        {
            if (!Bridge::IsAvatarWorldActive())
            {
                ImGui::TextDisabled("Physics entities unavailable (enter gameplay first)");
            }
            else
            {
                ImGui::SeparatorText("3D Visualization (Batched)");
                ImGui::Checkbox("Draw Inspected", &g_State.draw_inspected);
                ImGui::SameLine();
                ImGui::Checkbox("Draw Pinned", &g_State.draw_pinned);
                ImGui::SameLine();
                ImGui::Checkbox("Draw All Filtered", &g_State.draw_all_filtered);
                ImGui::SameLine();
                ImGui::Checkbox("Depth Test (Z)", &g_State.depth_test);

                ImGui::Checkbox("Fill Quads", &g_State.fill_quads);
                ImGui::SameLine();
                ImGui::Checkbox("Wireframe", &g_State.draw_wireframe);
                ImGui::SameLine();
                ImGui::Checkbox("Labels", &g_State.show_labels);
                ImGui::SameLine();
                ImGui::TextDisabled("| Open: %zu | Pinned: %zu",
                    g_State.open_inspectors.size(), g_State.pinned_draw_ids.size());

                if (!g_State.fill_quads)
                {
                    ImGui::BeginDisabled();
                }
                ImGui::SetNextItemWidth(220.0f);
                ImGui::SliderFloat("Fill Opacity", &g_State.fill_opacity, 0.05f, 0.85f, "%.2f");
                if (!g_State.fill_quads)
                {
                    ImGui::EndDisabled();
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(220.0f);
                ImGui::SliderFloat("Max Draw Dist", &g_State.max_draw_distance, 15.0f, 400.0f, "%.0f m");

                const Debug3D::BatchStats stats = Debug3D::LastFrameStats();
                ImGui::TextDisabled("Drawing %d entity(s) | Global 3D batch: %d tris, %d lines (%d DX8 calls)",
                    g_State.drawn_entities, stats.triangle_count, stats.line_count, stats.draw_calls);

                ImGui::SeparatorText("World Scene Entities");
                const std::vector<PhysEntitySummary> all_entities =
                    Bridge::ReadAllPhysEntities(g_State.include_static, g_State.include_dynamic);
                const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot();
                const std::string_view query{ g_State.search_text.data() };

                g_State.table_rows.clear();
                g_State.table_rows.reserve(all_entities.size());

                for (const PhysEntitySummary& summary : all_entities)
                {
                    if (!matches_subtype_filter(summary.kind, g_State.subtype_filter))
                    {
                        continue;
                    }

                    const float dist = avatar.has_value()
                        ? distance_between(summary.position, avatar->position)
                        : 0.0f;
                    if (avatar.has_value() && g_State.max_list_distance > 0.0f && dist > g_State.max_list_distance)
                    {
                        continue;
                    }

                    const std::string_view kind_str = Bridge::PhysEntityKindToString(summary.kind);
                    if (!contains_icase(summary.name, query) && !contains_icase(kind_str, query))
                    {
                        continue;
                    }

                    g_State.table_rows.push_back(PhysRow{ summary, dist, avatar.has_value() });
                }

                ImGui::Checkbox("Static", &g_State.include_static);
                ImGui::SameLine();
                ImGui::Checkbox("Dynamic", &g_State.include_dynamic);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(135.0f);
                int subtype_idx = static_cast<int>(g_State.subtype_filter);
                if (ImGui::Combo("##phys_subtype", &subtype_idx, kSubtypeLabels.data(), static_cast<int>(kSubtypeLabels.size())))
                {
                    g_State.subtype_filter = static_cast<SubtypeFilter>(subtype_idx);
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(170.0f);
                ImGui::InputTextWithHint("##phys_filter", "Search name/kind...", g_State.search_text.data(), g_State.search_text.size());
                if (g_State.search_text[0] != '\0')
                {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear"))
                    {
                        g_State.search_text[0] = '\0';
                    }
                }

                ImGui::SetNextItemWidth(220.0f);
                ImGui::SliderFloat("Max List Dist (0=All)", &g_State.max_list_distance, 0.0f, 500.0f, "%.0f m");
                ImGui::SameLine();
                ImGui::TextDisabled("Showing %zu / %zu", g_State.table_rows.size(), all_entities.size());
                if (!g_State.open_inspectors.empty())
                {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Close Inspectors"))
                    {
                        g_State.open_inspectors.clear();
                    }
                }

                constexpr ImGuiTableFlags kTableFlags =
                    ImGuiTableFlags_Resizable |
                    ImGuiTableFlags_Reorderable |
                    ImGuiTableFlags_Hideable |
                    ImGuiTableFlags_Sortable |
                    ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_BordersOuter |
                    ImGuiTableFlags_BordersV |
                    ImGuiTableFlags_ScrollY |
                    ImGuiTableFlags_SizingStretchProp;

                const float footer_reserve = ImGui::GetFrameHeightWithSpacing() + 4.0f;
                if (ImGui::BeginTable("phys_entities_table", 7, kTableFlags, ImVec2{ 0.0f, -footer_reserve }))
                {
                    ImGui::TableSetupScrollFreeze(0, 1);
                    ImGui::TableSetupColumn("Kind",
                        ImGuiTableColumnFlags_WidthFixed,
                        92.0f, static_cast<ImGuiID>(ColumnId::Kind));
                    ImGui::TableSetupColumn("Name",
                        ImGuiTableColumnFlags_WidthStretch,
                        1.5f, static_cast<ImGuiID>(ColumnId::Name));
                    ImGui::TableSetupColumn("Dist",
                        ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortAscending,
                        66.0f, static_cast<ImGuiID>(ColumnId::Distance));
                    ImGui::TableSetupColumn("Radius",
                        ImGuiTableColumnFlags_WidthFixed,
                        62.0f, static_cast<ImGuiID>(ColumnId::Radius));
                    ImGui::TableSetupColumn("Vols",
                        ImGuiTableColumnFlags_WidthFixed,
                        40.0f, static_cast<ImGuiID>(ColumnId::Volumes));
                    ImGui::TableSetupColumn("Col",
                        ImGuiTableColumnFlags_WidthFixed,
                        40.0f, static_cast<ImGuiID>(ColumnId::Collision));
                    ImGui::TableSetupColumn("Actions",
                        ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort,
                        152.0f, static_cast<ImGuiID>(ColumnId::Actions));
                    ImGui::TableHeadersRow();

                    if (ImGuiTableSortSpecs* const sort_specs = ImGui::TableGetSortSpecs())
                    {
                        sort_rows(g_State.table_rows, sort_specs);
                        sort_specs->SpecsDirty = false;
                    }

                    for (const PhysRow& row : g_State.table_rows)
                    {
                        const PhysEntitySummary& summary = row.summary;
                        const std::string_view kind_str = Bridge::PhysEntityKindToString(summary.kind);
                        const char* const name = summary.name.empty() ? "<unnamed>" : summary.name.c_str();
                        const bool open = is_inspector_open(summary.id);
                        const bool pinned = g_State.pinned_draw_ids.contains(summary.id);

                        ImGui::PushID(reinterpret_cast<const void*>(summary.id));
                        ImGui::TableNextRow();

                        ImGui::TableNextColumn();
                        ImGui::TextColored(kind_ui_color(summary.kind), "%.*s",
                            static_cast<int>(kind_str.size()), kind_str.data());

                        ImGui::TableNextColumn();
                        ImGui::Selectable(name, open, ImGuiSelectableFlags_AllowDoubleClick);
                        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        {
                            open_inspector(summary.id);
                            g_State.status_message = std::format("Opened inspector for '{}'", name);
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                        {
                            ImGui::SetTooltip("Double-click or click Inspect to open window\nPos: (%.1f, %.1f, %.1f)",
                                summary.position.x, summary.position.y, summary.position.z);
                        }

                        ImGui::TableNextColumn();
                        if (row.has_distance)
                        {
                            ImGui::Text("%.1f m", row.distance_to_player);
                        }
                        else
                        {
                            ImGui::TextDisabled("--");
                        }

                        ImGui::TableNextColumn();
                        ImGui::Text("%.2f", summary.bounding_radius);

                        ImGui::TableNextColumn();
                        ImGui::Text("%d", summary.volume_count);

                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("%s", summary.collision_enabled ? "On" : "Off");

                        ImGui::TableNextColumn();
                        if (ImGui::SmallButton(open ? "Focus" : "Inspect"))
                        {
                            open_inspector(summary.id);
                            g_State.status_message = std::format("Opened inspector for '{}'", name);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton(pinned ? "Unpin" : "Draw"))
                        {
                            toggle_pinned_draw(summary.id);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Goto"))
                        {
                            const Vec3 dest{ summary.position.x, summary.position.y + 2.0f, summary.position.z };
                            const bool ok = Bridge::TeleportAvatar(dest, true);
                            g_State.status_message = ok
                                ? std::format("Teleported to '{}'", name)
                                : "Teleport failed";
                        }

                        ImGui::PopID();
                    }

                    ImGui::EndTable();
                }

                ImGui::Separator();
                ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());
            }
        }
        ImGui::End();

        if (!Bridge::IsAvatarWorldActive())
        {
            return;
        }

        const std::vector<PhysEntityId> active_ids = g_State.open_inspectors;
        for (const PhysEntityId id : active_ids)
        {
            bool keep_open = true;
            render_single_inspector(id, keep_open);
            if (!keep_open)
            {
                std::erase(g_State.open_inspectors, id);
            }
        }
    }
}
