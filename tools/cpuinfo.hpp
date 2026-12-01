#pragma once
// The CPU identity in the fingerprint's terms: CPUID on x86, /proc/cpuinfo on aarch64.

#include <charconv>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

#include <patick/tsc.hpp>

namespace patick::tools {

struct cpu_identity {
    std::string vendor;
    unsigned family = 0;
    unsigned model = 0;
    unsigned stepping = 0;

    friend bool operator==(const cpu_identity&, const cpu_identity&) = default;
};

#if PATICK_ARCH_X86_64
/// CPUID leaves 0 and 1: the 12-byte vendor string and family/model/stepping.
inline cpu_identity cpu_identity_from_cpuid() noexcept {
    cpu_identity identity;
    const cpuid_result vendor_leaf = cpuid(0, 0);
    if (vendor_leaf.ebx == 0 && vendor_leaf.edx == 0 && vendor_leaf.ecx == 0) return identity;
    char vendor[13] = {};
    std::memcpy(vendor + 0, &vendor_leaf.ebx, 4);
    std::memcpy(vendor + 4, &vendor_leaf.edx, 4);
    std::memcpy(vendor + 8, &vendor_leaf.ecx, 4);
    identity.vendor = vendor;

    const cpuid_result leaf = cpuid(1, 0);
    if (leaf.eax == 0) return identity;
    const unsigned base_family = (leaf.eax >> 8) & 0xFu;
    const unsigned base_model = (leaf.eax >> 4) & 0xFu;
    identity.stepping = leaf.eax & 0xFu;
    identity.family = base_family == 0xFu ? base_family + ((leaf.eax >> 20) & 0xFFu) : base_family;
    identity.model = (base_family == 0x6u || base_family == 0xFu)
                         ? base_model + (((leaf.eax >> 16) & 0xFu) << 4)
                         : base_model;
    return identity;
}
#endif

namespace detail {

inline std::string_view trimmed(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

// The kernel prints 0x41 and 0xd0c in hex, and CPU revision as a decimal.
inline unsigned cpuinfo_number(std::string_view value) noexcept {
    int base = 10;
    if (value.size() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
        base = 16;
        value.remove_prefix(2);
    }
    unsigned parsed = 0;
    const std::from_chars_result result =
        std::from_chars(value.data(), value.data() + value.size(), parsed, base);
    return result.ec == std::errc{} ? parsed : 0;
}

inline std::string arm_vendor(unsigned implementer) {
    switch (implementer) {
        case 0x41: return "ARM";
        case 0x42: return "Broadcom";
        case 0x43: return "Cavium";
        case 0x44: return "DEC";
        case 0x46: return "Fujitsu";
        case 0x48: return "HiSilicon";
        case 0x49: return "Infineon";
        case 0x4e: return "NVIDIA";
        case 0x50: return "AppliedMicro";
        case 0x51: return "Qualcomm";
        case 0x53: return "Samsung";
        case 0x61: return "Apple";
        case 0xc0: return "Ampere";
        default: break;
    }
    // An unknown implementer keeps its number, so the field stays stable and still differs.
    static constexpr char digits[] = "0123456789abcdef";
    std::string vendor = "0x";
    vendor.push_back(digits[(implementer >> 4) & 0xFu]);
    vendor.push_back(digits[implementer & 0xFu]);
    return vendor;
}

}  // namespace detail

/// aarch64 has no CPUID: CPU implementer, part and revision name the core.
inline cpu_identity cpu_identity_from_proc_cpuinfo(std::string_view text) {
    cpu_identity identity;
    std::string_view implementer_text;
    unsigned part = 0;
    unsigned revision = 0;
    bool have_implementer = false;
    bool have_part = false;
    bool have_revision = false;

    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string_view line =
            text.substr(start, end == std::string_view::npos ? text.size() - start : end - start);
        start = end == std::string_view::npos ? text.size() : end + 1;
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view key = detail::trimmed(line.substr(0, colon));
        std::string_view value = line.substr(colon + 1);
        if (!value.empty() && value.back() == '\r') value.remove_suffix(1);
        value = detail::trimmed(value);
        if (!have_implementer && key == "CPU implementer") {
            implementer_text = value;
            have_implementer = true;
        } else if (!have_part && key == "CPU part") {
            part = detail::cpuinfo_number(value);
            have_part = true;
        } else if (!have_revision && key == "CPU revision") {
            revision = detail::cpuinfo_number(value);
            have_revision = true;
        }
    }
    if (!have_implementer) return identity;

    const unsigned implementer = detail::cpuinfo_number(implementer_text);
    identity.vendor = detail::arm_vendor(implementer);
    identity.family = implementer;
    identity.model = part;
    identity.stepping = revision;
    return identity;
}

}  // namespace patick::tools
