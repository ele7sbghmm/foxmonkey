#include "bridge/vehicle_bridge.h"
#include "bridge/avatar_bridge.h"

#include <ai/vehicle/vehicleai.h>
#include <mission/gameplaymanager.h>
#include <simcommon/simstate.hpp>
#include <simcommon/simstatearticulated.hpp>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/character/character.h>
#include <worldsim/redbrick/vehicle.h>
#include <worldsim/vehiclecentral.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Srr2Tools::Bridge
{
    namespace
    {
        [[nodiscard]] constexpr Vec3 to_vec3(const rmt::Vector& v) noexcept
        {
            return Vec3{ v.x, v.y, v.z };
        }

        [[nodiscard]] constexpr VehicleKind to_vehicle_kind(VehicleType vt) noexcept
        {
            switch (vt)
            {
            case VT_USER:
                return VehicleKind::User;
            case VT_AI:
                return VehicleKind::AI;
            case VT_TRAFFIC:
                return VehicleKind::Traffic;
            default:
                return VehicleKind::Unknown;
            }
        }

        [[nodiscard]] constexpr VehicleLocoKind to_loco_kind(VehicleLocomotionType loco) noexcept
        {
            switch (loco)
            {
            case VL_PHYSICS:
                return VehicleLocoKind::Physics;
            case VL_TRAFFIC:
                return VehicleLocoKind::Traffic;
            default:
                return VehicleLocoKind::Unknown;
            }
        }

        [[nodiscard]] const char* ai_type_to_string(VehicleAI::VehicleAITypeEnum type) noexcept
        {
            switch (type)
            {
            case VehicleAI::AI_WAYPOINT:
                return "Waypoint";
            case VehicleAI::AI_CHASE:
                return "Chase";
            default:
                return "Unknown";
            }
        }

        [[nodiscard]] const char* ai_state_to_string(VehicleAI::VehicleAIState state) noexcept
        {
            switch (state)
            {
            case VehicleAI::STATE_WAITING:
                return "Waiting";
            case VehicleAI::STATE_WAITING_FOR_PLAYER:
                return "WaitPlayer";
            case VehicleAI::STATE_ACCEL:
                return "Accel";
            case VehicleAI::STATE_BRAKE:
                return "Brake";
            case VehicleAI::STATE_CORNER_PREPARE:
                return "Corner";
            case VehicleAI::STATE_REVERSE:
                return "Reverse";
            case VehicleAI::STATE_STOP:
                return "Stop";
            case VehicleAI::STATE_EVADE:
                return "Evade";
            case VehicleAI::STATE_LIMBO:
                return "Limbo";
            case VehicleAI::STATE_STUNNED:
                return "Stunned";
            case VehicleAI::STATE_OUT_OF_CONTROL:
                return "OutOfCtrl";
            default:
                return "Unknown";
            }
        }

        [[nodiscard]] Vehicle* resolve_vehicle(VehicleHandleId id) noexcept
        {
            if (id == 0 || !IsAvatarWorldActive())
            {
                return nullptr;
            }

            VehicleCentral* const vc = GetVehicleCentral();
            if (vc == nullptr)
            {
                return nullptr;
            }

            const int max_veh = VehicleCentral::GetMaxActiveVehicles();
            for (int i = 0; i < max_veh; ++i)
            {
                Vehicle* const v = vc->GetVehicle(i);
                if (v != nullptr && reinterpret_cast<VehicleHandleId>(v) == id)
                {
                    return v;
                }
            }

            return nullptr;
        }

        [[nodiscard]] Vehicle* resolve_player_current_vehicle() noexcept
        {
            Avatar* const av = (GetAvatarManager() != nullptr) ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
            if (av != nullptr && av->GetVehicle() != nullptr)
            {
                return av->GetVehicle();
            }
            if (GameplayManager* const gm = GetGameplayManager(); gm != nullptr)
            {
                return gm->GetCurrentVehicle();
            }
            return nullptr;
        }
    }

    VehiclesGlobalState ReadVehiclesGlobalState() noexcept
    {
        VehiclesGlobalState state{};
        if (!IsAvatarWorldActive())
        {
            return state;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        if (vc == nullptr)
        {
            return state;
        }

        state.total_active = vc->GetNumVehicles();
        state.global_triggers_active = vc->GetVehicleTriggersActive();
        return state;
    }

    std::vector<VehicleSnapshot> ReadAllVehicles() noexcept
    {
        std::vector<VehicleSnapshot> out;
        if (!IsAvatarWorldActive())
        {
            return out;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        if (vc == nullptr)
        {
            return out;
        }

        Vehicle* const player_veh = resolve_player_current_vehicle();
        const int max_veh = VehicleCentral::GetMaxActiveVehicles();
        out.reserve(static_cast<std::size_t>((std::max)(vc->GetNumVehicles(), 0)));

        for (int i = 0; i < max_veh; ++i)
        {
            Vehicle* const v = vc->GetVehicle(i);
            if (v == nullptr)
            {
                continue;
            }

            VehicleSnapshot snap{};
            snap.id = reinterpret_cast<VehicleHandleId>(v);
            snap.central_index = i;
            snap.collision_area_index = v->mCollisionAreaIndex;

            if (const char* const name = v->GetName(); name != nullptr)
            {
                snap.name = name;
            }
            if (const char* const drv = v->GetDriverName(); drv != nullptr)
            {
                snap.driver_name = drv;
            }

            snap.kind = to_vehicle_kind(v->mVehicleType);
            snap.loco = to_loco_kind(v->GetLocomotionType());

            snap.is_player_current = (v == player_veh);
            snap.is_user_driving = v->IsUserDrivingCar();
            snap.is_husk = vc->mHuskPool.IsHuskType(v->mVehicleID);
            snap.is_destroyed = v->IsVehicleDestroyed();
            snap.has_driver = v->HasDriver();
            snap.phantom_driver = v->mPhantomDriver;
            snap.hijacked_by_user = v->mHijackedByUser;
            snap.using_in_car_physics = v->mUsingInCarPhysics;
            snap.has_out_of_car_sim = (v->mSimStateArticulatedOutOfCar != nullptr);
            snap.can_switch_to_traffic_loco = (v->mTrafficLocomotion != nullptr);
            snap.sim_controlled = (v->GetSimState() != nullptr && v->GetSimState()->GetControl() == sim::simSimulationCtrl);
            snap.trigger_active = v->mTriggerActive;
            snap.can_sustain_damage = v->mVehicleCanSustainDamage;
            snap.gas_brake_disabled = v->mGasBrakeDisabled;
            snap.doing_jump_boost = v->mDoingJumpBoost;
            snap.out_of_control = v->mOutOfControl;
            snap.airborne = v->mAirBorn;
            snap.bottomed_out = v->mBottomedOutThisFrame;
            snap.at_rest_for_triggers = v->mAtRestAsFarAsTriggersAreConcerned;
            snap.wheel_interior_flag = v->mInterior;
            snap.visible = v->mOkToDrawSelf && v->mDrawVehicle;
            snap.iris_transition = v->mIrisTransition;
            snap.has_attached_collectible = (v->GetAttachedCollectible() != nullptr);

            snap.hit_points = v->mHitPoints;
            snap.max_hit_points = (std::max)(v->mDesignerParams.mHitPoints, 0.001f);
            snap.health_pct = std::clamp(v->GetVehicleLifePercentage(v->mHitPoints), 0.0f, 1.0f);
            snap.speed_kmh = v->mSpeedKmh;
            snap.stuck_on_side_timer = v->mStuckOnSideTimer;
            snap.no_damage_timer = v->mNoDamageTimer;
            snap.damage_out_reset_timer = v->mDamageOutResetTimer;
            snap.num_turbos = v->mNumTurbos;

            snap.position = to_vec3(v->GetPosition());
            snap.facing = to_vec3(v->mVehicleFacing);
            snap.up = to_vec3(v->mVehicleUp);
            snap.transverse = to_vec3(v->mVehicleTransverse);
            snap.extents = to_vec3(v->GetExtents());
            snap.velocity = to_vec3(v->mVelocityCM);

            if (VehicleAI* const ai = vc->GetVehicleAI(v); ai != nullptr)
            {
                snap.has_ai = true;
                snap.ai_type = ai_type_to_string(ai->GetType());
                snap.ai_state = ai_state_to_string(ai->GetState());
                snap.ai_desired_speed_kmh = ai->GetDesiredSpeedKmh();

                rmt::Vector dest{};
                ai->GetDestination(dest);
                snap.ai_destination = to_vec3(dest);

                rmt::Vector next_dest{};
                ai->GetNextDestination(next_dest);
                snap.ai_next_destination = to_vec3(next_dest);
            }

            out.push_back(std::move(snap));
        }

        return out;
    }

    bool TeleportPlayerToVehicle(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        const rmt::Vector& vpos = v->GetPosition();
        const rmt::Vector& ext = v->GetExtents();
        const Vec3 dest{
            vpos.x,
            vpos.y + (std::max)(ext.y, 1.0f) + 1.5f,
            vpos.z
        };
        return TeleportAvatar(dest, true);
    }

    bool BringVehicleToPlayer(VehicleHandleId id, bool detach_traffic, float forward_offset) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        const std::optional<AvatarSnapshot> av = ReadAvatarSnapshot();
        if (v == nullptr || !av.has_value())
        {
            return false;
        }

        if (detach_traffic && v->GetLocomotionType() == VL_TRAFFIC)
        {
            v->SetLocomotion(VL_PHYSICS);
        }

        rmt::Vector fwd(av->heading.x, 0.0f, av->heading.z);
        if (fwd.MagnitudeSqr() < 1e-4f)
        {
            fwd.Set(0.0f, 0.0f, 1.0f);
        }
        fwd.Normalize();

        const float y_lift = v->GetRestHeightAboveGround() + 0.5f;
        const rmt::Vector target_pos(
            av->position.x + fwd.x * forward_offset,
            av->position.y + y_lift,
            av->position.z + fwd.z * forward_offset);

        rmt::Matrix m;
        m.Identity();
        m.FillHeading(fwd, rmt::Vector(0.0f, 1.0f, 0.0f));
        m.FillTranslate(target_pos);
        v->SetTransform(m);
        return true;
    }

    bool ForcePlayerEnterVehicle(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        VehicleCentral* const vc = GetVehicleCentral();
        Avatar* const av = (GetAvatarManager() != nullptr) ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        if (v == nullptr || vc == nullptr || av == nullptr || av->GetCharacter() == nullptr)
        {
            return false;
        }
        if (v->IsVehicleDestroyed() || vc->mHuskPool.IsHuskType(v->mVehicleID))
        {
            return false;
        }

        Character* const ch = av->GetCharacter();
        if (av->IsInCar() && av->GetVehicle() != nullptr)
        {
            if (av->GetVehicle() == v)
            {
                return true;
            }
            GetAvatarManager()->PutCharacterOnGround(ch, av->GetVehicle());
        }

        GetAvatarManager()->PutCharacterInCar(ch, v);
        return true;
    }

    bool ForcePlayerExitVehicle() noexcept
    {
        Avatar* const av = (GetAvatarManager() != nullptr) ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        if (av == nullptr || !av->IsInCar() || av->GetCharacter() == nullptr || av->GetVehicle() == nullptr)
        {
            return false;
        }

        GetAvatarManager()->PutCharacterOnGround(av->GetCharacter(), av->GetVehicle());
        return true;
    }

    bool SetVehiclePosition(VehicleHandleId id, const Vec3& pos, bool keep_orientation) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        rmt::Matrix m;
        if (keep_orientation)
        {
            m = v->GetTransform();
        }
        else
        {
            m.Identity();
        }
        m.FillTranslate(rmt::Vector(pos.x, pos.y, pos.z));
        v->SetTransform(m);
        return true;
    }

    bool ZeroVehicleVelocity(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr || v->GetSimState() == nullptr)
        {
            return false;
        }

        v->GetSimState()->ResetVelocities();
        v->mVelocityCM.Set(0.0f, 0.0f, 0.0f);
        v->mSpeed = 0.0f;
        v->mSpeedKmh = 0.0f;
        return true;
    }

    bool LaunchVehicle(VehicleHandleId id, const Vec3& velocity_delta) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr || v->mSimStateArticulated == nullptr)
        {
            return false;
        }

        if (v->GetLocomotionType() == VL_TRAFFIC)
        {
            v->SetLocomotion(VL_PHYSICS);
        }
        if (v->mSimStateArticulated->GetControl() == sim::simAICtrl)
        {
            v->mSimStateArticulated->SetControl(sim::simSimulationCtrl);
        }

        rmt::Vector& linear_vel = v->mSimStateArticulated->GetLinearVelocity();
        linear_vel.Add(rmt::Vector(velocity_delta.x, velocity_delta.y, velocity_delta.z));
        return true;
    }

    bool RepairVehicle(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->ResetFlagsOnly(true);
        v->SyncVisualDamage(1.0f);
        return true;
    }

    bool ResetVehicleOnSpot(VehicleHandleId id, bool reset_damage, bool move_onto_road) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->ResetOnSpot(reset_damage, move_onto_road);
        return true;
    }

    bool BlowUpVehicle(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr || v->IsVehicleDestroyed())
        {
            return false;
        }

        const float prev_hp = (std::max)(v->mHitPoints, 100.0f);
        v->SetVehicleCanSustainDamage(true);
        v->mNoDamageTimer = 0.0f;
        v->TriggerDamage(prev_hp * 2.0f, false);
        return true;
    }

    bool TriggerVehicleJump(VehicleHandleId id, float strength) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        const bool was_airborn = v->mAirBorn;
        v->mAirBorn = false;
        v->JumpOnHorn(strength);
        v->mAirBorn = was_airborn;
        return true;
    }

    bool TriggerVehicleTurbo(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->mSecondsTillNextTurbo = 0.0f;
        if (v->mNumTurbos <= 0)
        {
            v->mNumTurbos = 1;
        }
        v->TurboOnHorn();
        return true;
    }

    bool SetVehicleKind(VehicleHandleId id, VehicleKind kind) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        switch (kind)
        {
        case VehicleKind::User:
            v->mVehicleType = VT_USER;
            return true;
        case VehicleKind::AI:
            v->mVehicleType = VT_AI;
            return true;
        case VehicleKind::Traffic:
            v->mVehicleType = VT_TRAFFIC;
            return true;
        default:
            return false;
        }
    }

    bool TransitVehicleToAI(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->TransitToAI();
        return true;
    }

    bool SetVehicleLocoKind(VehicleHandleId id, VehicleLocoKind loco) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        if (loco == VehicleLocoKind::Physics)
        {
            v->SetLocomotion(VL_PHYSICS);
            return true;
        }
        if (loco == VehicleLocoKind::Traffic && v->mTrafficLocomotion != nullptr)
        {
            v->SetLocomotion(VL_TRAFFIC);
            return true;
        }
        return false;
    }

    bool SetVehicleInCarPhysics(VehicleHandleId id, bool in_car_sim) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr || v->mSimStateArticulatedOutOfCar == nullptr)
        {
            return false;
        }

        if (in_car_sim)
        {
            v->SetInCarSimState();
        }
        else
        {
            v->SetOutOfCarSimState();
        }
        return true;
    }

    bool SetVehicleSimControlled(VehicleHandleId id, bool sim_ctrl) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr || v->GetSimState() == nullptr)
        {
            return false;
        }

        v->GetSimState()->SetControl(sim_ctrl ? sim::simSimulationCtrl : sim::simAICtrl);
        return true;
    }

    bool SetVehicleTriggerActive(VehicleHandleId id, bool active) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->ActivateTriggers(active);
        return true;
    }

    bool SetVehicleCanSustainDamage(VehicleHandleId id, bool enabled) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->SetVehicleCanSustainDamage(enabled);
        return true;
    }

    bool SetVehicleHitPoints(VehicleHandleId id, float hp) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        const float max_hp = (std::max)(v->mDesignerParams.mHitPoints, 0.001f);
        const float clamped = std::clamp(hp, 0.0f, max_hp);
        v->mHitPoints = clamped;
        v->SyncVisualDamage(clamped / max_hp);
        return true;
    }

    bool SetVehicleGasBrakeDisabled(VehicleHandleId id, bool disabled) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->SetDisableGasAndBrake(disabled);
        return true;
    }

    bool SetVehicleDoingJumpBoost(VehicleHandleId id, bool enabled) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->mDoingJumpBoost = enabled;
        return true;
    }

    bool SetVehicleOutOfControl(VehicleHandleId id, bool enabled) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->mOutOfControl = enabled;
        return true;
    }

    bool SetVehicleHijackedFlag(VehicleHandleId id, bool hijacked) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->mHijackedByUser = hijacked;
        return true;
    }

    bool SetVehicleIrisTransitionFlag(VehicleHandleId id, bool iris) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->mIrisTransition = iris;
        return true;
    }

    bool SetVehicleVisible(VehicleHandleId id, bool visible) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        if (v == nullptr)
        {
            return false;
        }

        v->CarDisplay(visible);
        v->DrawVehicle(visible);
        return true;
    }

    bool SetVehicleAIActive(VehicleHandleId id, bool active) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        VehicleCentral* const vc = GetVehicleCentral();
        if (v == nullptr || vc == nullptr)
        {
            return false;
        }

        VehicleAI* const ai = vc->GetVehicleAI(v);
        if (ai == nullptr)
        {
            return false;
        }

        ai->SetActive(active);
        return true;
    }

    bool SetVehicleAILimbo(VehicleHandleId id, bool limbo) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        VehicleCentral* const vc = GetVehicleCentral();
        if (v == nullptr || vc == nullptr)
        {
            return false;
        }

        VehicleAI* const ai = vc->GetVehicleAI(v);
        if (ai == nullptr)
        {
            return false;
        }

        if (limbo)
        {
            ai->EnterLimbo();
        }
        else
        {
            ai->ExitLimbo();
        }
        return true;
    }

    bool ResetVehicleAI(VehicleHandleId id) noexcept
    {
        Vehicle* const v = resolve_vehicle(id);
        VehicleCentral* const vc = GetVehicleCentral();
        if (v == nullptr || vc == nullptr)
        {
            return false;
        }

        VehicleAI* const ai = vc->GetVehicleAI(v);
        if (ai == nullptr)
        {
            return false;
        }

        ai->Reset();
        return true;
    }

    bool SetGlobalVehicleTriggersActive(bool active) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        if (vc == nullptr)
        {
            return false;
        }

        vc->ActivateVehicleTriggers(active);
        return true;
    }

    bool ClearVehiclesAroundPlayer(float radius) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        const std::optional<AvatarSnapshot> av = ReadAvatarSnapshot();
        if (vc == nullptr || !av.has_value())
        {
            return false;
        }

        rmt::Vector pos(av->position.x, av->position.y, av->position.z);
        Vehicle* const player_veh = resolve_player_current_vehicle();
        vc->ClearSpot(pos, radius, player_veh);
        return true;
    }

    bool DetachAllVehicleCollectibles() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        if (vc == nullptr)
        {
            return false;
        }

        vc->DetachAllCollectibles();
        return true;
    }
}
