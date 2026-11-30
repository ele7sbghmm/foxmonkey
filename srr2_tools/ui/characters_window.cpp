#include "ui/characters_window.h"
#include "bridge/avatar_bridge.h"
#include "bridge/character_bridge.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::UI
{
    namespace
    {
        using Bridge::AvatarSnapshot;
        using Bridge::CharacterRole;
        using Bridge::CharacterSnapshot;
        using Bridge::Vec3;

        enum class ColumnId : ImGuiID
        {
            Id = 0,
            Name = 1,
            Role = 2,
            State = 3,
            Distance = 4,
            Position = 5,
            Actions = 6
        };

        enum class RoleFilter : int
        {
            All = 0,
            Player,
            Mission,
            Pedestrian,
            Driver,
            ActiveBonus,
            CompletedBonus,
            Reward,
            Unknown
        };

        constexpr std::array<const char*, 9> kRoleFilterLabels{
            "All",
            "Player",
            "Mission",
            "Pedestrian",
            "Driver",
            "Active Bonus",
            "Completed Bonus",
            "Reward",
            "Unknown"
        };

        struct CharacterRow
        {
            CharacterSnapshot data;
            float distance_to_player = 0.0f;
            bool has_distance = false;
        };

        struct CharactersWindowState
        {
            std::array<char, 64> search_text{};
            RoleFilter role_filter = RoleFilter::All;
            bool visible_only = false;
            bool snap_to_ground = true;
            std::string status_message = "Ready";
            std::vector<CharacterRow> rows;
        };

        CharactersWindowState g_State;

        constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;
        constexpr float kMpsToKmh = 3.6f;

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

        [[nodiscard]] std::string_view display_role(const CharacterSnapshot& snap) noexcept
        {
            if (!snap.is_npc)
            {
                return "Player";
            }
            return Bridge::RoleToString(snap.role);
        }

        [[nodiscard]] std::string_view display_state(const CharacterSnapshot& snap) noexcept
        {
            if (!snap.visible)
            {
                return "Hidden";
            }
            if (snap.in_car)
            {
                return "In Car";
            }
            if (snap.busy)
            {
                return "Busy";
            }
            return "On Foot";
        }

        [[nodiscard]] ImVec4 role_color(const CharacterSnapshot& snap) noexcept
        {
            if (!snap.is_npc)
            {
                return ImVec4{ 0.40f, 0.92f, 0.85f, 1.0f };
            }

            switch (snap.role)
            {
            case CharacterRole::Mission:
                return ImVec4{ 1.00f, 0.82f, 0.35f, 1.0f };
            case CharacterRole::Driver:
                return ImVec4{ 0.55f, 0.78f, 1.00f, 1.0f };
            case CharacterRole::ActiveBonus:
            case CharacterRole::Reward:
                return ImVec4{ 0.72f, 0.92f, 0.55f, 1.0f };
            case CharacterRole::CompletedBonus:
            case CharacterRole::Pedestrian:
                return ImVec4{ 0.86f, 0.86f, 0.88f, 1.0f };
            case CharacterRole::Unknown:
            default:
                return ImVec4{ 0.65f, 0.65f, 0.70f, 1.0f };
            }
        }

        [[nodiscard]] bool matches_role_filter(const CharacterSnapshot& snap, RoleFilter filter) noexcept
        {
            switch (filter)
            {
            case RoleFilter::All:
                return true;
            case RoleFilter::Player:
                return !snap.is_npc;
            case RoleFilter::Mission:
                return snap.is_npc && snap.role == CharacterRole::Mission;
            case RoleFilter::Pedestrian:
                return snap.is_npc && snap.role == CharacterRole::Pedestrian;
            case RoleFilter::Driver:
                return snap.is_npc && snap.role == CharacterRole::Driver;
            case RoleFilter::ActiveBonus:
                return snap.is_npc && snap.role == CharacterRole::ActiveBonus;
            case RoleFilter::CompletedBonus:
                return snap.is_npc && snap.role == CharacterRole::CompletedBonus;
            case RoleFilter::Reward:
                return snap.is_npc && snap.role == CharacterRole::Reward;
            case RoleFilter::Unknown:
                return snap.is_npc && snap.role == CharacterRole::Unknown;
            default:
                return true;
            }
        }

        [[nodiscard]] float distance_between(const Vec3& a, const Vec3& b) noexcept
        {
            const float dx = a.x - b.x;
            const float dy = a.y - b.y;
            const float dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        [[nodiscard]] int compare_rows(const CharacterRow& lhs, const CharacterRow& rhs, const ImGuiTableColumnSortSpecs& spec) noexcept
        {
            int delta = 0;
            switch (static_cast<ColumnId>(spec.ColumnUserID))
            {
            case ColumnId::Id:
                delta = (lhs.data.index < rhs.data.index) ? -1 : ((lhs.data.index > rhs.data.index) ? 1 : 0);
                break;
            case ColumnId::Name:
                delta = compare_icase(lhs.data.name, rhs.data.name);
                break;
            case ColumnId::Role:
                delta = compare_icase(display_role(lhs.data), display_role(rhs.data));
                break;
            case ColumnId::State:
                delta = compare_icase(display_state(lhs.data), display_state(rhs.data));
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
            case ColumnId::Position:
                delta = (lhs.data.position.x < rhs.data.position.x)
                    ? -1
                    : ((lhs.data.position.x > rhs.data.position.x) ? 1 : 0);
                break;
            case ColumnId::Actions:
            default:
                delta = 0;
                break;
            }

            if (delta == 0)
            {
                delta = (lhs.data.index < rhs.data.index) ? -1 : ((lhs.data.index > rhs.data.index) ? 1 : 0);
            }

            return (spec.SortDirection == ImGuiSortDirection_Descending) ? -delta : delta;
        }

        void sort_rows(std::vector<CharacterRow>& rows, const ImGuiTableSortSpecs* sort_specs)
        {
            if (sort_specs == nullptr || sort_specs->SpecsCount <= 0)
            {
                return;
            }

            std::ranges::sort(rows, [sort_specs](const CharacterRow& lhs, const CharacterRow& rhs) noexcept {
                for (int i = 0; i < sort_specs->SpecsCount; ++i)
                {
                    const int cmp = compare_rows(lhs, rhs, sort_specs->Specs[i]);
                    if (cmp != 0)
                    {
                        return cmp < 0;
                    }
                }
                return lhs.data.index < rhs.data.index;
            });
        }

        void render_character_tooltip(const CharacterRow& row)
        {
            const CharacterSnapshot& snap = row.data;
            const char* const name = snap.name.empty() ? "<unnamed>" : snap.name.c_str();
            const std::string_view role = display_role(snap);
            const std::string_view state = display_state(snap);

            ImGui::BeginTooltip();
            ImGui::Text("%s (Slot #%d)", name, snap.index);
            ImGui::Separator();
            ImGui::Text("Role: %.*s | State: %.*s",
                static_cast<int>(role.size()), role.data(),
                static_cast<int>(state.size()), state.data());
            ImGui::Text("Position: (%.2f, %.2f, %.2f)", snap.position.x, snap.position.y, snap.position.z);
            ImGui::Text("Facing: %.1f deg (%.2f rad)", snap.facing_rad * kRadToDeg, snap.facing_rad);
            ImGui::Text("Speed: %.2f m/s (%.1f km/h)", snap.speed_mps, snap.speed_mps * kMpsToKmh);
            if (row.has_distance)
            {
                ImGui::Text("Distance to Player: %.1f m", row.distance_to_player);
            }
            ImGui::Text("Flags: %s | %s | %s",
                snap.visible ? "Visible" : "Hidden",
                snap.in_car ? "In Car" : "On Foot",
                snap.busy ? "Busy" : "Idle");
            ImGui::EndTooltip();
        }

        void render_toolbar(std::size_t shown_count, std::size_t total_count)
        {
            ImGui::SetNextItemWidth(190.0f);
            ImGui::InputTextWithHint("##char_filter", "Search name or role...", g_State.search_text.data(), g_State.search_text.size());

            if (g_State.search_text[0] != '\0')
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear"))
                {
                    g_State.search_text[0] = '\0';
                }
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth(135.0f);
            int filter_index = static_cast<int>(g_State.role_filter);
            if (ImGui::Combo("##role_filter", &filter_index, kRoleFilterLabels.data(), static_cast<int>(kRoleFilterLabels.size())))
            {
                g_State.role_filter = static_cast<RoleFilter>(filter_index);
            }
            ImGui::SetItemTooltip("Filter characters by role");

            ImGui::SameLine();
            ImGui::Checkbox("Visible Only", &g_State.visible_only);

            ImGui::SameLine();
            ImGui::Checkbox("Snap Ground", &g_State.snap_to_ground);
            ImGui::SetItemTooltip("Snap character/player to terrain on teleport");

            ImGui::TextDisabled("Showing %zu / %zu active (max %d)",
                shown_count, total_count, Bridge::GetMaxCharacters());
        }
    }

    void RenderCharactersWindow()
    {
        ImGui::SetNextWindowSize(ImVec2{ 760.0f, 440.0f }, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Characters"))
        {
            ImGui::End();
            return;
        }

        if (!Bridge::IsAvatarWorldActive())
        {
            ImGui::TextDisabled("Characters unavailable (enter gameplay first)");
            ImGui::End();
            return;
        }

        const std::vector<CharacterSnapshot> all_characters = Bridge::ReadAllCharacters();
        const std::optional<AvatarSnapshot> avatar = Bridge::ReadAvatarSnapshot();
        const std::string_view query{ g_State.search_text.data() };

        g_State.rows.clear();
        g_State.rows.reserve(all_characters.size());

        for (const CharacterSnapshot& snap : all_characters)
        {
            if (g_State.visible_only && !snap.visible)
            {
                continue;
            }

            if (!matches_role_filter(snap, g_State.role_filter))
            {
                continue;
            }

            const std::string_view role_label = display_role(snap);
            if (!contains_icase(snap.name, query) && !contains_icase(role_label, query))
            {
                continue;
            }

            CharacterRow row{ snap, 0.0f, avatar.has_value() };
            if (avatar.has_value())
            {
                row.distance_to_player = distance_between(snap.position, avatar->position);
            }
            g_State.rows.push_back(std::move(row));
        }

        render_toolbar(g_State.rows.size(), all_characters.size());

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
        if (ImGui::BeginTable("characters_table", 7, kTableFlags, ImVec2{ 0.0f, -footer_reserve }))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("ID",
                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortAscending,
                34.0f, static_cast<ImGuiID>(ColumnId::Id));
            ImGui::TableSetupColumn("Name",
                ImGuiTableColumnFlags_WidthStretch,
                1.3f, static_cast<ImGuiID>(ColumnId::Name));
            ImGui::TableSetupColumn("Role",
                ImGuiTableColumnFlags_WidthFixed,
                96.0f, static_cast<ImGuiID>(ColumnId::Role));
            ImGui::TableSetupColumn("State",
                ImGuiTableColumnFlags_WidthFixed,
                72.0f, static_cast<ImGuiID>(ColumnId::State));
            ImGui::TableSetupColumn("Dist",
                ImGuiTableColumnFlags_WidthFixed,
                68.0f, static_cast<ImGuiID>(ColumnId::Distance));
            ImGui::TableSetupColumn("Position",
                ImGuiTableColumnFlags_WidthStretch,
                1.5f, static_cast<ImGuiID>(ColumnId::Position));
            ImGui::TableSetupColumn("Actions",
                ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort,
                148.0f, static_cast<ImGuiID>(ColumnId::Actions));
            ImGui::TableHeadersRow();

            if (ImGuiTableSortSpecs* const sort_specs = ImGui::TableGetSortSpecs())
            {
                sort_rows(g_State.rows, sort_specs);
                sort_specs->SpecsDirty = false;
            }

            for (const CharacterRow& row : g_State.rows)
            {
                const CharacterSnapshot& snap = row.data;
                const char* const name = snap.name.empty() ? "<unnamed>" : snap.name.c_str();
                const std::string_view role = display_role(snap);
                const std::string_view state = display_state(snap);

                ImGui::PushID(snap.index);
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                ImGui::Text("%d", snap.index);

                ImGui::TableNextColumn();
                ImGui::TextUnformatted(name);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    render_character_tooltip(row);
                }

                ImGui::TableNextColumn();
                ImGui::TextColored(role_color(snap), "%.*s", static_cast<int>(role.size()), role.data());

                ImGui::TableNextColumn();
                if (!snap.visible)
                {
                    ImGui::TextDisabled("%.*s", static_cast<int>(state.size()), state.data());
                }
                else
                {
                    ImGui::Text("%.*s", static_cast<int>(state.size()), state.data());
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    render_character_tooltip(row);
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
                ImGui::Text("%.1f, %.1f, %.1f", snap.position.x, snap.position.y, snap.position.z);

                ImGui::TableNextColumn();
                const bool is_player = !snap.is_npc;
                if (is_player)
                {
                    ImGui::BeginDisabled();
                }

                if (ImGui::SmallButton("Goto"))
                {
                    const bool ok = Bridge::TeleportPlayerToCharacter(snap.index, 1.0f, g_State.snap_to_ground);
                    g_State.status_message = ok
                        ? std::format("Teleported player to '{}' (#{})", name, snap.index)
                        : std::format("Failed to teleport to '{}'", name);
                }
                ImGui::SetItemTooltip("Teleport player to this character");

                ImGui::SameLine();
                if (ImGui::SmallButton("Bring"))
                {
                    const bool ok = Bridge::BringCharacterToPlayer(snap.index, 3.0f, g_State.snap_to_ground);
                    g_State.status_message = ok
                        ? std::format("Brought '{}' (#{}) in front of player", name, snap.index)
                        : std::format("Failed to bring '{}'", name);
                }
                ImGui::SetItemTooltip("Bring this character 3m ahead of player");

                if (is_player)
                {
                    ImGui::EndDisabled();
                }

                ImGui::SameLine();
                if (ImGui::SmallButton("Copy"))
                {
                    const std::string coords = std::format("{:.2f}, {:.2f}, {:.2f}",
                        snap.position.x, snap.position.y, snap.position.z);
                    ImGui::SetClipboardText(coords.c_str());
                    g_State.status_message = std::format("Copied position for '{}': {}", name, coords);
                }
                ImGui::SetItemTooltip("Copy XYZ coordinates to clipboard");

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        ImGui::Separator();
        ImGui::TextDisabled("Status: %s", g_State.status_message.c_str());

        ImGui::End();
    }
}
