#pragma once

#include "bridge/avatar_bridge.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Srr2Tools::Bridge
{
    struct CameraSnapshot
    {
        std::array<float, 16> world_to_camera{};
        Vec3 world_position{};
        float fov_rad = 0.0f;
        float aspect = 1.0f;
        float near_plane = 0.1f;
        float far_plane = 1000.0f;
        float view_l = 0.0f;
        float view_t = 0.0f;
        float view_r = 1.0f;
        float view_b = 1.0f;
    };

    enum class TriggerKind : std::uint8_t
    {
        TalkTo,
        BonusTalk,
        AmbientTalk,
        Death,
        ActionButton,
        Checkpoint,
        Interior,
        Other
    };

    enum class TriggerShape : std::uint8_t
    {
        Sphere,
        Box
    };

    [[nodiscard]] constexpr std::string_view TriggerKindToString(TriggerKind kind) noexcept
    {
        switch (kind)
        {
        case TriggerKind::TalkTo:
            return "TalkTo";
        case TriggerKind::BonusTalk:
            return "BonusTalk";
        case TriggerKind::AmbientTalk:
            return "AmbientTalk";
        case TriggerKind::Death:
            return "Death";
        case TriggerKind::ActionButton:
            return "ActionButton";
        case TriggerKind::Checkpoint:
            return "Checkpoint";
        case TriggerKind::Interior:
            return "Interior";
        case TriggerKind::Other:
        default:
            return "Other";
        }
    }

    struct TriggerSnapshot
    {
        std::string label;
        std::string volume_name;
        TriggerKind kind = TriggerKind::Other;
        TriggerShape shape = TriggerShape::Sphere;
        Vec3 position{};
        float radius = 1.0f;
        Vec3 axis_x{ 1.0f, 0.0f, 0.0f };
        Vec3 axis_y{ 0.0f, 1.0f, 0.0f };
        Vec3 axis_z{ 0.0f, 0.0f, 1.0f };
        Vec3 extents{ 1.0f, 1.0f, 1.0f };
        bool active = false;
        bool player_inside = false;
    };

    struct HitnRunSnapshot
    {
        float value = 0.0f;
        float warning_threshold = 0.0f;
        float decay_rate = 0.0f;
        bool chase_active = false;
        bool disabled = false;
        bool busting = false;
    };

    struct VehicleSummary
    {
        int total_active = 0;
        int other_alive = 0;
        bool has_player_vehicle = false;
        std::string player_vehicle_name;
        float player_vehicle_health_pct = 0.0f;
        bool player_vehicle_destroyed = false;
    };

    struct MissionTimerSnapshot
    {
        std::string mission_name;
        int stage_index = -1;
        int num_stages = 0;
        int time_left_ms = -1;
        bool sunday_drive = false;
        bool has_timer = false;
        bool timer_disabled = false;
    };

    [[nodiscard]] std::optional<CameraSnapshot> ReadActiveCamera() noexcept;
    [[nodiscard]] std::vector<TriggerSnapshot> ReadTriggers(bool include_non_talk = false) noexcept;

    [[nodiscard]] std::optional<HitnRunSnapshot> ReadHitnRunSnapshot() noexcept;
    [[nodiscard]] bool SetHitnRunValue(float value) noexcept;
    [[nodiscard]] bool SetHitnRunDisabled(bool disabled) noexcept;
    [[nodiscard]] bool SetHitnRunDecayDisabled(bool disabled) noexcept;
    [[nodiscard]] bool ResetHitnRun() noexcept;
    [[nodiscard]] bool TriggerMaxHitnRun() noexcept;

    [[nodiscard]] VehicleSummary ReadVehicleSummary() noexcept;
    [[nodiscard]] int BlowUpAllVehiclesExceptMine() noexcept;
    [[nodiscard]] bool RepairMyVehicle() noexcept;
    [[nodiscard]] bool ResetMyVehicleOnSpot(bool reset_damage = false) noexcept;
    [[nodiscard]] bool BlowUpMyVehicle() noexcept;

    [[nodiscard]] std::optional<int> ReadCoins() noexcept;
    [[nodiscard]] bool AddCoins(int delta) noexcept;

    [[nodiscard]] std::optional<MissionTimerSnapshot> ReadMissionTimerSnapshot() noexcept;
    [[nodiscard]] bool IsMissionTimerDisabled() noexcept;
    void SetMissionTimerDisabled(bool disabled) noexcept;
    [[nodiscard]] bool AddMissionTimeSeconds(int delta_seconds) noexcept;
    void TickMissionTimerLock() noexcept;
}
