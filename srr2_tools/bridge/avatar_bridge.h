#pragma once

#include <d3dx8.h>

#include <string>
#include <optional>

namespace Srr2Tools::Bridge
{
    using Vec3 = D3DXVECTOR3;

    struct AvatarSnapshot
    {
        Vec3 position{};
        Vec3 heading{};
        Vec3 velocity{};
        float speed_mps = 0.0f;
        float facing_rad = 0.0f;
        bool in_car = false;
        std::string vehicle_name;
    };

    /// Returns true when the game is in an active 3D world context where an avatar can exist.
    [[nodiscard]] bool IsAvatarWorldActive() noexcept;

    /// Reads the current player's avatar state, or returns std::nullopt if unavailable.
    [[nodiscard]] std::optional<AvatarSnapshot> ReadAvatarSnapshot(int player_id = 0) noexcept;

    /// Teleports the player's avatar (either current vehicle or on-foot character).
    [[nodiscard]] bool TeleportAvatar(const Vec3& target, bool snap_to_ground = true, int player_id = 0) noexcept;
}
