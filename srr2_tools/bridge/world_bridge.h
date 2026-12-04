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

    using TriggerId = std::uintptr_t;

    enum class TriggerLocatorFlag : std::uint8_t
    {
        Active = 0,
        Drawn,
        Used,
        Interior
    };

    struct TriggerSnapshot
    {
        TriggerId id = 0;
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

    struct TriggerDetail
    {
        TriggerSnapshot summary{};
        int tracker_index = -1;
        bool has_locator = false;
        std::string locator_name;
        std::string locator_type;
        std::string event_type;
        std::uint32_t locator_id = 0;
        std::uint32_t locator_data = 0;
        bool flag_active = false;
        bool flag_drawn = false;
        bool flag_used = false;
        bool flag_interior = false;
        bool player_entered = false;
        int num_locator_triggers = 0;
        float bounding_radius = 0.0f;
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

    enum class TalkToIconType : std::uint8_t
    {
        Exclamation = 0,
        Gift = 1,
        Door = 2
    };

    struct TalkToTriggerDefaults
    {
        float trigger_radius = 1.3f;
        float y_offset = 0.0f;
        TalkToIconType icon_type = TalkToIconType::Exclamation;
        bool override_script_values = false;
    };

    struct BonusTalkToTriggerDefaults
    {
        float trigger_radius = 1.3f;
        float y_offset = 0.0f;
        float approach_radius = 5.0f;
    };

    struct TrafficAndPedsSnapshot
    {
        bool traffic_available = false;
        bool traffic_enabled = false;
        int active_traffic = 0;
        int max_traffic = 0;
        int max_traffic_cap = 5;

        bool peds_available = false;
        bool peds_enabled = false;
        int active_peds = 0;
        int max_peds = 7;
    };

    [[nodiscard]] std::optional<CameraSnapshot> ReadActiveCamera() noexcept;
    [[nodiscard]] std::vector<TriggerSnapshot> ReadTriggers(bool include_non_talk = false) noexcept;
    [[nodiscard]] std::optional<TriggerDetail> ReadTriggerDetail(TriggerId id) noexcept;
    [[nodiscard]] bool SetTriggerPosition(TriggerId id, const Vec3& position) noexcept;
    [[nodiscard]] bool SetTriggerRadius(TriggerId id, float radius) noexcept;
    [[nodiscard]] bool SetTriggerExtents(TriggerId id, const Vec3& extents) noexcept;
    [[nodiscard]] bool RotateTriggerBoxYaw(TriggerId id, float delta_degrees) noexcept;
    [[nodiscard]] bool ResetTriggerBoxAxes(TriggerId id) noexcept;
    [[nodiscard]] bool SetTriggerLocatorFlag(TriggerId id, TriggerLocatorFlag flag, bool value) noexcept;
    [[nodiscard]] bool FireTriggerNow(TriggerId id, bool enter) noexcept;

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

    [[nodiscard]] TalkToTriggerDefaults GetTalkToTriggerDefaults() noexcept;
    void SetTalkToTriggerDefaults(const TalkToTriggerDefaults& defaults) noexcept;
    void ResetTalkToTriggerDefaults() noexcept;
    int ApplyDefaultRadiusToActiveTalkToTriggers(bool include_bonus = false) noexcept;

    [[nodiscard]] BonusTalkToTriggerDefaults GetBonusTalkToTriggerDefaults() noexcept;
    void SetBonusTalkToTriggerDefaults(const BonusTalkToTriggerDefaults& defaults) noexcept;
    void ResetBonusTalkToTriggerDefaults() noexcept;
    int ApplyDefaultRadiusToActiveBonusTalkTriggers() noexcept;

    [[nodiscard]] TrafficAndPedsSnapshot ReadTrafficAndPedsSnapshot() noexcept;
    [[nodiscard]] bool SetTrafficSpawningEnabled(bool enabled) noexcept;
    [[nodiscard]] bool SetMaxTrafficCount(int max_traffic) noexcept;
    [[nodiscard]] bool ClearAllTraffic() noexcept;
    [[nodiscard]] bool SetPedSpawningEnabled(bool enabled) noexcept;
    [[nodiscard]] bool RemoveAllPeds() noexcept;
}
