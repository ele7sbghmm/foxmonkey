#include "ui/triggers_window.h"
#include "bridge/avatar_bridge.h"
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
#include <utility>
#include <vector>

namespace Srr2Tools::UI
{
    namespace
    {
        namespace Debug3D = Srr2ImGui::Debug3D;

        using Bridge::AvatarSnapshot;
        using Bridge::CameraSnapshot;
        using Bridge::TriggerKind;
        using Bridge::TriggerShape;
        using Bridge::TriggerSnapshot;
        using Bridge::Vec3;

        constexpr std::size_t kCircleSegments = 20;

        struct TrigSample
        {
            float cos_a;
            float sin_a;
        };

        [[nodiscard]] const std::array<TrigSample, kCircleSegments>& circle_lut() noexcept
        {
            static const std::array<TrigSample, kCircleSegments> lut = []() {
                std::array<TrigSample, kCircleSegments> table{};
                constexpr float kStep = (2.0f * std::numbers::pi_v<float>) / static_cast<float>(kCircleSegments);
                for (std::size_t i = 0; i < kCircleSegments; ++i)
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
            Index = 0,
            Kind = 1,
            Label = 2,
            Shape = 3,
            Distance = 4,
            State = 5,
            Actions = 6
        };

        enum class KindFilter : int
        {
            All = 0,
            TalkTo,
            BonusTalk,
            AmbientTalk,
            Death,
            ActionButton,
            Checkpoint,
            Interior,
            Other
        };

        constexpr std::array<const char*, 9> kKindFilterLabels{
            "All",
            "TalkTo",
            "BonusTalk",
            "AmbientTalk",
            "Death",
            "ActionButton",
            "Checkpoint",
            "Interior",
            "Other"
        };

        struct TriggerRow
        {
            TriggerSnapshot data;
            int source_index = 0;
            float distance_to_player = 0.0f;
            bool has_distance = false;
        };

        struct TriggersWindowState
        {
            bool draw_talk_triggers = true;
            bool draw_bonus_triggers = true;
            bool draw_death_triggers = true;
            bool draw_ambient_triggers = false;
            bool draw_action_triggers = false;
            bool draw_checkpoint_triggers = false;
            bool draw_interior_triggers = false;
            bool draw_other_triggers = false;

            bool depth_test = true;
            bool fill_box_quads = true;
            bool draw_wireframe = true;
            bool show_labels = true;
            bool active_only = true;
            float box_fill_opacity = 0.28f;
            float max_draw_distance = 180.0f;

            std::array<char, 64> search_text{};
            KindFilter kind_filter = KindFilter::All;
            int drawn_triggers = 0;
            std::string status_message = "Ready";
            std::vector<TriggerRow> table_rows;
        };

        TriggersWindowState g_State;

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

        [[nodiscard]] float distance_between(const Vec3& a, const Vec3& b) noexcept
        {
            const float dx = a.x - b.x;
            const float dy = a.y - b.y;
            const float dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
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

        [[nodiscard]] constexpr ImU32 trigger_wire_color(const TriggerSnapshot& trig) noexcept
        {
            if (trig.player_inside)
            {
                return IM_COL32(80, 255, 110, 250);
            }

            switch (trig.kind)
            {
            case TriggerKind::Death:
                return IM_COL32(255, 45, 45, 240);
            case TriggerKind::TalkTo:
                return IM_COL32(255, 215, 40, 235);
            case TriggerKind::BonusTalk:
                return IM_COL32(70, 230, 255, 225);
            case TriggerKind::AmbientTalk:
                return IM_COL32(130, 240, 120, 190);
            case TriggerKind::ActionButton:
                return IM_COL32(205, 130, 255, 200);
            case TriggerKind::Checkpoint:
                return IM_COL32(255, 145, 40, 210);
            case TriggerKind::Interior:
                return IM_COL32(60, 210, 190, 200);
            case TriggerKind::Other:
            default:
                return IM_COL32(165, 190, 220, 160);
            }
        }

        [[nodiscard]] ImVec4 kind_ui_color(TriggerKind kind) noexcept
        {
            switch (kind)
            {
            case TriggerKind::Death:
                return ImVec4{ 1.00f, 0.28f, 0.28f, 1.0f };
            case TriggerKind::TalkTo:
                return ImVec4{ 1.00f, 0.84f, 0.25f, 1.0f };
            case TriggerKind::BonusTalk:
                return ImVec4{ 0.35f, 0.90f, 1.00f, 1.0f };
            case TriggerKind::AmbientTalk:
                return ImVec4{ 0.52f, 0.94f, 0.48f, 1.0f };
            case TriggerKind::ActionButton:
                return ImVec4{ 0.80f, 0.55f, 1.00f, 1.0f };
            case TriggerKind::Checkpoint:
                return ImVec4{ 1.00f, 0.60f, 0.22f, 1.0f };
            case TriggerKind::Interior:
                return ImVec4{ 0.30f, 0.85f, 0.78f, 1.0f };
            case TriggerKind::Other:
            default:
                return ImVec4{ 0.70f, 0.78f, 0.88f, 1.0f };
            }
        }

        [[nodiscard]] bool should_draw_trigger(const TriggerSnapshot& trig) noexcept
        {
            if (g_State.active_only && !trig.active)
            {
                return false;
            }

            switch (trig.kind)
            {
            case TriggerKind::TalkTo:
                return g_State.draw_talk_triggers;
            case TriggerKind::BonusTalk:
                return g_State.draw_bonus_triggers;
            case TriggerKind::Death:
                return g_State.draw_death_triggers;
            case TriggerKind::AmbientTalk:
                return g_State.draw_ambient_triggers;
            case TriggerKind::ActionButton:
                return g_State.draw_action_triggers;
            case TriggerKind::Checkpoint:
                return g_State.draw_checkpoint_triggers;
            case TriggerKind::Interior:
                return g_State.draw_interior_triggers;
            case TriggerKind::Other:
            default:
                return g_State.draw_other_triggers;
            }
        }

        [[nodiscard]] bool matches_kind_filter(TriggerKind kind, KindFilter filter) noexcept
        {
            switch (filter)
            {
            case KindFilter::All:
                return true;
            case KindFilter::TalkTo:
                return kind == TriggerKind::TalkTo;
            case KindFilter::BonusTalk:
                return kind == TriggerKind::BonusTalk;
            case KindFilter::AmbientTalk:
                return kind == TriggerKind::AmbientTalk;
            case KindFilter::Death:
                return kind == TriggerKind::Death;
            case KindFilter::ActionButton:
                return kind == TriggerKind::ActionButton;
            case KindFilter::Checkpoint:
                return kind == TriggerKind::Checkpoint;
            case KindFilter::Interior:
                return kind == TriggerKind::Interior;
            case KindFilter::Other:
                return kind == TriggerKind::Other;
            default:
                return true;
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

        void submit_sphere_rings(const Vec3& center, float radius, ImU32 color)
        {
            const auto& lut = circle_lut();

            auto emit_ring = [&](const Vec3& u_axis, const Vec3& v_axis) {
                std::array<Debug3D::Vec3, kCircleSegments> pts{};
                for (std::size_t i = 0; i < kCircleSegments; ++i)
                {
                    pts[i] = Debug3D::Vec3{
                        center.x + radius * (u_axis.x * lut[i].cos_a + v_axis.x * lut[i].sin_a),
                        center.y + radius * (u_axis.y * lut[i].cos_a + v_axis.y * lut[i].sin_a),
                        center.z + radius * (u_axis.z * lut[i].cos_a + v_axis.z * lut[i].sin_a)
                    };
                }
                for (std::size_t i = 0; i < kCircleSegments; ++i)
                {
                    const std::size_t next = (i + 1) % kCircleSegments;
                    Debug3D::AddLine(pts[i], pts[next], color);
                }
            };

            emit_ring(Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f });
            emit_ring(Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f });
            emit_ring(Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 1.0f, 0.0f });
        }

        void submit_box(const TriggerSnapshot& trig, ImU32 wire_color, bool emit_fill, std::uint8_t fill_alpha, bool emit_wire)
        {
            const Vec3 ex = scale_vec3(trig.axis_x, trig.extents.x);
            const Vec3 ey = scale_vec3(trig.axis_y, trig.extents.y);
            const Vec3 ez = scale_vec3(trig.axis_z, trig.extents.z);

            std::array<Debug3D::Vec3, 8> corners{};
            for (int i = 0; i < 8; ++i)
            {
                const float sx = (i & 1) ? 1.0f : -1.0f;
                const float sy = (i & 2) ? 1.0f : -1.0f;
                const float sz = (i & 4) ? 1.0f : -1.0f;
                corners[static_cast<std::size_t>(i)] = to_debug3d(add_vec3(
                    trig.position,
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

        [[nodiscard]] std::string_view shape_label(const TriggerSnapshot& trig) noexcept
        {
            return (trig.shape == TriggerShape::Sphere) ? "Sphere" : "Box";
        }

        [[nodiscard]] std::string_view state_label(const TriggerSnapshot& trig) noexcept
        {
            if (trig.player_inside)
            {
                return "Inside";
            }
            return trig.active ? "Active" : "Off";
        }

        [[nodiscard]] int compare_rows(const TriggerRow& lhs, const TriggerRow& rhs, const ImGuiTableColumnSortSpecs& spec) noexcept
        {
            int delta = 0;
            switch (static_cast<ColumnId>(spec.ColumnUserID))
            {
            case ColumnId::Index:
                delta = (lhs.source_index < rhs.source_index) ? -1 : ((lhs.source_index > rhs.source_index) ? 1 : 0);
                break;
            case ColumnId::Kind:
                delta = compare_icase(Bridge::TriggerKindToString(lhs.data.kind), Bridge::TriggerKindToString(rhs.data.kind));
                break;
            case ColumnId::Label:
                delta = compare_icase(lhs.data.label, rhs.data.label);
                break;
            case ColumnId::Shape:
                delta = compare_icase(shape_label(lhs.data), shape_label(rhs.data));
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
            case ColumnId::State:
                delta = compare_icase(state_label(lhs.data), state_label(rhs.data));
                break;
            case ColumnId::Actions:
            default:
                delta = 0;
                break;
            }

            if (delta == 0)
            {
                delta = (lhs.source_index < rhs.source_index) ? -1 : ((lhs.source_index > rhs.source_index) ? 1 : 0);
            }

            return (spec.SortDirection == ImGuiSortDirection_Descending) ? -delta : delta;
        }

        void sort_rows(std::vector<TriggerRow>& rows, const ImGuiTableSortSpecs* sort_specs)
        {
            if (sort_specs == nullptr || sort_specs->SpecsCount <= 0)
            {
                return;
            }

            std::ranges::sort(rows, [sort_specs](const TriggerRow& lhs, const TriggerRow& rhs) noexcept {
                for (int i = 0; i < sort_specs->SpecsCount; ++i)
                {
                    const int cmp = compare_rows(lhs, rhs, sort_specs->Specs[i]);
                    if (cmp != 0)
                    {
                        return cmp < 0;
                    }
                }
                return lhs.source_index < rhs.source_index;
            });
        }

        void color_checkbox(const char* label, bool* value, const ImVec4& color)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::Checkbox(label, value);
            ImGui::PopStyleColor();
        }
    }

    void RenderTriggersOverlay()
    {
        g_State.drawn_triggers = 0;

        if (!g_State.draw_talk_triggers &&
            !g_State.draw_bonus_triggers &&
            !g_State.draw_death_triggers &&
            !g_State.draw_ambient_triggers &&
            !g_State.draw_action_triggers &&
            !g_State.draw_checkpoint_triggers &&
            !g_State.draw_interior_triggers &&
            !g_State.draw_other_triggers)
        {
            return;
        }

        if (!Bridge::IsAvatarWorldActive())
        {
            return;
        }

        const std::optional<CameraSnapshot> cam = Bridge::ReadActiveCamera();
        if (!cam.has_value() || cam->fov_rad <= 0.01f)
        {
            return;
        }

        ImGuiViewport* const main_vp = ImGui::GetMainViewport();
        if (main_vp == nullptr || main_vp->Size.x <= 1.0f || main_vp->Size.y <= 1.0f)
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

        const std::vector<TriggerSnapshot> triggers = Bridge::ReadTriggers(true);
        if (triggers.empty())
        {
            return;
        }

        ImDrawList* const draw_list = g_State.show_labels ? ImGui::GetBackgroundDrawList(main_vp) : nullptr;
        const ScreenProjection proj{
            .fov_scale = 1.0f / std::tan(cam->fov_rad * 0.5f),
            .z_clip = (std::max)(cam->near_plane, 0.15f),
            .viewport_pos = main_vp->Pos,
            .viewport_size = main_vp->Size,
        };

        const auto fill_alpha = static_cast<std::uint8_t>(std::clamp(g_State.box_fill_opacity, 0.0f, 1.0f) * 255.0f);

        for (const TriggerSnapshot& trig : triggers)
        {
            if (!should_draw_trigger(trig))
            {
                continue;
            }

            const float dist = distance_between(trig.position, cam->world_position);
            if (dist > g_State.max_draw_distance)
            {
                continue;
            }

            const float bound_radius = (trig.shape == TriggerShape::Sphere)
                ? trig.radius
                : std::sqrt(
                    trig.extents.x * trig.extents.x +
                    trig.extents.y * trig.extents.y +
                    trig.extents.z * trig.extents.z);

            const Vec3 center_cam = to_camera_space(*cam, trig.position);
            if (center_cam.z + bound_radius < proj.z_clip)
            {
                continue;
            }

            const ImU32 color = trigger_wire_color(trig);

            if (trig.shape == TriggerShape::Sphere)
            {
                if (g_State.draw_wireframe)
                {
                    submit_sphere_rings(trig.position, trig.radius, color);
                }
            }
            else
            {
                submit_box(trig, color, g_State.fill_box_quads, fill_alpha, g_State.draw_wireframe);
            }

            if (draw_list != nullptr && center_cam.z >= proj.z_clip)
            {
                const ImVec2 center_px = project_cam_point(*cam, proj, center_cam);
                draw_list->AddCircleFilled(center_px, 3.0f, color);

                const std::string_view kind_str = Bridge::TriggerKindToString(trig.kind);
                const char* const name = trig.label.empty() ? "<unnamed>" : trig.label.c_str();
                const std::string text = std::format("{}: {} ({:.1f}m)", kind_str, name, dist);
                const ImVec2 text_size = ImGui::CalcTextSize(text.c_str());
                const ImVec2 pill_min{ center_px.x - text_size.x * 0.5f - 4.0f, center_px.y - text_size.y - 10.0f };
                const ImVec2 pill_max{ center_px.x + text_size.x * 0.5f + 4.0f, center_px.y - 6.0f };
                draw_list->AddRectFilled(pill_min, pill_max, IM_COL32(12, 14, 18, 195), 3.0f);
                draw_list->AddText(ImVec2{ pill_min.x + 4.0f, pill_min.y + 1.0f }, color, text.c_str());
            }

            ++g_State.drawn_triggers;
        }
    }

    void RenderTriggersWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 620.0f, 520.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Triggers"))
        {
            ImGui::End();
            return;
        }

        if (!Bridge::IsAvatarWorldActive())
        {
            ImGui::TextDisabled("Triggers unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        ImGui::SeparatorText("Trigger Types");
        color_checkbox("TalkTo", &g_State.draw_talk_triggers, kind_ui_color(TriggerKind::TalkTo));
        ImGui::SameLine();
        color_checkbox("Bonus TalkTo", &g_State.draw_bonus_triggers, kind_ui_color(TriggerKind::BonusTalk));
        ImGui::SameLine();
        color_checkbox("Death", &g_State.draw_death_triggers, kind_ui_color(TriggerKind::Death));
        ImGui::SameLine();
        color_checkbox("Ambient Talk", &g_State.draw_ambient_triggers, kind_ui_color(TriggerKind::AmbientTalk));

        color_checkbox("Action Buttons", &g_State.draw_action_triggers, kind_ui_color(TriggerKind::ActionButton));
        ImGui::SameLine();
        color_checkbox("Checkpoints", &g_State.draw_checkpoint_triggers, kind_ui_color(TriggerKind::Checkpoint));
        ImGui::SameLine();
        color_checkbox("Interiors", &g_State.draw_interior_triggers, kind_ui_color(TriggerKind::Interior));
        ImGui::SameLine();
        color_checkbox("Other", &g_State.draw_other_triggers, kind_ui_color(TriggerKind::Other));

        ImGui::SeparatorText("3D Render Options");
        ImGui::Checkbox("Depth Test (Z-Buffer)", &g_State.depth_test);
        ImGui::SetItemTooltip("Test trigger geometry against the scene depth buffer so world geometry occludes it");
        ImGui::SameLine();
        ImGui::Checkbox("Fill Box Quads", &g_State.fill_box_quads);
        ImGui::SameLine();
        ImGui::Checkbox("Wireframe", &g_State.draw_wireframe);
        ImGui::SameLine();
        ImGui::Checkbox("Labels", &g_State.show_labels);
        ImGui::SameLine();
        ImGui::Checkbox("Active Only", &g_State.active_only);

        if (!g_State.fill_box_quads)
        {
            ImGui::BeginDisabled();
        }
        ImGui::SliderFloat("Box Fill Opacity", &g_State.box_fill_opacity, 0.05f, 0.85f, "%.2f");
        if (!g_State.fill_box_quads)
        {
            ImGui::EndDisabled();
        }
        ImGui::SliderFloat("Max Distance (m)", &g_State.max_draw_distance, 15.0f, 500.0f, "%.0f m");

        const Debug3D::BatchStats stats = Debug3D::LastFrameStats();
        ImGui::TextDisabled("Drawing %d triggers | %d tris, %d lines (%d DX8 draw calls)",
            g_State.drawn_triggers, stats.triangle_count, stats.line_count, stats.draw_calls);

        ImGui::SeparatorText("Loaded Triggers");

        const std::vector<TriggerSnapshot> all_triggers = Bridge::ReadTriggers(true);
        const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot();
        const std::string_view query{ g_State.search_text.data() };

        g_State.table_rows.clear();
        g_State.table_rows.reserve(all_triggers.size());

        for (int i = 0; i < static_cast<int>(all_triggers.size()); ++i)
        {
            const TriggerSnapshot& trig = all_triggers[static_cast<std::size_t>(i)];
            if (g_State.active_only && !trig.active)
            {
                continue;
            }
            if (!matches_kind_filter(trig.kind, g_State.kind_filter))
            {
                continue;
            }

            const std::string_view kind_str = Bridge::TriggerKindToString(trig.kind);
            if (!contains_icase(trig.label, query) &&
                !contains_icase(trig.volume_name, query) &&
                !contains_icase(kind_str, query))
            {
                continue;
            }

            TriggerRow row{ trig, i, 0.0f, avatar.has_value() };
            if (avatar.has_value())
            {
                row.distance_to_player = distance_between(trig.position, avatar->position);
            }
            g_State.table_rows.push_back(std::move(row));
        }

        ImGui::SetNextItemWidth(190.0f);
        ImGui::InputTextWithHint("##trig_filter", "Search label or type...", g_State.search_text.data(), g_State.search_text.size());
        if (g_State.search_text[0] != '\0')
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear"))
            {
                g_State.search_text[0] = '\0';
            }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130.0f);
        int filter_idx = static_cast<int>(g_State.kind_filter);
        if (ImGui::Combo("##trig_kind_filter", &filter_idx, kKindFilterLabels.data(), static_cast<int>(kKindFilterLabels.size())))
        {
            g_State.kind_filter = static_cast<KindFilter>(filter_idx);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu / %zu", g_State.table_rows.size(), all_triggers.size());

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
        if (ImGui::BeginTable("triggers_table", 7, kTableFlags, ImVec2{ 0.0f, -footer_reserve }))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("ID",
                ImGuiTableColumnFlags_WidthFixed,
                34.0f, static_cast<ImGuiID>(ColumnId::Index));
            ImGui::TableSetupColumn("Kind",
                ImGuiTableColumnFlags_WidthFixed,
                92.0f, static_cast<ImGuiID>(ColumnId::Kind));
            ImGui::TableSetupColumn("Label",
                ImGuiTableColumnFlags_WidthStretch,
                1.5f, static_cast<ImGuiID>(ColumnId::Label));
            ImGui::TableSetupColumn("Shape",
                ImGuiTableColumnFlags_WidthFixed,
                54.0f, static_cast<ImGuiID>(ColumnId::Shape));
            ImGui::TableSetupColumn("Dist",
                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortAscending,
                68.0f, static_cast<ImGuiID>(ColumnId::Distance));
            ImGui::TableSetupColumn("State",
                ImGuiTableColumnFlags_WidthFixed,
                56.0f, static_cast<ImGuiID>(ColumnId::State));
            ImGui::TableSetupColumn("Actions",
                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort,
                96.0f, static_cast<ImGuiID>(ColumnId::Actions));
            ImGui::TableHeadersRow();

            if (ImGuiTableSortSpecs* const sort_specs = ImGui::TableGetSortSpecs())
            {
                sort_rows(g_State.table_rows, sort_specs);
                sort_specs->SpecsDirty = false;
            }

            for (const TriggerRow& row : g_State.table_rows)
            {
                const TriggerSnapshot& trig = row.data;
                const std::string_view kind_str = Bridge::TriggerKindToString(trig.kind);
                const char* const name = trig.label.empty() ? "<unnamed>" : trig.label.c_str();
                const std::string_view shape_str = shape_label(trig);
                const std::string_view state_str = state_label(trig);

                ImGui::PushID(row.source_index);
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                ImGui::Text("%d", row.source_index);

                ImGui::TableNextColumn();
                ImGui::TextColored(kind_ui_color(trig.kind), "%.*s",
                    static_cast<int>(kind_str.size()), kind_str.data());

                ImGui::TableNextColumn();
                ImGui::TextUnformatted(name);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    ImGui::BeginTooltip();
                    ImGui::Text("Label: %s", name);
                    if (!trig.volume_name.empty())
                    {
                        ImGui::Text("Volume: %s", trig.volume_name.c_str());
                    }
                    ImGui::Text("Pos: (%.2f, %.2f, %.2f)", trig.position.x, trig.position.y, trig.position.z);
                    if (trig.shape == TriggerShape::Sphere)
                    {
                        ImGui::Text("Radius: %.2f m", trig.radius);
                    }
                    else
                    {
                        ImGui::Text("Extents: (%.2f, %.2f, %.2f)", trig.extents.x, trig.extents.y, trig.extents.z);
                    }
                    ImGui::EndTooltip();
                }

                ImGui::TableNextColumn();
                ImGui::Text("%.*s", static_cast<int>(shape_str.size()), shape_str.data());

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
                if (trig.player_inside)
                {
                    ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "Inside");
                }
                else
                {
                    ImGui::TextDisabled("%.*s", static_cast<int>(state_str.size()), state_str.data());
                }

                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Goto"))
                {
                    const Vec3 dest{ trig.position.x, trig.position.y + 0.5f, trig.position.z };
                    const bool ok = Bridge::TeleportAvatar(dest, true);
                    g_State.status_message = ok
                        ? std::format("Teleported to '{}' (#{})", name, row.source_index)
                        : "Teleport failed";
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Copy"))
                {
                    const std::string coords = std::format("{:.2f}, {:.2f}, {:.2f}",
                        trig.position.x, trig.position.y, trig.position.z);
                    ImGui::SetClipboardText(coords.c_str());
                    g_State.status_message = std::format("Copied '{}': {}", name, coords);
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
