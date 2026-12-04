#pragma once

#include <d3dx8.h>

#include <cstdint>
#include <optional>
#include <string>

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

    struct InteriorStateSnapshot
    {
        bool available = false;
        bool is_inside = false;
        bool is_entering = false;
        bool is_exiting = false;
        int raw_state = 0; // 0=NONE, 1=ENTER, 2=EXIT, 3=INSIDE
        bool raw_in = false;
        bool entry_requested = false;
        bool interior_loaded = false;
        bool gags_loaded = false;
        bool playing_is_movie_dialog = false;
        bool level_slot_frozen = false;

        std::uint64_t current_interior_uid = 0;
        std::uint64_t loaded_interior_uid = 0;
        std::string current_interior_name;
        std::string loaded_interior_name;
        std::string classified_point_name;

        Vec3 exit_pos{};
        float exit_facing_rad = 0.0f;
        bool desync_detected = false;
    };

    struct AvatarExtendedState
    {
        AvatarSnapshot base{};
        InteriorStateSnapshot interior{};

        bool has_character = false;
        std::string character_name;
        std::string ai_state;
        std::string next_ai_state;
        bool getting_in_or_out = false;
        std::string target_vehicle_name;

        bool controller_active = false;
        std::string controller_intention;
        std::string preserve_intention;
        bool has_action_handler = false;

        bool busy = false;
        bool shocked = false;
        bool jumping = false;
        bool standing = false;
        bool turbo = false;
        bool simple_loco = false;
        bool solve_collisions = true;
        bool do_ground_intersect = true;
        bool in_collision = false;
        bool collided_this_frame = false;
        bool collided_with_vehicle = false;
        bool surfing = false;
        bool visible = true;
        bool sim_controlled = false;
        int collision_area_index = -1;

        std::string terrain_type;
        bool terrain_is_interior = false;
        Vec3 ground_pos{};
        Vec3 ground_normal{ 0.0f, 1.0f, 0.0f };
        float ground_y_vel = 0.0f;
        float y_adjust = 0.0f;
        float desired_speed = 0.0f;
        float max_speed = 0.0f;
    };

    /// Returns true when the game is in an active 3D world context where an avatar can exist.
    [[nodiscard]] bool IsAvatarWorldActive() noexcept;

    /// Reads the current player's avatar state, or returns std::nullopt if unavailable.
    [[nodiscard]] std::optional<AvatarSnapshot> ReadAvatarSnapshot(int player_id = 0) noexcept;

    /// Teleports the player's avatar (either current vehicle or on-foot character).
    [[nodiscard]] bool TeleportAvatar(const Vec3& target, bool snap_to_ground = true, int player_id = 0) noexcept;

    /// Reads combined avatar, interior/exterior, and character physics/AI states.
    [[nodiscard]] std::optional<AvatarExtendedState> ReadAvatarExtendedState(int player_id = 0) noexcept;

    [[nodiscard]] bool SetInteriorRawState(int raw_state) noexcept;
    [[nodiscard]] bool SetInteriorRawInFlag(bool in_flag) noexcept;
    [[nodiscard]] bool SetInteriorEntryRequested(bool requested) noexcept;
    [[nodiscard]] bool ForceSwitchToInterior() noexcept;
    [[nodiscard]] bool ForceSwitchToExterior() noexcept;
    [[nodiscard]] bool SetLevelSlotFrozen(bool frozen) noexcept;
    [[nodiscard]] bool TeleportToInteriorExitPos(int player_id = 0) noexcept;
    [[nodiscard]] bool TriggerCharacterPosResetEvent() noexcept;

    [[nodiscard]] bool SetAvatarControllerActive(bool active, int player_id = 0) noexcept;
    [[nodiscard]] bool SetAvatarSolveCollisions(bool enabled, int player_id = 0) noexcept;
    [[nodiscard]] bool SetAvatarGroundIntersect(bool enabled, int player_id = 0) noexcept;
    [[nodiscard]] bool SetAvatarTurbo(bool enabled, int player_id = 0) noexcept;
    [[nodiscard]] bool SetAvatarSimpleLoco(bool enabled, int player_id = 0) noexcept;
    [[nodiscard]] bool SetAvatarBusy(bool busy, int player_id = 0) noexcept;
    [[nodiscard]] bool SetAvatarJumping(bool jumping, int player_id = 0) noexcept;
    [[nodiscard]] bool ClearAvatarActionController(int player_id = 0) noexcept;
    [[nodiscard]] bool ClearAvatarActionHandlers(int player_id = 0) noexcept;
    [[nodiscard]] bool ResetAvatarStateManager(int player_id = 0) noexcept;
    [[nodiscard]] bool SnapAvatarToGround(int player_id = 0) noexcept;
    [[nodiscard]] bool ShockAvatar(float seconds = 1.5f, int player_id = 0) noexcept;
    [[nodiscard]] bool KickAvatar(int player_id = 0) noexcept;
    [[nodiscard]] bool SlamAvatar(int player_id = 0) noexcept;
}
