#include "bridge/collision_area_bridge.h"
#include "bridge/avatar_bridge.h"

#include <camera/supercamcentral.h>
#include <camera/supercammanager.h>
#include <mission/gameplaymanager.h>
#include <poser/pose.hpp>
#include <poser/poseengine.hpp>
#include <render/intersectmanager/intersectmanager.h>
#include <simcollision/collisionmanager.hpp>
#include <simcollision/collisionobject.hpp>
#include <simcollision/collisionvolume.hpp>
#include <simcommon/simstate.hpp>
#include <worldsim/avatar.h>
#include <worldsim/avatarmanager.h>
#include <worldsim/character/character.h>
#include <worldsim/character/charactermanager.h>
#include <worldsim/physicsairef.h>
#include <worldsim/redbrick/physicslocomotion.h>
#include <worldsim/redbrick/vehicle.h>
#include <worldsim/redbrick/wheel.h>
#include <worldsim/vehiclecentral.h>
#include <worldsim/worldphysicsmanager.h>

#include <cstdio>
#include <string>
#include <vector>

namespace Srr2Tools::Bridge
{
    namespace
    {
        [[nodiscard]] constexpr Vec3 to_vec3(const rmt::Vector& v) noexcept
        {
            return Vec3{ v.x, v.y, v.z };
        }

        [[nodiscard]] constexpr CollisionVolumeKind to_volume_kind(sim::CollisionVolumeTypeEnum type) noexcept
        {
            switch (type)
            {
            case sim::SphereVolumeType:
                return CollisionVolumeKind::Sphere;
            case sim::CylinderVolumeType:
                return CollisionVolumeKind::Cylinder;
            case sim::OBBoxVolumeType:
                return CollisionVolumeKind::OBBox;
            case sim::WallVolumeType:
                return CollisionVolumeKind::Wall;
            case sim::BBoxVolumeType:
                return CollisionVolumeKind::BBox;
            case sim::CollisionVolumeType:
            default:
                return CollisionVolumeKind::Unknown;
            }
        }

        [[nodiscard]] constexpr CollisionObjectRole classify_ai_ref(int ai_ref_index) noexcept
        {
            switch (ai_ref_index)
            {
            case PhysicsAIRef::redBrickPhizDefault:
                return CollisionObjectRole::Default;
            case PhysicsAIRef::redBrickVehicle:
                return CollisionObjectRole::Vehicle;
            case PhysicsAIRef::redBrickPhizVehicleGroundPlane:
                return CollisionObjectRole::VehicleGroundPlane;
            case PhysicsAIRef::redBrickPhizMoveableGroundPlane:
                return CollisionObjectRole::MoveableGroundPlane;
            case PhysicsAIRef::redBrickPhizFence:
                return CollisionObjectRole::Fence;
            case PhysicsAIRef::redBrickPhizStatic:
                return CollisionObjectRole::Static;
            case PhysicsAIRef::redBrickPhizMoveable:
                return CollisionObjectRole::Moveable;
            case PhysicsAIRef::PlayerCharacter:
                return CollisionObjectRole::PlayerCharacter;
            case PhysicsAIRef::NPCharacter:
                return CollisionObjectRole::NPCharacter;
            case PhysicsAIRef::redBrickPhizMoveableAnim:
                return CollisionObjectRole::MoveableAnim;
            case PhysicsAIRef::CameraSphere:
                return CollisionObjectRole::CameraSphere;
            case PhysicsAIRef::StateProp:
                return CollisionObjectRole::StateProp;
            case PhysicsAIRef::ActorStateProp:
                return CollisionObjectRole::ActorStateProp;
            default:
                return CollisionObjectRole::Unknown;
            }
        }

        void collect_volumes(sim::CollisionVolume* vol, int depth, int& next_sub_index, std::vector<CollisionVolumeSnapshot>& out)
        {
            if (vol == nullptr)
            {
                return;
            }

            CollisionVolumeSnapshot snap{};
            snap.sub_index = next_sub_index++;
            snap.depth = depth;
            snap.kind = to_volume_kind(vol->Type());
            snap.position = to_vec3(vol->mPosition);
            snap.box_size = to_vec3(vol->mBoxSize);
            snap.sphere_radius = vol->mSphereRadius;
            snap.visible = vol->IsVisible();
            snap.is_leaf = !vol->HasSubVolume();

            switch (vol->Type())
            {
            case sim::SphereVolumeType:
            {
                const auto* const sphere = static_cast<const sim::SphereVolume*>(vol);
                snap.sphere_radius = sphere->GetRadius();
                break;
            }
            case sim::CylinderVolumeType:
            {
                const auto* const cyl = static_cast<const sim::CylinderVolume*>(vol);
                snap.cylinder_radius = cyl->mCylinderRadius;
                snap.cylinder_half_length = cyl->mLength;
                snap.axis_y = to_vec3(cyl->mAxis);
                break;
            }
            case sim::OBBoxVolumeType:
            {
                const auto* const obb = static_cast<const sim::OBBoxVolume*>(vol);
                snap.axis_x = to_vec3(obb->mAxis[0]);
                snap.axis_y = to_vec3(obb->mAxis[1]);
                snap.axis_z = to_vec3(obb->mAxis[2]);
                snap.half_extents = Vec3{ obb->mLength[0], obb->mLength[1], obb->mLength[2] };
                break;
            }
            case sim::WallVolumeType:
            {
                const auto* const wall = static_cast<const sim::WallVolume*>(vol);
                snap.axis_z = to_vec3(wall->mNormal);
                snap.half_extents = to_vec3(wall->mBoxSize);
                break;
            }
            case sim::BBoxVolumeType:
            default:
                snap.half_extents = to_vec3(vol->mBoxSize);
                break;
            }

            out.push_back(snap);

            if (auto* const subs = vol->SubVolumeList(); subs != nullptr)
            {
                for (int i = 0; i < subs->GetSize(); ++i)
                {
                    collect_volumes(subs->GetAt(i), depth + 1, next_sub_index, out);
                }
            }
        }

        [[nodiscard]] CollisionAreaSlotKind classify_slot_kind(const WorldPhysicsManager& wpm, int index) noexcept
        {
            const int reserved_end = wpm.GetReservedCollisionAreas();
            if (index < reserved_end)
            {
                return CollisionAreaSlotKind::Reserved;
            }

            const int veh_end = reserved_end + wpm.GetMaxVehicles();
            if (index < veh_end)
            {
                return CollisionAreaSlotKind::Vehicle;
            }

            const int char_end = veh_end + wpm.GetMaxChars();
            if (index < char_end)
            {
                return CollisionAreaSlotKind::Character;
            }

            const int cam_end = char_end + wpm.GetMaxCameras();
            if (index < cam_end)
            {
                return CollisionAreaSlotKind::Camera;
            }

            return CollisionAreaSlotKind::Unknown;
        }

        void append_owner_tag(std::string& dst, const char* tag)
        {
            if (tag == nullptr || *tag == '\0')
            {
                return;
            }
            if (!dst.empty())
            {
                dst += ", ";
            }
            dst += tag;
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

        [[nodiscard]] sim::CollisionObject* resolve_collision_object(int area_index, CollisionObjectId id) noexcept
        {
            if (id == 0 || !IsAvatarWorldActive())
            {
                return nullptr;
            }

            WorldPhysicsManager* const wpm = GetWorldPhysicsManager();
            if (wpm == nullptr || wpm->mCollisionManager == nullptr)
            {
                return nullptr;
            }

            sim::CollisionManager* const cm = wpm->mCollisionManager;
            if (area_index < 0 || area_index >= cm->NbArea())
            {
                return nullptr;
            }

            sim::TList<sim::CollisionObject*>* const list = cm->GetCollisionObjectList(area_index);
            if (list == nullptr)
            {
                return nullptr;
            }

            const int count = list->GetSize();
            for (int i = 0; i < count; ++i)
            {
                sim::CollisionObject* const co = list->GetAt(i);
                if (co != nullptr && reinterpret_cast<CollisionObjectId>(co) == id)
                {
                    return co;
                }
            }

            return nullptr;
        }
    }

    CollisionAreasOverview ReadCollisionAreasOverview() noexcept
    {
        CollisionAreasOverview overview{};
        if (!IsAvatarWorldActive())
        {
            return overview;
        }

        WorldPhysicsManager* const wpm = GetWorldPhysicsManager();
        if (wpm == nullptr || wpm->mCollisionManager == nullptr)
        {
            return overview;
        }

        sim::CollisionManager* const cm = wpm->mCollisionManager;
        const int num_wpm = wpm->GetNumCollisionAreas();
        const int num_cm = cm->NbArea();
        const int num_areas = (num_wpm < num_cm) ? num_wpm : num_cm;
        if (num_areas <= 0)
        {
            return overview;
        }

        overview.num_areas = num_areas;
        overview.areas.resize(static_cast<std::size_t>(num_areas));

        for (int i = 0; i < num_areas; ++i)
        {
            CollisionAreaInfo& info = overview.areas[static_cast<std::size_t>(i)];
            info.area_index = i;
            info.slot_kind = classify_slot_kind(*wpm, i);
            info.allocated = wpm->IsCollisionAreaAllocated(i);
            info.active = wpm->IsCollisionAreaActive(i);
            info.cm_activated = cm->AreaActivated(i);
            info.active_fence_pool_count = wpm->GetActiveFenceCountInArea(i);

            if (auto* const obj_list = cm->GetCollisionObjectList(i); obj_list != nullptr)
            {
                info.object_count = obj_list->GetSize();
            }
            if (auto* const pair_list = cm->GetCollisionObjectPairList(i); pair_list != nullptr)
            {
                info.pair_count = pair_list->GetSize();
            }
            if (auto* const col_list = cm->GetCollisionList(i); col_list != nullptr)
            {
                info.collision_count = col_list->GetSize();
            }
        }

        Avatar* const avatar = (GetAvatarManager() != nullptr) ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        Character* const player_char = (avatar != nullptr) ? avatar->GetCharacter() : nullptr;
        Vehicle* player_veh = (avatar != nullptr) ? avatar->GetVehicle() : nullptr;
        if (player_veh == nullptr && GetGameplayManager() != nullptr)
        {
            player_veh = GetGameplayManager()->GetCurrentVehicle();
        }

        overview.player_in_vehicle = (avatar != nullptr && avatar->IsInCar());
        if (player_char != nullptr)
        {
            const int area = player_char->GetCollisionAreaIndex();
            if (area >= 0 && area < num_areas)
            {
                overview.player_char_area = area;
                overview.areas[static_cast<std::size_t>(area)].is_player_character = true;
            }
        }

        if (player_veh != nullptr)
        {
            const int area = player_veh->mCollisionAreaIndex;
            if (area >= 0 && area < num_areas)
            {
                overview.player_vehicle_area = area;
                overview.areas[static_cast<std::size_t>(area)].is_player_vehicle = true;
            }
        }

        if (SuperCamManager* const scm = GetSuperCamManager(); scm != nullptr)
        {
            if (SuperCamCentral* const scc = scm->GetSCC(0); scc != nullptr)
            {
                const int area = scc->mCollisionAreaIndex;
                if (area >= 0 && area < num_areas)
                {
                    overview.player_camera_area = area;
                    overview.areas[static_cast<std::size_t>(area)].is_player_camera = true;
                    append_owner_tag(overview.areas[static_cast<std::size_t>(area)].owner_label, "Player Camera");
                }
            }
        }

        overview.active_local_area = (overview.player_in_vehicle && overview.player_vehicle_area >= 0)
            ? overview.player_vehicle_area
            : overview.player_char_area;

        if (VehicleCentral* const vc = GetVehicleCentral(); vc != nullptr)
        {
            const int max_veh = VehicleCentral::GetMaxActiveVehicles();
            for (int i = 0; i < max_veh; ++i)
            {
                Vehicle* const v = vc->GetVehicle(i);
                if (v == nullptr)
                {
                    continue;
                }
                const int area = v->mCollisionAreaIndex;
                if (area >= 0 && area < num_areas)
                {
                    const char* const name = (v->GetName() != nullptr && *v->GetName() != '\0') ? v->GetName() : "vehicle";
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf), "%s%s", (v == player_veh) ? "Player Veh: " : "Veh: ", name);
                    CollisionAreaInfo& info = overview.areas[static_cast<std::size_t>(area)];
                    append_owner_tag(info.owner_label, buf);
                    info.has_world_position = true;
                    info.world_position = to_vec3(v->GetPosition());
                }
            }
        }

        if (CharacterManager* const chm = GetCharacterManager(); chm != nullptr)
        {
            const int max_chars = CharacterManager::GetMaxCharacters();
            for (int i = 0; i < max_chars; ++i)
            {
                Character* const ch = chm->GetCharacter(i);
                if (ch == nullptr)
                {
                    continue;
                }
                const int area = ch->GetCollisionAreaIndex();
                if (area >= 0 && area < num_areas)
                {
                    const char* const name = (ch->GetName() != nullptr && *ch->GetName() != '\0') ? ch->GetName() : "character";
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf), "%s%s", (ch == player_char) ? "Player Char: " : "Char: ", name);
                    CollisionAreaInfo& info = overview.areas[static_cast<std::size_t>(area)];
                    append_owner_tag(info.owner_label, buf);
                    rmt::Vector cpos{};
                    ch->GetPosition(cpos);
                    info.has_world_position = true;
                    info.world_position = to_vec3(cpos);
                }
            }
        }

        for (int i = 0; i < num_areas; ++i)
        {
            CollisionAreaInfo& info = overview.areas[static_cast<std::size_t>(i)];
            if (info.has_world_position || info.object_count <= 0)
            {
                continue;
            }

            sim::TList<sim::CollisionObject*>* const list = cm->GetCollisionObjectList(i);
            if (list == nullptr)
            {
                continue;
            }

            const int count = list->GetSize();
            for (int j = 0; j < count; ++j)
            {
                sim::CollisionObject* const co = list->GetAt(j);
                if (co == nullptr)
                {
                    continue;
                }
                sim::CollisionVolume* const vol = co->GetCollisionVolume();
                if (vol == nullptr)
                {
                    continue;
                }

                const bool is_cam = (co->GetSimState() != nullptr && co->GetSimState()->mAIRefIndex == PhysicsAIRef::CameraSphere);
                if (!info.has_world_position || is_cam)
                {
                    info.has_world_position = true;
                    info.world_position = to_vec3(vol->mPosition);
                    if (is_cam)
                    {
                        break;
                    }
                }
            }
        }

        return overview;
    }

    std::vector<CollisionAreaObjectSnapshot> ReadCollisionAreaObjects(int area_index) noexcept
    {
        std::vector<CollisionAreaObjectSnapshot> out;
        if (!IsAvatarWorldActive())
        {
            return out;
        }

        WorldPhysicsManager* const wpm = GetWorldPhysicsManager();
        if (wpm == nullptr || wpm->mCollisionManager == nullptr)
        {
            return out;
        }

        sim::CollisionManager* const cm = wpm->mCollisionManager;
        if (area_index < 0 || area_index >= wpm->GetNumCollisionAreas() || area_index >= cm->NbArea())
        {
            return out;
        }

        sim::TList<sim::CollisionObject*>* const list = cm->GetCollisionObjectList(area_index);
        if (list == nullptr)
        {
            return out;
        }

        const int count = list->GetSize();
        const int max_fences = wpm->GetMaxFencePerArea();
        out.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i)
        {
            sim::CollisionObject* const co = list->GetAt(i);
            if (co == nullptr)
            {
                continue;
            }

            CollisionAreaObjectSnapshot snap{};
            snap.id = reinterpret_cast<CollisionObjectId>(co);
            snap.area_index = area_index;
            snap.list_index = i;
            snap.default_area = co->GetDefaultArea();
            snap.is_static = co->IsStatic();
            snap.is_manual_update = co->IsManualUpdate();
            snap.collision_enabled = co->GetCollisionEnabled();
            snap.raycast_enabled = co->GetRayCastingEnabled();
            snap.auto_pair = co->GetAutoPair();

            if (const char* const raw_name = co->GetName(); raw_name != nullptr)
            {
                snap.name = raw_name;
            }

            for (int slot = 0; slot < max_fences; ++slot)
            {
                sim::ManualSimState* const mss = wpm->GetFenceSimState(area_index, slot);
                if (mss != nullptr && mss->GetCollisionObject() == co)
                {
                    snap.fence_pool_slot = slot;
                    break;
                }
            }

            sim::SimState* const ss = co->GetSimState();
            if (ss != nullptr)
            {
                snap.sim_state_ptr = reinterpret_cast<std::uintptr_t>(ss);
                snap.raw_ai_ref_index = ss->mAIRefIndex;
                snap.ai_ref_ptr = reinterpret_cast<std::uintptr_t>(ss->mAIRefPointer);
                snap.role = classify_ai_ref(ss->mAIRefIndex);
            }

            if (snap.fence_pool_slot >= 0 && snap.role == CollisionObjectRole::Unknown)
            {
                snap.role = CollisionObjectRole::Fence;
            }

            sim::CollisionVolume* const root = co->GetCollisionVolume();
            if (root != nullptr)
            {
                snap.position = to_vec3(root->mPosition);
                snap.bounding_radius = root->mSphereRadius;
                int sub_index = 0;
                collect_volumes(root, 0, sub_index, snap.volumes);
            }
            else if (ss != nullptr)
            {
                snap.position = to_vec3(ss->GetPosition());
            }

            out.push_back(std::move(snap));
        }

        return out;
    }

    std::optional<VehicleWheelGroundPlanesSnapshot> ReadVehicleWheelGroundPlanesForArea(int area_index) noexcept
    {
        if (!IsAvatarWorldActive() || area_index < 0)
        {
            return std::nullopt;
        }

        VehicleCentral* const vc = GetVehicleCentral();
        if (vc == nullptr)
        {
            return std::nullopt;
        }

        Vehicle* target = nullptr;
        const int max_veh = VehicleCentral::GetMaxActiveVehicles();
        for (int i = 0; i < max_veh; ++i)
        {
            Vehicle* const v = vc->GetVehicle(i);
            if (v != nullptr && v->mCollisionAreaIndex == area_index)
            {
                target = v;
                break;
            }
        }

        if (target == nullptr || target->mPhysicsLocomotion == nullptr)
        {
            return std::nullopt;
        }

        Avatar* const avatar = (GetAvatarManager() != nullptr) ? GetAvatarManager()->GetAvatarForPlayer(0) : nullptr;
        Vehicle* player_veh = (avatar != nullptr) ? avatar->GetVehicle() : nullptr;
        if (player_veh == nullptr && GetGameplayManager() != nullptr)
        {
            player_veh = GetGameplayManager()->GetCurrentVehicle();
        }

        VehicleWheelGroundPlanesSnapshot snap{};
        snap.area_index = area_index;
        if (target->GetName() != nullptr)
        {
            snap.vehicle_name = target->GetName();
        }
        snap.is_player_vehicle = (target == player_veh);
        snap.using_physics_loco = (target->mLoco == VL_PHYSICS);

        if (target->mGroundPlaneWallVolume != nullptr)
        {
            snap.has_vehicle_ground_plane = true;
            snap.vehicle_ground_plane_pos = to_vec3(target->mGroundPlaneWallVolume->mPosition);
            snap.vehicle_ground_plane_normal = to_vec3(target->mGroundPlaneWallVolume->mNormal);
        }

        const PhysicsLocomotion* const pl = target->mPhysicsLocomotion;
        const WorldPhysicsManager* const wpm = GetWorldPhysicsManager();
        const rmt::Vector world_up = (wpm != nullptr) ? wpm->mWorldUp : rmt::Vector(0.0f, 1.0f, 0.0f);

        int lowest_y_idx = 0;
        int most_upright_idx = 0;
        for (int i = 1; i < 4; ++i)
        {
            if (pl->mTerrainIntersectCache[i].planePosn.y < pl->mTerrainIntersectCache[lowest_y_idx].planePosn.y)
            {
                lowest_y_idx = i;
            }
            if (world_up.DotProduct(pl->mTerrainIntersectCache[i].planeNorm) >
                world_up.DotProduct(pl->mTerrainIntersectCache[most_upright_idx].planeNorm))
            {
                most_upright_idx = i;
            }
        }

        poser::Pose* const pose = (target->mPoseEngine != nullptr) ? target->mPoseEngine->GetPose() : nullptr;
        const int joint_count = (pose != nullptr) ? pose->GetJointCount() : 0;

        for (int i = 0; i < 4; ++i)
        {
            WheelGroundPlaneSnapshot& ws = snap.wheels[static_cast<std::size_t>(i)];
            ws.wheel_index = i;

            const char* const fb = (i >= 2) ? "F" : "R";
            const char* const lr = (target->mSuspensionRestPoints[i].x >= 0.0f) ? "R" : "L";
            char label_buf[32]{};
            std::snprintf(label_buf, sizeof(label_buf), "w%d (%s%s)", i, fb, lr);
            ws.wheel_label = label_buf;

            ws.suspension_world_pos = to_vec3(target->mSuspensionWorldSpacePoints[i]);
            ws.wheel_world_pos = ws.suspension_world_pos;

            const int joint_idx = target->mWheelToJointIndexMapping[i];
            if (pose != nullptr && joint_idx >= 0 && joint_idx < joint_count)
            {
                if (const poser::Joint* const joint = pose->GetJoint(joint_idx); joint != nullptr)
                {
                    ws.wheel_world_pos = to_vec3(joint->GetWorldTranslation());
                }
            }

            const auto& cache = pl->mTerrainIntersectCache[i];
            ws.plane_pos = to_vec3(cache.planePosn);
            ws.plane_normal = to_vec3(cache.planeNorm);
            ws.used_normal = to_vec3(pl->mIntersectNormalUsed[i]);
            ws.found_plane = pl->mFoundPlane[i];
            ws.interior_terrain = cache.mInteriorTerrain;
            ws.terrain_type = terrain_type_to_string(cache.mTerrainType);

            const float dot_norm =
                ws.plane_normal.x * ws.used_normal.x +
                ws.plane_normal.y * ws.used_normal.y +
                ws.plane_normal.z * ws.used_normal.z;
            const float used_len_sq =
                ws.used_normal.x * ws.used_normal.x +
                ws.used_normal.y * ws.used_normal.y +
                ws.used_normal.z * ws.used_normal.z;
            ws.normal_overridden = (used_len_sq > 0.5f && dot_norm < 0.995f);

            if (const Wheel* const w = target->mWheels[i]; w != nullptr)
            {
                ws.wheel_radius = w->GetRadius();
                ws.y_offset = w->GetYOffset();
                ws.wheel_in_collision = w->IsInCollision();
                ws.bottomed_out = w->IsBottomedOut();
            }

            ws.is_lowest_y_driver = (i == lowest_y_idx);
            ws.is_most_upright_driver = (i == most_upright_idx);
        }

        return snap;
    }

    bool SetCollisionAreaObjectCollisionEnabled(int area_index, CollisionObjectId id, bool enabled) noexcept
    {
        sim::CollisionObject* const co = resolve_collision_object(area_index, id);
        if (co == nullptr)
        {
            return false;
        }
        co->SetCollisionEnabled(enabled);
        return true;
    }

    bool SetCollisionAreaObjectRaycastEnabled(int area_index, CollisionObjectId id, bool enabled) noexcept
    {
        sim::CollisionObject* const co = resolve_collision_object(area_index, id);
        if (co == nullptr)
        {
            return false;
        }
        co->SetRayCastingEnabled(enabled);
        return true;
    }
}
