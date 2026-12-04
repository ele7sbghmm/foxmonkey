#pragma once

#include "bridge/avatar_bridge.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::Bridge
{
    using PhysEntityId = std::uintptr_t;

    enum class PhysEntityKind : std::uint8_t
    {
        StaticPhys,
        InstStatPhys,
        DynaPhys,
        InstDynaPhys,
        Vehicle,
        Character
    };

    enum class CollisionVolumeKind : std::uint8_t
    {
        Unknown,
        Sphere,
        Cylinder,
        OBBox,
        Wall,
        BBox
    };

    [[nodiscard]] constexpr std::string_view PhysEntityKindToString(PhysEntityKind kind) noexcept
    {
        switch (kind)
        {
        case PhysEntityKind::StaticPhys:
            return "StaticPhys";
        case PhysEntityKind::InstStatPhys:
            return "InstStatPhys";
        case PhysEntityKind::DynaPhys:
            return "DynaPhys";
        case PhysEntityKind::InstDynaPhys:
            return "InstDynaPhys";
        case PhysEntityKind::Vehicle:
            return "Vehicle";
        case PhysEntityKind::Character:
            return "Character";
        default:
            return "Unknown";
        }
    }

    [[nodiscard]] constexpr std::string_view CollisionVolumeKindToString(CollisionVolumeKind kind) noexcept
    {
        switch (kind)
        {
        case CollisionVolumeKind::Sphere:
            return "Sphere";
        case CollisionVolumeKind::Cylinder:
            return "Cylinder";
        case CollisionVolumeKind::OBBox:
            return "OBBox";
        case CollisionVolumeKind::Wall:
            return "Wall";
        case CollisionVolumeKind::BBox:
            return "BBox";
        case CollisionVolumeKind::Unknown:
        default:
            return "Unknown";
        }
    }

    struct CollisionVolumeSnapshot
    {
        int sub_index = 0;
        int depth = 0;
        CollisionVolumeKind kind = CollisionVolumeKind::Unknown;
        Vec3 position{};
        Vec3 box_size{};
        float sphere_radius = 0.0f;
        float cylinder_radius = 0.0f;
        float cylinder_half_length = 0.0f;
        Vec3 axis_x{ 1.0f, 0.0f, 0.0f };
        Vec3 axis_y{ 0.0f, 1.0f, 0.0f };
        Vec3 axis_z{ 0.0f, 0.0f, 1.0f };
        Vec3 half_extents{};
        bool visible = true;
        bool is_leaf = true;
    };

    struct PhysEntitySummary
    {
        PhysEntityId id = 0;
        std::string name;
        PhysEntityKind kind = PhysEntityKind::StaticPhys;
        Vec3 position{};
        float bounding_radius = 0.0f;
        int volume_count = 0;
        bool is_dynamic = false;
        bool collision_enabled = true;
        bool at_rest = true;
    };

    struct PhysEntityDetail
    {
        PhysEntitySummary summary{};
        Vec3 bbox_min{};
        Vec3 bbox_max{};
        Vec3 linear_velocity{};
        Vec3 angular_velocity{};
        float sim_scale = 1.0f;
        bool raycast_enabled = true;
        bool is_static_col = true;
        bool sim_controlled = false;
        bool can_break = false;
        std::vector<CollisionVolumeSnapshot> volumes;
    };

    [[nodiscard]] std::vector<PhysEntitySummary> ReadAllPhysEntities(bool include_static = true, bool include_dynamic = true) noexcept;
    [[nodiscard]] std::optional<PhysEntityDetail> ReadPhysEntityDetail(PhysEntityId id) noexcept;

    [[nodiscard]] bool SetPhysEntityPosition(PhysEntityId id, const Vec3& new_pos) noexcept;
    [[nodiscard]] bool SetVolumeRadius(PhysEntityId id, int sub_index, float new_radius) noexcept;
    [[nodiscard]] bool SetCylinderHalfLength(PhysEntityId id, int sub_index, float new_half_length) noexcept;
    [[nodiscard]] bool SetOBBoxHalfExtents(PhysEntityId id, int sub_index, const Vec3& new_extents) noexcept;
    [[nodiscard]] bool ScaleCollisionVolume(PhysEntityId id, int sub_index, float scale_factor) noexcept;

    [[nodiscard]] bool SetPhysCollisionEnabled(PhysEntityId id, bool enabled) noexcept;
    [[nodiscard]] bool SetPhysRaycastEnabled(PhysEntityId id, bool enabled) noexcept;
    [[nodiscard]] bool ApplyPhysImpulse(PhysEntityId id, const Vec3& direction, float force) noexcept;
    [[nodiscard]] bool ResetPhysVelocities(PhysEntityId id) noexcept;
    [[nodiscard]] bool BreakPhysEntity(PhysEntityId id) noexcept;
}
