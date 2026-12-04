#include "bridge/avatar_bridge.h"

#include <ai/sequencer/actioncontroller.h>
#include <ai/state.h>
#include <ai/statemanager.h>
#include <contexts/contextenum.h>
#include <events/eventenum.h>
#include <events/eventmanager.h>
#include <gameflow/gameflow.h>
#include <interiors/interiormanager.h>
#include <p3d/entity.hpp>
#include <render/RenderManager/RenderLayer.h>
#include <render/RenderManager/RenderManager.h>
#include <render/intersectmanager/intersectmanager.h>
#include <simcommon/simstate.hpp>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/character/character.h>
#include <worldsim/character/charactercontroller.h>
#include <worldsim/redbrick/vehicle.h>

#include <array>
#include <cstdio>

namespace Srr2Tools::Bridge
{
    namespace
    {
        [[nodiscard]] Vec3 to_vec3(const rmt::Vector& v) noexcept
        {
            return reinterpret_cast<const D3DXVECTOR3&>(v);
        }

        [[nodiscard]] Avatar* resolve_avatar(int player_id) noexcept
        {
            if (!IsAvatarWorldActive())
            {
                return nullptr;
            }

            AvatarManager* const manager = GetAvatarManager();
            if (manager == nullptr)
            {
                return nullptr;
            }

            return manager->GetAvatarForPlayer(player_id);
        }

        [[nodiscard]] Character* resolve_character(int player_id) noexcept
        {
            Avatar* const av = resolve_avatar(player_id);
            return (av != nullptr) ? av->GetCharacter() : nullptr;
        }

        [[nodiscard]] std::uint64_t uid_to_u64(tUID uid) noexcept
        {
            return static_cast<std::uint64_t>(static_cast<radInt64>(uid));
        }

        [[nodiscard]] std::string resolve_interior_uid_name(tUID uid)
        {
            if (uid == static_cast<tUID>(0))
            {
                return "None";
            }

            constexpr std::array<const char*, 8> kKnownInteriors{
                "SpringfieldElementary",
                "KwikEMart",
                "SimpsonsHouse",
                "dmv",
                "moe1",
                "Android",
                "Observatory",
                "bartroom"
            };

            for (const char* const name : kKnownInteriors)
            {
                if (tEntity::MakeUID(name) == uid)
                {
                    return std::string{ name };
                }
            }

            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(uid_to_u64(uid)));
            return std::string{ buf };
        }

        [[nodiscard]] const char* character_state_to_string(CharacterAi::CharacterState st) noexcept
        {
            switch (st)
            {
            case CharacterAi::NOSTATE:
                return "NOSTATE";
            case CharacterAi::LOCO:
                return "LOCO";
            case CharacterAi::INCAR:
                return "INCAR";
            case CharacterAi::GET_IN:
                return "GET_IN";
            case CharacterAi::GET_OUT:
                return "GET_OUT";
            case CharacterAi::INSIM:
                return "INSIM";
            default:
                return "UNKNOWN";
            }
        }

        [[nodiscard]] const char* intention_to_string(CharacterController::eIntention intent) noexcept
        {
            switch (intent)
            {
            case CharacterController::NONE:
                return "NONE";
            case CharacterController::LeftStickX:
                return "LeftStickX";
            case CharacterController::LeftStickY:
                return "LeftStickY";
            case CharacterController::DoAction:
                return "DoAction";
            case CharacterController::Jump:
                return "Jump";
            case CharacterController::Dash:
                return "Dash";
            case CharacterController::Attack:
                return "Attack";
            case CharacterController::DPadUp:
                return "DPadUp";
            case CharacterController::DPadDown:
                return "DPadDown";
            case CharacterController::DPadLeft:
                return "DPadLeft";
            case CharacterController::DPadRight:
                return "DPadRight";
            case CharacterController::GetOutCar:
                return "GetOutCar";
            case CharacterController::Dodge:
                return "Dodge";
            case CharacterController::Cringe:
                return "Cringe";
            case CharacterController::TurnRight:
                return "TurnRight";
            case CharacterController::TurnLeft:
                return "TurnLeft";
            case CharacterController::CelebrateSmall:
                return "CelebrateSmall";
            case CharacterController::CelebrateBig:
                return "CelebrateBig";
            case CharacterController::WaveHello:
                return "WaveHello";
            case CharacterController::WaveGoodbye:
                return "WaveGoodbye";
            default:
                return "Other";
            }
        }

        [[nodiscard]] const char* terrain_type_to_string(eTerrainType tt) noexcept
        {
            switch (tt)
            {
            case TT_Road:
                return "Road";
            case TT_Grass:
                return "Grass";
            case TT_Sand:
                return "Sand";
            case TT_Gravel:
                return "Gravel";
            case TT_Water:
                return "Water";
            case TT_Wood:
                return "Wood";
            case TT_Metal:
                return "Metal";
            case TT_Dirt:
                return "Dirt";
            default:
                return "Unknown";
            }
        }
    }

    bool IsAvatarWorldActive() noexcept
    {
        GameFlow* const game_flow = GetGameFlow();
        if (game_flow == nullptr)
        {
            return false;
        }

        switch (game_flow->GetCurrentContext())
        {
        case CONTEXT_GAMEPLAY:
        case CONTEXT_PAUSE:
        case CONTEXT_DEMO:
        case CONTEXT_SUPERSPRINT:
            return true;
        default:
            return false;
        }
    }

    std::optional<AvatarSnapshot> ReadAvatarSnapshot(int player_id) noexcept
    {
        Avatar* const avatar = resolve_avatar(player_id);
        if (avatar == nullptr)
        {
            return std::nullopt;
        }

        rmt::Vector pos{};
        rmt::Vector heading{};
        rmt::Vector vel{};
        avatar->GetPosition(pos);
        avatar->GetHeading(heading);
        avatar->GetVelocity(vel);

        AvatarSnapshot snapshot{};
        snapshot.position = to_vec3(pos);
        snapshot.heading = to_vec3(heading);
        snapshot.velocity = to_vec3(vel);
        snapshot.speed_mps = avatar->GetSpeedMps();
        snapshot.in_car = avatar->IsInCar();

        if (Character* const character = avatar->GetCharacter(); character != nullptr)
        {
            snapshot.facing_rad = character->GetFacingDir();
        }

        if (snapshot.in_car)
        {
            if (Vehicle* const vehicle = avatar->GetVehicle(); vehicle != nullptr && vehicle->mName != nullptr)
            {
                snapshot.vehicle_name = vehicle->mName;
            }
        }

        return snapshot;
    }

    bool TeleportAvatar(const Vec3& target, bool snap_to_ground, int player_id) noexcept
    {
        Avatar* const avatar = resolve_avatar(player_id);
        if (avatar == nullptr)
        {
            return false;
        }

        const rmt::Vector target_vec(target.x, target.y, target.z);

        if (avatar->IsInCar())
        {
            Vehicle* const vehicle = avatar->GetVehicle();
            if (vehicle == nullptr)
            {
                return false;
            }

            rmt::Matrix transform = vehicle->GetTransform();
            transform.FillTranslate(target_vec);
            vehicle->SetTransform(transform);
            return true;
        }

        Character* const character = avatar->GetCharacter();
        if (character == nullptr)
        {
            return false;
        }

        character->RelocateAndReset(target_vec, character->GetFacingDir(), true, snap_to_ground);
        return true;
    }

    std::optional<AvatarExtendedState> ReadAvatarExtendedState(int player_id) noexcept
    {
        Avatar* const avatar = resolve_avatar(player_id);
        if (avatar == nullptr)
        {
            return std::nullopt;
        }

        std::optional<AvatarSnapshot> base = ReadAvatarSnapshot(player_id);
        if (!base.has_value())
        {
            return std::nullopt;
        }

        AvatarExtendedState ext{};
        ext.base = std::move(*base);

        if (RenderManager* const rm = GetRenderManager(); rm != nullptr)
        {
            if (RenderLayer* const lvl = rm->mpLayer(RenderEnums::LevelSlot); lvl != nullptr)
            {
                ext.interior.level_slot_frozen = lvl->IsFrozen();
            }
        }

        if (InteriorManager* const im = GetInteriorManager(); im != nullptr)
        {
            ext.interior.available = true;
            ext.interior.is_inside = im->IsInside();
            ext.interior.is_entering = im->IsEntering();
            ext.interior.is_exiting = im->IsExiting();
            ext.interior.raw_state = im->GetRawState();
            ext.interior.raw_in = im->GetRawInFlag();
            ext.interior.entry_requested = im->IsEntryRequested();
            ext.interior.interior_loaded = im->IsInteriorLoaded();
            ext.interior.gags_loaded = im->AreGagsLoaded();
            ext.interior.playing_is_movie_dialog = im->IsPlayingISMovieDialog();

            tUID cur_uid = im->GetInterior();
            tUID loaded_uid = im->GetLoadedInteriorUID();
            ext.interior.current_interior_uid = uid_to_u64(cur_uid);
            ext.interior.loaded_interior_uid = uid_to_u64(loaded_uid);
            ext.interior.current_interior_name = resolve_interior_uid_name(cur_uid);
            ext.interior.loaded_interior_name = resolve_interior_uid_name(loaded_uid);

            const tName& point_name = im->ClassifyPoint(rmt::Vector(
                ext.base.position.x,
                ext.base.position.y,
                ext.base.position.z));
            if (point_name.GetUID() != static_cast<tUID>(0))
            {
                ext.interior.classified_point_name = resolve_interior_uid_name(point_name.GetUID());
            }

            rmt::Vector exit_p{};
            im->ExteriorCharPosn(exit_p);
            ext.interior.exit_pos = to_vec3(exit_p);
            ext.interior.exit_facing_rad = im->GetExitFacing();

            const bool pos_in_interior = !ext.interior.classified_point_name.empty();
            ext.interior.desync_detected =
                (ext.interior.is_inside != pos_in_interior) ||
                (ext.interior.raw_in != ext.interior.is_inside) ||
                ext.interior.level_slot_frozen;
        }

        if (AvatarManager* const am = GetAvatarManager(); am != nullptr)
        {
            ext.getting_in_or_out = am->IsAvatarGettingInOrOutOfCar(player_id);
        }

        if (Character* const ch = avatar->GetCharacter(); ch != nullptr)
        {
            ext.has_character = true;
            if (ch->GetName() != nullptr)
            {
                ext.character_name = ch->GetName();
            }

            if (CharacterAi::StateManager* const sm = ch->GetStateManager(); sm != nullptr)
            {
                ext.ai_state = character_state_to_string(sm->GetState());
                if (const CharacterAi::State* const next = sm->GetNextState(); next != nullptr)
                {
                    ext.next_ai_state = character_state_to_string(next->GetStateID());
                }
            }

            if (Vehicle* const tv = ch->GetTargetVehicle(); tv != nullptr && tv->GetName() != nullptr)
            {
                ext.target_vehicle_name = tv->GetName();
            }

            if (CharacterController* const ctrl = ch->GetController(); ctrl != nullptr)
            {
                ext.controller_active = ctrl->IsActive();
                ext.controller_intention = intention_to_string(ctrl->GetIntention());
                ext.preserve_intention = intention_to_string(ctrl->GetPreserveIntention());
            }

            ext.has_action_handler = (ch->GetActionButtonHandler() != nullptr);
            ext.busy = ch->IsBusy();
            ext.shocked = ch->IsShocked();
            ext.jumping = ch->IsJumping();
            ext.standing = ch->IsStanding();
            ext.turbo = ch->IsTurbo();
            ext.simple_loco = ch->IsSimpleLoco();
            ext.solve_collisions = ch->GetSolveCollisions();
            ext.do_ground_intersect = ch->DoesGroundIntersect();
            ext.in_collision = ch->IsInCollision();
            ext.collided_this_frame = ch->CollidedThisFrame();
            ext.collided_with_vehicle = ch->mbCollidedWithVehicle;
            ext.surfing = ch->mbSurfing;
            ext.visible = ch->IsVisible();
            ext.sim_controlled = (ch->GetSimState() != nullptr && ch->GetSimState()->GetControl() == sim::simSimulationCtrl);
            ext.collision_area_index = ch->GetCollisionAreaIndex();

            eTerrainType tt = TT_Road;
            bool terrain_int = false;
            ch->GetTerrainType(tt, terrain_int);
            ext.terrain_type = terrain_type_to_string(tt);
            ext.terrain_is_interior = terrain_int;

            rmt::Vector gp{};
            rmt::Vector gn{};
            ch->GetTerrainIntersect(gp, gn);
            ext.ground_pos = to_vec3(gp);
            ext.ground_normal = to_vec3(gn);
            ext.ground_y_vel = ch->GetGroundVerticalVelocity();
            ext.y_adjust = ch->GetYAdjust();
            ext.desired_speed = ch->GetDesiredSpeed();
            ext.max_speed = ch->GetMaxSpeed();
        }

        return ext;
    }

    bool SetInteriorRawState(int raw_state) noexcept
    {
        if (!IsAvatarWorldActive() || GetInteriorManager() == nullptr)
        {
            return false;
        }
        GetInteriorManager()->DebugSetState(raw_state);
        return true;
    }

    bool SetInteriorRawInFlag(bool in_flag) noexcept
    {
        if (!IsAvatarWorldActive() || GetInteriorManager() == nullptr)
        {
            return false;
        }
        GetInteriorManager()->DebugSetInFlag(in_flag);
        return true;
    }

    bool SetInteriorEntryRequested(bool requested) noexcept
    {
        if (!IsAvatarWorldActive() || GetInteriorManager() == nullptr)
        {
            return false;
        }
        GetInteriorManager()->DebugSetEntryRequested(requested);
        return true;
    }

    bool ForceSwitchToInterior() noexcept
    {
        if (!IsAvatarWorldActive() || GetInteriorManager() == nullptr)
        {
            return false;
        }
        GetInteriorManager()->DebugForceSwitchToInterior();
        return true;
    }

    bool ForceSwitchToExterior() noexcept
    {
        if (!IsAvatarWorldActive() || GetInteriorManager() == nullptr)
        {
            return false;
        }
        GetInteriorManager()->DebugForceSwitchToExterior();
        return true;
    }

    bool SetLevelSlotFrozen(bool frozen) noexcept
    {
        if (!IsAvatarWorldActive() || GetRenderManager() == nullptr)
        {
            return false;
        }
        RenderLayer* const lvl = GetRenderManager()->mpLayer(RenderEnums::LevelSlot);
        if (lvl == nullptr)
        {
            return false;
        }
        if (frozen)
        {
            lvl->Freeze();
        }
        else
        {
            lvl->Thaw();
        }
        return true;
    }

    bool TeleportToInteriorExitPos(int player_id) noexcept
    {
        if (!IsAvatarWorldActive() || GetInteriorManager() == nullptr)
        {
            return false;
        }

        rmt::Vector exit_p{};
        GetInteriorManager()->ExteriorCharPosn(exit_p);
        return TeleportAvatar(to_vec3(exit_p), true, player_id);
    }

    bool TriggerCharacterPosResetEvent() noexcept
    {
        if (!IsAvatarWorldActive() || GetEventManager() == nullptr)
        {
            return false;
        }
        GetEventManager()->TriggerEvent(EVENT_CHARACTER_POS_RESET);
        return true;
    }

    bool SetAvatarControllerActive(bool active, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr || ch->GetController() == nullptr)
        {
            return false;
        }
        ch->GetController()->SetActive(active);
        return true;
    }

    bool SetAvatarSolveCollisions(bool enabled, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->SetSolveCollisions(enabled);
        return true;
    }

    bool SetAvatarGroundIntersect(bool enabled, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->DoGroundIntersect(enabled);
        return true;
    }

    bool SetAvatarTurbo(bool enabled, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->SetTurbo(enabled);
        return true;
    }

    bool SetAvatarSimpleLoco(bool enabled, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->SetSimpleLoco(enabled);
        return true;
    }

    bool SetAvatarBusy(bool busy, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->SetBusy(busy);
        return true;
    }

    bool SetAvatarJumping(bool jumping, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->SetJumping(jumping);
        return true;
    }

    bool ClearAvatarActionController(int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr || ch->GetActionController() == nullptr)
        {
            return false;
        }
        ch->GetActionController()->Clear();
        return true;
    }

    bool ClearAvatarActionHandlers(int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->ClearAllActionButtonHandlers();
        return true;
    }

    bool ResetAvatarStateManager(int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr || ch->GetStateManager() == nullptr)
        {
            return false;
        }
        ch->GetStateManager()->ResetState();
        return true;
    }

    bool SnapAvatarToGround(int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->SnapToGround();
        return true;
    }

    bool ShockAvatar(float seconds, int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->Shock(seconds);
        return true;
    }

    bool KickAvatar(int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->Kick();
        return true;
    }

    bool SlamAvatar(int player_id) noexcept
    {
        Character* const ch = resolve_character(player_id);
        if (ch == nullptr)
        {
            return false;
        }
        ch->Slam();
        return true;
    }
}
