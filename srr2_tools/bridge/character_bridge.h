#pragma once

#include "bridge/avatar_bridge.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::Bridge
{
    enum class CharacterRole : std::uint8_t
    {
        Unknown,
        Driver,
        Reward,
        ActiveBonus,
        CompletedBonus,
        Pedestrian,
        Mission
    };

    [[nodiscard]] constexpr std::string_view RoleToString(CharacterRole role) noexcept
    {
        switch (role)
        {
        case CharacterRole::Driver:
            return "Driver";
        case CharacterRole::Reward:
            return "Reward";
        case CharacterRole::ActiveBonus:
            return "Active Bonus";
        case CharacterRole::CompletedBonus:
            return "Completed Bonus";
        case CharacterRole::Pedestrian:
            return "Pedestrian";
        case CharacterRole::Mission:
            return "Mission";
        case CharacterRole::Unknown:
        default:
            return "Unknown";
        }
    }

    struct CharacterSnapshot
    {
        int index = -1;
        std::string name;
        Vec3 position{};
        float facing_rad = 0.0f;
        float speed_mps = 0.0f;
        CharacterRole role = CharacterRole::Unknown;
        bool is_npc = true;
        bool in_car = false;
        bool visible = true;
        bool busy = false;
    };

    [[nodiscard]] int GetMaxCharacters() noexcept;
    [[nodiscard]] std::optional<CharacterSnapshot> ReadCharacterSnapshot(int index) noexcept;
    [[nodiscard]] std::vector<CharacterSnapshot> ReadAllCharacters() noexcept;
    [[nodiscard]] bool TeleportCharacterTo(int index, const Vec3& target, bool snap_to_ground = true) noexcept;
    [[nodiscard]] bool BringCharacterToPlayer(int index, float forward_offset = 3.0f, bool snap_to_ground = true) noexcept;
    [[nodiscard]] bool TeleportPlayerToCharacter(int index, float height_offset = 1.0f, bool snap_to_ground = true) noexcept;
    [[nodiscard]] bool SnapCharacterToGround(int index) noexcept;
}
