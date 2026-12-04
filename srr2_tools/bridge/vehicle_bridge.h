#pragma once

#include "bridge/avatar_bridge.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::Bridge
{
    using VehicleHandleId = std::uintptr_t;

    enum class VehicleKind : std::uint8_t
    {
        User,
        AI,
        Traffic,
        Unknown
    };

    enum class VehicleLocoKind : std::uint8_t
    {
        Physics,
        Traffic,
        Unknown
    };

    [[nodiscard]] constexpr std::string_view VehicleKindToString(VehicleKind kind) noexcept
    {
        switch (kind)
        {
        case VehicleKind::User:
            return "User";
        case VehicleKind::AI:
            return "AI";
        case VehicleKind::Traffic:
            return "Traffic";
        case VehicleKind::Unknown:
        default:
            return "Unknown";
        }
    }

    [[nodiscard]] constexpr std::string_view VehicleLocoKindToString(VehicleLocoKind loco) noexcept
    {
        switch (loco)
        {
        case VehicleLocoKind::Physics:
            return "Physics";
        case VehicleLocoKind::Traffic:
            return "Traffic";
        case VehicleLocoKind::Unknown:
        default:
            return "Unknown";
        }
    }

    struct VehicleSnapshot
    {
        VehicleHandleId id = 0;
        int central_index = -1;
        int collision_area_index = -1;
        std::string name;
        std::string driver_name;
        VehicleKind kind = VehicleKind::Unknown;
        VehicleLocoKind loco = VehicleLocoKind::Unknown;

        bool is_player_current = false;
        bool is_user_driving = false;
        bool is_husk = false;
        bool is_destroyed = false;
        bool has_driver = false;
        bool phantom_driver = false;
        bool hijacked_by_user = false;
        bool using_in_car_physics = false;
        bool has_out_of_car_sim = false;
        bool can_switch_to_traffic_loco = false;
        bool sim_controlled = false;
        bool trigger_active = false;
        bool can_sustain_damage = false;
        bool gas_brake_disabled = false;
        bool doing_jump_boost = false;
        bool out_of_control = false;
        bool airborne = false;
        bool bottomed_out = false;
        bool at_rest_for_triggers = false;
        bool wheel_interior_flag = false;
        bool visible = true;
        bool iris_transition = false;
        bool has_attached_collectible = false;

        float hit_points = 0.0f;
        float max_hit_points = 1.0f;
        float health_pct = 0.0f;
        float speed_kmh = 0.0f;
        float stuck_on_side_timer = 0.0f;
        float no_damage_timer = 0.0f;
        float damage_out_reset_timer = 0.0f;
        int num_turbos = 0;

        Vec3 position{};
        Vec3 facing{ 0.0f, 0.0f, 1.0f };
        Vec3 up{ 0.0f, 1.0f, 0.0f };
        Vec3 transverse{ 1.0f, 0.0f, 0.0f };
        Vec3 extents{ 1.0f, 0.8f, 2.0f };
        Vec3 velocity{};

        bool has_ai = false;
        std::string ai_type;
        std::string ai_state;
        float ai_desired_speed_kmh = 0.0f;
        Vec3 ai_destination{};
        Vec3 ai_next_destination{};
    };

    struct VehiclesGlobalState
    {
        int total_active = 0;
        bool global_triggers_active = false;
    };

    [[nodiscard]] VehiclesGlobalState ReadVehiclesGlobalState() noexcept;
    [[nodiscard]] std::vector<VehicleSnapshot> ReadAllVehicles() noexcept;

    [[nodiscard]] bool TeleportPlayerToVehicle(VehicleHandleId id) noexcept;
    [[nodiscard]] bool BringVehicleToPlayer(VehicleHandleId id, bool detach_traffic = true, float forward_offset = 6.0f) noexcept;
    [[nodiscard]] bool ForcePlayerEnterVehicle(VehicleHandleId id) noexcept;
    [[nodiscard]] bool ForcePlayerExitVehicle() noexcept;

    [[nodiscard]] bool SetVehiclePosition(VehicleHandleId id, const Vec3& pos, bool keep_orientation = true) noexcept;
    [[nodiscard]] bool ZeroVehicleVelocity(VehicleHandleId id) noexcept;
    [[nodiscard]] bool LaunchVehicle(VehicleHandleId id, const Vec3& velocity_delta) noexcept;
    [[nodiscard]] bool RepairVehicle(VehicleHandleId id) noexcept;
    [[nodiscard]] bool ResetVehicleOnSpot(VehicleHandleId id, bool reset_damage, bool move_onto_road) noexcept;
    [[nodiscard]] bool BlowUpVehicle(VehicleHandleId id) noexcept;
    [[nodiscard]] bool TriggerVehicleJump(VehicleHandleId id, float strength = 1.0f) noexcept;
    [[nodiscard]] bool TriggerVehicleTurbo(VehicleHandleId id) noexcept;

    [[nodiscard]] bool SetVehicleKind(VehicleHandleId id, VehicleKind kind) noexcept;
    [[nodiscard]] bool TransitVehicleToAI(VehicleHandleId id) noexcept;
    [[nodiscard]] bool SetVehicleLocoKind(VehicleHandleId id, VehicleLocoKind loco) noexcept;
    [[nodiscard]] bool SetVehicleInCarPhysics(VehicleHandleId id, bool in_car_sim) noexcept;
    [[nodiscard]] bool SetVehicleSimControlled(VehicleHandleId id, bool sim_ctrl) noexcept;
    [[nodiscard]] bool SetVehicleTriggerActive(VehicleHandleId id, bool active) noexcept;
    [[nodiscard]] bool SetVehicleCanSustainDamage(VehicleHandleId id, bool enabled) noexcept;
    [[nodiscard]] bool SetVehicleHitPoints(VehicleHandleId id, float hp) noexcept;
    [[nodiscard]] bool SetVehicleGasBrakeDisabled(VehicleHandleId id, bool disabled) noexcept;
    [[nodiscard]] bool SetVehicleDoingJumpBoost(VehicleHandleId id, bool enabled) noexcept;
    [[nodiscard]] bool SetVehicleOutOfControl(VehicleHandleId id, bool enabled) noexcept;
    [[nodiscard]] bool SetVehicleHijackedFlag(VehicleHandleId id, bool hijacked) noexcept;
    [[nodiscard]] bool SetVehicleIrisTransitionFlag(VehicleHandleId id, bool iris) noexcept;
    [[nodiscard]] bool SetVehicleVisible(VehicleHandleId id, bool visible) noexcept;

    [[nodiscard]] bool SetVehicleAIActive(VehicleHandleId id, bool active) noexcept;
    [[nodiscard]] bool SetVehicleAILimbo(VehicleHandleId id, bool limbo) noexcept;
    [[nodiscard]] bool ResetVehicleAI(VehicleHandleId id) noexcept;

    [[nodiscard]] bool SetGlobalVehicleTriggersActive(bool active) noexcept;
    [[nodiscard]] bool ClearVehiclesAroundPlayer(float radius = 15.0f) noexcept;
    [[nodiscard]] bool DetachAllVehicleCollectibles() noexcept;
}
