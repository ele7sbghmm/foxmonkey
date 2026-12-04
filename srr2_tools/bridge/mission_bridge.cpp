#include "bridge/mission_bridge.h"

#include <camera/animatedcam.h>
#include <contexts/context.h>
#include <contexts/contextenum.h>
#include <contexts/gameplay/gameplaycontext.h>
#include <events/eventenum.h>
#include <events/eventmanager.h>
#include <gameflow/gameflow.h>
#include <input/inputmanager.h>
#include <meta/eventlocator.h>
#include <meta/locator.h>
#include <meta/triggervolume.h>
#include <mission/bonusmissioninfo.h>
#include <mission/conditions/missioncondition.h>
#include <mission/gameplaymanager.h>
#include <mission/mission.h>
#include <mission/missionstage.h>
#include <mission/objectives/collectibleobjective.h>
#include <mission/objectives/gotoobjective.h>
#include <mission/objectives/missionobjective.h>
#include <mission/objectives/talktoobjective.h>
#include <presentation/gui/guimanager.h>
#include <presentation/gui/guisystem.h>
#include <presentation/gui/guiwindow.h>
#include <presentation/gui/ingame/guiscreenletterbox.h>
#include <worldsim/character/character.h>
#include <worldsim/character/charactermanager.h>

#include <algorithm>
#include <format>

namespace Srr2Tools::Bridge
{
    namespace
    {
        bool g_LockSuppressLetterbox = false;

        [[nodiscard]] constexpr Vec3 to_vec3(const rmt::Vector& v) noexcept
        {
            return Vec3{ v.x, v.y, v.z };
        }

        [[nodiscard]] std::string format_input_state_name(std::uint32_t state)
        {
            switch (state)
            {
            case Input::ACTIVE_NONE:
                return "ACTIVE_NONE";
            case Input::ACTIVE_GAMEPLAY:
                return "ACTIVE_GAMEPLAY";
            case Input::ACTIVE_FRONTEND:
                return "ACTIVE_FRONTEND";
            case Input::ACTIVE_SS_GAME:
                return "ACTIVE_SS_GAME";
            case Input::ACTIVE_FIRST_PERSON:
                return "ACTIVE_FIRST_PERSON";
            case Input::ACTIVE_ANIM_CAM:
                return "ACTIVE_ANIM_CAM";
            case Input::DEACTIVE_ANIM_CAM:
                return "DEACTIVE_ANIM_CAM";
            case Input::ACTIVE_ALL:
                return "ACTIVE_ALL";
            default:
                return std::format("Mask({:#x})", state);
            }
        }

        [[nodiscard]] const char* gui_screen_name(CGuiWindow::eGuiWindowID id) noexcept
        {
            switch (id)
            {
            case CGuiWindow::GUI_WINDOW_ID_UNDEFINED:
                return "UNDEFINED";
            case CGuiWindow::GUI_SCREEN_ID_LOADING:
                return "LOADING";
            case CGuiWindow::GUI_SCREEN_ID_MAIN_MENU:
                return "MAIN_MENU";
            case CGuiWindow::GUI_SCREEN_ID_HUD:
                return "HUD";
            case CGuiWindow::GUI_SCREEN_ID_MULTI_HUD:
                return "MULTI_HUD";
            case CGuiWindow::GUI_SCREEN_ID_PAUSE_SUNDAY:
                return "PAUSE_SUNDAY";
            case CGuiWindow::GUI_SCREEN_ID_PAUSE_MISSION:
                return "PAUSE_MISSION";
            case CGuiWindow::GUI_SCREEN_ID_MISSION_SELECT:
                return "MISSION_SELECT";
            case CGuiWindow::GUI_SCREEN_ID_SETTINGS:
                return "SETTINGS";
            case CGuiWindow::GUI_SCREEN_ID_LEVEL_STATS:
                return "LEVEL_STATS";
            case CGuiWindow::GUI_SCREEN_ID_MISSION_LOAD:
                return "MISSION_LOAD";
            case CGuiWindow::GUI_SCREEN_ID_MISSION_OVER:
                return "MISSION_OVER";
            case CGuiWindow::GUI_SCREEN_ID_MISSION_SUCCESS:
                return "MISSION_SUCCESS";
            case CGuiWindow::GUI_SCREEN_ID_LETTER_BOX:
                return "LETTER_BOX";
            case CGuiWindow::GUI_SCREEN_ID_PHONE_BOOTH:
                return "PHONE_BOOTH";
            case CGuiWindow::GUI_SCREEN_ID_PURCHASE_REWARDS:
                return "PURCHASE_REWARDS";
            case CGuiWindow::GUI_SCREEN_ID_IRIS_WIPE:
                return "IRIS_WIPE";
            case CGuiWindow::GUI_SCREEN_ID_LEVEL_END:
                return "LEVEL_END";
            case CGuiWindow::GUI_SCREEN_ID_TUTORIAL:
                return "TUTORIAL";
            default:
                return "OTHER_SCREEN";
            }
        }

        [[nodiscard]] const char* mission_state_name(Mission::MissionState state) noexcept
        {
            switch (state)
            {
            case Mission::STATE_WAITING:
                return "Waiting";
            case Mission::STATE_INPROGRESS:
                return "In Progress";
            case Mission::STATE_FAILED:
                return "Failed";
            case Mission::STATE_SUCCESS:
                return "Success";
            default:
                return "Unknown";
            }
        }

        [[nodiscard]] const char* stage_state_name(MissionStage::MissionStageState state) noexcept
        {
            switch (state)
            {
            case MissionStage::STAGE_IDLE:
                return "Idle";
            case MissionStage::STAGE_INPROGRESS:
                return "In Progress";
            case MissionStage::STAGE_COMPLETE:
                return "Complete";
            case MissionStage::STAGE_FAILED:
                return "Failed";
            case MissionStage::STAGE_BACKUP:
                return "Backup";
            case MissionStage::STAGE_ALL_COMPLETE:
                return "All Complete";
            default:
                return "Unknown";
            }
        }

        [[nodiscard]] const char* objective_type_name(MissionObjective::ObjectiveTypeEnum type) noexcept
        {
            const int idx = static_cast<int>(type);
            if (idx >= 0 && idx < MissionObjective::NUM_OBJECTIVES)
            {
                return MissionObjectiveNames::Name[idx];
            }
            return "unknown";
        }

        [[nodiscard]] const char* condition_type_name(MissionCondition::ConditionTypeEnum type) noexcept
        {
            const int idx = static_cast<int>(type);
            if (idx >= 0 && idx < MissionCondition::NUM_CONDITIONS)
            {
                return MissionConditionNames::Name[idx];
            }
            return "unknown";
        }

        [[nodiscard]] StageSnapshot snapshot_stage(MissionStage& stage, int stage_idx, bool is_current)
        {
            StageSnapshot snap{};
            snap.stage_index = stage_idx;
            snap.is_current = is_current;
            snap.is_final = stage.GetFinalStage();
            snap.is_locked = stage.GetMissionLocked();
            snap.stage_state = stage_state_name(stage.GetProgress());

            if (MissionObjective* const obj = stage.GetObjective(); obj != nullptr)
            {
                const MissionObjective::ObjectiveTypeEnum obj_type = obj->GetObjectiveType();
                snap.objective_type = objective_type_name(obj_type);
                snap.objective_finished = obj->IsFinished();

                if (obj_type == MissionObjective::OBJ_DELIVERY ||
                    obj_type == MissionObjective::OBJ_RACE ||
                    obj_type == MissionObjective::OBJ_DUMP)
                {
                    auto* const col = static_cast<CollectibleObjective*>(obj);
                    const unsigned int count = (std::min)(
                        col->GetNumCollectibles(),
                        static_cast<unsigned int>(CollectibleObjective::MAX_COLLECTIBLES));
                    snap.num_collectibles = static_cast<int>(count);
                    snap.num_collected = static_cast<int>(col->GetNumCollected());
                    snap.target_summary = std::format("{}/{} checkpoints", snap.num_collected, snap.num_collectibles);
                    snap.checkpoints.reserve(count);

                    for (unsigned int i = 0; i < count; ++i)
                    {
                        CheckpointSnapshot cp{};
                        cp.index = static_cast<int>(i);
                        if (const char* const lname = col->GetCollectibleLocatorName(i); lname != nullptr && lname[0] != '\0')
                        {
                            cp.name = lname;
                        }
                        else
                        {
                            cp.name = std::format("checkpoint_{}", i);
                        }
                        cp.triggered = col->IsCollectibleTriggered(i);

                        if (const Locator* const loc = col->GetCollectibleLocator(i); loc != nullptr)
                        {
                            cp.active = loc->GetFlag(Locator::ACTIVE);
                            rmt::Vector pos{};
                            loc->GetLocation(&pos);
                            cp.has_position = true;
                            cp.position = to_vec3(pos);

                            if (!cp.triggered && !snap.has_target_position)
                            {
                                snap.has_target_position = true;
                                snap.target_position = cp.position;
                            }
                        }

                        snap.checkpoints.push_back(std::move(cp));
                    }
                }
                else if (obj_type == MissionObjective::OBJ_GOTO ||
                         obj_type == MissionObjective::OBJ_GO_OUTSIDE)
                {
                    auto* const go = static_cast<GoToObjective*>(obj);
                    const char* const dest_name = go->GetDestinationLocatorName();
                    CheckpointSnapshot cp{};
                    cp.index = 0;
                    cp.name = (dest_name != nullptr && dest_name[0] != '\0') ? dest_name : "<destination>";
                    cp.triggered = snap.objective_finished;

                    if (Locator* const loc = go->GetDestinationLocator(); loc != nullptr)
                    {
                        cp.active = loc->GetFlag(Locator::ACTIVE);
                        rmt::Vector pos{};
                        loc->GetLocation(&pos);
                        cp.has_position = true;
                        cp.position = to_vec3(pos);
                        snap.has_target_position = true;
                        snap.target_position = cp.position;
                    }

                    snap.target_summary = std::format("Goto: {}", cp.name);
                    snap.checkpoints.push_back(std::move(cp));
                }
                else if (obj_type == MissionObjective::OBJ_TALKTO)
                {
                    auto* const talk = static_cast<TalkToObjective*>(obj);
                    const char* const char_name = talk->GetCharacterName();
                    const std::string npc = (char_name != nullptr && char_name[0] != '\0') ? char_name : "<npc>";
                    snap.target_summary = std::format("Talk to: {} (r={:.2f}m)", npc, talk->GetTriggerRadius());

                    if (CharacterManager* const char_mgr = GetCharacterManager();
                        char_mgr != nullptr && char_name != nullptr && char_name[0] != '\0')
                    {
                        if (Character* const ch = char_mgr->GetCharacterByName(char_name); ch != nullptr)
                        {
                            rmt::Vector pos{};
                            ch->GetPosition(&pos);
                            snap.has_target_position = true;
                            snap.target_position = to_vec3(pos);
                        }
                    }
                }
            }
            else
            {
                snap.objective_type = "<none>";
            }

            const unsigned int num_conds = stage.GetNumConditions();
            snap.conditions.reserve(num_conds);
            for (unsigned int c = 0; c < num_conds; ++c)
            {
                MissionCondition* const cond = stage.GetCondition(static_cast<int>(c));
                if (cond == nullptr)
                {
                    continue;
                }

                ConditionSnapshot cs{};
                cs.index = static_cast<int>(c);
                cs.type_name = condition_type_name(cond->GetType());
                cs.violated = cond->IsViolated();
                cs.leave_interior = cond->LeaveInterior();
                cs.is_close = cond->IsClose();
                snap.conditions.push_back(std::move(cs));
            }

            return snap;
        }

        [[nodiscard]] MissionSummary snapshot_mission(Mission& mission, int mission_idx, bool is_current)
        {
            MissionSummary out{};
            out.mission_index = mission_idx;
            if (const char* const raw_name = mission.GetName(); raw_name != nullptr)
            {
                out.name = raw_name;
            }
            out.state = mission_state_name(mission.GetState());
            out.is_current = is_current;
            out.is_sunday_drive = mission.IsSundayDrive();
            out.is_bonus = mission.IsBonusMission();
            out.is_race = mission.IsRaceMission();
            out.is_wager = mission.IsWagerMission();
            out.is_forced_car = mission.IsForcedCar();
            out.is_complete = mission.IsComplete();
            out.is_changing_stages = mission.IsChangingStages();
            out.current_stage = mission.GetCurrentStageIndex();
            out.num_stages = mission.GetNumStages();
            out.time_left_ms = mission.GetMissionTimeLeftInMilliSeconds();

            if (out.num_stages > 0)
            {
                out.stages.reserve(static_cast<std::size_t>(out.num_stages));
                for (int s = 0; s < out.num_stages; ++s)
                {
                    if (MissionStage* const stage = mission.GetStage(s); stage != nullptr)
                    {
                        out.stages.push_back(snapshot_stage(*stage, s, is_current && (s == out.current_stage)));
                    }
                }
            }

            return out;
        }
    }

    std::optional<MissionSystemSnapshot> ReadMissionSystemSnapshot() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return std::nullopt;
        }

        GameplayManager* const gm = GetGameplayManager();
        if (gm == nullptr)
        {
            return std::nullopt;
        }

        MissionSystemSnapshot sys{};
        sys.level_index = static_cast<int>(gm->GetCurrentLevelIndex());
        sys.current_mission_index = gm->GetCurrentMissionIndex();
        sys.is_sunday_drive = gm->IsSundayDrive();
        sys.is_in_bonus_mission = gm->GetIsInBonusMission();
        sys.fire_bonus_dialogue_pending = gm->GetFireBonusMissionDialogue();
        sys.jump_to_bonus_pending = gm->GetJumpToBonusMission();
        sys.desired_bonus_mission = gm->GetDesiredBonusMission();

        if (GameFlow* const gf = GetGameFlow(); gf != nullptr)
        {
            if (Context* const ctx = gf->GetContext(CONTEXT_GAMEPLAY); ctx != nullptr)
            {
                sys.gameplay_context_suspended = ctx->IsSuspended();
            }
        }

        const int num_story = (std::clamp)(gm->GetNumMissions(), 0, GameplayManager::MAX_MISSIONS);
        sys.story_missions.reserve(static_cast<std::size_t>(num_story));
        for (int i = 0; i < num_story; ++i)
        {
            if (Mission* const m = gm->GetMission(i); m != nullptr)
            {
                sys.story_missions.push_back(snapshot_mission(*m, i, i == sys.current_mission_index));
            }
        }

        const int num_bonus = (std::clamp)(gm->GetNumBonusMissions(), 0, GameplayManager::MAX_BONUS_MISSIONS);
        sys.bonus_missions.reserve(static_cast<std::size_t>(num_bonus));
        for (int i = 0; i < num_bonus; ++i)
        {
            const int slot = GameplayManager::MAX_MISSIONS + i;
            if (Mission* const m = gm->GetMission(slot); m != nullptr)
            {
                sys.bonus_missions.push_back(snapshot_mission(*m, slot, slot == sys.current_mission_index));
            }
        }

        sys.bonus_mission_infos.reserve(static_cast<std::size_t>(num_bonus));
        for (int i = 0; i < num_bonus; ++i)
        {
            BonusMissionInfo* const info = gm->GetBonusMissionInfo(i);
            if (info == nullptr)
            {
                continue;
            }

            BonusMissionSnapshot b{};
            b.bonus_index = i;
            b.mission_num = info->GetMissionNum();
            b.completed = info->GetCompleted();

            if (Character* const npc = info->GetNPC(); npc != nullptr)
            {
                if (const char* const npc_name = npc->GetName(); npc_name != nullptr)
                {
                    b.npc_name = npc_name;
                }
                rmt::Vector pos{};
                npc->GetPosition(&pos);
                b.has_position = true;
                b.position = to_vec3(pos);
            }

            if (EventLocator* const loc = info->GetEventLocator(); loc != nullptr)
            {
                b.has_locator = true;
                b.trigger_active = loc->GetFlag(Locator::ACTIVE);
                if (!b.has_position && loc->GetNumTriggers() > 0 && loc->GetTriggerVolume(0) != nullptr)
                {
                    b.has_position = true;
                    b.position = to_vec3(loc->GetTriggerVolume(0)->GetPosition());
                }
            }

            sys.bonus_mission_infos.push_back(std::move(b));
        }

        return sys;
    }

    bool SetGameplayContextSuspended(bool suspended) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        GameFlow* const gf = GetGameFlow();
        if (gf == nullptr)
        {
            return false;
        }

        Context* const ctx = gf->GetContext(CONTEXT_GAMEPLAY);
        if (ctx == nullptr)
        {
            return false;
        }

        if (suspended)
        {
            if (!ctx->IsSuspended())
            {
                ctx->Suspend();
            }
        }
        else
        {
            if (ctx->IsSuspended())
            {
                ctx->Resume();
            }
        }
        return true;
    }

    bool JumpToStage(int stage_index) noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        GameplayManager* const gm = GetGameplayManager();
        Mission* const mission = (gm != nullptr) ? gm->GetCurrentMission() : nullptr;
        if (mission == nullptr)
        {
            return false;
        }

        const int num_stages = mission->GetNumStages();
        if (stage_index < 0 || stage_index >= num_stages)
        {
            return false;
        }

        mission->SetToStage(stage_index);
        if (MissionStage* const st = mission->GetCurrentStage(); st != nullptr)
        {
            st->Start();
        }
        return true;
    }

    bool AdvanceStage() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        GameplayManager* const gm = GetGameplayManager();
        Mission* const mission = (gm != nullptr) ? gm->GetCurrentMission() : nullptr;
        if (mission == nullptr)
        {
            return false;
        }

        const int next = mission->GetCurrentStageIndex() + 1;
        if (next >= mission->GetNumStages())
        {
            return false;
        }

        mission->NextStage();
        if (MissionStage* const st = mission->GetCurrentStage(); st != nullptr)
        {
            st->Start();
        }
        return true;
    }

    bool RewindStage() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        GameplayManager* const gm = GetGameplayManager();
        Mission* const mission = (gm != nullptr) ? gm->GetCurrentMission() : nullptr;
        if (mission == nullptr)
        {
            return false;
        }

        if (mission->GetCurrentStageIndex() <= 0)
        {
            return false;
        }

        mission->PrevStage();
        if (MissionStage* const st = mission->GetCurrentStage(); st != nullptr)
        {
            st->Start();
        }
        return true;
    }

    bool ResetCurrentStage() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        GameplayManager* const gm = GetGameplayManager();
        Mission* const mission = (gm != nullptr) ? gm->GetCurrentMission() : nullptr;
        if (mission == nullptr || mission->GetCurrentStageIndex() < 0)
        {
            return false;
        }

        mission->ResetStage();
        return true;
    }

    bool ResetCurrentMission() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return false;
        }

        GameplayManager* const gm = GetGameplayManager();
        Mission* const mission = (gm != nullptr) ? gm->GetCurrentMission() : nullptr;
        if (mission == nullptr)
        {
            return false;
        }

        mission->Reset();
        return true;
    }

    std::optional<CutsceneDoodadsSnapshot> ReadCutsceneDoodads() noexcept
    {
        if (!IsAvatarWorldActive())
        {
            return std::nullopt;
        }

        CutsceneDoodadsSnapshot snap{};
        snap.suppress_next_letterbox = AnimatedCam::GetSupressNextLetterbox();
        snap.lock_suppress_letterbox = g_LockSuppressLetterbox;
        snap.allow_skipping = AnimatedCam::GetAllowSkipping();
        snap.camera_switch_pending = AnimatedCam::GetCameraSwitchPending();
        snap.triggered_next_camera = AnimatedCam::GetTriggeredNextCamera();
        snap.anim_cam_playing = AnimatedCam::IsPlaying();

        snap.suppress_skip_button = CGuiScreenLetterBox::GetSurpressSkipButton();
        snap.letterbox_force_open = CGuiScreenLetterBox::GetForceOpen();
        snap.letterbox_enable_reopen = CGuiScreenLetterBox::GetEnableReopen();
        snap.suppress_accept_cancel = CGuiScreenLetterBox::GetSuppressAcceptCancelButtons();

        if (GameplayContext* const gc = GetGameplayContext(); gc != nullptr)
        {
            snap.paused_all_but_presentation = gc->IsPaused();
            snap.slow_mo_hack = gc->GetSlowMoHack();
        }

        if (GameplayManager* const gm = GetGameplayManager(); gm != nullptr)
        {
            snap.iris_closed = gm->IsIrisClosed();
            snap.fade_in_progress = gm->FadeInProgress();
        }

        if (InputManager* const im = GetInputManager(); im != nullptr)
        {
            const std::uint32_t state = static_cast<std::uint32_t>(im->GetGameState());
            snap.input_game_state = state;
            snap.input_game_state_name = format_input_state_name(state);
        }

        if (CGuiSystem* const gui = GetGuiSystem(); gui != nullptr)
        {
            if (CGuiManager* const mgr = gui->GetCurrentManager(); mgr != nullptr)
            {
                const CGuiWindow::eGuiWindowID screen_id = mgr->GetCurrentScreen();
                snap.gui_screen_id = static_cast<int>(screen_id);
                snap.gui_screen_name = gui_screen_name(screen_id);
            }
        }

        return snap;
    }

    void SetSuppressNextLetterbox(bool suppress) noexcept
    {
        AnimatedCam::SetSupressNextLetterbox(suppress);
        if (!suppress)
        {
            g_LockSuppressLetterbox = false;
        }
    }

    void SetLockSuppressLetterbox(bool lock) noexcept
    {
        g_LockSuppressLetterbox = lock;
        if (lock)
        {
            AnimatedCam::SetSupressNextLetterbox(true);
        }
    }

    void TickCutsceneDoodads() noexcept
    {
        if (g_LockSuppressLetterbox)
        {
            AnimatedCam::SetSupressNextLetterbox(true);
        }
    }

    void SetAnimCamAllowSkipping(bool allow) noexcept
    {
        AnimatedCam::AllowSkipping(allow);
    }

    void SkipAnimatedCam() noexcept
    {
        if (IsAvatarWorldActive())
        {
            AnimatedCam::Skip();
        }
    }

    void SetLetterboxSuppressSkip(bool suppress) noexcept
    {
        if (suppress)
        {
            CGuiScreenLetterBox::SurpressSkipButton();
        }
        else
        {
            CGuiScreenLetterBox::UnSurpressSkipButton();
        }
    }

    void SetLetterboxForceOpen(bool force_open) noexcept
    {
        CGuiScreenLetterBox::SetForceOpen(force_open);
    }

    void SetLetterboxEnableReopen(bool enable) noexcept
    {
        CGuiScreenLetterBox::SetEnableReopen(enable);
    }

    void SetLetterboxSuppressAcceptCancel(bool suppress) noexcept
    {
        CGuiScreenLetterBox::SuppressAcceptCancelButtons(suppress);
    }

    void SetPauseAllButPresentation(bool pause) noexcept
    {
        if (GameplayContext* const gc = GetGameplayContext(); gc != nullptr)
        {
            gc->PauseAllButPresentation(pause);
        }
    }

    void SetGameplaySlowMo(bool slow_mo) noexcept
    {
        if (GameplayContext* const gc = GetGameplayContext(); gc != nullptr)
        {
            gc->SetSlowMoHack(slow_mo);
        }
    }

    void SetInputGameState(std::uint32_t state) noexcept
    {
        if (InputManager* const im = GetInputManager(); im != nullptr)
        {
            im->SetGameState(static_cast<Input::ActiveState>(state));
        }
    }

    void FireConversationSkip() noexcept
    {
        if (IsAvatarWorldActive())
        {
            if (EventManager* const em = GetEventManager(); em != nullptr)
            {
                em->TriggerEvent(EVENT_CONVERSATION_SKIP);
            }
        }
    }

    void FireLetterboxClosed() noexcept
    {
        if (IsAvatarWorldActive())
        {
            if (EventManager* const em = GetEventManager(); em != nullptr)
            {
                em->TriggerEvent(EVENT_LETTERBOX_CLOSED);
            }
        }
    }

    void ForceGotoHudScreen() noexcept
    {
        if (IsAvatarWorldActive())
        {
            if (CGuiSystem* const gui = GetGuiSystem(); gui != nullptr)
            {
                gui->GotoScreen(CGuiWindow::GUI_SCREEN_ID_HUD, 0x00, 0x00, CLEAR_WINDOW_HISTORY);
            }
        }
    }

    void AbortScreenFade() noexcept
    {
        if (IsAvatarWorldActive())
        {
            if (GameplayManager* const gm = GetGameplayManager(); gm != nullptr)
            {
                gm->AbortFade();
            }
        }
    }
}
