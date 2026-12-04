#include "bridge/phys_bridge.h"
#include "bridge/avatar_bridge.h"

#include <render/Culling/SpatialNode.h>
#include <render/Culling/SpatialTreeIter.h>
#include <render/Culling/WorldScene.h>
#include <render/DSG/DynaPhysDSG.h>
#include <render/DSG/InstDynaPhysDSG.h>
#include <render/DSG/InstStatPhysDSG.h>
#include <render/DSG/StaticPhysDSG.h>
#include <render/RenderManager/RenderManager.h>
#include <render/RenderManager/WorldRenderLayer.h>
#include <simcollision/collisionobject.hpp>
#include <simcollision/collisionvolume.hpp>
#include <simcommon/simstate.hpp>
#include <worldsim/character/character.h>
#include <worldsim/redbrick/vehicle.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Srr2Tools::Bridge
{
    namespace
    {
        [[nodiscard]] constexpr Vec3 to_vec3(const rmt::Vector& v) noexcept
        {
            return Vec3{ v.x, v.y, v.z };
        }

        [[nodiscard]] WorldScene* resolve_world_scene() noexcept
        {
            if (!IsAvatarWorldActive())
            {
                return nullptr;
            }

            RenderManager* const rm = GetRenderManager();
            if (rm == nullptr)
            {
                return nullptr;
            }

            WorldRenderLayer* const layer = rm->pWorldRenderLayer();
            if (layer == nullptr)
            {
                return nullptr;
            }

            WorldScene* const scene = layer->pWorldScene();
            if (scene == nullptr || !scene->mStaticTreeWalker.IsSetUp())
            {
                return nullptr;
            }

            return scene;
        }

        struct ResolvedEntity
        {
            StaticPhysDSG* entity = nullptr;
            WorldScene* scene = nullptr;
            bool is_dynamic = false;
        };

        [[nodiscard]] ResolvedEntity resolve_entity(PhysEntityId id) noexcept
        {
            if (id == 0)
            {
                return {};
            }

            WorldScene* const scene = resolve_world_scene();
            if (scene == nullptr)
            {
                return {};
            }

            const int num_nodes = scene->mStaticTreeWalker.NumNodes();
            for (int node_idx = 0; node_idx < num_nodes; ++node_idx)
            {
                SpatialNode& node = scene->mStaticTreeWalker.rIthNode(node_idx);

                for (int i = 0; i < node.mDPhysElems.mUseSize; ++i)
                {
                    DynaPhysDSG* const dyn = node.mDPhysElems[i];
                    if (reinterpret_cast<PhysEntityId>(dyn) == id)
                    {
                        return ResolvedEntity{ dyn, scene, true };
                    }
                }

                for (int i = 0; i < node.mSPhysElems.mUseSize; ++i)
                {
                    StaticPhysDSG* const stat = node.mSPhysElems[i];
                    if (reinterpret_cast<PhysEntityId>(stat) == id)
                    {
                        return ResolvedEntity{ stat, scene, false };
                    }
                }
            }

            return {};
        }

        [[nodiscard]] PhysEntityKind classify_entity(StaticPhysDSG* entity, bool in_dynamic_list) noexcept
        {
            if (dynamic_cast<Character*>(entity) != nullptr)
            {
                return PhysEntityKind::Character;
            }
            if (dynamic_cast<Vehicle*>(entity) != nullptr)
            {
                return PhysEntityKind::Vehicle;
            }
            if (dynamic_cast<InstDynaPhysDSG*>(entity) != nullptr)
            {
                return PhysEntityKind::InstDynaPhys;
            }
            if (in_dynamic_list || dynamic_cast<DynaPhysDSG*>(entity) != nullptr)
            {
                return PhysEntityKind::DynaPhys;
            }
            if (dynamic_cast<InstStatPhysDSG*>(entity) != nullptr)
            {
                return PhysEntityKind::InstStatPhys;
            }
            return PhysEntityKind::StaticPhys;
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

        [[nodiscard]] int count_volumes(sim::CollisionVolume* vol) noexcept
        {
            if (vol == nullptr)
            {
                return 0;
            }

            int total = 1;
            if (auto* const subs = vol->SubVolumeList(); subs != nullptr)
            {
                for (int i = 0; i < subs->GetSize(); ++i)
                {
                    total += count_volumes(subs->GetAt(i));
                }
            }
            return total;
        }

        [[nodiscard]] sim::CollisionVolume* find_volume_by_index(sim::CollisionVolume* vol, int target_index, int& current_index) noexcept
        {
            if (vol == nullptr)
            {
                return nullptr;
            }

            if (current_index == target_index)
            {
                return vol;
            }
            ++current_index;

            if (auto* const subs = vol->SubVolumeList(); subs != nullptr)
            {
                for (int i = 0; i < subs->GetSize(); ++i)
                {
                    if (sim::CollisionVolume* const hit = find_volume_by_index(subs->GetAt(i), target_index, current_index))
                    {
                        return hit;
                    }
                }
            }
            return nullptr;
        }

        [[nodiscard]] PhysEntitySummary build_summary(StaticPhysDSG* entity, bool is_dynamic) noexcept
        {
            PhysEntitySummary summary{};
            summary.id = reinterpret_cast<PhysEntityId>(entity);
            summary.kind = classify_entity(entity, is_dynamic);
            summary.is_dynamic = (is_dynamic || dynamic_cast<DynaPhysDSG*>(entity) != nullptr);

            if (const char* const raw_name = entity->GetName(); raw_name != nullptr)
            {
                summary.name = raw_name;
            }

            rmt::Vector pos{};
            entity->GetPosition(&pos);
            summary.position = to_vec3(pos);

            rmt::Sphere sphere{};
            entity->GetBoundingSphere(&sphere);
            summary.bounding_radius = sphere.radius;

            if (sim::SimState* const ss = entity->GetSimState(); ss != nullptr)
            {
                if (sim::CollisionObject* const co = ss->GetCollisionObject(); co != nullptr)
                {
                    summary.collision_enabled = co->GetCollisionEnabled();
                    summary.volume_count = count_volumes(co->GetCollisionVolume());
                }
            }

            if (auto* const dyn = dynamic_cast<DynaPhysDSG*>(entity); dyn != nullptr)
            {
                summary.at_rest = dyn->IsAtRest();
            }

            return summary;
        }

        void refresh_entity_bounds(StaticPhysDSG* entity, WorldScene* scene, const rmt::Box3D& old_box) noexcept
        {
            if (sim::SimState* const ss = entity->GetSimState(); ss != nullptr)
            {
                if (sim::CollisionObject* const co = ss->GetCollisionObject(); co != nullptr)
                {
                    if (sim::CollisionVolume* const root = co->GetCollisionVolume(); root != nullptr)
                    {
                        root->UpdateBBox();
                        root->UpdateBSphere();
                    }
                }

                if (dynamic_cast<Vehicle*>(entity) == nullptr && dynamic_cast<Character*>(entity) == nullptr)
                {
                    entity->SetSimState(ss);
                }
            }

            if (scene != nullptr)
            {
                rmt::Box3D non_const_old = old_box;
                scene->Move(non_const_old, entity);
            }
        }
    }

    std::vector<PhysEntitySummary> ReadAllPhysEntities(bool include_static, bool include_dynamic) noexcept
    {
        std::vector<PhysEntitySummary> out;
        WorldScene* const scene = resolve_world_scene();
        if (scene == nullptr)
        {
            return out;
        }

        std::unordered_set<PhysEntityId> seen;
        const int num_nodes = scene->mStaticTreeWalker.NumNodes();
        seen.reserve(256);
        out.reserve(256);

        for (int node_idx = 0; node_idx < num_nodes; ++node_idx)
        {
            SpatialNode& node = scene->mStaticTreeWalker.rIthNode(node_idx);

            if (include_dynamic)
            {
                for (int i = 0; i < node.mDPhysElems.mUseSize; ++i)
                {
                    DynaPhysDSG* const dyn = node.mDPhysElems[i];
                    if (dyn == nullptr)
                    {
                        continue;
                    }
                    const auto id = reinterpret_cast<PhysEntityId>(dyn);
                    if (seen.insert(id).second)
                    {
                        out.push_back(build_summary(dyn, true));
                    }
                }
            }

            if (include_static)
            {
                for (int i = 0; i < node.mSPhysElems.mUseSize; ++i)
                {
                    StaticPhysDSG* const stat = node.mSPhysElems[i];
                    if (stat == nullptr)
                    {
                        continue;
                    }
                    const auto id = reinterpret_cast<PhysEntityId>(stat);
                    if (seen.insert(id).second)
                    {
                        out.push_back(build_summary(stat, false));
                    }
                }
            }
        }

        return out;
    }

    std::optional<PhysEntityDetail> ReadPhysEntityDetail(PhysEntityId id) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return std::nullopt;
        }

        StaticPhysDSG* const entity = resolved.entity;
        PhysEntityDetail detail{};
        detail.summary = build_summary(entity, resolved.is_dynamic);
        detail.can_break = (dynamic_cast<InstDynaPhysDSG*>(entity) != nullptr);

        rmt::Box3D bbox{};
        entity->GetBoundingBox(&bbox);
        detail.bbox_min = to_vec3(bbox.low);
        detail.bbox_max = to_vec3(bbox.high);

        if (sim::SimState* const ss = entity->GetSimState(); ss != nullptr)
        {
            detail.linear_velocity = to_vec3(ss->GetLinearVelocity());
            detail.angular_velocity = to_vec3(ss->GetAngularVelocity());
            detail.sim_scale = ss->GetScale();
            detail.sim_controlled = (ss->GetControl() == sim::simSimulationCtrl);

            if (sim::CollisionObject* const co = ss->GetCollisionObject(); co != nullptr)
            {
                detail.raycast_enabled = co->GetRayCastingEnabled();
                detail.is_static_col = co->IsStatic();

                int sub_index = 0;
                detail.volumes.reserve(static_cast<std::size_t>((std::max)(detail.summary.volume_count, 1)));
                collect_volumes(co->GetCollisionVolume(), 0, sub_index, detail.volumes);
            }
        }

        return detail;
    }

    bool SetPhysEntityPosition(PhysEntityId id, const Vec3& new_pos) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        StaticPhysDSG* const entity = resolved.entity;
        const rmt::Vector target(new_pos.x, new_pos.y, new_pos.z);

        if (auto* const vehicle = dynamic_cast<Vehicle*>(entity); vehicle != nullptr)
        {
            rmt::Matrix transform = vehicle->GetTransform();
            transform.FillTranslate(target);
            vehicle->SetTransform(transform);
            return true;
        }

        if (auto* const character = dynamic_cast<Character*>(entity); character != nullptr)
        {
            character->RelocateAndReset(target, character->GetFacingDir(), true, false);
            return true;
        }

        rmt::Box3D old_box{};
        entity->GetBoundingBox(&old_box);

        rmt::Vector old_pos{};
        entity->GetPosition(&old_pos);
        rmt::Vector delta{};
        delta.Sub(target, old_pos);

        if (auto* const isp = dynamic_cast<InstStatPhysDSG*>(entity); isp != nullptr)
        {
            if (rmt::Matrix* const mat = isp->pMatrix(); mat != nullptr)
            {
                mat->Row(3).Add(delta);
            }
        }
        else if (auto* const idp = dynamic_cast<InstDynaPhysDSG*>(entity); idp != nullptr)
        {
            if (rmt::Matrix* const mat = idp->pMatrix(); mat != nullptr)
            {
                mat->Row(3).Add(delta);
            }
        }

        if (rmt::Vector* const pos_ptr = entity->pPosition(); pos_ptr != nullptr)
        {
            *pos_ptr = target;
        }

        if (sim::SimState* const ss = entity->GetSimState(); ss != nullptr)
        {
            sim::CollisionObject* const co = ss->GetCollisionObject();
            const sim::SimControlEnum prev_ctrl = ss->GetControl();
            const bool prev_static = (co != nullptr) ? co->IsStatic() : false;
            const bool prev_manual = (co != nullptr) ? co->IsManualUpdate() : false;

            if (co != nullptr)
            {
                co->SetIsStatic(false);
                co->SetManualUpdate(false);
            }

            if (prev_ctrl != sim::simAICtrl)
            {
                ss->SetControl(sim::simAICtrl);
            }

            rmt::Matrix ss_transform = ss->GetTransform();
            ss_transform.Row(3).Add(delta);
            ss->SetTransform(ss_transform);

            if (co != nullptr)
            {
                co->Update();
                co->EndCollision();
                co->SetIsStatic(prev_static);
                co->SetManualUpdate(prev_manual);
            }

            if (prev_ctrl != sim::simAICtrl)
            {
                ss->SetControl(prev_ctrl);
            }
        }

        refresh_entity_bounds(entity, resolved.scene, old_box);
        return true;
    }

    bool SetVolumeRadius(PhysEntityId id, int sub_index, float new_radius) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        sim::CollisionObject* const co = (ss != nullptr) ? ss->GetCollisionObject() : nullptr;
        sim::CollisionVolume* const root = (co != nullptr) ? co->GetCollisionVolume() : nullptr;
        if (root == nullptr)
        {
            return false;
        }

        int cursor = 0;
        sim::CollisionVolume* const target = find_volume_by_index(root, sub_index, cursor);
        if (target == nullptr)
        {
            return false;
        }

        const float r = std::clamp(new_radius, 0.05f, 500.0f);
        rmt::Box3D old_box{};
        resolved.entity->GetBoundingBox(&old_box);

        if (target->Type() == sim::SphereVolumeType)
        {
            static_cast<sim::SphereVolume*>(target)->UpdateRadius(r);
        }
        else if (target->Type() == sim::CylinderVolumeType)
        {
            auto* const cyl = static_cast<sim::CylinderVolume*>(target);
            cyl->mCylinderRadius = r;
            cyl->UpdateBBox();
            cyl->UpdateBSphere();
        }
        else
        {
            return false;
        }

        refresh_entity_bounds(resolved.entity, resolved.scene, old_box);
        return true;
    }

    bool SetCylinderHalfLength(PhysEntityId id, int sub_index, float new_half_length) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        sim::CollisionObject* const co = (ss != nullptr) ? ss->GetCollisionObject() : nullptr;
        sim::CollisionVolume* const root = (co != nullptr) ? co->GetCollisionVolume() : nullptr;
        if (root == nullptr)
        {
            return false;
        }

        int cursor = 0;
        sim::CollisionVolume* const target = find_volume_by_index(root, sub_index, cursor);
        if (target == nullptr || target->Type() != sim::CylinderVolumeType)
        {
            return false;
        }

        rmt::Box3D old_box{};
        resolved.entity->GetBoundingBox(&old_box);

        auto* const cyl = static_cast<sim::CylinderVolume*>(target);
        cyl->mLength = std::clamp(new_half_length, 0.05f, 500.0f);
        cyl->UpdateBBox();
        cyl->UpdateBSphere();

        refresh_entity_bounds(resolved.entity, resolved.scene, old_box);
        return true;
    }

    bool SetOBBoxHalfExtents(PhysEntityId id, int sub_index, const Vec3& new_extents) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        sim::CollisionObject* const co = (ss != nullptr) ? ss->GetCollisionObject() : nullptr;
        sim::CollisionVolume* const root = (co != nullptr) ? co->GetCollisionVolume() : nullptr;
        if (root == nullptr)
        {
            return false;
        }

        int cursor = 0;
        sim::CollisionVolume* const target = find_volume_by_index(root, sub_index, cursor);
        if (target == nullptr || target->Type() != sim::OBBoxVolumeType)
        {
            return false;
        }

        rmt::Box3D old_box{};
        resolved.entity->GetBoundingBox(&old_box);

        auto* const obb = static_cast<sim::OBBoxVolume*>(target);
        obb->mLength[0] = std::clamp(new_extents.x, 0.05f, 500.0f);
        obb->mLength[1] = std::clamp(new_extents.y, 0.05f, 500.0f);
        obb->mLength[2] = std::clamp(new_extents.z, 0.05f, 500.0f);
        obb->UpdateBBox();
        obb->UpdateBSphere();

        refresh_entity_bounds(resolved.entity, resolved.scene, old_box);
        return true;
    }

    bool ScaleCollisionVolume(PhysEntityId id, int sub_index, float scale_factor) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr || scale_factor <= 0.01f)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        sim::CollisionObject* const co = (ss != nullptr) ? ss->GetCollisionObject() : nullptr;
        sim::CollisionVolume* const root = (co != nullptr) ? co->GetCollisionVolume() : nullptr;
        if (root == nullptr)
        {
            return false;
        }

        int cursor = 0;
        sim::CollisionVolume* const target = find_volume_by_index(root, sub_index, cursor);
        if (target == nullptr)
        {
            return false;
        }

        rmt::Box3D old_box{};
        resolved.entity->GetBoundingBox(&old_box);

        switch (target->Type())
        {
        case sim::SphereVolumeType:
        {
            auto* const sphere = static_cast<sim::SphereVolume*>(target);
            sphere->UpdateRadius(std::clamp(sphere->GetRadius() * scale_factor, 0.05f, 500.0f));
            break;
        }
        case sim::CylinderVolumeType:
        {
            auto* const cyl = static_cast<sim::CylinderVolume*>(target);
            cyl->mCylinderRadius = std::clamp(cyl->mCylinderRadius * scale_factor, 0.05f, 500.0f);
            cyl->mLength = std::clamp(cyl->mLength * scale_factor, 0.05f, 500.0f);
            cyl->UpdateBBox();
            cyl->UpdateBSphere();
            break;
        }
        case sim::OBBoxVolumeType:
        {
            auto* const obb = static_cast<sim::OBBoxVolume*>(target);
            for (int i = 0; i < 3; ++i)
            {
                obb->mLength[i] = std::clamp(obb->mLength[i] * scale_factor, 0.05f, 500.0f);
            }
            obb->UpdateBBox();
            obb->UpdateBSphere();
            break;
        }
        default:
            target->UpdateScale(scale_factor);
            break;
        }

        refresh_entity_bounds(resolved.entity, resolved.scene, old_box);
        return true;
    }

    bool SetPhysCollisionEnabled(PhysEntityId id, bool enabled) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        sim::CollisionObject* const co = (ss != nullptr) ? ss->GetCollisionObject() : nullptr;
        if (co == nullptr)
        {
            return false;
        }

        co->SetCollisionEnabled(enabled);
        return true;
    }

    bool SetPhysRaycastEnabled(PhysEntityId id, bool enabled) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        sim::CollisionObject* const co = (ss != nullptr) ? ss->GetCollisionObject() : nullptr;
        if (co == nullptr)
        {
            return false;
        }

        co->SetRayCastingEnabled(enabled);
        return true;
    }

    bool ApplyPhysImpulse(PhysEntityId id, const Vec3& direction, float force) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        auto* const dyn = dynamic_cast<DynaPhysDSG*>(resolved.entity);
        if (dyn == nullptr)
        {
            return false;
        }

        dyn->ApplyForce(rmt::Vector(direction.x, direction.y, direction.z), force);
        return true;
    }

    bool ResetPhysVelocities(PhysEntityId id) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        sim::SimState* const ss = resolved.entity->GetSimState();
        if (ss == nullptr)
        {
            return false;
        }

        ss->ResetVelocities();
        return true;
    }

    bool BreakPhysEntity(PhysEntityId id) noexcept
    {
        const ResolvedEntity resolved = resolve_entity(id);
        if (resolved.entity == nullptr)
        {
            return false;
        }

        auto* const idp = dynamic_cast<InstDynaPhysDSG*>(resolved.entity);
        if (idp == nullptr)
        {
            return false;
        }

        return idp->Break();
    }
}
