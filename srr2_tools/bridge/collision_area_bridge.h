#pragma once

#include "bridge/phys_bridge.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::Bridge
{
    using CollisionObjectId = std::uintptr_t;

    enum class CollisionAreaSlotKind : std::uint8_t
    {
        Reserved,
        Vehicle,
        Character,
        Camera,
        Unknown
    };

    enum class CollisionObjectRole : std::uint8_t
    {
        Default,
        Vehicle,
        VehicleGroundPlane,
        MoveableGroundPlane,
        Fence,
        Static,
        Moveable,
        PlayerCharacter,
        NPCharacter,
        MoveableAnim,
        CameraSphere,
        StateProp,
        ActorStateProp,
        Unknown
    };

    [[nodiscard]] constexpr std::string_view CollisionAreaSlotKindToString(CollisionAreaSlotKind kind) noexcept
    {
        switch (kind)
        {
        case CollisionAreaSlotKind::Reserved:
            return "Reserved";
        case CollisionAreaSlotKind::Vehicle:
            return "Vehicle";
        case CollisionAreaSlotKind::Character:
            return "Character";
        case CollisionAreaSlotKind::Camera:
            return "Camera";
        case CollisionAreaSlotKind::Unknown:
        default:
            return "Unknown";
        }
    }

    [[nodiscard]] constexpr std::string_view CollisionObjectRoleToString(CollisionObjectRole role) noexcept
    {
        switch (role)
        {
        case CollisionObjectRole::Default:
            return "Default";
        case CollisionObjectRole::Vehicle:
            return "Vehicle";
        case CollisionObjectRole::VehicleGroundPlane:
            return "VehGround";
        case CollisionObjectRole::MoveableGroundPlane:
            return "DynGround";
        case CollisionObjectRole::Fence:
            return "Fence";
        case CollisionObjectRole::Static:
            return "Static";
        case CollisionObjectRole::Moveable:
            return "Moveable";
        case CollisionObjectRole::PlayerCharacter:
            return "PlayerChar";
        case CollisionObjectRole::NPCharacter:
            return "NPChar";
        case CollisionObjectRole::MoveableAnim:
            return "AnimObj";
        case CollisionObjectRole::CameraSphere:
            return "CamSphere";
        case CollisionObjectRole::StateProp:
            return "StateProp";
        case CollisionObjectRole::ActorStateProp:
            return "ActorProp";
        case CollisionObjectRole::Unknown:
        default:
            return "Unknown";
        }
    }

    struct CollisionAreaInfo
    {
        int area_index = -1;
        CollisionAreaSlotKind slot_kind = CollisionAreaSlotKind::Unknown;
        bool allocated = false;
        bool active = false;
        bool cm_activated = false;
        bool is_player_character = false;
        bool is_player_vehicle = false;
        bool is_player_camera = false;
        bool has_world_position = false;
        Vec3 world_position{};
        std::string owner_label;
        int object_count = 0;
        int pair_count = 0;
        int collision_count = 0;
        int active_fence_pool_count = 0;
    };

    struct CollisionAreaObjectSnapshot
    {
        CollisionObjectId id = 0;
        int area_index = -1;
        int list_index = -1;
        std::string name;
        CollisionObjectRole role = CollisionObjectRole::Unknown;
        int raw_ai_ref_index = 0;
        std::uintptr_t sim_state_ptr = 0;
        std::uintptr_t ai_ref_ptr = 0;
        Vec3 position{};
        float bounding_radius = 0.0f;
        int default_area = 0;
        int fence_pool_slot = -1;
        bool is_static = false;
        bool is_manual_update = false;
        bool collision_enabled = true;
        bool raycast_enabled = true;
        bool auto_pair = true;
        std::vector<CollisionVolumeSnapshot> volumes;
    };

    struct CollisionAreasOverview
    {
        int num_areas = 0;
        int player_char_area = -1;
        int player_vehicle_area = -1;
        int player_camera_area = -1;
        bool player_in_vehicle = false;
        int active_local_area = -1;
        std::vector<CollisionAreaInfo> areas;
    };

    struct WheelGroundPlaneSnapshot
    {
        int wheel_index = 0;
        std::string wheel_label;
        Vec3 wheel_world_pos{};
        Vec3 suspension_world_pos{};
        Vec3 plane_pos{};
        Vec3 plane_normal{ 0.0f, 1.0f, 0.0f };
        Vec3 used_normal{ 0.0f, 1.0f, 0.0f };
        float wheel_radius = 0.0f;
        float y_offset = 0.0f;
        bool found_plane = false;
        bool wheel_in_collision = false;
        bool bottomed_out = false;
        bool interior_terrain = false;
        bool normal_overridden = false;
        bool is_lowest_y_driver = false;
        bool is_most_upright_driver = false;
        std::string terrain_type;
    };

    struct VehicleWheelGroundPlanesSnapshot
    {
        int area_index = -1;
        std::string vehicle_name;
        bool is_player_vehicle = false;
        bool using_physics_loco = false;
        bool has_vehicle_ground_plane = false;
        Vec3 vehicle_ground_plane_pos{};
        Vec3 vehicle_ground_plane_normal{ 0.0f, 1.0f, 0.0f };
        std::array<WheelGroundPlaneSnapshot, 4> wheels{};
    };

    [[nodiscard]] CollisionAreasOverview ReadCollisionAreasOverview() noexcept;
    [[nodiscard]] std::vector<CollisionAreaObjectSnapshot> ReadCollisionAreaObjects(int area_index) noexcept;
    [[nodiscard]] std::optional<VehicleWheelGroundPlanesSnapshot> ReadVehicleWheelGroundPlanesForArea(int area_index) noexcept;
    [[nodiscard]] bool SetCollisionAreaObjectCollisionEnabled(int area_index, CollisionObjectId id, bool enabled) noexcept;
    [[nodiscard]] bool SetCollisionAreaObjectRaycastEnabled(int area_index, CollisionObjectId id, bool enabled) noexcept;
}
