// The Windows reading of the platform: version, cores, firmware table, power plan, one window.

#include "env.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "cpuinfo.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>

#include <patick/clock.hpp>

namespace patick::tools {
namespace {

// The process CPU counter moves once per scheduler tick, so the window has to outlast it.
constexpr std::uint64_t kObservationWindowNs = 2'000'000'000;
// What a 64 Hz scheduler tick measures, used when the API will not say.
constexpr std::uint64_t kDefaultCpuTimeResolutionNs = 15'625'000;

// A namespace-scope volatile sink: the loop is real work, and it must survive the optimizer.
volatile std::uint64_t g_busy_sink = 0;

std::string narrow(const wchar_t* text) {
    if (text == nullptr) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
    out.resize(static_cast<std::size_t>(needed) - 1);  // the terminating NUL is not content
    return out;
}

std::string windows_version() {
    using rtl_get_version = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) return {};
    const auto version_of = reinterpret_cast<rtl_get_version>(
        reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (version_of == nullptr || version_of(&info) != 0) return {};
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%lu.%lu.%lu", static_cast<unsigned long>(info.dwMajorVersion),
                  static_cast<unsigned long>(info.dwMinorVersion),
                  static_cast<unsigned long>(info.dwBuildNumber));
    return buffer;
}

unsigned logical_cpu_count() {
    const DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return count == 0 ? 0u : static_cast<unsigned>(count);
}

unsigned physical_core_count() {
    DWORD length = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &length);
    if (length == 0) return 0;
    std::vector<unsigned char> buffer(length);
    if (GetLogicalProcessorInformationEx(
            RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &length) == 0) {
        return 0;
    }
    unsigned cores = 0;
    std::size_t offset = 0;
    while (offset + 2 * sizeof(DWORD) <= length) {
        const auto* entry = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
            buffer.data() + offset);
        if (entry->Size < 2 * sizeof(DWORD) || offset + entry->Size > length) break;
        if (entry->Relationship == RelationProcessorCore) ++cores;
        offset += entry->Size;
    }
    return cores;
}

std::string smbios_string(const unsigned char* table, std::size_t length, unsigned index) {
    if (index == 0) return {};
    std::size_t offset = 0;
    for (unsigned n = 1; offset < length; ++n) {
        std::size_t text = 0;
        while (offset + text < length && table[offset + text] != 0) ++text;
        if (n == index) return std::string(reinterpret_cast<const char*>(table + offset), text);
        offset += text + 1;
    }
    return {};
}

struct firmware_names {
    std::string manufacturer;
    std::string product;
};

// SMBIOS Type 1: the system manufacturer and the product name, from the raw firmware table.
firmware_names read_firmware_names() {
    firmware_names names;
    const DWORD size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size < 8) return names;
    std::vector<unsigned char> buffer(size);
    if (GetSystemFirmwareTable('RSMB', 0, buffer.data(), size) != size) return names;

    std::size_t offset = 8;  // past the RawSMBIOSData header
    while (offset + 4 <= size) {
        const unsigned char type = buffer[offset];
        const unsigned char formatted = buffer[offset + 1];
        if (formatted < 4 || offset + formatted > size) break;
        const std::size_t strings = offset + formatted;
        std::size_t end = strings;
        while (end + 1 < size && !(buffer[end] == 0 && buffer[end + 1] == 0)) ++end;
        if (type == 0x7f) break;  // end-of-table
        if (type == 1 && formatted >= 0x06) {
            names.manufacturer =
                smbios_string(buffer.data() + strings, end - strings, buffer[offset + 0x04]);
            names.product =
                smbios_string(buffer.data() + strings, end - strings, buffer[offset + 0x05]);
            break;
        }
        offset = strings + (end - strings) + 2;
    }
    return names;
}

std::string power_plan_guid() {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes", 0, KEY_READ,
                      &key) != ERROR_SUCCESS) {
        return {};
    }
    wchar_t buffer[64]{};
    DWORD size = sizeof buffer;
    DWORD type = 0;
    const LONG status = RegQueryValueExW(key, L"ActivePowerScheme", nullptr, &type,
                                         reinterpret_cast<LPBYTE>(buffer), &size);
    RegCloseKey(key);
    return status == ERROR_SUCCESS && type == REG_SZ ? narrow(buffer) : std::string{};
}

std::string affinity_mask() {
    DWORD_PTR process_mask = 0;
    DWORD_PTR system_mask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) == 0) return {};
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "0x%llx",
                  static_cast<unsigned long long>(process_mask));
    return buffer;
}

std::string priority_class() {
    switch (GetPriorityClass(GetCurrentProcess())) {
        case IDLE_PRIORITY_CLASS: return "idle";
        case BELOW_NORMAL_PRIORITY_CLASS: return "below normal";
        case NORMAL_PRIORITY_CLASS: return "normal";
        case ABOVE_NORMAL_PRIORITY_CLASS: return "above normal";
        case HIGH_PRIORITY_CLASS: return "high";
        case REALTIME_PRIORITY_CLASS: return "realtime";
        default: return {};
    }
}

std::uint64_t filetime_ns(const FILETIME& time) {
    const std::uint64_t ticks =
        (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    return ticks * 100ull;  // FILETIME counts 100 ns intervals
}

bool process_cpu_ns(std::uint64_t& out) {
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user) == 0) {
        out = 0;
        return false;
    }
    out = filetime_ns(kernel) + filetime_ns(user);
    return true;
}

/// The scheduler tick the process CPU counter advances by, in nanoseconds.
std::uint64_t cpu_time_resolution_ns() {
    DWORD adjustment = 0;
    DWORD increment = 0;
    BOOL disabled = FALSE;
    if (GetSystemTimeAdjustment(&adjustment, &increment, &disabled) == 0) {
        return kDefaultCpuTimeResolutionNs;
    }
    const std::uint64_t resolution = static_cast<std::uint64_t>(increment) * 100ull;
    if (resolution == 0 || resolution > 100'000'000ull) return kDefaultCpuTimeResolutionNs;
    return resolution;
}

// Real work, not a sleep: a sleeping process would report a CPU share of zero and look noisy.
void busy_window(const reference_clock& wall, std::uint64_t nanoseconds) {
    if (wall.now == nullptr || wall.hz == 0) return;
    const std::uint64_t start = wall.now();
    std::uint64_t state = 0x9e3779b97f4a7c15ull;
    while (ticks_to_ns(wall.now() - start, wall.hz) < nanoseconds) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        state ^= state >> 29;
    }
    g_busy_sink = state;
}

}  // namespace

platform_environment collect_platform_environment() {
    platform_environment environment;
    environment.os = "Windows";
#if PATICK_ARCH_X86_64
    environment.arch = "x86_64";
#elif PATICK_ARCH_AARCH64
    environment.arch = "aarch64";
#endif
    environment.os_version = windows_version();
#if PATICK_ARCH_X86_64
    const cpu_identity identity = cpu_identity_from_cpuid();
    environment.cpu_vendor = identity.vendor;
    environment.cpu_family = identity.family;
    environment.cpu_model = identity.model;
    environment.cpu_stepping = identity.stepping;
#endif

    const firmware_names firmware = read_firmware_names();
    environment.system_manufacturer = firmware.manufacturer;
    environment.system_product = firmware.product;

    environment.logical_cpus = logical_cpu_count();
    environment.physical_cores = physical_core_count();
    environment.power_plan_guid = power_plan_guid();
    environment.affinity = affinity_mask();
    environment.priority = priority_class();

    const detail::hypervisor_bits hypervisor = detail::read_hypervisor_bits();
    environment.hypervisor = hypervisor.present;
    environment.hypervisor_vendor = hypervisor.vendor;

    // Windows keeps involuntary context switches in the scheduler, not per process.
    environment.context_switches_readable = false;
    environment.involuntary_context_switches = UINT64_MAX;
    environment.cpu_time_resolution_ns = cpu_time_resolution_ns();

    const reference_clock wall = reference();
    if (wall.now != nullptr && wall.hz != 0) {
        const std::uint64_t wall_start = wall.now();
        std::uint64_t cpu_start = 0;
        const bool cpu_start_ok = process_cpu_ns(cpu_start);
        busy_window(wall, kObservationWindowNs);
        const std::uint64_t wall_end = wall.now();
        std::uint64_t cpu_end = 0;
        const bool cpu_end_ok = process_cpu_ns(cpu_end);
        environment.wall_ns =
            wall_end > wall_start ? ticks_to_ns(wall_end - wall_start, wall.hz) : 0;
        environment.cpu_time_ns = cpu_end >= cpu_start ? cpu_end - cpu_start : 0;
        environment.cpu_time_readable = cpu_start_ok && cpu_end_ok;
    }
    return environment;
}

}  // namespace patick::tools
