#include "bridge/character_bridge.h"
#include "bridge/avatar_bridge.h"

#include <worldsim/character/character.h>
#include <worldsim/character/charactermanager.h>

namespace Srr2Tools::Bridge
{
    namespace
    {
        [[nodiscard]] Character* resolve_character(int index) noexcept
        {
            if (!IsAvatarWorldActive())
            {
                return nullptr;
            }

            if (index < 0 || index >= CharacterManager::GetMaxCharacters())
            {
                return nullptr;
            }

            CharacterManager* const manager = GetCharacterManager();
            if (manager == nullptr)
            {
                return nullptr;
            }

            return manager->GetCharacter(index);
        }

        [[nodiscard]] constexpr CharacterRole to_role(Character::Role role) noexcept
        {
            switch (role)
            {
            case Character::ROLE_DRIVER:
                return CharacterRole::Driver;
            case Character::ROLE_REWARD:
                return CharacterRole::Reward;
            case Character::ROLE_ACTIVE_BONUS:
                return CharacterRole::ActiveBonus;
            case Character::ROLE_COMPLETED_BONUS:
                return CharacterRole::CompletedBonus;
            case Character::ROLE_PEDESTRIAN:
                return CharacterRole::Pedestrian;
            case Character::ROLE_MISSION:
                return CharacterRole::Mission;
            case Character::ROLE_UNKNOWN:
            default:
                return CharacterRole::Unknown;
            }
        }

        [[nodiscard]] CharacterSnapshot build_snapshot(int index, Character& character) noexcept
        {
            rmt::Vector pos{};
            character.GetPosition(pos);

            const char* const raw_name = character.GetName();

            CharacterSnapshot snapshot{};
            snapshot.index = index;
            snapshot.name = (raw_name != nullptr) ? raw_name : "";
            snapshot.position = Vec3{ pos.x, pos.y, pos.z };
            snapshot.facing_rad = character.GetFacingDir();
            snapshot.speed_mps = character.GetSpeed();
            snapshot.role = to_role(character.GetRole());
            snapshot.is_npc = character.IsNPC();
            snapshot.in_car = character.IsInCar();
            snapshot.visible = character.IsVisible();
            snapshot.busy = character.IsBusy();
            return snapshot;
        }
    }

    int GetMaxCharacters() noexcept
    {
        return CharacterManager::GetMaxCharacters();
    }

    std::optional<CharacterSnapshot> ReadCharacterSnapshot(int index) noexcept
    {
        Character* const character = resolve_character(index);
        if (character == nullptr)
        {
            return std::nullopt;
        }

        return build_snapshot(index, *character);
    }

    std::vector<CharacterSnapshot> ReadAllCharacters() noexcept
    {
        std::vector<CharacterSnapshot> result;
        if (!IsAvatarWorldActive())
        {
            return result;
        }

        CharacterManager* const manager = GetCharacterManager();
        if (manager == nullptr)
        {
            return result;
        }

        const int max_characters = CharacterManager::GetMaxCharacters();
        result.reserve(static_cast<std::size_t>(max_characters));

        for (int i = 0; i < max_characters; ++i)
        {
            if (Character* const character = manager->GetCharacter(i); character != nullptr)
            {
                result.push_back(build_snapshot(i, *character));
            }
        }

        return result;
    }

    bool TeleportCharacterTo(int index, const Vec3& target, bool snap_to_ground) noexcept
    {
        Character* const character = resolve_character(index);
        if (character == nullptr)
        {
            return false;
        }

        const rmt::Vector target_vec(target.x, target.y, target.z);
        character->RelocateAndReset(target_vec, character->GetFacingDir(), true, snap_to_ground);
        return true;
    }

    bool BringCharacterToPlayer(int index, float forward_offset, bool snap_to_ground) noexcept
    {
        const std::optional<AvatarSnapshot> avatar = ReadAvatarSnapshot();
        if (!avatar.has_value())
        {
            return false;
        }

        const Vec3 target{
            avatar->position.x + avatar->heading.x * forward_offset,
            avatar->position.y + 0.5f,
            avatar->position.z + avatar->heading.z * forward_offset
        };
        return TeleportCharacterTo(index, target, snap_to_ground);
    }

    bool TeleportPlayerToCharacter(int index, float height_offset, bool snap_to_ground) noexcept
    {
        const Character* const character = resolve_character(index);
        if (character == nullptr)
        {
            return false;
        }

        rmt::Vector pos{};
        character->GetPosition(pos);

        const Vec3 target{ pos.x, pos.y + height_offset, pos.z };
        return TeleportAvatar(target, snap_to_ground);
    }

    bool SnapCharacterToGround(int index) noexcept
    {
        Character* const character = resolve_character(index);
        if (character == nullptr)
        {
            return false;
        }

        character->SnapToGround();
        return true;
    }
}
