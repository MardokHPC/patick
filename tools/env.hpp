#pragma once
// What the platform reports about itself: one TU per OS fills it, no #if anywhere else.

#include <cstdint>
#include <cstring>
#include <string>

#include <patick/tsc.hpp>

namespace patick::tools {

struct platform_environment {
    std::string os;           // "Windows" | "Linux"
    std::string arch;         // "x86_64" | "aarch64"
    std::string cpu_vendor;
    unsigned cpu_family = 0;
    unsigned cpu_model = 0;
    unsigned cpu_stepping = 0;
    std::string os_version;
    std::string clocksource;  // Linux: the clocksource the kernel picked; empty elsewhere
    unsigned logical_cpus = 0;
    unsigned physical_cores = 0;
    std::string scaling_driver;
    std::string governor;
    std::string power_plan_guid;  // Windows only
    std::string affinity;
    std::string priority;
    std::string system_manufacturer;
    std::string system_product;
    bool hypervisor = false;
    std::string hypervisor_vendor;
    // The observation window: after 2 s of real work these describe what happened in it.
    bool context_switches_readable = false;
    std::uint64_t involuntary_context_switches = UINT64_MAX;
    bool cpu_time_readable = false;
    std::uint64_t cpu_time_ns = 0;
    std::uint64_t wall_ns = 0;
    /// How coarsely the platform counts process CPU time; 0 is full resolution.
    std::uint64_t cpu_time_resolution_ns = 0;
};

/// Reads the platform, then burns one short window so CPU time and switches have a base.
platform_environment collect_platform_environment();

namespace detail {

struct hypervisor_bits {
    bool present = false;
    std::string vendor;
};

/// CPUID.1:ECX[31] plus the vendor leaf; both read zero off x86-64, so this answers false there.
inline hypervisor_bits read_hypervisor_bits() {
    hypervisor_bits result;
    if (cpuid(0, 0).eax < 1u) return result;
    const cpuid_result leaf = cpuid(1, 0);
    result.present = (leaf.ecx & (1u << 31)) != 0;
    if (!result.present) return result;
    const cpuid_result vendor = cpuid(0x40000000u, 0);
    char name[13] = {};
    std::memcpy(name + 0, &vendor.ebx, 4);
    std::memcpy(name + 4, &vendor.ecx, 4);
    std::memcpy(name + 8, &vendor.edx, 4);
    result.vendor = name;
    return result;
}

}  // namespace detail
}  // namespace patick::tools
