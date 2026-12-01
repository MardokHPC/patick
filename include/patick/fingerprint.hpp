#pragma once
// The machine fingerprint: what one measurement is allowed to be reused on.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace patick {

enum class virtualization { none, guest, host_hypervisor };

inline const char* virtualization_name(virtualization record) noexcept {
    switch (record) {
        case virtualization::none: return "none";
        case virtualization::guest: return "guest";
        case virtualization::host_hypervisor: return "host_hypervisor";
    }
    return "none";
}

inline bool virtualization_from_name(std::string_view name, virtualization& out) noexcept {
    if (name == "none") {
        out = virtualization::none;
        return true;
    }
    if (name == "guest") {
        out = virtualization::guest;
        return true;
    }
    if (name == "host_hypervisor") {
        out = virtualization::host_hypervisor;
        return true;
    }
    return false;
}

namespace detail {

inline char lowered(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
}

inline bool contains_lowered(std::string_view text, std::string_view needle) noexcept {
    if (needle.size() > text.size()) return false;
    for (std::size_t start = 0; start + needle.size() <= text.size(); ++start) {
        std::size_t i = 0;
        while (i < needle.size() && lowered(text[start + i]) == needle[i]) ++i;
        if (i == needle.size()) return true;
    }
    return false;
}

}  // namespace detail

/// SMBIOS names the guest; the CPUID bit only says a hypervisor exists, and aarch64 has none.
inline virtualization classify_virtualization(bool hypervisor, std::string_view system_manufacturer,
                                              std::string_view system_product) noexcept {
    static constexpr std::string_view marks[] = {
        "vmware",         "virtualbox",     "vbox",           "qemu",          "kvm",
        "xen",            "virtual machine", "amazon ec2",    "google compute", "openstack",
        "bochs",          "parallels",      "innotek",        "cloud",         "wsl"};
    // A marker is proof even without the CPUID bit: aarch64 has no CPUID to ask.
    for (const std::string_view mark : marks) {
        if (detail::contains_lowered(system_manufacturer, mark) ||
            detail::contains_lowered(system_product, mark)) {
            return virtualization::guest;
        }
    }
    return hypervisor ? virtualization::host_hypervisor : virtualization::none;
}

struct fingerprint {
    struct hard_fields {
        std::string cpu_vendor;
        unsigned cpu_family = 0;
        unsigned cpu_model = 0;
        unsigned cpu_stepping = 0;
        std::string arch;          // "x86_64" | "aarch64"
        std::string os;            // "Windows" | "Linux"
        std::string clock_source;  // "tsc" | "qpc" | "monotonic" | "cntvct" | "none"
        std::uint64_t tsc_hz = 0;  // 0 when the selected clock is not the TSC
        virtualization virt = virtualization::none;

        friend bool operator==(const hard_fields&, const hard_fields&) = default;
    } hard;

    struct soft_fields {
        unsigned logical_cpus = 0;
        unsigned physical_cores = 0;
        std::string os_version;
        std::string scaling_driver;
        std::string governor;
        std::string reference_source;
        bool hypervisor = false;
        std::string hypervisor_vendor;
        std::string affinity;         // empty = unknown
        std::string priority;         // empty = unknown
        std::string power_plan_guid;  // Windows, empty elsewhere
        std::uint64_t reference_hz = 0;
        std::string drift_check;      // independent | same_source | unknown_or_same_source | not_applicable
        double tsc_drift_ppm = -1.0;  // < 0 = not measured
        std::uint64_t involuntary_context_switches = UINT64_MAX;  // max = unknown
        double cpu_time_ratio = -1.0;                             // < 0 = unknown

        friend bool operator==(const soft_fields&, const soft_fields&) = default;
    } soft;

    friend bool operator==(const fingerprint&, const fingerprint&) = default;
};

}  // namespace patick
