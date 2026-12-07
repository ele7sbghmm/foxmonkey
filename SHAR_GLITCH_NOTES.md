# The Simpsons: Hit & Run (SRR2) — Bug, Glitch & Engine Mechanics Notes

Technical reference documenting SHAR (`Simpsons Hit&Run`) speedrun glitches, state machine desyncs, physics quirks, and engine behaviors verified against the C++ source tree in `Simpsons Hit&Run/game/code/`.

---

## Table of Contents

1. [TalkTo Buffering & Suspended `GameplayContext` ("TalkTo Queue" Myth)](#1-talkto-buffering--suspended-gameplaycontext-talkto-queue-myth)
2. [Mission TalkTo vs. Bonus TalkTo (`TalkToObjective` vs. `BonusMissionInfo`)](#2-mission-talkto-vs-bonus-talkto-talktoobjective-vs-bonusmissioninfo)
3. [Letterbox Suppression (`g_SurpressNextLetterbox`) & Cutscene / Context Resume Quirks](#3-letterbox-suppression-g_surpressnextletterbox--cutscene--context-resume-quirks)
4. [Interior / Exterior State Machine Desyncs (`InteriorManager`)](#4-interior--exterior-state-machine-desyncs-interiormanager)
5. [Wheel Ground Planes vs. Vehicle Chassis `WallVolume` & Driving Off `IntersectDSG`s](#5-wheel-ground-planes-vs-vehicle-chassis-wallvolume--driving-off-intersectdsgs)
6. [Collision Areas, Converted `ManualSimState` Fences & One-Way Fence Culling](#6-collision-areas-converted-manualsimstate-fences--one-way-fence-culling)
7. [Vehicle Physics, SimState Swapping & AI / Traffic Hijacking](#7-vehicle-physics-simstate-swapping--ai--traffic-hijacking)
8. [Multi-Core Loading Stalls & Win32 CPU Affinity (`radFile` / `radLoad`)](#8-multi-core-loading-stalls--win32-cpu-affinity-radfile--radload)
9. [`RenderManager` Z-Buffer Clearing Before `RenderEnums::GUI`](#9-rendermanager-z-buffer-clearing-before-renderenumsgui)

---

## 1. TalkTo Buffering & Suspended `GameplayContext` ("TalkTo Queue" Myth)

Players sometimes talk about "queuing" a TalkTo during a pause, transition, or cutscene. There is **no general TalkTo event queue**. Instead, the effect comes from a partial update freeze when `GameplayContext` is suspended:

- **Partial Update When Suspended** (`Simpsons Hit&Run/game/code/contexts/gameplay/gameplaycontext.cpp#L482-L525`):
  When `m_state == S_SUSPENDED`, only `GameplayManager::Update()` stops running. `TriggerVolumeTracker`, `ActionButtonManager`, and synchronous `EventManager::TriggerEvent()` dispatches keep running normally.

- **Mission TalkTo (`TalkToObjective` -> `DialogueObjective`)**:
  1. Pressing Talk inside `"Talk Trigger"` fires `EVENT_TALK_TO_NPC` synchronously (`Simpsons Hit&Run/game/code/worldsim/redbrick/actionbuttonhandler.cpp#L4251-L4254`).
  2. `TalkToObjective::HandleEvent()` (`Simpsons Hit&Run/game/code/mission/objectives/talktoobjective.cpp#L383-L404`) removes the trigger and calls **`SetFinished(true)`** (setting `MissionObjective::mIsFinished = true`).
  3. Nothing happens visually yet because advancing the stage (`MissionStage::Update()` checking `mObjective->IsFinished()` -> `STAGE_COMPLETE` at `Simpsons Hit&Run/game/code/mission/missionstage.cpp#L1725-L1732`, followed by `Mission::Update()` -> `SetupStageChange()` at `Simpsons Hit&Run/game/code/mission/mission.cpp#L904-L1050` -> `DialogueObjective` at `Simpsons Hit&Run/game/code/mission/objectives/dialogueobjective.cpp#L402-L411`) only executes inside `GameplayManager::Update()`.
  4. As soon as `CONTEXT_GAMEPLAY` resumes, the stage advances immediately and fires the dialogue/cutscene.

- **Bonus TalkTo (`BonusMissionInfo`)**:
  1. Pressing Talk inside `"BONUS Trigger"` fires `EVENT_BONUS_MISSION_DIALOGUE` into `GameplayManager::HandleEvent()` (`Simpsons Hit&Run/game/code/mission/gameplaymanager.cpp#L1361-L1385`).
  2. `GameplayManager::HandleEvent()` stores `mDesiredBonusMission = i + MAX_MISSIONS` and sets **`mFireBonusMissionDialogue = true`** (accompanied by the source comment: `"We have to fire the dialogue event outside of an eventhandler... Sigh."`).
  3. `GameplayManager::Update()` (`Simpsons Hit&Run/game/code/mission/gameplaymanager.cpp#L500-L515`) consumes `mFireBonusMissionDialogue` on the next active tick and calls `mBonusMissions[...].TriggerDialogue()`.

- **Where a Real Queue *Does* Exist**:
  - The actual audio/conversation queue (`DialogCoordinator` / `DialogQueueElement`) only activates *after* `EVENT_CONVERSATION_INIT_DIALOG` fires — it queues dialogue lines, not buffered button-press triggers.

---

## 2. Mission TalkTo vs. Bonus TalkTo (`TalkToObjective` vs. `BonusMissionInfo`)

Mission TalkTo NPCs and Bonus Mission / Street Race TalkTo NPCs share the same action-button locator mechanism, but differ in lifecycle, naming, and dispatched event:

| Property | Mission TalkTo (`TalkToObjective`) | Bonus / Race TalkTo (`BonusMissionInfo`) |
| --- | --- | --- |
| **Allocation** | Constructed fresh per mission stage | Pre-allocated once at level load in `GameplayManager::mBonusMissions[]` (`missionscriptloader.cpp#L4316-L4356` -> `gameplaymanager.cpp#L2065-L2164`) |
| **Enable / Disable** | Created in `TalkToObjective::OnInitialize()` | `BonusMissionInfo::Enable()` (`bonusmissioninfo.cpp#L459-L478`) & `Disable()` (`#L490-L506`) add/remove the same `SphereTriggerVolume` in `TriggerVolumeTracker` |
| **Locator Type & Event** | `LocatorType::EVENT` / `LocatorEvent::GENERIC_BUTTON_HANDLER_EVENT` | `LocatorType::EVENT` / `LocatorEvent::GENERIC_BUTTON_HANDLER_EVENT` (`gameplaymanager.cpp#L2114`) |
| **Trigger Volume Name** | `"Talk Trigger"` | `"BONUS Trigger"` (`gameplaymanager.cpp#L2140`) |
| **Dispatched Event** | `EVENT_TALK_TO_NPC` | `EVENT_BONUS_MISSION_DIALOGUE` (`gameplaymanager.cpp#L2117`) |
| **Locator / NPC Prefix** | Mission script target name | Prefixed with `b_` (`missionscriptloader.cpp#L4319`) |

Source paths:
- `Simpsons Hit&Run/game/code/mission/missionscriptloader.cpp#L4316-L4356` (`AddNPCCharacterBonusMission`)
- `Simpsons Hit&Run/game/code/mission/gameplaymanager.cpp#L2065-L2164` (`SetBonusMissionInfo`)
- `Simpsons Hit&Run/game/code/mission/bonusmissioninfo.cpp#L459-L506`
- `Simpsons Hit&Run/game/code/mission/objectives/talktoobjective.cpp`

---

## 3. Letterbox Suppression (`g_SurpressNextLetterbox`) & Cutscene / Context Resume Quirks

Animated cameras and the letterbox screen coordinate context suspension, input locking, and camera cut timing across multiple flags that do not always reset cleanly together:

- **`AnimatedCam`** (`Simpsons Hit&Run/game/code/camera/animatedcam.h`, `animatedcam.cpp`):
  - Tracks **`g_SurpressNextLetterbox`**, `AllowSkipping`, `CameraSwitchPending`, and `TriggeredNextCamera`.
  - `g_SurpressNextLetterbox` suppresses or pads the letterbox GUI sequence that normally closes the bars and restores gameplay.
- **`CGuiScreenLetterBox`** (`Simpsons Hit&Run/game/code/presentation/gui/ingame/guiscreenletterbox.h`, `guiscreenletterbox.cpp`):
  - Exposes `SurpressSkipButton`, `ForceOpen`, `EnableReopen`, and `SuppressAcceptCancelButtons`.
- **Context / Input Interactions**:
  - Interacts with `EVENT_CONVERSATION_SKIP`, `EVENT_LETTERBOX_CLOSED`, `InputManager::SetGameState()`, `PauseAllButPresentation`, and `GameplayContext::mSlowMoHack` (`Simpsons Hit&Run/game/code/contexts/gameplay/gameplaycontext.h`).
  - Desynchronizing these flags (or skipping/interrupting around a suppressed letterbox) can leave `CONTEXT_GAMEPLAY` suspended, input locked, or slow-motion/presentation pause flags active.

---

## 4. Interior / Exterior State Machine Desyncs (`InteriorManager`)

`InteriorManager` (`Simpsons Hit&Run/game/code/interiors/interiormanager.h`, `interiormanager.cpp`) tracks interior state across **five separate variables** rather than a single source of truth:

- `mState` (`NONE`, `ENTER`, `INSIDE`, `EXIT`)
- `mIn` (`bool`)
- `mEntryRequested` (`bool`)
- `mCurrentInteriorUID` (`tUID`)
- `mInteriorLoaded` (`bool`)

Crucially, `InteriorManager::IsInside()` is defined as:

```cpp
return mIn || mEntryRequested; // interiormanager.h#L69
```

### Verified Desync Bugs

1. **Mission Fail / Reset During `mEntryRequested` Window ("Outside, Game Thinks Inside")**:
   - On `EVENT_GUI_IRIS_WIPE_CLOSED` while `mState == ENTER`, `InteriorManager` freezes `LevelSlot` and sets `mEntryRequested = true` **before** `SwitchToInterior()` runs or the player is teleported (`interiormanager.cpp#L1469-L1479`).
   - `GetOutOfCarCondition` immediately fails whenever `GetInteriorManager()->IsInside()` is true (`Simpsons Hit&Run/game/code/mission/conditions/getoutofcarcondition.cpp#L102`).
   - `Mission::Update()` calls `LevelSlot->Thaw()` if `IsEntering()` (`Simpsons Hit&Run/game/code/mission/mission.cpp#L1108-L1112`), **without clearing `mState` or `mEntryRequested`**.
   - When `EVENT_CHARACTER_POS_RESET` places the player outside (`interior == 0`), `LoadLevelGags()` checks `needTo = (mCurrentInteriorUID != interior)` (`interiormanager.cpp#L1973`). Because `SwitchToInterior()` never ran, `mCurrentInteriorUID` is still `0`, so `needTo` evaluates to `false` — skipping the reset of `mState = NONE` and `mEntryRequested = false`!

2. **Unscoped Global Iris Wipe Listener (`EVENT_GUI_IRIS_WIPE_CLOSED` / `OPEN`)**:
   - `InteriorManager::HandleEvent()` (`interiormanager.cpp#L1452-L1493`) reacts to **every** iris wipe in the game (deaths, mission restarts, character resets, phone booth / wardrobe swaps) purely by switching on `mState`.
   - Any `EVENT_GUI_IRIS_WIPE_OPEN` while `mState == ENTER` flips `mState = INSIDE` and re-enables controller input (`SetActive(true)`).
   - If `EVENT_ENTER_INTERIOR_START` (or transition start) fires and the character's `ActionController` is cleared before `EVENT_ENTER_INTERIOR_END`:
     - `Mission::mNoTimeUpdate` stays `true` (**frozen mission timer**, `mission.cpp#L793-L800`).
     - `HitnRunManager::mHitnRunDisabled` stays `true`, leaving chase vehicles suspended (`Simpsons Hit&Run/game/code/worldsim/hitnrunmanager.cpp#L359-L395`).

3. **`EnterInterior::OnButtonPressed()` Minimal Guards & Infinite `AttemptEntry()` Spin**:
   - `EnterInterior::OnButtonPressed()` (`actionbuttonhandler.cpp#L815-L822`) only checks `GetNextContext() != CONTEXT_PAUSE` — it does not verify `mInteriorLoaded`, `IsEntering()`, `IsExiting()`, or car entry state.
   - If `mInteriorLoaded == false` (e.g., unloaded/dumped via `EVENT_INTERIOR_DUMPED`), the iris close still sets `mEntryRequested = true` (`IsInside() == true`) and freezes `LevelSlot`, while `AttemptEntry()` (`interiormanager.cpp#L2168-L2171`) waits forever for the interior to load.

4. **`LoadLevelGags()` Early Return & OOB Bypass ("Inside, Game Thinks Outside" or Vice Versa)**:
   - `InteriorManager::ClassifyPoint()` (`interiormanager.cpp#L967-L1028`) checks 8 hardcoded 24m spheres at `y = -20` indexed by `levelIndex % 3` (`SpringfieldElementary`, `KwikEMart`, `SimpsonsHouse`, `dmv`, `moe1`, `Android`, `Observatory`, `bartroom`).
   - In `LoadLevelGags()`, if `!initial` and `EVENT_CHARACTER_POS_RESET` lands in an interior whose UID differs from `mLoadedInteriorUID`, `interiormanager.cpp#L1968-L1971` returns early without updating `mCurrentInteriorUID`, `mState`, or `mIn`.
   - Clipping out-of-bounds directly into or out of the underground interior rooms at `y = -20` bypasses `InteriorManager` transitions altogether.

5. **`OnGameplayEnd()` / `OnGameplayStart()` Do Not Reset `mState`**:
   - `OnGameplayEnd()` (`interiormanager.cpp#L1260-L1268`) calls `SwitchToExterior()` (clearing `mIn` and `mCurrentInteriorUID`), but leaves `mState`, `mEntryRequested`, and `mInteriorLoaded` untouched.
   - `OnGameplayStart()` (`interiormanager.cpp#L1237-L1246`) never resets `mState` and only clears `mEntryRequested` when `!mLoadedGags`.

### Gameplay Effects of Interior / Exterior Desync

| Desync Direction | Effects |
| --- | --- |
| **Outside, Game Thinks `INSIDE`** | - `InteriorObjective` auto-completes (`Simpsons Hit&Run/game/code/mission/objectives/interiorobjective.cpp#L95`)<br>- `GoToObjective` auto-skips if target is within 20m of `mCurrentInteriorUID`'s entrance (`gotoobjective.cpp#L222-L238`)<br>- Jump / Dash / Kick disabled (`state.cpp#L683`, `#L805`, `character.cpp#L700`)<br>- No Hit & Run buildup + faster interior decay (`hitnrunmanager.cpp#L400`, `#L930`)<br>- Minimap hidden (`hudmap.cpp#L386`)<br>- `GetOutOfCarCondition` fails immediately (`getoutofcarcondition.cpp#L102`)<br>- `AnimatedCam` skipped (`animatedcam.cpp#L697`) |
| **Inside, Game Thinks `OUTSIDE`** | - Full Jump / Dash / Kick movement restored<br>- Exterior lighting & minimap remain active<br>- `InteriorExit` door refuses to attach its exit action because it requires `(mState == INSIDE) || (mState == ENTER)` (`interiormanager.cpp#L1504-L1522`) |

### Dead Code Note: `WorldPhysicsManager::mInInterior`

- `WorldPhysicsManager::SuspendForInterior()` and `ResumeForOutside()` (`Simpsons Hit&Run/game/code/worldsim/worldphysicsmanager.cpp#L754-L773`, updating `WorldPhysicsManager::mInInterior`) have **zero callers** anywhere in the codebase — vehicle physics is never actually suspended while inside an interior.

---

## 5. Wheel Ground Planes vs. Vehicle Chassis `WallVolume` & Driving Off `IntersectDSG`s

A common question is whether each wheel has its own infinite ground plane in physics when you drive off `IntersectDSG` geometry:

- **What `sim::CollisionManager` Sees**:
  - Each vehicle registers **only one** `sim::WallVolume` in `sim::CollisionManager`: `Vehicle::mGroundPlaneWallVolume` (tag `PhysicsAIRef::redBrickPhizVehicleGroundPlane`).
  - Individual wheels do not register `WallVolume`s. When `mUsingInCarPhysics == true`, `RedBrickCollisionSolverAgent` aborts wheel-vs-non-static collisions (`Simpsons Hit&Run/game/code/worldsim/redbrick/redbrickcollisionsolveragent.cpp#L459-L494`).

- **Per-Wheel Terrain Cache (`mTerrainIntersectCache[0..3]`)**:
  - `PhysicsLocomotion` (`Simpsons Hit&Run/game/code/worldsim/redbrick/physicslocomotion.h#L113-L126`) maintains one persistent cache slot per wheel (`w0, w1` rear; `w2, w3` front), queried each frame via `IntersectManager::FindIntersection()` (`physicslocomotion.cpp#L1695-L1786`).

- **Driving Off `IntersectDSG`s ("Infinite Plane" Behavior)**:
  1. When a wheel drives past the edge of all `IntersectDSG` triangles, `IntersectManager::FindIntersection()` (`Simpsons Hit&Run/game/code/worldsim/IntersectManager.cpp#L1378-L1445`) returns `0` with `obFoundPlane = false`.
  2. `FetchWheelTerrainCollisionInfo()` (`physicslocomotion.cpp#L1747-L1766`) only overwrites `mTerrainIntersectCache[i].planePosn` and `planeNorm` inside `if (mFoundPlane[i])`, so on a miss **the last hit stays cached per wheel**.
  3. `UseWheelTerrainCollisionInfo()` (`physicslocomotion.cpp#L1828-L1866`) falls back to the stale cache (`foundPlane = true;`) and tests **only the flat Y height**:
     ```cpp
     float y = mTerrainIntersectCache[i].planePosn.y;
     float penetratingDepth = y - (trans.y - wheel->mRadius);
     ```
     Each wheel therefore rides on an **infinite horizontal flat plane at `Y = lastHit.planePosn.y`** (not a tilted plane along the old slope!), while still feeding the cached `planeNorm` / `mIntersectNormalUsed[i]` into suspension force direction and skid/surface logic.
  4. Simultaneously, `PhysicsLocomotion::UpdateVehicleGroundPlane()` (`physicslocomotion.cpp#L250-L277`) aggregates the lowest `planePosn.y` and most upright `planeNorm` from all 4 wheel caches into `Vehicle::mGroundPlaneWallVolume`, which **is** a true tilted infinite half-space plane `(p, n)` for the vehicle chassis.

---

## 6. Collision Areas, Converted `ManualSimState` Fences & One-Way Fence Culling

- **Collision Area Partitioning**:
  - `WorldPhysicsManager` (`Simpsons Hit&Run/game/code/worldsim/worldphysicsmanager.cpp#L504-L535`, `#L995-L1104`) partitions `sim::CollisionManager`'s areas (`0 .. mNumCollisionAreas - 1`) into **Reserved**, **Vehicle**, **Character**, and **Camera** slots.

- **Raw `FenceEntityDSG` vs. Pooled `OBBoxVolume`s**:
  - Physics does **not** collide directly against raw `FenceEntityDSG` objects in `WorldScene`.
  - Every frame, `SubmitFencePiecesPseudoCallback()` (`worldphysicsmanager.cpp#L2523-L2623`) queries nearby `FenceEntityDSG`s (up to `mMaxFencePerArea = 8` per area) and updates pooled `sim::ManualSimState` `sim::OBBoxVolume` objects (`fence_a%d_n%d`, `PhysicsAIRef::redBrickPhizFence`) via `UpdateFencePiece()` (`#L2636-L2745`):
    - Half-height `l1 = 10.0f`
    - Half-thickness `l2 = 10.0f` (vehicles/characters) or `2.0f` (camera)
    - Center offset behind the fence face by `-normal * l2`

- **One-Way Fence Quirk**:
  - `UpdateFencePiece()` skips/disables collision on any fence where `(callerPos - midpoint) · normal < 0` (except for `CameraSphere`).
  - As a result, converted fence volumes are **one-way**: once you clip or spawn behind a fence's outward normal, that converted `OBBoxVolume` disables collision so you can drive back out through it unobstructed.

- **Engine Pitfall (`ManualSimState::GetPosition()`)**:
  - `sim::ManualSimState::GetPosition()` (`Simpsons Hit&Run/libs/sim/simcommon/simstate.hpp#L177`) always returns `sIdentity.m[3] = (0, 0, 0)`. The actual world-space position of a converted fence lives on `co->GetCollisionVolume()->mPosition`.

---

## 7. Vehicle Physics, SimState Swapping & AI / Traffic Hijacking

- **`InCar` vs. `OutOfCar` SimState Swapping**:
  - `Vehicle::SetInCarSimState()` and `SetOutOfCarSimState()` (`Simpsons Hit&Run/game/code/worldsim/redbrick/vehicle.cpp#L356-L450`) swap `mSimStateArticulatedInCar` vs. `mSimStateArticulatedOutOfCar` and toggle `mUsingInCarPhysics`.
  - That flag also controls whether `RedBrickCollisionSolverAgent` aborts wheel-vs-non-static collisions.

- **AI & Traffic Vehicle Entry Triggers**:
  - `Vehicle::ActivateTriggers(true)` (`vehicle.cpp#L131-L149`) explicitly refuses `VT_AI` and destroyed vehicles, which is why AI/mission vehicles normally have no enter trigger.
  - Switching `mVehicleType` from `VT_AI` to `VT_USER` and calling `ActivateTriggers(true)` unlocks the enter action — or calling `AvatarManager::PutCharacterInCar` (`Simpsons Hit&Run/game/code/worldsim/avatarmanager.cpp#L327-L355`) directly places the player in the car, switches locomotion from `VL_TRAFFIC` to `VL_PHYSICS`, and sets `mHijackedByUser = true`.
  - `Vehicle::TransitToAI()` (`vehicle.cpp#L190-L195`) sets `mVehicleType = VT_AI`, disables triggers, and submits `EVENT_USER_VEHICLE_REMOVED_FROM_WORLD`.

---

## 8. Multi-Core Loading Stalls & Win32 CPU Affinity (`radFile` / `radLoad`)

- **Root Cause**:
  - SHAR's `radFile` / `radLoad` async file and asset loading worker threads suffer from multi-core race conditions on modern CPUs (more logical cores = worse loading stalls, soft-locks, or stream corruption).
  - Pinning the process to **1 core** serializes the worker threads and eliminates those stalls.

- **Modern Win32 Scheduling & Hybrid CPU Considerations**:
  - Naive `SetProcessAffinityMask(1)` pins to CPU 0 (often heavy with OS DPCs/interrupts) and fails to account for hybrid Intel/AMD P-cores vs. E-cores or SMT siblings.
  - Using `GetSystemCpuSetInformation` selects a preferred high-efficiency P-core avoiding CPU 0 and SMT pairs.
  - Calling both `SetProcessAffinityMask` (hard 1-core serialization) / `SetProcessDefaultCpuSets` (Win10+ soft preference) and `SetProcessInformation(ProcessPowerThrottling)` prevents Windows 11 EcoQoS from parking the single-core thread onto E-cores or throttling timer resolution.
  - Hooking affinity early inside `Win32Platform::InitializeFoundation()` (`Simpsons Hit&Run/game/code/main/win32platform.cpp#L383-L387`) ensures `radFile` worker threads inherit the affinity from creation.

---

## 9. `RenderManager` Z-Buffer Clearing Before `RenderEnums::GUI`

- `PlayingContext` sets `PDDI_BUFFER_DEPTH | PDDI_BUFFER_STENCIL` as the clear mask on `RenderEnums::GUI` (`Simpsons Hit&Run/game/code/contexts/playingcontext.cpp#L98`).
- Because Pure3D clears the depth buffer right when `RenderEnums::GUI` begins, any depth-tested 3D overlay drawn later at `pddiSwapBuffers` (`Present`) sees a wiped depth buffer containing only the HUD/minimap geometry.
- Any depth-tested 3D world debug overlay (e.g., triggers, collision volumes, fences, wheel ground planes) must flush inside `RenderManager::RenderLayer` right before the `i == RenderEnums::GUI` layer runs (`Simpsons Hit&Run/game/code/render/RenderManager/RenderManager.cpp#L545-L552`), while 2D HUD text/ImGui windows draw later on `SwapBuffers`.
