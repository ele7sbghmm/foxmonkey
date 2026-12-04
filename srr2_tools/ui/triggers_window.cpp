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
        using Bridge::TriggerDetail;
        using Bridge::TriggerId;
        using Bridge::TriggerKind;
        using Bridge::TriggerLocatorFlag;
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

        struct PendingLabel
        {
            Vec3 world_pos{};
            std::string text;
            ImU32 color = IM_COL32_WHITE;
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
            bool draw_inspected = true;
            bool draw_pinned = true;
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
            std::vector<TriggerId> open_inspectors;
            std::unordered_set<TriggerId> pinned_draw_ids;
            std::optional<TriggerId> focus_inspector;
            std::optional<CameraSnapshot> last_camera;
            std::vector<PendingLabel> pending_labels;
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

        [[nodiscard]] constexpr ImU32 trigger_wire_color(const TriggerSnapshot& trig, bool inspected) noexcept
        {
            if (trig.player_inside)
            {
                return IM_COL32(80, 255, 110, 250);
            }
            if (inspected)
            {
                return IM_COL32(255, 245, 95, 250);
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

        bool color_checkbox(const char* label, bool* value, const ImVec4& color)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            const bool toggled = ImGui::Checkbox(label, value);
            ImGui::PopStyleColor();
            return toggled;
        }

        void open_inspector(TriggerId id)
        {
            if (id == 0)
            {
                return;
            }
            if (std::ranges::find(g_State.open_inspectors, id) == g_State.open_inspectors.end())
            {
                g_State.open_inspectors.push_back(id);
            }
            g_State.focus_inspector = id;
        }

        [[nodiscard]] bool is_inspector_open(TriggerId id) noexcept
        {
            return std::ranges::find(g_State.open_inspectors, id) != g_State.open_inspectors.end();
        }

        void toggle_pinned_draw(TriggerId id)
        {
            if (id == 0)
            {
                return;
            }
            if (!g_State.pinned_draw_ids.erase(id))
            {
                g_State.pinned_draw_ids.insert(id);
            }
        }

        void render_single_inspector(TriggerId id, bool& keep_open)
        {
            const std::optional<TriggerDetail> detail = Bridge::ReadTriggerDetail(id);
            const char* const raw_name = (detail.has_value() && !detail->summary.label.empty())
                ? detail->summary.label.c_str()
                : "<unloaded>";

            const std::string title = std::format("Trigger: {}###trigger_{:#x}", raw_name, id);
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
                ImGui::TextDisabled("Trigger is no longer registered in TriggerVolumeTracker.");
                if (ImGui::Button("Unpin Draw"))
                {
                    g_State.pinned_draw_ids.erase(id);
                }
                ImGui::End();
                return;
            }

            const TriggerSnapshot& trig = detail->summary;
            const std::string_view kind_str = Bridge::TriggerKindToString(trig.kind);

            ImGui::TextColored(kind_ui_color(trig.kind), "%.*s",
                static_cast<int>(kind_str.size()), kind_str.data());
            ImGui::SameLine();
            ImGui::TextDisabled("| #%d | Ptr %#x |",
                detail->tracker_index,
                static_cast<std::uint32_t>(trig.id));
            ImGui::SameLine();
            if (trig.player_inside)
            {
                ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "Inside");
            }
            else if (trig.active)
            {
                ImGui::Text("Active");
            }
            else
            {
                ImGui::TextDisabled("Inactive");
            }

            if (!trig.volume_name.empty())
            {
                ImGui::TextDisabled("Volume Name: %s", trig.volume_name.c_str());
            }

            bool pinned = g_State.pinned_draw_ids.contains(id);
            if (ImGui::Checkbox("Pin 3D Draw", &pinned))
            {
                toggle_pinned_draw(id);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Goto"))
            {
                const Vec3 dest{ trig.position.x, trig.position.y + 0.5f, trig.position.z };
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
                        avatar->position.y + 0.5f,
                        avatar->position.z + avatar->heading.z * 3.5f
                    };
                    const bool ok = Bridge::SetTriggerPosition(id, dest);
                    g_State.status_message = ok
                        ? std::format("Moved trigger '{}' in front of player", raw_name)
                        : "Move trigger failed";
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy Pos"))
            {
                const std::string coords = std::format("{:.2f}, {:.2f}, {:.2f}",
                    trig.position.x, trig.position.y, trig.position.z);
                ImGui::SetClipboardText(coords.c_str());
                g_State.status_message = std::format("Copied '{}': {}", raw_name, coords);
            }

            if (ImGui::SmallButton("Fire Enter"))
            {
                const bool ok = Bridge::FireTriggerNow(id, true);
                g_State.status_message = ok
                    ? std::format("Fired Trigger(0, true) on '{}'", raw_name)
                    : "Fire failed";
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Fire Exit"))
            {
                const bool ok = Bridge::FireTriggerNow(id, false);
                g_State.status_message = ok
                    ? std::format("Fired Trigger(0, false) on '{}'", raw_name)
                    : "Fire failed";
            }

            ImGui::SeparatorText("Transform & Shape");
            std::array<float, 3> pos_edit{ trig.position.x, trig.position.y, trig.position.z };
            if (ImGui::DragFloat3("Position", pos_edit.data(), 0.1f, -5000.0f, 5000.0f, "%.2f"))
            {
                if (!Bridge::SetTriggerPosition(id, Vec3{ pos_edit[0], pos_edit[1], pos_edit[2] }))
                {
                    g_State.status_message = "Failed to move trigger";
                }
            }

            if (trig.shape == TriggerShape::Sphere)
            {
                float radius_edit = trig.radius;
                if (ImGui::DragFloat("Radius (m)", &radius_edit, 0.25f, 0.05f, 500.0f, "%.2f m"))
                {
                    if (!Bridge::SetTriggerRadius(id, radius_edit))
                    {
                        g_State.status_message = "Failed to set trigger radius";
                    }
                }

                constexpr std::array<float, 5> kSpherePresets{ 1.3f, 5.0f, 25.0f, 100.0f, 250.0f };
                for (std::size_t i = 0; i < kSpherePresets.size(); ++i)
                {
                    if (i > 0)
                    {
                        ImGui::SameLine();
                    }
                    const std::string btn = (i == 0)
                        ? std::string("1.3m##insp_rad")
                        : std::format("{:.0f}m##insp_rad", kSpherePresets[i]);
                    if (ImGui::SmallButton(btn.c_str()))
                    {
                        [[maybe_unused]] const bool ok = Bridge::SetTriggerRadius(id, kSpherePresets[i]);
                    }
                }
            }
            else
            {
                std::array<float, 3> ext_edit{ trig.extents.x, trig.extents.y, trig.extents.z };
                if (ImGui::DragFloat3("Half-Extents", ext_edit.data(), 0.1f, 0.05f, 500.0f, "%.2f"))
                {
                    if (!Bridge::SetTriggerExtents(id, Vec3{ ext_edit[0], ext_edit[1], ext_edit[2] }))
                    {
                        g_State.status_message = "Failed to resize trigger box";
                    }
                }

                if (ImGui::SmallButton("0.5x Size"))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetTriggerExtents(id, scale_vec3(trig.extents, 0.5f));
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("2x Size"))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetTriggerExtents(id, scale_vec3(trig.extents, 2.0f));
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Yaw -15"))
                {
                    [[maybe_unused]] const bool ok = Bridge::RotateTriggerBoxYaw(id, -15.0f);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Yaw +15"))
                {
                    [[maybe_unused]] const bool ok = Bridge::RotateTriggerBoxYaw(id, 15.0f);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Reset Axes"))
                {
                    [[maybe_unused]] const bool ok = Bridge::ResetTriggerBoxAxes(id);
                }

                ImGui::TextDisabled("Bounding Radius: %.2f m", detail->bounding_radius);
                ImGui::TextDisabled("Axis X: (%.2f, %.2f, %.2f) | Axis Z: (%.2f, %.2f, %.2f)",
                    trig.axis_x.x, trig.axis_x.y, trig.axis_x.z,
                    trig.axis_z.x, trig.axis_z.y, trig.axis_z.z);
            }

            ImGui::SeparatorText("Locator & Flags");
            if (!detail->has_locator)
            {
                ImGui::TextDisabled("Standalone volume (no TriggerLocator attached).");
            }
            else
            {
                ImGui::Text("Locator: %s", detail->locator_name.empty() ? "<unnamed>" : detail->locator_name.c_str());
                ImGui::TextDisabled("Type: %s | ID: %u | Data: %u | Vols: %d",
                    detail->locator_type.c_str(),
                    detail->locator_id,
                    detail->locator_data,
                    detail->num_locator_triggers);
                if (!detail->event_type.empty())
                {
                    ImGui::Text("Event: %s", detail->event_type.c_str());
                }
                ImGui::TextDisabled("Player Entered: %s", detail->player_entered ? "Yes" : "No");

                bool f_active = detail->flag_active;
                if (ImGui::Checkbox("Active##loc_flag", &f_active))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetTriggerLocatorFlag(id, TriggerLocatorFlag::Active, f_active);
                }
                ImGui::SameLine();
                bool f_drawn = detail->flag_drawn;
                if (ImGui::Checkbox("Drawn##loc_flag", &f_drawn))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetTriggerLocatorFlag(id, TriggerLocatorFlag::Drawn, f_drawn);
                }
                ImGui::SameLine();
                bool f_used = detail->flag_used;
                if (ImGui::Checkbox("Used##loc_flag", &f_used))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetTriggerLocatorFlag(id, TriggerLocatorFlag::Used, f_used);
                }
                ImGui::SameLine();
                bool f_interior = detail->flag_interior;
                if (ImGui::Checkbox("Interior##loc_flag", &f_interior))
                {
                    [[maybe_unused]] const bool ok = Bridge::SetTriggerLocatorFlag(id, TriggerLocatorFlag::Interior, f_interior);
                }
            }

            ImGui::End();
        }

        void render_open_inspectors()
        {
            if (!Bridge::IsAvatarWorldActive())
            {
                return;
            }

            const std::vector<TriggerId> active_ids = g_State.open_inspectors;
            for (const TriggerId id : active_ids)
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

    void RenderTriggers3D()
    {
        g_State.drawn_triggers = 0;
        g_State.last_camera.reset();
        g_State.pending_labels.clear();

        const bool any_inspector_draw =
            (g_State.draw_inspected && !g_State.open_inspectors.empty()) ||
            (g_State.draw_pinned && !g_State.pinned_draw_ids.empty());

        if (!any_inspector_draw &&
            !g_State.draw_talk_triggers &&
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

        g_State.last_camera = *cam;
        const float z_clip = (std::max)(cam->near_plane, 0.15f);
        const auto fill_alpha = static_cast<std::uint8_t>(std::clamp(g_State.box_fill_opacity, 0.0f, 1.0f) * 255.0f);

        for (const TriggerSnapshot& trig : triggers)
        {
            const bool is_open = is_inspector_open(trig.id);
            const bool is_pinned = g_State.pinned_draw_ids.contains(trig.id);
            const bool force_draw = (g_State.draw_inspected && is_open) || (g_State.draw_pinned && is_pinned);

            if (!force_draw && !should_draw_trigger(trig))
            {
                continue;
            }

            const float dist = distance_between(trig.position, cam->world_position);
            if (!force_draw && dist > g_State.max_draw_distance)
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
            if (center_cam.z + bound_radius < z_clip)
            {
                continue;
            }

            const ImU32 color = trigger_wire_color(trig, is_open);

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

            if (g_State.show_labels && center_cam.z >= z_clip)
            {
                const std::string_view kind_str = Bridge::TriggerKindToString(trig.kind);
                const char* const name = trig.label.empty() ? "<unnamed>" : trig.label.c_str();
                g_State.pending_labels.push_back(PendingLabel{
                    .world_pos = trig.position,
                    .text = std::format("{}: {} ({:.1f}m)", kind_str, name, dist),
                    .color = color,
                });
            }

            ++g_State.drawn_triggers;
        }
    }

    void RenderTriggersOverlay()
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

    void RenderTriggersWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 660.0f, 640.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Triggers"))
        {
            ImGui::End();
            render_open_inspectors();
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

        if (ImGui::CollapsingHeader("TalkTo Trigger Defaults", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextColored(kind_ui_color(TriggerKind::TalkTo), "Mission TalkTo (TalkToObjective)");
            Bridge::TalkToTriggerDefaults defaults = Bridge::GetTalkToTriggerDefaults();
            bool mission_changed = false;

            ImGui::SetNextItemWidth(170.0f);
            mission_changed |= ImGui::DragFloat("Default Radius (m)##talkto_def_rad", &defaults.trigger_radius, 0.5f, 0.05f, 500.0f, "%.2f m");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(130.0f);
            mission_changed |= ImGui::DragFloat("Default Y Offset##talkto_def_y", &defaults.y_offset, 0.05f, -20.0f, 20.0f, "%.2f m");

            constexpr std::array<const char*, 3> kIconLabels{
                "Exclamation",
                "Gift",
                "Door"
            };
            int icon_idx = static_cast<int>(defaults.icon_type);
            ImGui::SetNextItemWidth(130.0f);
            if (ImGui::Combo("Default Icon##talkto_def_icon", &icon_idx, kIconLabels.data(), static_cast<int>(kIconLabels.size())))
            {
                defaults.icon_type = static_cast<Bridge::TalkToIconType>(icon_idx);
                mission_changed = true;
            }
            ImGui::SameLine();
            mission_changed |= ImGui::Checkbox("Override Script Args##talkto_override_args", &defaults.override_script_values);
            ImGui::SetItemTooltip("Scripts omitting optional arguments use these defaults automatically. Enable this to also override scripts that pass explicit radius/yOffset/icon arguments.");

            if (ImGui::SmallButton("1.3m (Default)##talkto_def_1_3"))
            {
                defaults.trigger_radius = 1.3f;
                mission_changed = true;
            }
            constexpr std::array<float, 4> kRadiusPresets{ 5.0f, 25.0f, 100.0f, 250.0f };
            for (float preset : kRadiusPresets)
            {
                ImGui::SameLine();
                const std::string btn = std::format("{:.0f}m##talkto_def_preset", preset);
                if (ImGui::SmallButton(btn.c_str()))
                {
                    defaults.trigger_radius = preset;
                    mission_changed = true;
                }
            }

            ImGui::SameLine();
            if (ImGui::SmallButton("Apply to Active Mission"))
            {
                if (mission_changed)
                {
                    Bridge::SetTalkToTriggerDefaults(defaults);
                    mission_changed = false;
                }
                const int updated = Bridge::ApplyDefaultRadiusToActiveTalkToTriggers(false);
                g_State.status_message = std::format("Applied {:.2f}m default radius to {} active Mission TalkTo trigger(s)",
                    defaults.trigger_radius, updated);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset Mission"))
            {
                Bridge::ResetTalkToTriggerDefaults();
                mission_changed = false;
                g_State.status_message = "Reset TalkToObjective defaults (1.30m, 0.00m Y, Exclamation)";
            }

            if (mission_changed)
            {
                Bridge::SetTalkToTriggerDefaults(defaults);
                g_State.status_message = std::format("Updated TalkToObjective defaults: radius {:.2f}m, Y {:.2f}m",
                    defaults.trigger_radius, defaults.y_offset);
            }

            ImGui::Separator();
            ImGui::TextColored(kind_ui_color(TriggerKind::BonusTalk), "Bonus TalkTo (BonusMissionInfo)");
            Bridge::BonusTalkToTriggerDefaults bonus_defaults = Bridge::GetBonusTalkToTriggerDefaults();
            bool bonus_changed = false;

            ImGui::SetNextItemWidth(140.0f);
            bonus_changed |= ImGui::DragFloat("Radius (m)##bonus_def_rad", &bonus_defaults.trigger_radius, 0.5f, 0.05f, 500.0f, "%.2f m");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(115.0f);
            bonus_changed |= ImGui::DragFloat("Icon Y Offset##bonus_def_y", &bonus_defaults.y_offset, 0.05f, -20.0f, 20.0f, "%.2f m");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            bonus_changed |= ImGui::DragFloat("Approach (m)##bonus_def_approach", &bonus_defaults.approach_radius, 0.25f, 0.05f, 500.0f, "%.2f m");
            ImGui::SetItemTooltip("Controls the bonus NPC approach event detection distance (game default 5.0m)");

            if (ImGui::SmallButton("1.3m (Default)##bonus_def_1_3"))
            {
                bonus_defaults.trigger_radius = 1.3f;
                bonus_changed = true;
            }
            for (float preset : kRadiusPresets)
            {
                ImGui::SameLine();
                const std::string btn = std::format("{:.0f}m##bonus_def_preset", preset);
                if (ImGui::SmallButton(btn.c_str()))
                {
                    bonus_defaults.trigger_radius = preset;
                    bonus_changed = true;
                }
            }

            ImGui::SameLine();
            if (ImGui::SmallButton("Apply to Active Bonus"))
            {
                if (bonus_changed)
                {
                    Bridge::SetBonusTalkToTriggerDefaults(bonus_defaults);
                    bonus_changed = false;
                }
                const int updated = Bridge::ApplyDefaultRadiusToActiveBonusTalkTriggers();
                g_State.status_message = std::format("Applied {:.2f}m default radius to {} active Bonus TalkTo trigger(s)",
                    bonus_defaults.trigger_radius, updated);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset Bonus"))
            {
                Bridge::ResetBonusTalkToTriggerDefaults();
                bonus_changed = false;
                g_State.status_message = "Reset BonusMissionInfo defaults (1.30m, 0.00m Y, 5.00m approach)";
            }

            if (bonus_changed)
            {
                Bridge::SetBonusTalkToTriggerDefaults(bonus_defaults);
                g_State.status_message = std::format("Updated BonusMissionInfo defaults: radius {:.2f}m, Y {:.2f}m, approach {:.2f}m",
                    bonus_defaults.trigger_radius, bonus_defaults.y_offset, bonus_defaults.approach_radius);
            }
        }

        ImGui::SeparatorText("3D Render Options");
        ImGui::Checkbox("Depth Test (Z-Buffer)", &g_State.depth_test);
        ImGui::SetItemTooltip("Test trigger geometry against the scene depth buffer so world geometry occludes it");
        ImGui::SameLine();
        ImGui::Checkbox("Draw Inspected", &g_State.draw_inspected);
        ImGui::SameLine();
        ImGui::Checkbox("Draw Pinned", &g_State.draw_pinned);
        ImGui::SameLine();
        ImGui::Checkbox("Fill Box Quads", &g_State.fill_box_quads);

        ImGui::Checkbox("Wireframe", &g_State.draw_wireframe);
        ImGui::SameLine();
        ImGui::Checkbox("Labels", &g_State.show_labels);
        ImGui::SameLine();
        ImGui::Checkbox("Active Only", &g_State.active_only);
        ImGui::SameLine();
        ImGui::TextDisabled("| Open: %zu | Pinned: %zu",
            g_State.open_inspectors.size(), g_State.pinned_draw_ids.size());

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
                96.0f, static_cast<ImGuiID>(ColumnId::Shape));
            ImGui::TableSetupColumn("Dist",
                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortAscending,
                68.0f, static_cast<ImGuiID>(ColumnId::Distance));
            ImGui::TableSetupColumn("State",
                ImGuiTableColumnFlags_WidthFixed,
                56.0f, static_cast<ImGuiID>(ColumnId::State));
            ImGui::TableSetupColumn("Actions",
                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort,
                188.0f, static_cast<ImGuiID>(ColumnId::Actions));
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
                const bool open = is_inspector_open(trig.id);
                const bool pinned = g_State.pinned_draw_ids.contains(trig.id);

                ImGui::PushID(reinterpret_cast<const void*>(trig.id));
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                ImGui::Text("%d", row.source_index);

                ImGui::TableNextColumn();
                ImGui::TextColored(kind_ui_color(trig.kind), "%.*s",
                    static_cast<int>(kind_str.size()), kind_str.data());

                ImGui::TableNextColumn();
                ImGui::Selectable(name, open, ImGuiSelectableFlags_AllowDoubleClick);
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                {
                    open_inspector(trig.id);
                    g_State.status_message = std::format("Opened inspector for '{}'", name);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    ImGui::BeginTooltip();
                    ImGui::Text("Label: %s (double-click to inspect)", name);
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
                if (trig.shape == TriggerShape::Sphere)
                {
                    ImGui::Text("Sphere (%.1fm)", trig.radius);
                }
                else
                {
                    ImGui::Text("%.*s", static_cast<int>(shape_str.size()), shape_str.data());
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
                if (trig.player_inside)
                {
                    ImGui::TextColored(ImVec4{ 0.35f, 1.0f, 0.45f, 1.0f }, "Inside");
                }
                else
                {
                    ImGui::TextDisabled("%.*s", static_cast<int>(state_str.size()), state_str.data());
                }

                ImGui::TableNextColumn();
                if (ImGui::SmallButton(open ? "Focus" : "Inspect"))
                {
                    open_inspector(trig.id);
                    g_State.status_message = std::format("Opened inspector for '{}'", name);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(pinned ? "Unpin" : "Draw"))
                {
                    toggle_pinned_draw(trig.id);
                }
                ImGui::SameLine();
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
        render_open_inspectors();
    }
}
