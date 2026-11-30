#include "bridge/avatar_bridge.h"

#include <contexts/contextenum.h>
#include <gameflow/gameflow.h>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/character/character.h>
#include <worldsim/redbrick/vehicle.h>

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
}
