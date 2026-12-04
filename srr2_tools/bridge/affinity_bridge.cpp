#include "bridge/affinity_bridge.h"

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4UL
#endif

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace Srr2Tools::Bridge
{
    namespace
    {
        using GetSystemCpuSetInformationFn = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
        using SetProcessDefaultCpuSetsFn = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
        using GetProcessDefaultCpuSetsFn = BOOL(WINAPI*)(HANDLE, PULONG, ULONG, PULONG);
        using SetProcessInformationFn = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);

        struct Kernel32Procs
        {
            GetSystemCpuSetInformationFn get_system_cpu_set_information = nullptr;
            SetProcessDefaultCpuSetsFn set_process_default_cpu_sets = nullptr;
            GetProcessDefaultCpuSetsFn get_process_default_cpu_sets = nullptr;
            SetProcessInformationFn set_process_information = nullptr;
        };

        template <typename Fn>
        [[nodiscard]] Fn resolve_proc(HMODULE mod, const char* name) noexcept
        {
            if (mod == nullptr)
            {
                return nullptr;
            }
            return reinterpret_cast<Fn>(::GetProcAddress(mod, name));
        }

        [[nodiscard]] const Kernel32Procs& kernel32_procs() noexcept
        {
            static const Kernel32Procs procs = []() {
                const HMODULE k32 = ::GetModuleHandleW(L"kernel32.dll");
                return Kernel32Procs{
                    .get_system_cpu_set_information = resolve_proc<GetSystemCpuSetInformationFn>(k32, "GetSystemCpuSetInformation"),
                    .set_process_default_cpu_sets = resolve_proc<SetProcessDefaultCpuSetsFn>(k32, "SetProcessDefaultCpuSets"),
                    .get_process_default_cpu_sets = resolve_proc<GetProcessDefaultCpuSetsFn>(k32, "GetProcessDefaultCpuSets"),
                    .set_process_information = resolve_proc<SetProcessInformationFn>(k32, "SetProcessInformation"),
                };
            }();
            return procs;
        }

        struct AffinityState
        {
            bool initialized = false;
            AffinityMode mode = AffinityMode::Unrestricted;
            bool power_throttling_disabled = false;
        };

        AffinityState g_State;

        struct CoreKey
        {
            std::uint16_t group = 0;
            std::uint8_t core_index = 0;
        };

        [[nodiscard]] std::uint32_t pack_core_key(std::uint16_t group, std::uint8_t core_index) noexcept
        {
            return (static_cast<std::uint32_t>(group) << 8u) | static_cast<std::uint32_t>(core_index);
        }

        void query_topology(
            std::vector<LogicalCoreInfo>& out_cores,
            bool& out_cpu_sets_supported,
            bool& out_hybrid,
            int& out_preferred_logical_idx,
            std::uint32_t& out_preferred_cpu_set_id,
            std::uint32_t system_mask) noexcept
        {
            out_cores.clear();
            out_cpu_sets_supported = false;
            out_hybrid = false;
            out_preferred_logical_idx = 0;
            out_preferred_cpu_set_id = 0;

            const Kernel32Procs& procs = kernel32_procs();
            const HANDLE proc = ::GetCurrentProcess();

            if (procs.get_system_cpu_set_information != nullptr)
            {
                ULONG required_bytes = 0;
                procs.get_system_cpu_set_information(nullptr, 0, &required_bytes, proc, 0);
                if (required_bytes > 0)
                {
                    std::vector<std::byte> buffer(required_bytes);
                    if (procs.get_system_cpu_set_information(
                            reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()),
                            required_bytes,
                            &required_bytes,
                            proc,
                            0) != FALSE)
                    {
                        out_cpu_sets_supported = (procs.set_process_default_cpu_sets != nullptr);

                        std::uint8_t min_eff = 255;
                        std::uint8_t max_eff = 0;
                        std::unordered_set<std::uint32_t> seen_cores;

                        std::size_t offset = 0;
                        while (offset + sizeof(DWORD) <= required_bytes)
                        {
                            const auto* entry = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buffer.data() + offset);
                            if (entry->Size == 0 || offset + entry->Size > required_bytes)
                            {
                                break;
                            }

                            if (entry->Type == CpuSetInformation)
                            {
                                LogicalCoreInfo info{};
                                info.cpu_set_id = entry->CpuSet.Id;
                                info.group = entry->CpuSet.Group;
                                info.logical_index = entry->CpuSet.LogicalProcessorIndex;
                                info.core_index = entry->CpuSet.CoreIndex;
                                info.efficiency_class = entry->CpuSet.EfficiencyClass;
                                info.parked = (entry->CpuSet.Parked != 0);

                                const std::uint32_t key = pack_core_key(info.group, info.core_index);
                                info.is_smt_sibling = !seen_cores.insert(key).second;

                                min_eff = (std::min)(min_eff, info.efficiency_class);
                                max_eff = (std::max)(max_eff, info.efficiency_class);
                                out_cores.push_back(info);
                            }

                            offset += entry->Size;
                        }

                        if (!out_cores.empty())
                        {
                            out_hybrid = (min_eff != max_eff);
                            for (LogicalCoreInfo& core : out_cores)
                            {
                                core.is_p_core = !out_hybrid || (core.efficiency_class == max_eff);
                            }
                        }
                    }
                }
            }

            if (out_cores.empty())
            {
                // Fallback to bitmask enumeration when GetSystemCpuSetInformation is unavailable.
                for (std::uint8_t bit = 0; bit < 32; ++bit)
                {
                    if ((system_mask & (1u << bit)) != 0u)
                    {
                        out_cores.push_back(LogicalCoreInfo{
                            .cpu_set_id = bit,
                            .group = 0,
                            .logical_index = bit,
                            .core_index = bit,
                            .efficiency_class = 0,
                            .is_p_core = true,
                            .is_smt_sibling = false,
                            .parked = false,
                        });
                    }
                }
            }

            // Pick best P-core: non-parked, primary (non-SMT), group 0, mask-addressable, preferring logical_index > 0.
            int fallback_idx = -1;
            int best_idx = -1;
            for (std::size_t i = 0; i < out_cores.size(); ++i)
            {
                const LogicalCoreInfo& c = out_cores[i];
                if (c.group != 0 || c.logical_index >= 32)
                {
                    continue;
                }
                if ((system_mask & (1u << c.logical_index)) == 0u)
                {
                    continue;
                }
                if (fallback_idx < 0)
                {
                    fallback_idx = static_cast<int>(i);
                }
                if (c.is_p_core && !c.is_smt_sibling && !c.parked)
                {
                    if (c.logical_index > 0)
                    {
                        best_idx = static_cast<int>(i);
                        break;
                    }
                    if (best_idx < 0)
                    {
                        best_idx = static_cast<int>(i);
                    }
                }
            }

            const int chosen = (best_idx >= 0) ? best_idx : fallback_idx;
            if (chosen >= 0)
            {
                out_preferred_logical_idx = static_cast<int>(out_cores[static_cast<std::size_t>(chosen)].logical_index);
                out_preferred_cpu_set_id = out_cores[static_cast<std::size_t>(chosen)].cpu_set_id;
            }
            else if (system_mask != 0u)
            {
                out_preferred_logical_idx = std::countr_zero(system_mask);
            }
        }
    }

    void InitializeProcessAffinity() noexcept
    {
        if (g_State.initialized)
        {
            return;
        }
        g_State.initialized = true;

        [[maybe_unused]] const bool power_ok = SetPowerThrottlingDisabled(true);
        if (!ApplyAffinityMode(AffinityMode::HardSingleBestPCore))
        {
            [[maybe_unused]] const bool fallback_ok = ApplyAffinityMode(AffinityMode::HardCpu0);
        }
    }

    CpuAffinitySnapshot ReadCpuAffinitySnapshot() noexcept
    {
        CpuAffinitySnapshot snap{};
        snap.mode = g_State.mode;
        snap.power_throttling_disabled = g_State.power_throttling_disabled;
        snap.current_processor = ::GetCurrentProcessorNumber();

        DWORD_PTR proc_mask = 0;
        DWORD_PTR sys_mask = 0;
        if (::GetProcessAffinityMask(::GetCurrentProcess(), &proc_mask, &sys_mask) != FALSE)
        {
            snap.process_affinity_mask = static_cast<std::uint32_t>(proc_mask);
            snap.system_affinity_mask = static_cast<std::uint32_t>(sys_mask);
            snap.active_mask_core_count = std::popcount(snap.process_affinity_mask);
        }

        query_topology(
            snap.cores,
            snap.cpu_sets_supported,
            snap.hybrid_cpu_detected,
            snap.preferred_pcore_logical_index,
            snap.preferred_pcore_cpu_set_id,
            snap.system_affinity_mask);

        const Kernel32Procs& procs = kernel32_procs();
        if (procs.get_process_default_cpu_sets != nullptr)
        {
            ULONG count = 0;
            procs.get_process_default_cpu_sets(::GetCurrentProcess(), nullptr, 0, &count);
            if (count > 0)
            {
                std::vector<ULONG> ids(count);
                if (procs.get_process_default_cpu_sets(::GetCurrentProcess(), ids.data(), count, &count) != FALSE)
                {
                    snap.active_cpu_set_ids.assign(ids.begin(), ids.begin() + static_cast<std::ptrdiff_t>(count));
                }
            }
        }

        for (LogicalCoreInfo& core : snap.cores)
        {
            if (core.group == 0 && core.logical_index < 32)
            {
                core.in_process_mask = (snap.process_affinity_mask & (1u << core.logical_index)) != 0u;
            }
            core.in_cpu_set = std::ranges::find(snap.active_cpu_set_ids, core.cpu_set_id) != snap.active_cpu_set_ids.end();
        }

        return snap;
    }

    bool ApplyAffinityMode(AffinityMode mode) noexcept
    {
        const HANDLE proc = ::GetCurrentProcess();
        const Kernel32Procs& procs = kernel32_procs();

        DWORD_PTR proc_mask = 0;
        DWORD_PTR sys_mask = 0;
        if (::GetProcessAffinityMask(proc, &proc_mask, &sys_mask) == FALSE || sys_mask == 0)
        {
            return false;
        }

        const auto sys_mask32 = static_cast<std::uint32_t>(sys_mask);
        std::vector<LogicalCoreInfo> cores;
        bool cpu_sets_supported = false;
        bool hybrid = false;
        int preferred_logical = 0;
        std::uint32_t preferred_cpu_set_id = 0;
        query_topology(cores, cpu_sets_supported, hybrid, preferred_logical, preferred_cpu_set_id, sys_mask32);

        const auto clear_cpu_sets = [&]() noexcept {
            if (procs.set_process_default_cpu_sets != nullptr)
            {
                procs.set_process_default_cpu_sets(proc, nullptr, 0);
            }
        };

        switch (mode)
        {
        case AffinityMode::HardSingleBestPCore:
        {
            if (preferred_logical < 0 || preferred_logical >= 32)
            {
                return false;
            }
            const DWORD_PTR target = DWORD_PTR{ 1 } << preferred_logical;
            if ((target & sys_mask) == 0)
            {
                return false;
            }
            clear_cpu_sets();
            if (::SetProcessAffinityMask(proc, target) == FALSE)
            {
                return false;
            }
            g_State.mode = AffinityMode::HardSingleBestPCore;
            return true;
        }
        case AffinityMode::HardCpu0:
        {
            const DWORD_PTR target = DWORD_PTR{ 1 };
            if ((target & sys_mask) == 0)
            {
                return false;
            }
            clear_cpu_sets();
            if (::SetProcessAffinityMask(proc, target) == FALSE)
            {
                return false;
            }
            g_State.mode = AffinityMode::HardCpu0;
            return true;
        }
        case AffinityMode::CpuSetSingleBestPCore:
        {
            if (!cpu_sets_supported || procs.set_process_default_cpu_sets == nullptr || preferred_cpu_set_id == 0)
            {
                return false;
            }
            if (::SetProcessAffinityMask(proc, sys_mask) == FALSE)
            {
                return false;
            }
            const ULONG id = preferred_cpu_set_id;
            if (procs.set_process_default_cpu_sets(proc, &id, 1) == FALSE)
            {
                return false;
            }
            g_State.mode = AffinityMode::CpuSetSingleBestPCore;
            return true;
        }
        case AffinityMode::CpuSetPCoresNoSmt:
        {
            if (!cpu_sets_supported || procs.set_process_default_cpu_sets == nullptr)
            {
                return false;
            }
            std::vector<ULONG> ids;
            for (const LogicalCoreInfo& core : cores)
            {
                if (core.is_p_core && !core.is_smt_sibling && !core.parked)
                {
                    ids.push_back(core.cpu_set_id);
                }
            }
            if (ids.empty())
            {
                return false;
            }
            if (::SetProcessAffinityMask(proc, sys_mask) == FALSE)
            {
                return false;
            }
            if (procs.set_process_default_cpu_sets(proc, ids.data(), static_cast<ULONG>(ids.size())) == FALSE)
            {
                return false;
            }
            g_State.mode = AffinityMode::CpuSetPCoresNoSmt;
            return true;
        }
        case AffinityMode::Unrestricted:
        {
            clear_cpu_sets();
            if (::SetProcessAffinityMask(proc, sys_mask) == FALSE)
            {
                return false;
            }
            g_State.mode = AffinityMode::Unrestricted;
            return true;
        }
        case AffinityMode::HardCustomMask:
        default:
            return false;
        }
    }

    bool SetHardAffinityMask(std::uint32_t mask) noexcept
    {
        const HANDLE proc = ::GetCurrentProcess();
        const Kernel32Procs& procs = kernel32_procs();

        DWORD_PTR proc_mask = 0;
        DWORD_PTR sys_mask = 0;
        if (::GetProcessAffinityMask(proc, &proc_mask, &sys_mask) == FALSE)
        {
            return false;
        }

        const DWORD_PTR filtered = static_cast<DWORD_PTR>(mask) & sys_mask;
        if (filtered == 0)
        {
            return false;
        }

        if (procs.set_process_default_cpu_sets != nullptr)
        {
            procs.set_process_default_cpu_sets(proc, nullptr, 0);
        }

        if (::SetProcessAffinityMask(proc, filtered) == FALSE)
        {
            return false;
        }

        g_State.mode = (filtered == sys_mask) ? AffinityMode::Unrestricted : AffinityMode::HardCustomMask;
        return true;
    }

    bool SetPowerThrottlingDisabled(bool disabled) noexcept
    {
        const Kernel32Procs& procs = kernel32_procs();
        if (procs.set_process_information == nullptr)
        {
            return false;
        }

        PROCESS_POWER_THROTTLING_STATE state{};
        state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        if (disabled)
        {
            state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
            state.StateMask = 0;
        }
        else
        {
            state.ControlMask = 0;
            state.StateMask = 0;
        }

        if (procs.set_process_information(
                ::GetCurrentProcess(),
                ProcessPowerThrottling,
                &state,
                sizeof(state)) == FALSE)
        {
            // Fallback without IGNORE_TIMER_RESOLUTION for older Windows 10 builds.
            if (!disabled)
            {
                return false;
            }
            state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
            state.StateMask = 0;
            if (procs.set_process_information(
                    ::GetCurrentProcess(),
                    ProcessPowerThrottling,
                    &state,
                    sizeof(state)) == FALSE)
            {
                return false;
            }
        }

        g_State.power_throttling_disabled = disabled;
        return true;
    }
}
