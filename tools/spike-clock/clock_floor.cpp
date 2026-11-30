// M0 spike: floor of one timing pair (steady_clock vs TSC), TSC calibration and
// drift against QPC. JSON on stdout, human notes on stderr. Windows x86-64 only.
// This file is a throwaway probe, not the library: M1 replaces it.

#include <windows.h>
#include <winternl.h>

#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Cpuid {
    unsigned eax, ebx, ecx, edx;
};

Cpuid cpuid(unsigned leaf, unsigned sub) {
    int r[4];
    __cpuidex(r, static_cast<int>(leaf), static_cast<int>(sub));
    return {static_cast<unsigned>(r[0]), static_cast<unsigned>(r[1]),
            static_cast<unsigned>(r[2]), static_cast<unsigned>(r[3])};
}

bool bit(unsigned word, unsigned n) { return ((word >> n) & 1u) != 0; }

struct Cpu {
    char vendor[13]{};
    char brand[49]{};
    char hypervisor_vendor[13]{};
    unsigned family = 0, model = 0, stepping = 0;
    bool invariant_tsc = false, rdtscp = false, hypervisor = false;
    unsigned logical = 0;
};

Cpu read_cpu() {
    Cpu c{};
    const Cpuid v = cpuid(0, 0);
    std::memcpy(c.vendor + 0, &v.ebx, 4);
    std::memcpy(c.vendor + 4, &v.edx, 4);
    std::memcpy(c.vendor + 8, &v.ecx, 4);

    for (unsigned i = 0; i < 3; ++i) {
        const Cpuid b = cpuid(0x80000002u + i, 0);
        std::memcpy(c.brand + i * 16 + 0, &b.eax, 4);
        std::memcpy(c.brand + i * 16 + 4, &b.ebx, 4);
        std::memcpy(c.brand + i * 16 + 8, &b.ecx, 4);
        std::memcpy(c.brand + i * 16 + 12, &b.edx, 4);
    }
    // Trim the leading spaces Intel pads the brand string with.
    char* start = c.brand;
    while (*start == ' ') ++start;
    std::memmove(c.brand, start, std::strlen(start) + 1);

    const Cpuid one = cpuid(1, 0);
    const unsigned base_family = (one.eax >> 8) & 0xFu;
    const unsigned base_model = (one.eax >> 4) & 0xFu;
    const unsigned ext_family = (one.eax >> 20) & 0xFFu;
    const unsigned ext_model = (one.eax >> 16) & 0xFu;
    c.stepping = one.eax & 0xFu;
    c.family = base_family == 0xFu ? base_family + ext_family : base_family;
    c.model = (base_family == 0x6u || base_family == 0xFu) ? base_model + (ext_model << 4) : base_model;
    c.hypervisor = bit(one.ecx, 31);
    if (c.hypervisor) {
        const Cpuid hv = cpuid(0x40000000u, 0);
        std::memcpy(c.hypervisor_vendor + 0, &hv.ebx, 4);
        std::memcpy(c.hypervisor_vendor + 4, &hv.ecx, 4);
        std::memcpy(c.hypervisor_vendor + 8, &hv.edx, 4);
    }

    const Cpuid max_ext = cpuid(0x80000000u, 0);
    if (max_ext.eax >= 0x80000007u) {
        const Cpuid ext = cpuid(0x80000007u, 0);
        c.invariant_tsc = bit(ext.edx, 8);
    }
    if (max_ext.eax >= 0x80000001u) {
        const Cpuid ext = cpuid(0x80000001u, 0);
        c.rdtscp = bit(ext.edx, 27);
    }

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    c.logical = si.dwNumberOfProcessors;
    return c;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool contains(const std::string& haystack, const char* needle) {
    return haystack.find(needle) != std::string::npos;
}

// A VM vendor in SMBIOS is the only user-space evidence that the hypervisor bit
// means "guest". Windows with VBS/Hyper-V sets the same bit on bare metal.
bool looks_like_guest(const std::string& manufacturer, const std::string& product) {
    const std::string m = lower(manufacturer + " " + product);
    static const char* kMarks[] = {"vmware",  "virtualbox", "vbox",     "qemu",   "kvm",
                                   "xen",     "virtual machine", "amazon ec2", "google compute",
                                   "openstack", "bochs",   "parallels", "innotek", "cloud"};
    for (const char* mark : kMarks) {
        if (contains(m, mark)) return true;
    }
    return false;
}

std::string smbios_string(const unsigned char* table, std::size_t len, unsigned index) {
    if (index == 0) return {};
    std::size_t i = 0;
    for (unsigned n = 1; i < len; ++n) {
        std::size_t l = 0;
        while (i + l < len && table[i + l] != 0) ++l;
        if (n == index) return std::string(reinterpret_cast<const char*>(table + i), l);
        i += l + 1;
    }
    return {};
}

struct Smbios {
    std::string manufacturer, product, bios_vendor;
};

Smbios read_smbios() {
    Smbios out{};
    const DWORD size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size < 8) return out;
    std::vector<unsigned char> buf(size);
    if (GetSystemFirmwareTable('RSMB', 0, buf.data(), size) != size) return out;

    std::size_t off = 8;  // "RSMB" + DWORD length
    while (off + 4 <= size) {
        const unsigned char type = buf[off];
        const unsigned char formatted_len = buf[off + 1];
        if (formatted_len < 4 || off + formatted_len > size) break;
        const unsigned char* formatted = buf.data() + off;
        const std::size_t str_off = off + formatted_len;
        std::size_t end = str_off;
        while (end + 1 < size && !(buf[end] == 0 && buf[end + 1] == 0)) ++end;
        const std::size_t str_len = end - str_off;
        if (type == 0x7f) break;  // end-of-table
        if (type == 1 && formatted_len >= 0x06) {
            out.manufacturer = smbios_string(buf.data() + str_off, str_len, formatted[0x04]);
            out.product = smbios_string(buf.data() + str_off, str_len, formatted[0x05]);
        } else if (type == 0 && formatted_len >= 0x05) {
            out.bios_vendor = smbios_string(buf.data() + str_off, str_len, formatted[0x04]);
        }
        off = str_off + str_len + 2;
    }
    return out;
}

// CPUID.15H gives TSC = crystal * EBX / EAX; zero means "not enumerated".
double tsc_hz_from_cpuid() {
    const Cpuid leaf = cpuid(0x15, 0);
    if (leaf.eax == 0 || leaf.ebx == 0 || leaf.ecx == 0) return 0.0;
    return static_cast<double>(leaf.ecx) * static_cast<double>(leaf.ebx) /
           static_cast<double>(leaf.eax);
}

double calibrate_tsc_hz() {
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    _mm_lfence();
    const std::uint64_t t0 = __rdtsc();
    LARGE_INTEGER deadline{};
    deadline.QuadPart = q0.QuadPart + f.QuadPart / 10;  // 100 ms
    do {
        QueryPerformanceCounter(&q1);
    } while (q1.QuadPart < deadline.QuadPart);
    unsigned aux = 0;
    const std::uint64_t t1 = __rdtscp(&aux);
    _mm_lfence();
    const long double dt = static_cast<long double>(q1.QuadPart - q0.QuadPart) /
                           static_cast<long double>(f.QuadPart);
    return static_cast<double>(static_cast<long double>(t1 - t0) / dt);
}

struct Stats {
    double min_ns = 0, p10_ns = 0, median_ns = 0, p90_ns = 0, max_ns = 0, mean_ns = 0;
    std::uint64_t zeros = 0;
};

Stats summarize(std::vector<std::uint64_t> ticks, double hz) {
    Stats s{};
    std::sort(ticks.begin(), ticks.end());
    const std::size_t n = ticks.size();
    const auto at = [&](std::size_t i) { return static_cast<double>(ticks[i]) * 1e9 / hz; };
    s.min_ns = at(0);
    s.p10_ns = at(n / 10);
    s.median_ns = n % 2 == 0 ? (at(n / 2 - 1) + at(n / 2)) / 2.0 : at(n / 2);
    s.p90_ns = at(n * 9 / 10);
    s.max_ns = at(n - 1);
    long double sum = 0;
    for (const auto t : ticks) {
        sum += static_cast<long double>(t) * 1e9 / hz;
        if (t == 0) ++s.zeros;
    }
    s.mean_ns = static_cast<double>(sum / static_cast<long double>(n));
    return s;
}

std::vector<std::uint64_t> sample_tsc(std::size_t n) {
    std::vector<std::uint64_t> v;
    v.reserve(n);
    unsigned aux = 0;
    for (std::size_t i = 0; i < n; ++i) {
        _mm_lfence();
        const std::uint64_t a = __rdtsc();
        _mm_lfence();
        const std::uint64_t b = __rdtscp(&aux);
        _mm_lfence();
        v.push_back(b - a);
    }
    return v;
}

std::vector<std::uint64_t> sample_chrono(std::size_t n) {
    using clk = std::chrono::steady_clock;
    std::vector<std::uint64_t> v;
    v.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto a = clk::now();
        const auto b = clk::now();
        const auto d = std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count();
        v.push_back(d < 0 ? 0 : static_cast<std::uint64_t>(d));
    }
    return v;
}

struct Drift {
    double ppm = 0, min_ratio = 0, max_ratio = 0;
};

// Ten 20 ms windows inside a 200 ms span; the spread of the per-window ratio is
// the drift. On Windows QPC is often TSC-based, so the number can be tautological.
Drift measure_drift() {
    constexpr int kWindows = 10;
    constexpr int kWindowMs = 20;
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    LARGE_INTEGER q_prev{};
    QueryPerformanceCounter(&q_prev);
    _mm_lfence();
    std::uint64_t t_prev = __rdtsc();

    long double ratios[kWindows]{};
    for (int i = 0; i < kWindows; ++i) {
        LARGE_INTEGER target{};
        target.QuadPart = q_prev.QuadPart + f.QuadPart * kWindowMs / 1000;
        LARGE_INTEGER q_cur{};
        do {
            QueryPerformanceCounter(&q_cur);
        } while (q_cur.QuadPart < target.QuadPart);
        _mm_lfence();
        unsigned aux = 0;
        const std::uint64_t t_cur = __rdtscp(&aux);
        const long double dt = static_cast<long double>(q_cur.QuadPart - q_prev.QuadPart) /
                               static_cast<long double>(f.QuadPart);
        ratios[i] = static_cast<long double>(t_cur - t_prev) / dt;
        q_prev = q_cur;
        t_prev = t_cur;
    }
    long double lo = ratios[0], hi = ratios[0], sum = 0;
    for (const auto r : ratios) {
        lo = r < lo ? r : lo;
        hi = r > hi ? r : hi;
        sum += r;
    }
    const long double mean = sum / kWindows;
    Drift d{};
    d.min_ratio = static_cast<double>(lo);
    d.max_ratio = static_cast<double>(hi);
    d.ppm = static_cast<double>((hi - lo) / mean * 1e6L);
    return d;
}

std::string wide_to_utf8(const wchar_t* w) {
    const int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1) return {};
    std::string out(static_cast<std::size_t>(need - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), need, nullptr, nullptr);
    return out;
}

std::string power_plan_guid() {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes", 0,
                      KEY_READ, &key) != ERROR_SUCCESS) {
        return {};
    }
    wchar_t buf[64]{};
    DWORD size = sizeof(buf);
    DWORD type = 0;
    const LONG rc = RegQueryValueExW(key, L"ActivePowerScheme", nullptr, &type,
                                     reinterpret_cast<LPBYTE>(buf), &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && type == REG_SZ ? wide_to_utf8(buf) : std::string{};
}

std::string os_version() {
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto fn = reinterpret_cast<RtlGetVersionFn>(
        reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
    RTL_OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (fn == nullptr || fn(&vi) != 0) return "unknown";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%lu.%lu.%lu", vi.dwMajorVersion, vi.dwMinorVersion,
                  vi.dwBuildNumber);
    return buf;
}

std::string iso_now() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04u-%02u-%02uT%02u:%02u:%02uZ", st.wYear, st.wMonth,
                  st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

void print_stats(const char* name, const Stats& s, double resolution_ns) {
    std::fprintf(stderr,
                 "%-14s median %8.2f ns  p10 %8.2f  p90 %8.2f  min %8.2f  max %8.2f  zeros %llu "
                 " resolution %.3f ns\n",
                 name, s.median_ns, s.p10_ns, s.p90_ns, s.min_ns, s.max_ns,
                 static_cast<unsigned long long>(s.zeros), resolution_ns);
}

}  // namespace

int main() {
    constexpr std::size_t kSamples = 10000;
    constexpr int kRuns = 3;

    const Cpu cpu = read_cpu();
    const Smbios smbios = read_smbios();
    const bool guest = cpu.hypervisor && looks_like_guest(smbios.manufacturer, smbios.product);
    const char* virtualization = !cpu.hypervisor ? "none" : (guest ? "guest" : "host_hypervisor");
    const bool baseline_trusted = !guest;
    LARGE_INTEGER qpf{};
    QueryPerformanceFrequency(&qpf);
    const double qpc_hz = static_cast<double>(qpf.QuadPart);

    const double cpuid_hz = tsc_hz_from_cpuid();
    const double measured_hz = calibrate_tsc_hz();
    const bool cpuid_agrees =
        cpuid_hz > 0 && std::abs(cpuid_hz - measured_hz) / measured_hz < 0.01;
    const double tsc_hz = cpuid_agrees ? cpuid_hz : measured_hz;
    const char* tsc_hz_source = cpuid_agrees ? "cpuid.15h" : "calibrated against qpc";
    const Drift drift = measure_drift();

    struct Run {
        Stats chrono{}, tsc{};
    };
    Run runs[kRuns];
    std::vector<double> chrono_medians, tsc_medians;

    // One discarded warm-up pass: the first cells are cold.
    sample_tsc(1000);
    sample_chrono(1000);

    for (int r = 0; r < kRuns; ++r) {
        runs[r].chrono = summarize(sample_chrono(kSamples), 1e9);   // nanoseconds already
        runs[r].tsc = summarize(sample_tsc(kSamples), tsc_hz);
        chrono_medians.push_back(runs[r].chrono.median_ns);
        tsc_medians.push_back(runs[r].tsc.median_ns);
        std::fprintf(stderr, "run %d\n", r + 1);
        print_stats("  steady_clock", runs[r].chrono, 1e9 / qpc_hz);
        print_stats("  tsc", runs[r].tsc, 1e9 / tsc_hz);
    }

    std::sort(chrono_medians.begin(), chrono_medians.end());
    std::sort(tsc_medians.begin(), tsc_medians.end());
    const double chrono_median = chrono_medians[kRuns / 2];
    const double tsc_median = tsc_medians[kRuns / 2];
    std::uint64_t chrono_zeros = 0, chrono_total = 0;
    for (const auto& r : runs) {
        chrono_zeros += r.chrono.zeros;
        chrono_total += kSamples;
    }
    const double chrono_zero_fraction =
        static_cast<double>(chrono_zeros) / static_cast<double>(chrono_total);
    // Two consecutive reads inside one 100 ns tick read 0: the floor is below the
    // resolution, not zero. A ratio against it would be a fabricated number.
    const bool chrono_floor_measurable = chrono_zero_fraction < 0.5;
    const bool tsc_usable = cpu.invariant_tsc && cpu.rdtscp && tsc_median < 200.0;
    const char* clock_source = tsc_usable ? "tsc" : "qpc";

    std::fprintf(stderr, "\ncpu          %s %s family %u model %u stepping %u\n", cpu.vendor,
                 cpu.brand, cpu.family, cpu.model, cpu.stepping);
    std::fprintf(stderr, "invariant    %s  rdtscp %s  hypervisor %s (%s)\n",
                 cpu.invariant_tsc ? "yes" : "no", cpu.rdtscp ? "yes" : "no",
                 cpu.hypervisor ? "yes" : "no",
                 cpu.hypervisor ? cpu.hypervisor_vendor : "n/a");
    std::fprintf(stderr, "smbios       %s / %s -> virtualization=%s\n",
                 smbios.manufacturer.c_str(), smbios.product.c_str(), virtualization);
    std::fprintf(stderr, "tsc_hz       %.0f (%s), measured %.0f\n", tsc_hz, tsc_hz_source,
                 measured_hz);
    std::fprintf(stderr, "drift        %.1f ppm over 200 ms against qpc (%.0f Hz)\n", drift.ppm,
                 qpc_hz);
    std::fprintf(stderr, "verdict      clock_source=%s tsc_usable=%s\n", clock_source,
                 tsc_usable ? "true" : "false");

    std::printf("{\n");
    std::printf("  \"schema\": \"patick/clock-floor/1\",\n");
    std::printf("  \"date\": \"%s\",\n", iso_now().c_str());
    std::printf("  \"machine\": {\n");
    std::printf("    \"os\": \"Windows\",\n");
    std::printf("    \"os_version\": \"%s\",\n", os_version().c_str());
    std::printf("    \"arch\": \"x86_64\",\n");
    std::printf("    \"cpu_vendor\": \"%s\",\n", json_escape(cpu.vendor).c_str());
    std::printf("    \"cpu_brand\": \"%s\",\n", json_escape(cpu.brand).c_str());
    std::printf("    \"cpu_family\": %u,\n", cpu.family);
    std::printf("    \"cpu_model\": %u,\n", cpu.model);
    std::printf("    \"cpu_stepping\": %u,\n", cpu.stepping);
    std::printf("    \"logical_cpus\": %u,\n", cpu.logical);
    std::printf("    \"hypervisor\": %s,\n", cpu.hypervisor ? "true" : "false");
    std::printf("    \"hypervisor_vendor\": \"%s\",\n",
                cpu.hypervisor ? json_escape(cpu.hypervisor_vendor).c_str() : "");
    std::printf("    \"virtualization\": \"%s\",\n", virtualization);
    std::printf("    \"system_manufacturer\": \"%s\",\n",
                json_escape(smbios.manufacturer).c_str());
    std::printf("    \"system_product\": \"%s\",\n", json_escape(smbios.product).c_str());
    std::printf("    \"bios_vendor\": \"%s\",\n", json_escape(smbios.bios_vendor).c_str());
    std::printf("    \"invariant_tsc\": %s,\n", cpu.invariant_tsc ? "true" : "false");
    std::printf("    \"rdtscp\": %s,\n", cpu.rdtscp ? "true" : "false");
    std::printf("    \"clock_source\": \"%s\",\n", clock_source);
    std::printf("    \"tsc_hz\": %.0f,\n", tsc_hz);
    std::printf("    \"tsc_hz_source\": \"%s\",\n", tsc_hz_source);
    std::printf("    \"tsc_hz_measured\": %.0f,\n", measured_hz);
    std::printf("    \"qpc_frequency_hz\": %.0f,\n", qpc_hz);
    std::printf("    \"power_plan_guid\": \"%s\",\n", power_plan_guid().c_str());
    std::printf("    \"clocksource\": null,\n");
    std::printf("    \"governor\": null,\n");
    std::printf("    \"linux_fields_note\": \"clocksource and governor are Linux-only; on Windows "
                "the equivalents are the QPC source and the power plan GUID\"\n");
    std::printf("  },\n");
    std::printf("  \"method\": {\n");
    std::printf("    \"samples_per_run\": %zu,\n", kSamples);
    std::printf("    \"runs\": %d,\n", kRuns);
    std::printf("    \"warmup_pairs\": 1000,\n");
    std::printf("    \"tsc_pair\": \"lfence; rdtsc ... rdtscp; lfence\",\n");
    std::printf("    \"chrono_pair\": \"steady_clock::now() twice\",\n");
    std::printf("    \"timer_overhead_subtracted\": false,\n");
    std::printf("    \"drift_window_ms\": 200,\n");
    std::printf("    \"drift_windows\": 10\n");
    std::printf("  },\n");
    std::printf("  \"runs\": [\n");
    for (int r = 0; r < kRuns; ++r) {
        std::printf("    {\"run\": %d, \"chrono\": {\"min_ns\": %.2f, \"p10_ns\": %.2f, "
                    "\"median_ns\": %.2f, \"p90_ns\": %.2f, \"max_ns\": %.2f, \"mean_ns\": "
                    "%.2f, \"zeros\": %llu}, \"tsc\": {\"min_ns\": %.2f, \"p10_ns\": %.2f, "
                    "\"median_ns\": %.2f, \"p90_ns\": %.2f, \"max_ns\": %.2f, \"mean_ns\": "
                    "%.2f, \"zeros\": %llu}}%s\n",
                    r + 1, runs[r].chrono.min_ns, runs[r].chrono.p10_ns, runs[r].chrono.median_ns,
                    runs[r].chrono.p90_ns, runs[r].chrono.max_ns, runs[r].chrono.mean_ns,
                    static_cast<unsigned long long>(runs[r].chrono.zeros), runs[r].tsc.min_ns,
                    runs[r].tsc.p10_ns, runs[r].tsc.median_ns, runs[r].tsc.p90_ns,
                    runs[r].tsc.max_ns, runs[r].tsc.mean_ns,
                    static_cast<unsigned long long>(runs[r].tsc.zeros),
                    r + 1 == kRuns ? "" : ",");
    }
    std::printf("  ],\n");
    std::printf("  \"summary\": {\n");
    std::printf("    \"chrono_median_ns\": %.2f,\n", chrono_median);
    std::printf("    \"tsc_median_ns\": %.2f,\n", tsc_median);
    if (chrono_floor_measurable) {
        std::printf("    \"ratio\": %.3f,\n", chrono_median / tsc_median);
    } else {
        std::printf("    \"ratio\": null,\n");
    }
    std::printf("    \"chrono_zero_fraction\": %.3f,\n", chrono_zero_fraction);
    std::printf("    \"chrono_floor_measurable\": %s,\n",
                chrono_floor_measurable ? "true" : "false");
    std::printf("    \"chrono_floor_note\": \"steady_clock reads in %.0f ns steps; %.0f%% of "
                "consecutive pairs read 0, so the floor is below the resolution and the ratio "
                "is not a measurement\",\n",
                qpc_hz > 0 ? 1e9 / qpc_hz : 0.0, chrono_zero_fraction * 100.0);
    std::printf("    \"tsc_drift_ppm\": %.1f,\n", drift.ppm);
    std::printf("    \"drift_check\": \"unknown_or_same_source\",\n");
    std::printf("    \"drift_note\": \"on Windows 8+ QPC is TSC-based when the TSC is invariant, "
                "so this drift can be tautological; it is not evidence of an independent "
                "reference\",\n");
    std::printf("    \"baseline_trusted\": %s,\n", baseline_trusted ? "true" : "false");
    std::printf("    \"baseline_note\": \"%s\",\n",
                guest
                    ? "SMBIOS identifies a virtual machine: a baseline captured here is not "
                      "comparable with bare metal (hard fingerprint field)"
                    : "SMBIOS identifies physical hardware; the hypervisor bit comes from the "
                      "host (VBS/Hyper-V), so the baseline is usable on this machine");
    std::printf("    \"tsc_usable\": %s,\n", tsc_usable ? "true" : "false");
    std::printf("    \"tsc_usable_rule\": \"invariant tsc and rdtscp and median pair below 200 "
                "ns\"\n");
    std::printf("  }\n");
    std::printf("}\n");
    return 0;
}
