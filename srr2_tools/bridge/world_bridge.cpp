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
#include <mission/bonusmissioninfo.h>
#include <mission/gameplaymanager.h>
#include <mission/mission.h>
#include <mission/objectives/talktoobjective.h>
#include <p3d/camera.hpp>
#include <p3d/view.hpp>
#include <render/RenderManager/RenderManager.h>
#include <render/RenderManager/WorldRenderLayer.h>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/coins/coinmanager.h>
#include <worldsim/hitnrunmanager.h>
#include <worldsim/ped/pedestrianmanager.h>
#include <worldsim/redbrick/vehicle.h>
#include <worldsim/traffic/trafficmanager.h>
#include <worldsim/vehiclecentral.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>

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

        [[nodiscard]] TriggerSnapshot fill_trigger_snapshot(TriggerVolume& vol, TriggerKind kind) noexcept
        {
            TriggerSnapshot snap{};
            snap.id = reinterpret_cast<TriggerId>(&vol);
            snap.kind = kind;
            snap.position = to_vec3(vol.GetPosition());
            snap.active = vol.IsActive();
            snap.player_inside = vol.IsPlayerTracking(0);

            if (const char* const vname = vol.GetName(); vname != nullptr)
            {
                snap.volume_name = vname;
            }

            if (TriggerLocator* const loc = vol.GetLocator(); loc != nullptr && loc->GetName() != nullptr && loc->GetName()[0] != '\0')
            {
                snap.label = loc->GetName();
            }
            else
            {
                snap.label = snap.volume_name;
            }

            if (vol.GetType() == TriggerVolume::SPHERE)
            {
                const auto* const sphere = static_cast<const SphereTriggerVolume*>(&vol);
                snap.shape = TriggerShape::Sphere;
                snap.radius = sphere->GetSphereRadius();
            }
            else
            {
                const auto* const rect = static_cast<const RectTriggerVolume*>(&vol);
                snap.shape = TriggerShape::Box;
                snap.axis_x = to_vec3(rect->GetAxisX());
                snap.axis_y = to_vec3(rect->GetAxisY());
                snap.axis_z = to_vec3(rect->GetAxisZ());
                snap.extents = Vec3{ rect->GetExtentX(), rect->GetExtentY(), rect->GetExtentZ() };
            }

            return snap;
        }

        [[nodiscard]] TriggerVolume* find_live_trigger(TriggerId id, int* out_index = nullptr) noexcept
        {
            if (out_index != nullptr)
            {
                *out_index = -1;
            }

            if (id == 0 || !IsAvatarWorldActive())
            {
                return nullptr;
            }

            TriggerVolumeTracker* const tracker = GetTriggerVolumeTracker();
            if (tracker == nullptr)
            {
                return nullptr;
            }

            const unsigned int count = tracker->GetNumTriggers();
            for (unsigned int i = 0; i < count; ++i)
            {
                TriggerVolume* const vol = tracker->GetTrigger(i);
                if (vol != nullptr && reinterpret_cast<TriggerId>(vol) == id)
                {
                    if (out_index != nullptr)
                    {
                        *out_index = static_cast<int>(i);
                    }
                    return vol;
                }
            }

            return nullptr;
        }

        [[nodiscard]] const char* locator_type_name(LocatorType::Type type) noexcept
        {
            const int idx = static_cast<int>(type);
            if (idx >= 0 && idx < LocatorType::NUM_TYPES)
            {
                return LocatorType::Name[idx];
            }
            return "Unknown";
        }

        [[nodiscard]] const char* locator_event_name(LocatorEvent::Event evt) noexcept
        {
            switch (evt)
            {
            case LocatorEvent::DYNAMIC_ZONE:
                return "Dynamic Zone";
            case LocatorEvent::OCCLUSION_ZONE:
                return "Occlusion Zone";
            case LocatorEvent::CAR_DOOR:
                return "Car Door";
            case LocatorEvent::ACTION_BUTTON:
                return "Action Button";
            case LocatorEvent::INTERIOR_ENTRANCE:
                return "Interior Entrance";
            case LocatorEvent::GENERIC_BUTTON_HANDLER_EVENT:
                return "Talk / Generic Button";
            case LocatorEvent::FOUNTAIN_JUMP:
                return "Jump on Fountain";
            case LocatorEvent::LOAD_PED_MODEL_GROUP:
                return "Load Pedestrian Model Group";
            case LocatorEvent::GAG:
                return "Gag";
            default:
                break;
            }

            const int idx = static_cast<int>(evt);
            if (idx >= 0 && idx < static_cast<int>(LocatorEvent::SPECIAL))
            {
                return LocatorEvent::Name[idx];
            }
            return "Unknown";
        }

        [[nodiscard]] Locator::Flag to_locator_flag(TriggerLocatorFlag flag) noexcept
        {
            switch (flag)
            {
            case TriggerLocatorFlag::Active:
                return Locator::ACTIVE;
            case TriggerLocatorFlag::Drawn:
                return Locator::DRAWN;
            case TriggerLocatorFlag::Used:
                return Locator::USED;
            case TriggerLocatorFlag::Interior:
            default:
                return Locator::INTERIOR;
            }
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

            out.push_back(fill_trigger_snapshot(*vol, kind));
        }

        return out;
    }

    std::optional<TriggerDetail> ReadTriggerDetail(TriggerId id) noexcept
    {
        int tracker_index = -1;
        TriggerVolume* const vol = find_live_trigger(id, &tracker_index);
        if (vol == nullptr)
        {
            return std::nullopt;
        }

        TriggerDetail detail{};
        const TriggerKind kind = classify_trigger(*vol);
        detail.summary = fill_trigger_snapshot(*vol, kind);
        detail.tracker_index = tracker_index;

        rmt::Sphere bound{};
        vol->GetBoundingSphere(&bound);
        detail.bounding_radius = bound.radius;

        if (TriggerLocator* const loc = vol->GetLocator(); loc != nullptr)
        {
            detail.has_locator = true;
            if (const char* const lname = loc->GetName(); lname != nullptr)
            {
                detail.locator_name = lname;
            }
            const LocatorType::Type loc_type = loc->GetDataType();
            detail.locator_type = locator_type_name(loc_type);
            if (loc_type == LocatorType::EVENT)
            {
                const auto* const evt = static_cast<const EventLocator*>(loc);
                detail.event_type = locator_event_name(evt->GetEventType());
            }
            detail.locator_id = loc->GetID();
            detail.locator_data = loc->GetData();
            detail.flag_active = loc->GetFlag(Locator::ACTIVE);
            detail.flag_drawn = loc->GetFlag(Locator::DRAWN);
            detail.flag_used = loc->GetFlag(Locator::USED);
            detail.flag_interior = loc->GetFlag(Locator::INTERIOR);
            detail.player_entered = loc->GetPlayerEntered();
            detail.num_locator_triggers = static_cast<int>(loc->GetNumTriggers());
        }

        return detail;
    }

    bool SetTriggerPosition(TriggerId id, const Vec3& position) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr)
        {
            return false;
        }

        if (vol->GetType() == TriggerVolume::RECTANGLE)
        {
            auto* const rect = static_cast<RectTriggerVolume*>(vol);
            rmt::Matrix m;
            m.Identity();
            m.Row(0) = rect->GetAxisX();
            m.Row(1) = rect->GetAxisY();
            m.Row(2) = rect->GetAxisZ();
            m.Row(3) = rmt::Vector(position.x, position.y, position.z);
            rect->SetTransform(m);
        }
        else
        {
            vol->SetPosition(rmt::Vector(position.x, position.y, position.z));
        }

        return true;
    }

    bool SetTriggerRadius(TriggerId id, float radius) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr || vol->GetType() != TriggerVolume::SPHERE)
        {
            return false;
        }

        const float clamped = std::clamp(radius, 0.05f, 500.0f);
        static_cast<SphereTriggerVolume*>(vol)->SetSphereRadius(clamped);
        return true;
    }

    bool SetTriggerExtents(TriggerId id, const Vec3& extents) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr || vol->GetType() != TriggerVolume::RECTANGLE)
        {
            return false;
        }

        auto* const rect = static_cast<RectTriggerVolume*>(vol);
        rect->SetExtentX(std::clamp(extents.x, 0.05f, 500.0f));
        rect->SetExtentY(std::clamp(extents.y, 0.05f, 500.0f));
        rect->SetExtentZ(std::clamp(extents.z, 0.05f, 500.0f));
        return true;
    }

    bool RotateTriggerBoxYaw(TriggerId id, float delta_degrees) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr || vol->GetType() != TriggerVolume::RECTANGLE)
        {
            return false;
        }

        auto* const rect = static_cast<RectTriggerVolume*>(vol);
        const float rad = delta_degrees * (std::numbers::pi_v<float> / 180.0f);
        const float c = std::cos(rad);
        const float s = std::sin(rad);

        const auto rotate_y = [c, s](const rmt::Vector& v) noexcept {
            return rmt::Vector(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
        };

        rmt::Matrix m;
        m.Identity();
        m.Row(0) = rotate_y(rect->GetAxisX());
        m.Row(1) = rotate_y(rect->GetAxisY());
        m.Row(2) = rotate_y(rect->GetAxisZ());
        m.Row(3) = rect->GetPosition();
        rect->SetTransform(m);
        return true;
    }

    bool ResetTriggerBoxAxes(TriggerId id) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr || vol->GetType() != TriggerVolume::RECTANGLE)
        {
            return false;
        }

        auto* const rect = static_cast<RectTriggerVolume*>(vol);
        rmt::Matrix m;
        m.Identity();
        m.Row(3) = rect->GetPosition();
        rect->SetTransform(m);
        return true;
    }

    bool SetTriggerLocatorFlag(TriggerId id, TriggerLocatorFlag flag, bool value) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr)
        {
            return false;
        }

        TriggerLocator* const loc = vol->GetLocator();
        if (loc == nullptr)
        {
            return false;
        }

        loc->SetFlag(to_locator_flag(flag), value);
        return true;
    }

    bool FireTriggerNow(TriggerId id, bool enter) noexcept
    {
        TriggerVolume* const vol = find_live_trigger(id);
        if (vol == nullptr)
        {
            return false;
        }

        vol->Trigger(0, enter);
        return true;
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

    TalkToTriggerDefaults GetTalkToTriggerDefaults() noexcept
    {
        return TalkToTriggerDefaults{
            .trigger_radius = TalkToObjective::GetDefaultTriggerRadius(),
            .y_offset = TalkToObjective::GetDefaultYOffset(),
            .icon_type = static_cast<TalkToIconType>(TalkToObjective::GetDefaultIconType()),
            .override_script_values = TalkToObjective::GetOverrideScriptValues(),
        };
    }

    void SetTalkToTriggerDefaults(const TalkToTriggerDefaults& defaults) noexcept
    {
        TalkToObjective::SetDefaultTriggerRadius(std::clamp(defaults.trigger_radius, 0.05f, 500.0f));
        TalkToObjective::SetDefaultYOffset(std::clamp(defaults.y_offset, -50.0f, 50.0f));

        TalkToObjective::IconType icon = TalkToObjective::EXCLAMATION;
        switch (defaults.icon_type)
        {
        case TalkToIconType::Gift:
            icon = TalkToObjective::GIFT;
            break;
        case TalkToIconType::Door:
            icon = TalkToObjective::DOOR;
            break;
        case TalkToIconType::Exclamation:
        default:
            icon = TalkToObjective::EXCLAMATION;
            break;
        }
        TalkToObjective::SetDefaultIconType(icon);
        TalkToObjective::SetOverrideScriptValues(defaults.override_script_values);
    }

    void ResetTalkToTriggerDefaults() noexcept
    {
        TalkToObjective::SetDefaultTriggerRadius(1.3f);
        TalkToObjective::SetDefaultYOffset(0.0f);
        TalkToObjective::SetDefaultIconType(TalkToObjective::EXCLAMATION);
        TalkToObjective::SetOverrideScriptValues(false);
    }

    int ApplyDefaultRadiusToActiveTalkToTriggers(bool include_bonus) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return 0;
        }

        TriggerVolumeTracker* const tracker = GetTriggerVolumeTracker();
        if (tracker == nullptr)
        {
            return 0;
        }

        const float target_radius = TalkToObjective::GetDefaultTriggerRadius();
        int updated = 0;

        const unsigned int count = tracker->GetNumTriggers();
        for (unsigned int i = 0; i < count; ++i)
        {
            TriggerVolume* const vol = tracker->GetTrigger(i);
            if (vol == nullptr || vol->GetType() != TriggerVolume::SPHERE)
            {
                continue;
            }

            const TriggerKind kind = classify_trigger(*vol);
            if (kind != TriggerKind::TalkTo && !(include_bonus && kind == TriggerKind::BonusTalk))
            {
                continue;
            }

            static_cast<SphereTriggerVolume*>(vol)->SetSphereRadius(target_radius);
            ++updated;
        }

        return updated;
    }

    BonusTalkToTriggerDefaults GetBonusTalkToTriggerDefaults() noexcept
    {
        return BonusTalkToTriggerDefaults{
            .trigger_radius = BonusMissionInfo::GetDefaultTriggerRadius(),
            .y_offset = BonusMissionInfo::GetDefaultYOffset(),
            .approach_radius = BonusMissionInfo::GetDefaultApproachRadius(),
        };
    }

    void SetBonusTalkToTriggerDefaults(const BonusTalkToTriggerDefaults& defaults) noexcept
    {
        BonusMissionInfo::SetDefaultTriggerRadius(std::clamp(defaults.trigger_radius, 0.05f, 500.0f));
        BonusMissionInfo::SetDefaultYOffset(std::clamp(defaults.y_offset, -50.0f, 50.0f));
        BonusMissionInfo::SetDefaultApproachRadius(std::clamp(defaults.approach_radius, 0.05f, 500.0f));
    }

    void ResetBonusTalkToTriggerDefaults() noexcept
    {
        BonusMissionInfo::SetDefaultTriggerRadius(1.3f);
        BonusMissionInfo::SetDefaultYOffset(0.0f);
        BonusMissionInfo::SetDefaultApproachRadius(5.0f);
    }

    int ApplyDefaultRadiusToActiveBonusTalkTriggers() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return 0;
        }

        TriggerVolumeTracker* const tracker = GetTriggerVolumeTracker();
        if (tracker == nullptr)
        {
            return 0;
        }

        const float target_radius = BonusMissionInfo::GetDefaultTriggerRadius();
        int updated = 0;

        const unsigned int count = tracker->GetNumTriggers();
        for (unsigned int i = 0; i < count; ++i)
        {
            TriggerVolume* const vol = tracker->GetTrigger(i);
            if (vol == nullptr || vol->GetType() != TriggerVolume::SPHERE)
            {
                continue;
            }

            if (classify_trigger(*vol) != TriggerKind::BonusTalk)
            {
                continue;
            }

            static_cast<SphereTriggerVolume*>(vol)->SetSphereRadius(target_radius);
            ++updated;
        }

        return updated;
    }

    TrafficAndPedsSnapshot ReadTrafficAndPedsSnapshot() noexcept
    {
        TrafficAndPedsSnapshot snap{};
        if (!IsAvatarWorldActive())
        {
            return snap;
        }

        if (TrafficManager::mInstance != nullptr)
        {
            TrafficManager* const tm = TrafficManager::GetInstance();
            snap.traffic_available = true;
            snap.traffic_enabled = tm->IsTrafficEnabled();
            snap.active_traffic = tm->GetNumTraffic();
            snap.max_traffic = tm->GetMaxTraffic();
            snap.max_traffic_cap = TrafficManager::GetMaxTrafficCap();
        }

        if (PedestrianManager::mInstance != nullptr)
        {
            PedestrianManager* const pm = PedestrianManager::GetInstance();
            snap.peds_available = true;
            snap.peds_enabled = pm->IsAddingPedsAllowed();
            snap.active_peds = pm->mActivePeds.GetNumElems();
            snap.max_peds = PedestrianManager::GetMaxPedestrians();
        }

        return snap;
    }

    bool SetTrafficSpawningEnabled(bool enabled) noexcept
    {
        if (!IsAvatarWorldActive() || TrafficManager::mInstance == nullptr)
        {
            return false;
        }

        TrafficManager* const tm = TrafficManager::GetInstance();
        if (enabled)
        {
            tm->EnableTraffic();
        }
        else
        {
            tm->DisableTraffic();
        }
        return true;
    }

    bool SetMaxTrafficCount(int max_traffic) noexcept
    {
        if (!IsAvatarWorldActive() || TrafficManager::mInstance == nullptr)
        {
            return false;
        }

        TrafficManager::GetInstance()->SetMaxTraffic(std::clamp(max_traffic, 0, TrafficManager::GetMaxTrafficCap()));
        return true;
    }

    bool ClearAllTraffic() noexcept
    {
        if (!IsAvatarWorldActive() || TrafficManager::mInstance == nullptr)
        {
            return false;
        }

        TrafficManager::GetInstance()->ClearTrafficInSphere(rmt::Sphere(rmt::Vector(0.0f, 0.0f, 0.0f), 100000.0f));
        return true;
    }

    bool SetPedSpawningEnabled(bool enabled) noexcept
    {
        if (!IsAvatarWorldActive() || PedestrianManager::mInstance == nullptr)
        {
            return false;
        }

        PedestrianManager::GetInstance()->AllowAddingPeds(enabled);
        return true;
    }

    bool RemoveAllPeds() noexcept
    {
        if (!IsAvatarWorldActive() || PedestrianManager::mInstance == nullptr)
        {
            return false;
        }

        PedestrianManager::GetInstance()->RemoveAllPeds();
        return true;
    }
}
