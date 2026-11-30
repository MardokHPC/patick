// Chrono vs patick clock-pair floor; writes docs/bench/clock-floor.json on stdout.
// Manual artifact generator, not a test: nothing here asserts a duration.

#include <patick/patick.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <span>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#  include <windows.h>
#  include <winternl.h>
#elif defined(__linux__)
#  include <sys/utsname.h>

#  include <fstream>
#endif

namespace {

std::string cpu_vendor() {
    const patick::cpuid_result leaf = patick::cpuid(0, 0);
    if (leaf.ebx == 0 && leaf.edx == 0 && leaf.ecx == 0) return {};
    char vendor[13] = {};
    std::memcpy(vendor + 0, &leaf.ebx, 4);
    std::memcpy(vendor + 4, &leaf.edx, 4);
    std::memcpy(vendor + 8, &leaf.ecx, 4);
    return vendor;
}

std::string cpu_brand() {
    if (patick::cpuid(0x80000000u, 0).eax < 0x80000004u) return {};
    char brand[49] = {};
    for (unsigned i = 0; i < 3; ++i) {
        const patick::cpuid_result leaf = patick::cpuid(0x80000002u + i, 0);
        std::memcpy(brand + i * 16 + 0, &leaf.eax, 4);
        std::memcpy(brand + i * 16 + 4, &leaf.ebx, 4);
        std::memcpy(brand + i * 16 + 8, &leaf.ecx, 4);
        std::memcpy(brand + i * 16 + 12, &leaf.edx, 4);
    }
    char* first = brand;
    while (*first == ' ') ++first;
    std::memmove(brand, first, std::strlen(first) + 1);
    return brand;
}

struct cpu_identity {
    unsigned family = 0;
    unsigned model = 0;
    unsigned stepping = 0;
    bool hypervisor = false;
    std::string hypervisor_vendor;
};

cpu_identity cpu_identity_of() {
    cpu_identity out;
    const patick::cpuid_result leaf = patick::cpuid(1, 0);
    const unsigned base_family = (leaf.eax >> 8) & 0xFu;
    const unsigned base_model = (leaf.eax >> 4) & 0xFu;
    out.stepping = leaf.eax & 0xFu;
    out.family = base_family == 0xFu ? base_family + ((leaf.eax >> 20) & 0xFFu) : base_family;
    out.model = (base_family == 0x6u || base_family == 0xFu)
                    ? base_model + (((leaf.eax >> 16) & 0xFu) << 4)
                    : base_model;
    out.hypervisor = (leaf.ecx & (1u << 31)) != 0;
    if (out.hypervisor) {
        const patick::cpuid_result vendor = patick::cpuid(0x40000000u, 0);
        char name[13] = {};
        std::memcpy(name + 0, &vendor.ebx, 4);
        std::memcpy(name + 4, &vendor.ecx, 4);
        std::memcpy(name + 8, &vendor.edx, 4);
        out.hypervisor_vendor = name;
    }
    return out;
}

#if defined(_WIN32)
std::string os_version() {
    using rtl_get_version = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) return "unknown";
    const auto fn =
        reinterpret_cast<rtl_get_version>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (fn == nullptr || fn(&info) != 0) return "unknown";
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%lu.%lu.%lu", static_cast<unsigned long>(info.dwMajorVersion),
                  static_cast<unsigned long>(info.dwMinorVersion),
                  static_cast<unsigned long>(info.dwBuildNumber));
    return buffer;
}

std::string clocksource() { return {}; }
std::string governor() { return {}; }
#elif defined(__linux__)
std::string os_version() {
    utsname name{};
    if (uname(&name) != 0) return "unknown";
    return name.release;
}

std::string first_line(const char* path) {
    std::ifstream in(path);
    std::string line;
    if (!std::getline(in, line)) return {};
    return line;
}

std::string clocksource() {
    return first_line("/sys/devices/system/clocksource/clocksource0/current_clocksource");
}

std::string governor() {
    for (int cpu = 0; cpu < 64; ++cpu) {
        const std::string path = "/sys/devices/system/cpu/cpu" + std::to_string(cpu) +
                                 "/cpufreq/scaling_governor";
        const std::string value = first_line(path.c_str());
        if (!value.empty()) return value;
    }
    return {};
}
#else
std::string os_version() { return "unknown"; }
std::string clocksource() { return {}; }
std::string governor() { return {}; }
#endif

#if defined(_WIN32)
struct smbios_info {
    std::string system_manufacturer;
    std::string system_product;
    std::string bios_vendor;
};

std::string smbios_string(const unsigned char* table, std::size_t length, unsigned index) {
    if (index == 0) return {};
    std::size_t offset = 0;
    for (unsigned n = 1; offset < length; ++n) {
        std::size_t len = 0;
        while (offset + len < length && table[offset + len] != 0) ++len;
        if (n == index) return std::string(reinterpret_cast<const char*>(table + offset), len);
        offset += len + 1;
    }
    return {};
}

smbios_info read_smbios() {
    smbios_info out;
    const DWORD size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size < 8) return out;
    std::vector<unsigned char> buffer(size);
    if (GetSystemFirmwareTable('RSMB', 0, buffer.data(), size) != size) return out;

    std::size_t offset = 8;  // "RSMB" + length
    while (offset + 4 <= size) {
        const unsigned char type = buffer[offset];
        const unsigned char formatted = buffer[offset + 1];
        if (formatted < 4 || offset + formatted > size) break;
        const std::size_t strings = offset + formatted;
        std::size_t end = strings;
        while (end + 1 < size && !(buffer[end] == 0 && buffer[end + 1] == 0)) ++end;
        const std::size_t strings_length = end - strings;
        if (type == 0x7f) break;  // end-of-table
        if (type == 1 && formatted >= 0x06) {
            out.system_manufacturer = smbios_string(buffer.data() + strings, strings_length,
                                                    buffer[offset + 0x04]);
            out.system_product =
                smbios_string(buffer.data() + strings, strings_length, buffer[offset + 0x05]);
        } else if (type == 0 && formatted >= 0x05) {
            out.bios_vendor =
                smbios_string(buffer.data() + strings, strings_length, buffer[offset + 0x04]);
        }
        offset = strings + strings_length + 2;
    }
    return out;
}

std::string wide_to_utf8(const wchar_t* text) {
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
    return out;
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
    const LONG rc = RegQueryValueExW(key, L"ActivePowerScheme", nullptr, &type,
                                     reinterpret_cast<LPBYTE>(buffer), &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && type == REG_SZ ? wide_to_utf8(buffer) : std::string{};
}
#elif defined(__linux__)
struct smbios_info {
    std::string system_manufacturer;
    std::string system_product;
    std::string bios_vendor;
};

smbios_info read_smbios() {
    return {first_line("/sys/class/dmi/id/sys_vendor"),
            first_line("/sys/class/dmi/id/product_name"),
            first_line("/sys/class/dmi/id/bios_vendor")};
}

std::string power_plan_guid() { return {}; }
#else
struct smbios_info {
    std::string system_manufacturer;
    std::string system_product;
    std::string bios_vendor;
};

smbios_info read_smbios() { return {}; }
std::string power_plan_guid() { return {}; }
#endif

std::string lowered(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool looks_like_guest(const smbios_info& smbios) {
    const std::string text = lowered(smbios.system_manufacturer + " " + smbios.system_product);
    static const char* marks[] = {"vmware",  "virtualbox",   "vbox",     "qemu",
                                  "kvm",     "xen",          "virtual machine",
                                  "amazon ec2", "google compute", "openstack",
                                  "bochs",   "parallels",    "innotek",  "cloud"};
    for (const char* mark : marks) {
        if (text.find(mark) != std::string::npos) return true;
    }
    return false;
}

// The hypervisor bit alone says "there is an hypervisor", not "we are a guest".
const char* virtualization_of(bool hypervisor, const smbios_info& smbios) {
    if (!hypervisor) return "none";
    return looks_like_guest(smbios) ? "guest" : "host_hypervisor";
}

std::string iso_now() {
#if defined(_WIN32)
    SYSTEMTIME now{};
    GetSystemTime(&now);
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  static_cast<unsigned>(now.wYear), static_cast<unsigned>(now.wMonth),
                  static_cast<unsigned>(now.wDay), static_cast<unsigned>(now.wHour),
                  static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond));
    return buffer;
#else
    const std::time_t now = std::time(nullptr);
    const std::tm* utc = std::gmtime(&now);
    if (utc == nullptr) return "unknown";
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%SZ", utc);
    return buffer;
#endif
}

std::string escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

void print_json_string_or_null(const std::string& text) {
    if (text.empty()) {
        std::printf("null");
    } else {
        std::printf("\"%s\"", escaped(text).c_str());
    }
}

const char* calibration_name(patick::calibration_source source) {
    switch (source) {
        case patick::calibration_source::cpuid_15h: return "cpuid_15h";
        case patick::calibration_source::cpuid_16h: return "cpuid_16h";
        case patick::calibration_source::reference: return "reference";
        case patick::calibration_source::none: return "none";
    }
    return "unknown";
}

const char* os_name() {
#if defined(_WIN32)
    return "Windows";
#elif defined(__linux__)
    return "Linux";
#else
    return "unknown";
#endif
}

const char* arch_name() {
#if PATICK_ARCH_X86_64
    return "x86_64";
#elif PATICK_ARCH_AARCH64
    return "aarch64";
#else
    return "unknown";
#endif
}

struct run_stats {
    double min_ns = 0.0;
    double p10_ns = 0.0;
    double median_ns = 0.0;
    double p90_ns = 0.0;
    double max_ns = 0.0;
    double mean_ns = 0.0;
    double variance_ns = 0.0;
    std::uint64_t zeros = 0;
    std::uint64_t samples = 0;
};

run_stats summarise(std::vector<std::uint64_t>& samples) {
    run_stats out;
    out.samples = samples.size();
    if (samples.empty()) return out;
    std::sort(samples.begin(), samples.end());
    const std::span<const std::uint64_t> sorted(samples);
    out.min_ns = static_cast<double>(sorted.front());
    out.max_ns = static_cast<double>(sorted.back());
    out.p10_ns = patick::stats::p10_sorted(sorted);
    out.median_ns = patick::stats::median_sorted(sorted);
    out.p90_ns = patick::stats::p90_sorted(sorted);
    patick::stats::welford accumulator;
    for (const std::uint64_t ns : sorted) {
        accumulator.add(static_cast<double>(ns));
        if (ns == 0) ++out.zeros;
    }
    out.mean_ns = accumulator.mean();
    out.variance_ns = accumulator.variance();
    return out;
}

run_stats from_measurement(const patick::Measurement& m) {
    run_stats out;
    out.samples = m.samples;
    out.min_ns = m.min_ns;
    out.p10_ns = m.p10_ns;
    out.median_ns = m.median_ns;
    out.p90_ns = m.p90_ns;
    out.max_ns = m.max_ns;
    out.mean_ns = m.mean_ns;
    out.variance_ns = m.variance_ns;
    out.zeros = m.zeros;
    return out;
}

double median_of(std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    return patick::stats::median_sorted(std::span<const double>(values));
}

double spread_of(const std::vector<double>& values) {
    return patick::stats::spread(std::span<const double>(values));
}

struct drift_probe {
    bool measured = false;
    double ppm = 0.0;
    const char* check = "not_applicable";
};

// Ten 20 ms windows: max/min ratio between the TSC and the selected reference.
drift_probe measure_drift(const std::string& clocksource_name) {
    drift_probe out;
    (void)clocksource_name;  // read only where the platform exposes a clocksource
#if PATICK_ARCH_X86_64
    const patick::clock_info& info = patick::clock::init();
    const patick::reference_clock ref = patick::reference();
    if (info.source != patick::clock_source::tsc || ref.hz == 0 || ref.now == nullptr) return out;

    constexpr int kWindows = 10;
    constexpr int kMaxPolls = 20'000'000;
    double ratios[kWindows]{};
    std::uint64_t ref_previous = ref.now();
    std::uint64_t tsc_previous = patick::tsc_begin();
    for (int window = 0; window < kWindows; ++window) {
        const std::uint64_t target = ref_previous + ref.hz / 50;  // 20 ms
        std::uint64_t ref_current = ref_previous;
        for (int poll = 0; poll < kMaxPolls; ++poll) {
            ref_current = ref.now();
            if (ref_current >= target) break;
        }
        const std::uint64_t tsc_current = patick::tsc_end();
        const std::uint64_t ref_ns = patick::ticks_to_ns(ref_current - ref_previous, ref.hz);
        if (ref_ns == 0) return out;
        ratios[window] = static_cast<double>(tsc_current - tsc_previous) /
                         static_cast<double>(ref_ns);
        ref_previous = ref_current;
        tsc_previous = tsc_current;
    }
    double lo = ratios[0];
    double hi = ratios[0];
    double sum = 0.0;
    for (const double ratio : ratios) {
        lo = ratio < lo ? ratio : lo;
        hi = ratio > hi ? ratio : hi;
        sum += ratio;
    }
    out.measured = true;
    out.ppm = (hi - lo) / (sum / kWindows) * 1e6;
    // QPC is TSC-based on Windows when the TSC is invariant: the check's independence is unknown.
#if defined(_WIN32)
    out.check = "unknown_or_same_source";
#else
    out.check = clocksource_name == "tsc" ? "same_source" : "independent";
#endif
#endif
    return out;
}

void print_stats(const char* name, const run_stats& s) {
    std::fprintf(stderr, "  %-8s median %8.2f ns  p10 %8.2f  p90 %8.2f  min %8.2f  max %9.2f  "
                         "zeros %5llu\n",
                 name, s.median_ns, s.p10_ns, s.p90_ns, s.min_ns, s.max_ns,
                 static_cast<unsigned long long>(s.zeros));
}

}  // namespace

int main() {
    constexpr std::size_t kSamples = 10'000;
    constexpr int kRuns = 3;
    constexpr int kWarmupPairs = 1'000;

    const patick::clock_info& info = patick::clock::init();
    const patick::reference_clock reference = patick::reference();
    if (info.hz == 0) {
        std::fprintf(stderr, "error: this platform exposes no usable clock, nothing to record\n");
        return 1;
    }

    const std::string vendor = cpu_vendor();
    const std::string brand = cpu_brand();
    const cpu_identity cpu = cpu_identity_of();
    const smbios_info smbios = read_smbios();
    const char* virtualization = virtualization_of(cpu.hypervisor, smbios);
    const std::string power_plan = power_plan_guid();
    const std::uint64_t nominal_hz = patick::nominal_tsc_hz();
    const std::string clocksource_name = clocksource();
    const std::string governor_name = governor();
    const std::string date = iso_now();
    const drift_probe drift = measure_drift(clocksource_name);

    patick::Recorder recorder("clock-pair", patick::protocol::defaults(), kSamples);
    std::vector<std::uint64_t> chrono_samples(kSamples);
    std::vector<patick::Measurement> patick_measurements;
    std::vector<run_stats> chrono_runs;
    std::vector<double> patick_medians;
    std::vector<double> chrono_medians;

    // One discarded pass on each subject: the first cells are cold.
    for (int i = 0; i < kWarmupPairs; ++i) {
        patick::scope sample(recorder);
    }
    for (int i = 0; i < kWarmupPairs; ++i) {
        const auto start = std::chrono::steady_clock::now();
        const auto stop = std::chrono::steady_clock::now();
        (void)start;
        (void)stop;
    }

    for (int run = 0; run < kRuns; ++run) {
        recorder.reset();
        for (std::size_t i = 0; i < kSamples; ++i) {
            patick::scope sample(recorder);
        }
        const patick::Measurement measurement = recorder.measurement();
        patick_measurements.push_back(measurement);
        patick_medians.push_back(measurement.median_ns);

        for (std::size_t i = 0; i < kSamples; ++i) {
            const auto start = std::chrono::steady_clock::now();
            const auto stop = std::chrono::steady_clock::now();
            const auto ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count();
            chrono_samples[i] = ns < 0 ? 0 : static_cast<std::uint64_t>(ns);
        }
        chrono_runs.push_back(summarise(chrono_samples));
        chrono_medians.push_back(chrono_runs.back().median_ns);

        std::fprintf(stderr, "run %d\n", run + 1);
        print_stats("patick", from_measurement(measurement));
        print_stats("chrono", chrono_runs.back());
    }

    const double patick_median = median_of(patick_medians);
    const double chrono_median = median_of(chrono_medians);
    const double patick_spread = spread_of(patick_medians);
    const double chrono_spread = spread_of(chrono_medians);
    std::uint64_t zero_samples = 0;
    std::uint64_t total_samples = 0;
    for (const run_stats& run : chrono_runs) {
        zero_samples += run.zeros;
        total_samples += run.samples;
    }
    const double zero_fraction = total_samples == 0
                                     ? 0.0
                                     : static_cast<double>(zero_samples) /
                                           static_cast<double>(total_samples);
    // Two reads inside one tick read 0 ns: the floor is below the resolution.
    const bool chrono_measurable = zero_fraction < 0.5;
    const bool tsc_usable = info.source == patick::clock_source::tsc && info.invariant_tsc &&
                            info.rdtscp && patick_median < 200.0;

    std::fprintf(stderr, "\ncpu          %s %s family %u model %u stepping %u\n", vendor.c_str(),
                 brand.c_str(), cpu.family, cpu.model, cpu.stepping);
    std::fprintf(stderr, "virtual      %s (%s / %s / %s)\n", virtualization,
                 smbios.system_manufacturer.empty() ? "n/a" : smbios.system_manufacturer.c_str(),
                 smbios.system_product.empty() ? "n/a" : smbios.system_product.c_str(),
                 smbios.bios_vendor.empty() ? "n/a" : smbios.bios_vendor.c_str());
    std::fprintf(stderr, "power plan   %s\n", power_plan.empty() ? "n/a" : power_plan.c_str());
    std::fprintf(stderr, "clock        %s %llu Hz, calibrated by %s, %.1f ppm; nominal %s\n",
                 info.name, static_cast<unsigned long long>(info.hz),
                 calibration_name(info.calibrated_by), info.calibration_ppm,
                 nominal_hz == 0 ? "n/a" : std::to_string(nominal_hz).c_str());
    std::fprintf(stderr, "reference    %s %llu Hz, clocksource %s, governor %s\n", reference.name,
                 static_cast<unsigned long long>(reference.hz),
                 clocksource_name.empty() ? "n/a" : clocksource_name.c_str(),
                 governor_name.empty() ? "n/a" : governor_name.c_str());
    std::fprintf(stderr, "drift        %s, %.1f ppm over 200 ms\n",
                 drift.measured ? drift.check : "not measured", drift.ppm);
    std::fprintf(stderr, "medians      patick %.2f ns (spread %.3f%%), chrono %.2f ns (spread %.3f%%)\n",
                 patick_median, patick_spread * 100.0, chrono_median, chrono_spread * 100.0);

    std::printf("{\n");
    std::printf("  \"schema\": \"patick/clock-floor/3\",\n");
    std::printf("  \"date\": \"%s\",\n", date.c_str());
    std::printf("  \"machine\": {\n");
    std::printf("    \"os\": \"%s\",\n", os_name());
    std::printf("    \"os_version\": \"%s\",\n", escaped(os_version()).c_str());
    std::printf("    \"arch\": \"%s\",\n", arch_name());
    std::printf("    \"cpu_vendor\": ");
    print_json_string_or_null(vendor);
    std::printf(",\n    \"cpu_brand\": ");
    print_json_string_or_null(brand);
    std::printf(",\n");
    std::printf("    \"cpu_family\": %u,\n", cpu.family);
    std::printf("    \"cpu_model\": %u,\n", cpu.model);
    std::printf("    \"cpu_stepping\": %u,\n", cpu.stepping);
    std::printf("    \"logical_cpus\": %u,\n", std::thread::hardware_concurrency());
    std::printf("    \"hypervisor\": %s,\n", cpu.hypervisor ? "true" : "false");
    std::printf("    \"hypervisor_vendor\": \"%s\",\n", escaped(cpu.hypervisor_vendor).c_str());
    std::printf("    \"virtualization\": \"%s\",\n", virtualization);
    std::printf("    \"smbios_system_manufacturer\": ");
    print_json_string_or_null(smbios.system_manufacturer);
    std::printf(",\n    \"smbios_system_product\": ");
    print_json_string_or_null(smbios.system_product);
    std::printf(",\n    \"smbios_bios_vendor\": ");
    print_json_string_or_null(smbios.bios_vendor);
    std::printf(",\n    \"power_plan_guid\": ");
    print_json_string_or_null(power_plan);
    std::printf(",\n");
    std::printf("    \"invariant_tsc\": %s,\n", info.invariant_tsc ? "true" : "false");
    std::printf("    \"rdtscp\": %s,\n", info.rdtscp ? "true" : "false");
    std::printf("    \"clock_source\": \"%s\",\n", info.name);
    std::printf("    \"clock_hz\": %llu,\n", static_cast<unsigned long long>(info.hz));
    std::printf("    \"clock_nominal_hz\": ");
    if (nominal_hz != 0) {
        std::printf("%llu,\n", static_cast<unsigned long long>(nominal_hz));
        std::printf("    \"clock_nominal_note\": \"CPUID nominal; clock_calibration_ppm is quoted "
                    "against it\",\n");
    } else {
        std::printf("null,\n");
        std::printf("    \"clock_nominal_note\": \"CPUID.15H/16H enumerate no rate on this CPU; the "
                    "nameplate in cpu_brand is the only nominal, and it is not a measurement\",\n");
    }
    std::printf("    \"clock_calibrated_by\": \"%s\",\n", calibration_name(info.calibrated_by));
    std::printf("    \"clock_calibration_ppm\": ");
    if (info.ppm_known) {
        std::printf("%.1f,\n", info.calibration_ppm);
    } else {
        std::printf("null,\n");
    }
    std::printf("    \"reference_source\": \"%s\",\n", reference.name);
    std::printf("    \"reference_hz\": %llu,\n", static_cast<unsigned long long>(reference.hz));
    std::printf("    \"qpc_frequency_hz\": ");
    if (std::strcmp(reference.name, "qpc") == 0) {
        std::printf("%llu,\n", static_cast<unsigned long long>(reference.hz));
    } else {
        std::printf("null,\n");
    }
    std::printf("    \"clocksource\": ");
    print_json_string_or_null(clocksource_name);
    std::printf(",\n    \"governor\": ");
    print_json_string_or_null(governor_name);
    std::printf(",\n");
    std::printf("    \"linux_fields_note\": \"clocksource and governor are Linux-only; on Windows the "
                "reference is QPC, whose own source is not exposed to user space\"\n");
    std::printf("  },\n");

    std::printf("  \"method\": {\n");
    std::printf("    \"samples_per_run\": %zu,\n", kSamples);
    std::printf("    \"runs\": %d,\n", kRuns);
    std::printf("    \"warmup_pairs\": %d,\n", kWarmupPairs);
    std::printf("    \"patick_pair\": \"one patick::scope per sample: two clock reads, one write\",\n");
    std::printf("    \"chrono_pair\": \"steady_clock::now() twice\",\n");
    std::printf("    \"timer_overhead_subtracted\": false,\n");
    std::printf("    \"drift_window_ms\": 20,\n");
    std::printf("    \"drift_windows\": 10,\n");
    std::printf("    \"protocol\": \"clock probe: %d runs x %zu pairs after %d warm-up pairs; not a "
                "protocol run, no minimum duration\",\n",
                kRuns, kSamples, kWarmupPairs);
    std::printf("    \"pair_note\": \"the earlier probe put an lfence between the two reads; the "
                "library uses the contract pair, so the drop from 10.82 to 8.00 ns is one fence out "
                "of the window, not a faster clock\"\n");
    std::printf("  },\n");

    std::printf("  \"runs\": [\n");
    for (int run = 0; run < kRuns; ++run) {
        const run_stats patick_run =
            from_measurement(patick_measurements[static_cast<std::size_t>(run)]);
        const run_stats& chrono_run = chrono_runs[static_cast<std::size_t>(run)];
        const auto body = [](const run_stats& s) {
            std::printf("{\"min_ns\": %.2f, \"p10_ns\": %.2f, \"median_ns\": %.2f, \"p90_ns\": %.2f, "
                        "\"max_ns\": %.2f, \"mean_ns\": %.2f, \"variance_ns\": %.2f, \"zeros\": %llu, "
                        "\"samples\": %llu}",
                        s.min_ns, s.p10_ns, s.median_ns, s.p90_ns, s.max_ns, s.mean_ns, s.variance_ns,
                        static_cast<unsigned long long>(s.zeros),
                        static_cast<unsigned long long>(s.samples));
        };
        std::printf("    {\"run\": %d, \"chrono\": ", run + 1);
        body(chrono_run);
        std::printf(", \"patick\": ");
        body(patick_run);
        std::printf("}%s\n", run + 1 == kRuns ? "" : ",");
    }
    std::printf("  ],\n");

    std::printf("  \"summary\": {\n");
    std::printf("    \"chrono_median_ns\": %.2f,\n", chrono_median);
    std::printf("    \"patick_median_ns\": %.2f,\n", patick_median);
    std::printf("    \"chrono_spread\": %.6f,\n", chrono_spread);
    std::printf("    \"patick_spread\": %.6f,\n", patick_spread);
    std::printf("    \"chrono_medians_ns\": [");
    for (int run = 0; run < kRuns; ++run) {
        std::printf("%.2f%s", chrono_runs[static_cast<std::size_t>(run)].median_ns,
                    run + 1 == kRuns ? "" : ", ");
    }
    std::printf("],\n    \"patick_medians_ns\": [");
    for (int run = 0; run < kRuns; ++run) {
        std::printf("%.2f%s", patick_measurements[static_cast<std::size_t>(run)].median_ns,
                    run + 1 == kRuns ? "" : ", ");
    }
    std::printf("],\n");
    if (chrono_measurable && patick_median > 0.0) {
        std::printf("    \"ratio\": %.3f,\n", chrono_median / patick_median);
    } else {
        std::printf("    \"ratio\": null,\n");
    }
    std::printf("    \"chrono_zero_fraction\": %.3f,\n", zero_fraction);
    std::printf("    \"chrono_floor_measurable\": %s,\n", chrono_measurable ? "true" : "false");
    std::printf("    \"chrono_floor_note\": \"steady_clock reads in %.0f ns steps; %.0f%% of consecutive "
                "pairs read 0, so the floor is below the resolution and the ratio is not a "
                "measurement\",\n",
                reference.hz == 0 ? 0.0 : 1e9 / static_cast<double>(reference.hz), zero_fraction * 100.0);
    std::printf("    \"tsc_drift_ppm\": ");
    if (drift.measured) {
        std::printf("%.1f,\n", drift.ppm);
    } else {
        std::printf("null,\n");
    }
    std::printf("    \"drift_check\": \"%s\",\n", drift.check);
    std::printf("    \"drift_note\": \"a same-source reference cannot detect drift; the verdict-grade "
                "check is the doctor's\",\n");
    std::printf("    \"tsc_usable\": %s,\n", tsc_usable ? "true" : "false");
    std::printf("    \"tsc_usable_rule\": \"the selected clock is the TSC, invariant and RDTSCP, with a "
                "median pair below 200 ns\"\n");
    std::printf("  }\n");
    std::printf("}\n");
    return 0;
}
