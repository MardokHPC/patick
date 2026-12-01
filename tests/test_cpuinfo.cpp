// The CPU identity: CPUID on x86, the parsed text of /proc/cpuinfo on aarch64.

#include <gtest/gtest.h>

#include "cpuinfo.hpp"

#include <cstdint>
#include <string>

namespace tools = patick::tools;

namespace {

// What a Graviton2 guest prints, tabs and all.
std::string graviton2_text() {
    return "processor\t: 0\n"
           "BogoMIPS\t: 243.75\n"
           "Features\t: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics\n"
           "CPU implementer\t: 0x41\n"
           "CPU architecture: 8\n"
           "CPU variant\t: 0x3\n"
           "CPU part\t: 0xd0c\n"
           "CPU revision\t: 0\n"
           "\n"
           "Hardware\t: Amazon EC2\n";
}

}  // namespace

TEST(CpuInfo, GravitonTwoIsArmWithItsPartAndRevision) {
    const tools::cpu_identity identity = tools::cpu_identity_from_proc_cpuinfo(graviton2_text());
    EXPECT_EQ(identity.vendor, "ARM");
    EXPECT_EQ(identity.family, 0x41u);
    EXPECT_EQ(identity.model, 0xd0cu);
    EXPECT_EQ(identity.stepping, 0u);
}

TEST(CpuInfo, GravitonThreeDiffersFromGravitonTwoInTheModel) {
    const tools::cpu_identity two = tools::cpu_identity_from_proc_cpuinfo(graviton2_text());
    const tools::cpu_identity three = tools::cpu_identity_from_proc_cpuinfo(
        "CPU implementer\t: 0x41\nCPU part\t: 0xd40\nCPU revision\t: 1\n");
    EXPECT_EQ(three.vendor, "ARM");
    EXPECT_EQ(three.model, 0xd40u);
    EXPECT_NE(three.model, two.model);
    EXPECT_EQ(three.stepping, 1u);
}

TEST(CpuInfo, AmpereAndAnUnknownImplementerKeepAPlausibleVendor) {
    const tools::cpu_identity ampere =
        tools::cpu_identity_from_proc_cpuinfo("CPU implementer\t: 0xc0\nCPU part\t: 0xac3\n");
    EXPECT_EQ(ampere.vendor, "Ampere");
    EXPECT_EQ(ampere.family, 0xc0u);
    EXPECT_EQ(ampere.model, 0xac3u);

    const tools::cpu_identity unknown =
        tools::cpu_identity_from_proc_cpuinfo("CPU implementer\t: 0x99\nCPU part\t: 0x1\n");
    EXPECT_EQ(unknown.vendor, "0x99");
    EXPECT_EQ(unknown.family, 0x99u);
}

TEST(CpuInfo, MissingKeysLeaveTheIdentityEmpty) {
    const tools::cpu_identity identity =
        tools::cpu_identity_from_proc_cpuinfo("processor\t: 0\nBogoMIPS\t: 243.75\n");
    EXPECT_TRUE(identity.vendor.empty());
    EXPECT_EQ(identity.family, 0u);
    EXPECT_EQ(identity.model, 0u);
    EXPECT_EQ(identity.stepping, 0u);

    EXPECT_TRUE(tools::cpu_identity_from_proc_cpuinfo("").vendor.empty());
}

TEST(CpuInfo, CRLFTabsAndAnUppercasePrefixAreTolerated) {
    const tools::cpu_identity identity = tools::cpu_identity_from_proc_cpuinfo(
        "CPU implementer\t:\t0X41  \r\nCPU part\t:  0xD0C\r\nCPU revision:\t0\r\n");
    EXPECT_EQ(identity.vendor, "ARM");
    EXPECT_EQ(identity.family, 0x41u);
    EXPECT_EQ(identity.model, 0xd0cu);
}

// CPU revision is printed in decimal even though implementer and part are hex.
TEST(CpuInfo, RevisionIsDecimalAndTakesTheFirstOccurrence) {
    const tools::cpu_identity identity = tools::cpu_identity_from_proc_cpuinfo(
        "CPU implementer\t: 0x41\nCPU part\t: 0xd0c\nCPU revision\t: 3\nCPU revision\t: 9\n");
    EXPECT_EQ(identity.stepping, 3u);
}

#if PATICK_ARCH_X86_64
TEST(CpuInfo, CpuidNamesAVendorAndAFamily) {
    const tools::cpu_identity identity = tools::cpu_identity_from_cpuid();
    EXPECT_EQ(identity.vendor.size(), 12u) << identity.vendor;
    EXPECT_NE(identity.family, 0u);
}
#endif
