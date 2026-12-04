#pragma once

#include "bridge/avatar_bridge.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Srr2Tools::Bridge
{
    struct CheckpointSnapshot
    {
        int index = 0;
        std::string name;
        bool triggered = false;
        bool active = false;
        bool has_position = false;
        Vec3 position{};
    };

    struct ConditionSnapshot
    {
        int index = 0;
        std::string type_name;
        bool violated = false;
        bool leave_interior = false;
        bool is_close = false;
    };

    struct StageSnapshot
    {
        int stage_index = 0;
        bool is_current = false;
        bool is_final = false;
        bool is_locked = false;
        std::string stage_state;
        std::string objective_type;
        bool objective_finished = false;
        std::string target_summary;
        bool has_target_position = false;
        Vec3 target_position{};
        int num_collectibles = 0;
        int num_collected = 0;
        std::vector<CheckpointSnapshot> checkpoints;
        std::vector<ConditionSnapshot> conditions;
    };

    struct MissionSummary
    {
        int mission_index = -1;
        std::string name;
        std::string state;
        bool is_current = false;
        bool is_sunday_drive = false;
        bool is_bonus = false;
        bool is_race = false;
        bool is_wager = false;
        bool is_forced_car = false;
        bool is_complete = false;
        bool is_changing_stages = false;
        int current_stage = -1;
        int num_stages = 0;
        int time_left_ms = -1;
        std::vector<StageSnapshot> stages;
    };

    struct BonusMissionSnapshot
    {
        int bonus_index = 0;
        int mission_num = -1;
        std::string npc_name;
        bool completed = false;
        bool has_locator = false;
        bool trigger_active = false;
        bool has_position = false;
        Vec3 position{};
    };

    struct MissionSystemSnapshot
    {
        int level_index = 0;
        int current_mission_index = -1;
        bool is_sunday_drive = false;
        bool is_in_bonus_mission = false;
        bool gameplay_context_suspended = false;
        bool fire_bonus_dialogue_pending = false;
        bool jump_to_bonus_pending = false;
        int desired_bonus_mission = -1;
        std::vector<MissionSummary> story_missions;
        std::vector<MissionSummary> bonus_missions;
        std::vector<BonusMissionSnapshot> bonus_mission_infos;
    };

    struct CutsceneDoodadsSnapshot
    {
        bool suppress_next_letterbox = false;
        bool lock_suppress_letterbox = false;
        bool allow_skipping = false;
        bool camera_switch_pending = false;
        bool triggered_next_camera = false;
        bool anim_cam_playing = false;
        bool suppress_skip_button = false;
        bool letterbox_force_open = false;
        bool letterbox_enable_reopen = false;
        bool suppress_accept_cancel = false;
        bool paused_all_but_presentation = false;
        bool slow_mo_hack = false;
        bool iris_closed = false;
        bool fade_in_progress = false;
        std::uint32_t input_game_state = 0;
        std::string input_game_state_name;
        int gui_screen_id = -1;
        std::string gui_screen_name;
    };

    [[nodiscard]] std::optional<MissionSystemSnapshot> ReadMissionSystemSnapshot() noexcept;

    [[nodiscard]] bool SetGameplayContextSuspended(bool suspended) noexcept;
    [[nodiscard]] bool JumpToStage(int stage_index) noexcept;
    [[nodiscard]] bool AdvanceStage() noexcept;
    [[nodiscard]] bool RewindStage() noexcept;
    [[nodiscard]] bool ResetCurrentStage() noexcept;
    [[nodiscard]] bool ResetCurrentMission() noexcept;

    [[nodiscard]] std::optional<CutsceneDoodadsSnapshot> ReadCutsceneDoodads() noexcept;
    void SetSuppressNextLetterbox(bool suppress) noexcept;
    void SetLockSuppressLetterbox(bool lock) noexcept;
    void TickCutsceneDoodads() noexcept;
    void SetAnimCamAllowSkipping(bool allow) noexcept;
    void SkipAnimatedCam() noexcept;
    void SetLetterboxSuppressSkip(bool suppress) noexcept;
    void SetLetterboxForceOpen(bool force_open) noexcept;
    void SetLetterboxEnableReopen(bool enable) noexcept;
    void SetLetterboxSuppressAcceptCancel(bool suppress) noexcept;
    void SetPauseAllButPresentation(bool pause) noexcept;
    void SetGameplaySlowMo(bool slow_mo) noexcept;
    void SetInputGameState(std::uint32_t state) noexcept;
    void FireConversationSkip() noexcept;
    void FireLetterboxClosed() noexcept;
    void ForceGotoHudScreen() noexcept;
    void AbortScreenFade() noexcept;
}
