// The Linux reading of the platform: proc, sysfs, dmi, and one window of real work.

#include "env.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "cpuinfo.hpp"

#include <sys/resource.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include <patick/clock.hpp>

namespace patick::tools {
namespace {

constexpr std::uint64_t kObservationWindowNs = 50'000'000;

// A namespace-scope volatile sink: the loop is a real 50 ms of work, and it must survive.
volatile std::uint64_t g_busy_sink = 0;

std::string first_line(const char* path) {
    std::ifstream file(path);
    std::string line;
    if (!std::getline(file, line)) return {};
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line;
}

std::string whole_file(const char* path) {
    std::ifstream file(path);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::string lowered(std::string text) {
    for (char& character : text) {
        if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    }
    return text;
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

std::uint64_t parse_count(std::string_view text) {
    std::uint64_t value = 0;
    const std::from_chars_result result =
        std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} ? value : 0;
}

std::string os_version() {
    utsname name{};
    if (uname(&name) != 0) return {};
    return name.release;
}

unsigned logical_cpu_count() {
    const long count = sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? static_cast<unsigned>(count) : 0u;
}

// /proc/cpuinfo repeats a (physical id, core id) pair for every SMT sibling.
unsigned physical_core_count() {
    std::ifstream file("/proc/cpuinfo");
    if (!file) return 0;
    std::vector<std::string> seen;
    std::string physical;
    std::string line;
    while (std::getline(file, line)) {
        const std::string_view view(line);
        const std::size_t colon = view.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = trimmed(view.substr(0, colon));
        const std::string_view value = trimmed(view.substr(colon + 1));
        if (key == "physical id") {
            physical.assign(value);
        } else if (key == "core id") {
            const std::string pair = physical + "/" + std::string(value);
            if (std::find(seen.begin(), seen.end(), pair) == seen.end()) seen.push_back(pair);
        }
    }
    return static_cast<unsigned>(seen.size());
}

// cpu0 can be offline, so the first cpu that answers wins.
std::string cpufreq_value(const char* name) {
    for (int cpu = 0; cpu < 64; ++cpu) {
        const std::string path =
            "/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpufreq/" + name;
        const std::string value = first_line(path.c_str());
        if (!value.empty()) return value;
    }
    return {};
}

struct status_fields {
    std::string affinity;
    std::uint64_t involuntary_switches = 0;
    bool switches_readable = false;
};

status_fields read_status() {
    status_fields fields;
    std::ifstream file("/proc/self/status");
    if (!file) return fields;
    std::string line;
    while (std::getline(file, line)) {
        const std::string_view view(line);
        const std::size_t colon = view.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = view.substr(0, colon);
        const std::string_view value = trimmed(view.substr(colon + 1));
        if (key == "nonvoluntary_ctxt_switches") {
            fields.involuntary_switches = parse_count(value);
            fields.switches_readable = true;
        } else if (key == "Cpus_allowed_list") {
            fields.affinity.assign(value);
        }
    }
    return fields;
}

std::string nice_value() {
    errno = 0;
    const int value = getpriority(PRIO_PROCESS, 0);
    if (errno != 0) return {};
    return std::to_string(value);
}

bool process_cpu_ns(std::uint64_t& out) {
    timespec ts{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        out = 0;
        return false;
    }
    out = static_cast<std::uint64_t>(ts.tv_sec) * 1'000'000'000ull +
          static_cast<std::uint64_t>(ts.tv_nsec);
    return true;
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
    environment.os = "Linux";
#if PATICK_ARCH_X86_64
    environment.arch = "x86_64";
    const cpu_identity identity = cpu_identity_from_cpuid();
    environment.cpu_vendor = identity.vendor;
    environment.cpu_family = identity.family;
    environment.cpu_model = identity.model;
    environment.cpu_stepping = identity.stepping;
#elif PATICK_ARCH_AARCH64
    environment.arch = "aarch64";
    const cpu_identity identity = cpu_identity_from_proc_cpuinfo(whole_file("/proc/cpuinfo"));
    environment.cpu_vendor = identity.vendor;
    environment.cpu_family = identity.family;
    environment.cpu_model = identity.model;
    environment.cpu_stepping = identity.stepping;
#endif
    environment.os_version = os_version();
    environment.clocksource =
        first_line("/sys/devices/system/clocksource/clocksource0/current_clocksource");
    environment.logical_cpus = logical_cpu_count();
    environment.physical_cores = physical_core_count();
    environment.scaling_driver = cpufreq_value("scaling_driver");
    environment.governor = cpufreq_value("scaling_governor");
    environment.system_manufacturer = first_line("/sys/class/dmi/id/sys_vendor");
    environment.system_product = first_line("/sys/class/dmi/id/product_name");
    // WSL exposes no DMI, so the only proof of being a guest is the kernel version string.
    if (environment.system_manufacturer.empty() && environment.system_product.empty() &&
        lowered(whole_file("/proc/version")).find("microsoft") != std::string::npos) {
        environment.system_product = "WSL";
    }
    environment.priority = nice_value();

    const detail::hypervisor_bits hypervisor = detail::read_hypervisor_bits();
    environment.hypervisor = hypervisor.present;
    environment.hypervisor_vendor = hypervisor.vendor;

    // CLOCK_PROCESS_CPUTIME_ID counts nanoseconds: nothing to compensate for.
    environment.cpu_time_resolution_ns = 0;

    const status_fields before = read_status();
    environment.affinity = before.affinity;

    const reference_clock wall = reference();
    if (wall.now != nullptr && wall.hz != 0) {
        const std::uint64_t wall_start = wall.now();
        std::uint64_t cpu_start = 0;
        const bool cpu_start_ok = process_cpu_ns(cpu_start);
        busy_window(wall, kObservationWindowNs);
        const std::uint64_t wall_end = wall.now();
        std::uint64_t cpu_end = 0;
        const bool cpu_end_ok = process_cpu_ns(cpu_end);
        const status_fields after = read_status();

        environment.wall_ns =
            wall_end > wall_start ? ticks_to_ns(wall_end - wall_start, wall.hz) : 0;
        environment.cpu_time_ns = cpu_end >= cpu_start ? cpu_end - cpu_start : 0;
        environment.cpu_time_readable = cpu_start_ok && cpu_end_ok;
        environment.context_switches_readable = before.switches_readable && after.switches_readable;
        if (environment.context_switches_readable) {
            environment.involuntary_context_switches =
                after.involuntary_switches >= before.involuntary_switches
                    ? after.involuntary_switches - before.involuntary_switches
                    : 0;
        }
    }
    return environment;
}

}  // namespace patick::tools
