#include "bridge/world_bridge.h"
#include "bridge/avatar_bridge.h"

#include <meta/eventlocator.h>
#include <meta/locatorevents.h>
#include <meta/locatortypes.h>
#include <meta/recttriggervolume.h>
#include <meta/spheretriggervolume.h>
#include <meta/triggerlocator.h>
#include <meta/triggervolume.h>
#include <meta/triggervolumetracker.h>
#include <mission/gameplaymanager.h>
#include <mission/mission.h>
#include <p3d/camera.hpp>
#include <p3d/view.hpp>
#include <render/RenderManager/RenderManager.h>
#include <render/RenderManager/WorldRenderLayer.h>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/coins/coinmanager.h>
#include <worldsim/hitnrunmanager.h>
#include <worldsim/redbrick/vehicle.h>
#include <worldsim/vehiclecentral.h>

#include <algorithm>
#include <cstring>

namespace Srr2Tools::Bridge
{
    namespace
    {
        struct MissionTimerLockState
        {
            bool disabled = false;
            Mission* last_mission = nullptr;
            int last_stage_index = -1;
            int locked_ms = -1;
        };

        MissionTimerLockState g_MissionTimerLock;

        [[nodiscard]] Mission* resolve_active_mission() noexcept
        {
            if (!IsAvatarWorldActive())
            {
                return nullptr;
            }

            GameplayManager* const gm = GetGameplayManager();
            return (gm != nullptr) ? gm->GetCurrentMission() : nullptr;
        }

        [[nodiscard]] constexpr Vec3 to_vec3(const rmt::Vector& v) noexcept
        {
            return Vec3{ v.x, v.y, v.z };
        }

        [[nodiscard]] bool contains_ascii_icase(const char* haystack, const char* needle) noexcept
        {
            if (haystack == nullptr || needle == nullptr || *needle == '\0')
            {
                return false;
            }

            const std::size_t needle_len = std::strlen(needle);
            for (const char* p = haystack; *p != '\0'; ++p)
            {
                std::size_t i = 0;
                while (i < needle_len && p[i] != '\0')
                {
                    char a = p[i];
                    char b = needle[i];
                    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                    if (a != b)
                    {
                        break;
                    }
                    ++i;
                }
                if (i == needle_len)
                {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] TriggerKind classify_trigger(TriggerVolume& vol) noexcept
        {
            TriggerLocator* const loc = vol.GetLocator();
            if (loc == nullptr)
            {
                return TriggerKind::AmbientTalk;
            }

            if (loc->GetDataType() == LocatorType::EVENT)
            {
                EventLocator* const evt = static_cast<EventLocator*>(loc);
                const LocatorEvent::Event evt_type = evt->GetEventType();
                if (evt_type == LocatorEvent::GENERIC_BUTTON_HANDLER_EVENT)
                {
                    if (contains_ascii_icase(vol.GetName(), "BONUS"))
                    {
                        return TriggerKind::BonusTalk;
                    }
                    return TriggerKind::TalkTo;
                }
                if (evt_type == LocatorEvent::ACTION_BUTTON)
                {
                    return TriggerKind::ActionButton;
                }
                if (evt_type == LocatorEvent::DEATH)
                {
                    return TriggerKind::Death;
                }
                if (evt_type == LocatorEvent::CHECK_POINT)
                {
                    return TriggerKind::Checkpoint;
                }
                if (evt_type == LocatorEvent::INTERIOR_ENTRANCE || evt_type == LocatorEvent::INTERIOR_EXIT)
                {
                    return TriggerKind::Interior;
                }
            }

            return TriggerKind::Other;
        }

        [[nodiscard]] Vehicle* resolve_player_avatar_vehicle() noexcept
        {
            AvatarManager* const avatar_mgr = GetAvatarManager();
            if (avatar_mgr == nullptr)
            {
                return nullptr;
            }

            Avatar* const avatar = avatar_mgr->GetAvatarForPlayer(0);
            if (avatar == nullptr)
            {
                return nullptr;
            }

            return avatar->GetVehicle();
        }

        [[nodiscard]] Vehicle* resolve_gameplay_vehicle() noexcept
        {
            GameplayManager* const gm = GetGameplayManager();
            return (gm != nullptr) ? gm->GetCurrentVehicle() : nullptr;
        }

        [[nodiscard]] Vehicle* resolve_my_vehicle() noexcept
        {
            if (Vehicle* const v = resolve_player_avatar_vehicle(); v != nullptr)
            {
                return v;
            }
            return resolve_gameplay_vehicle();
        }
    }

    std::optional<CameraSnapshot> ReadActiveCamera() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return std::nullopt;
        }

        RenderManager* const render_mgr = GetRenderManager();
        if (render_mgr == nullptr)
        {
            return std::nullopt;
        }

        WorldRenderLayer* const layer = render_mgr->pWorldRenderLayer();
        if (layer == nullptr)
        {
            return std::nullopt;
        }

        tView* const view = layer->pView(0);
        if (view == nullptr)
        {
            return std::nullopt;
        }

        tCamera* const cam = view->GetCamera();
        if (cam == nullptr)
        {
            return std::nullopt;
        }

        CameraSnapshot out{};
        const rmt::Matrix& w2c = cam->GetWorldToCameraMatrix();
        for (int row = 0; row < 4; ++row)
        {
            for (int col = 0; col < 4; ++col)
            {
                out.world_to_camera[static_cast<std::size_t>(row * 4 + col)] = w2c.m[row][col];
            }
        }

        rmt::Vector cam_pos{};
        cam->GetWorldPosition(&cam_pos);
        out.world_position = to_vec3(cam_pos);
        cam->GetFOV(&out.fov_rad, &out.aspect);
        out.near_plane = cam->GetNearPlane();
        out.far_plane = cam->GetFarPlane();
        view->GetWindow(&out.view_l, &out.view_t, &out.view_r, &out.view_b);
        return out;
    }

    std::vector<TriggerSnapshot> ReadTriggers(bool include_all) noexcept
    {
        std::vector<TriggerSnapshot> out;
        if (!IsAvatarWorldActive())
        {
            return out;
        }

        TriggerVolumeTracker* const tracker = GetTriggerVolumeTracker();
        if (tracker == nullptr)
        {
            return out;
        }

        const unsigned int count = tracker->GetNumTriggers();
        out.reserve(include_all ? count : (std::min)(count, 64u));

        for (unsigned int i = 0; i < count; ++i)
        {
            TriggerVolume* const vol = tracker->GetTrigger(i);
            if (vol == nullptr)
            {
                continue;
            }

            const TriggerKind kind = classify_trigger(*vol);
            if (!include_all &&
                kind != TriggerKind::TalkTo &&
                kind != TriggerKind::BonusTalk &&
                kind != TriggerKind::AmbientTalk &&
                kind != TriggerKind::Death)
            {
                continue;
            }

            TriggerSnapshot snap{};
            snap.kind = kind;
            snap.position = to_vec3(vol->GetPosition());
            snap.active = vol->IsActive();
            snap.player_inside = vol->IsPlayerTracking(0);

            if (const char* const vname = vol->GetName(); vname != nullptr)
            {
                snap.volume_name = vname;
            }

            if (TriggerLocator* const loc = vol->GetLocator(); loc != nullptr && loc->GetName() != nullptr && loc->GetName()[0] != '\0')
            {
                snap.label = loc->GetName();
            }
            else
            {
                snap.label = snap.volume_name;
            }

            if (vol->GetType() == TriggerVolume::SPHERE)
            {
                const auto* const sphere = static_cast<const SphereTriggerVolume*>(vol);
                snap.shape = TriggerShape::Sphere;
                snap.radius = sphere->GetSphereRadius();
            }
            else
            {
                const auto* const rect = static_cast<const RectTriggerVolume*>(vol);
                snap.shape = TriggerShape::Box;
                snap.axis_x = to_vec3(rect->GetAxisX());
                snap.axis_y = to_vec3(rect->GetAxisY());
                snap.axis_z = to_vec3(rect->GetAxisZ());
                snap.extents = Vec3{ rect->GetExtentX(), rect->GetExtentY(), rect->GetExtentZ() };
            }

            out.push_back(std::move(snap));
        }

        return out;
    }

    std::optional<HitnRunSnapshot> ReadHitnRunSnapshot() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return std::nullopt;
        }

        HitnRunManager* const hnr = GetHitnRunManager();
        if (hnr == nullptr)
        {
            return std::nullopt;
        }

        HitnRunSnapshot snap{};
        snap.value = hnr->GetHitnRunValue();
        snap.warning_threshold = hnr->GetWarningThreshold();
        snap.decay_rate = hnr->GetDecayRate();
        snap.chase_active = hnr->IsHitnRunActive();
        snap.disabled = hnr->IsHitnRunDisabled();
        snap.busting = hnr->BustingPlayer();
        return snap;
    }

    bool SetHitnRunValue(float value) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        HitnRunManager* const hnr = GetHitnRunManager();
        if (hnr == nullptr)
        {
            return false;
        }

        const float clamped = std::clamp(value, 0.0f, 100.0f);
        hnr->SetHitnRunValue(clamped);
        return true;
    }

    bool SetHitnRunDisabled(bool disabled) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        HitnRunManager* const hnr = GetHitnRunManager();
        if (hnr == nullptr)
        {
            return false;
        }

        if (disabled)
        {
            hnr->DisableHitnRun();
        }
        else
        {
            hnr->EnableHitnRun();
        }
        return true;
    }

    bool SetHitnRunDecayDisabled(bool disabled) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        HitnRunManager* const hnr = GetHitnRunManager();
        if (hnr == nullptr)
        {
            return false;
        }

        if (disabled)
        {
            hnr->DisableMeterDecay();
        }
        else
        {
            hnr->EnableMeterDecay();
        }
        return true;
    }

    bool ResetHitnRun() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        HitnRunManager* const hnr = GetHitnRunManager();
        if (hnr == nullptr)
        {
            return false;
        }

        hnr->ResetState();
        return true;
    }

    bool TriggerMaxHitnRun() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        HitnRunManager* const hnr = GetHitnRunManager();
        if (hnr == nullptr)
        {
            return false;
        }

        hnr->MaxHitnRunValue();
        return true;
    }

    VehicleSummary ReadVehicleSummary() noexcept
    {
        VehicleSummary summary{};
        if (!IsAvatarWorldActive())
        {
            return summary;
        }

        Vehicle* const avatar_car = resolve_player_avatar_vehicle();
        Vehicle* const gameplay_car = resolve_gameplay_vehicle();
        Vehicle* const my_car = (avatar_car != nullptr) ? avatar_car : gameplay_car;

        if (my_car != nullptr)
        {
            summary.has_player_vehicle = true;
            summary.player_vehicle_name = (my_car->mName != nullptr) ? my_car->mName : "<unnamed>";
            summary.player_vehicle_destroyed = my_car->IsVehicleDestroyed();
            summary.player_vehicle_health_pct = std::clamp(
                my_car->GetVehicleLifePercentage(my_car->mHitPoints), 0.0f, 1.0f);
        }

        if (VehicleCentral* const vc = GetVehicleCentral(); vc != nullptr)
        {
            summary.total_active = vc->GetNumVehicles();
            const int max_vehicles = VehicleCentral::GetMaxActiveVehicles();
            for (int i = 0; i < max_vehicles; ++i)
            {
                Vehicle* const v = vc->GetVehicle(i);
                if (v == nullptr || v == avatar_car || v == gameplay_car)
                {
                    continue;
                }
                if (v->mVehicleID != VehicleEnum::HUSKA && !v->IsVehicleDestroyed())
                {
                    ++summary.other_alive;
                }
            }
        }

        return summary;
    }

    int BlowUpAllVehiclesExceptMine() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return 0;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        if (vc == nullptr)
        {
            return 0;
        }

        Vehicle* const avatar_car = resolve_player_avatar_vehicle();
        Vehicle* const gameplay_car = resolve_gameplay_vehicle();

        int destroyed = 0;
        const int max_vehicles = VehicleCentral::GetMaxActiveVehicles();
        for (int i = 0; i < max_vehicles; ++i)
        {
            Vehicle* const v = vc->GetVehicle(i);
            if (v == nullptr || v == avatar_car || v == gameplay_car)
            {
                continue;
            }
            if (v->mVehicleID == VehicleEnum::HUSKA || v->IsVehicleDestroyed())
            {
                continue;
            }

            v->TriggerDamage(999999.0f, false);
            ++destroyed;
        }

        return destroyed;
    }

    bool RepairMyVehicle() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        Vehicle* const my_car = resolve_my_vehicle();
        if (my_car == nullptr)
        {
            return false;
        }

        my_car->ResetDamageState();
        my_car->mAlreadyPlayedExplosion = false;
        return true;
    }

    bool ResetMyVehicleOnSpot(bool reset_damage) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        Vehicle* const my_car = resolve_my_vehicle();
        if (my_car == nullptr)
        {
            return false;
        }

        my_car->ResetOnSpot(reset_damage, false);
        return true;
    }

    bool BlowUpMyVehicle() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        Vehicle* const my_car = resolve_my_vehicle();
        if (my_car == nullptr || my_car->IsVehicleDestroyed())
        {
            return false;
        }

        my_car->TriggerDamage(999999.0f, false);
        return true;
    }

    std::optional<int> ReadCoins() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return std::nullopt;
        }

        CoinManager* const cm = CoinManager::GetInstance();
        if (cm == nullptr)
        {
            return std::nullopt;
        }

        return cm->GetBankValue();
    }

    bool AddCoins(int delta) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        CoinManager* const cm = CoinManager::GetInstance();
        if (cm == nullptr)
        {
            return false;
        }

        if (delta < 0)
        {
            const int bank = cm->GetBankValue();
            const int clamped_delta = -(std::min)(bank, -delta);
            cm->AdjustBankValue(clamped_delta);
        }
        else
        {
            cm->AdjustBankValue(delta);
        }
        return true;
    }

    std::optional<MissionTimerSnapshot> ReadMissionTimerSnapshot() noexcept
    {
        Mission* const mission = resolve_active_mission();
        if (mission == nullptr)
        {
            return std::nullopt;
        }

        MissionTimerSnapshot snap{};
        if (const char* const raw_name = mission->GetName(); raw_name != nullptr)
        {
            snap.mission_name = raw_name;
        }
        snap.stage_index = mission->GetCurrentStageIndex();
        snap.num_stages = mission->GetNumStages();
        snap.time_left_ms = mission->GetMissionTimeLeftInMilliSeconds();
        snap.sunday_drive = mission->IsSundayDrive();
        snap.has_timer = (!snap.sunday_drive && snap.time_left_ms >= 0);
        snap.timer_disabled = g_MissionTimerLock.disabled;
        return snap;
    }

    bool IsMissionTimerDisabled() noexcept
    {
        return g_MissionTimerLock.disabled;
    }

    void SetMissionTimerDisabled(bool disabled) noexcept
    {
        g_MissionTimerLock.disabled = disabled;
        g_MissionTimerLock.locked_ms = -1;
        if (disabled)
        {
            TickMissionTimerLock();
        }
    }

    bool AddMissionTimeSeconds(int delta_seconds) noexcept
    {
        Mission* const mission = resolve_active_mission();
        if (mission == nullptr || mission->IsSundayDrive())
        {
            return false;
        }

        const int current_ms = mission->GetMissionTimeLeftInMilliSeconds();
        if (current_ms < 0)
        {
            return false;
        }

        const int next_ms = (std::max)(current_ms + delta_seconds * 1000, 5000);
        mission->SetMissionTime(next_ms);

        if (g_MissionTimerLock.disabled)
        {
            g_MissionTimerLock.last_mission = mission;
            g_MissionTimerLock.last_stage_index = mission->GetCurrentStageIndex();
            g_MissionTimerLock.locked_ms = next_ms;
        }
        return true;
    }

    void TickMissionTimerLock() noexcept
    {
        if (!g_MissionTimerLock.disabled)
        {
            return;
        }

        Mission* const mission = resolve_active_mission();
        if (mission == nullptr || mission->IsSundayDrive())
        {
            g_MissionTimerLock.last_mission = nullptr;
            g_MissionTimerLock.last_stage_index = -1;
            g_MissionTimerLock.locked_ms = -1;
            return;
        }

        const int stage_idx = mission->GetCurrentStageIndex();
        const int current_ms = mission->GetMissionTimeLeftInMilliSeconds();
        if (current_ms < 0)
        {
            g_MissionTimerLock.last_mission = mission;
            g_MissionTimerLock.last_stage_index = stage_idx;
            g_MissionTimerLock.locked_ms = -1;
            return;
        }

        if (mission != g_MissionTimerLock.last_mission ||
            stage_idx != g_MissionTimerLock.last_stage_index ||
            g_MissionTimerLock.locked_ms < 0 ||
            current_ms > g_MissionTimerLock.locked_ms + 500)
        {
            g_MissionTimerLock.last_mission = mission;
            g_MissionTimerLock.last_stage_index = stage_idx;
            g_MissionTimerLock.locked_ms = (std::max)(current_ms, 5000);
        }

        mission->SetMissionTime(g_MissionTimerLock.locked_ms);
    }
}
