#pragma once

#include <cstdint>
#include <vector>

namespace Srr2Tools::Bridge
{
    enum class AffinityMode : std::uint8_t
    {
        HardSingleBestPCore = 0,
        HardCpu0,
        CpuSetSingleBestPCore,
        CpuSetPCoresNoSmt,
        HardCustomMask,
        Unrestricted
    };

    struct LogicalCoreInfo
    {
        std::uint32_t cpu_set_id = 0;
        std::uint16_t group = 0;
        std::uint8_t logical_index = 0;
        std::uint8_t core_index = 0;
        std::uint8_t efficiency_class = 0;
        bool is_p_core = true;
        bool is_smt_sibling = false;
        bool parked = false;
        bool in_process_mask = false;
        bool in_cpu_set = false;
    };

    struct CpuAffinitySnapshot
    {
        AffinityMode mode = AffinityMode::Unrestricted;
        std::uint32_t process_affinity_mask = 0;
        std::uint32_t system_affinity_mask = 0;
        int active_mask_core_count = 0;
        std::uint32_t current_processor = 0;
        bool cpu_sets_supported = false;
        bool hybrid_cpu_detected = false;
        bool power_throttling_disabled = false;
        int preferred_pcore_logical_index = 0;
        std::uint32_t preferred_pcore_cpu_set_id = 0;
        std::vector<LogicalCoreInfo> cores;
        std::vector<std::uint32_t> active_cpu_set_ids;
    };

    void InitializeProcessAffinity() noexcept;
    [[nodiscard]] CpuAffinitySnapshot ReadCpuAffinitySnapshot() noexcept;
    [[nodiscard]] bool ApplyAffinityMode(AffinityMode mode) noexcept;
    [[nodiscard]] bool SetHardAffinityMask(std::uint32_t mask) noexcept;
    [[nodiscard]] bool SetPowerThrottlingDisabled(bool disabled) noexcept;
}
