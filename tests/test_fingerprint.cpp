// Fingerprint: the virtualization rule from the hypervisor bit and SMBIOS, its marker
// list, and the vocabulary the report reads back.

#include <gtest/gtest.h>

#include <patick/fingerprint.hpp>

#include <cstdint>

namespace {

patick::virtualization classify(bool hypervisor, const char* manufacturer, const char* product) {
    return patick::classify_virtualization(hypervisor, manufacturer, product);
}

constexpr patick::virtualization kNone = patick::virtualization::none;
constexpr patick::virtualization kGuest = patick::virtualization::guest;
constexpr patick::virtualization kHost = patick::virtualization::host_hypervisor;

}  // namespace

TEST(Virtualization, NoHypervisorBitIsNoneEvenUnderAVirtualMachineName) {
    // A marker is proof on its own: aarch64 cannot answer the CPUID question at all.
    EXPECT_EQ(classify(false, "VMware, Inc.", "VMware Virtual Platform"), kGuest);
    EXPECT_EQ(classify(false, "", ""), kNone);
}

TEST(Virtualization, AHypervisorWithNoGuestMarkerIsTheHostHypervisor) {
    // What a Hyper-V guest reports in SMBIOS: the literal placeholder strings.
    EXPECT_EQ(classify(true, "System manufacturer", "System Product Name"), kHost);
    EXPECT_EQ(classify(true, "Dell Inc.", "PowerEdge R750"), kHost);
    EXPECT_EQ(classify(true, "", ""), kHost);
}

TEST(Virtualization, EveryGuestFamilyIsRecognised) {
    EXPECT_EQ(classify(true, "VMware, Inc.", "VMware Virtual Platform"), kGuest);
    EXPECT_EQ(classify(true, "innotek GmbH", "VirtualBox"), kGuest);
    EXPECT_EQ(classify(true, "", "vbox"), kGuest);
    EXPECT_EQ(classify(true, "QEMU", "Standard PC (i440FX + PIIX, 1996)"), kGuest);
    EXPECT_EQ(classify(true, "Red Hat", "KVM"), kGuest);
    EXPECT_EQ(classify(true, "Xen", "HVM domU"), kGuest);
    EXPECT_EQ(classify(true, "Microsoft Corporation", "Virtual Machine"), kGuest);
    EXPECT_EQ(classify(true, "Amazon EC2", "x1.32xlarge"), kGuest);
    EXPECT_EQ(classify(true, "Google", "Google Compute Engine"), kGuest);
    EXPECT_EQ(classify(true, "OpenStack Foundation", "OpenStack Nova"), kGuest);
    EXPECT_EQ(classify(true, "Bochs", ""), kGuest);
    EXPECT_EQ(classify(true, "Parallels Software International Inc.", "Parallels Virtual Platform"),
              kGuest);
    EXPECT_EQ(classify(true, "Acme Cloud", ""), kGuest);
}

TEST(Virtualization, MarkerMatchingIgnoresCase) {
    EXPECT_EQ(classify(true, "VMWARE, INC.", ""), kGuest);
    EXPECT_EQ(classify(true, "", "vmware virtual platform"), kGuest);
    EXPECT_EQ(classify(true, "VBox", ""), kGuest);
    EXPECT_EQ(classify(true, "GOOGLE", "google compute engine"), kGuest);
}

TEST(Virtualization, WslIsAGuestWithOrWithoutTheBit) {
    EXPECT_EQ(classify(true, "", "WSL"), kGuest);
    EXPECT_EQ(classify(false, "", "WSL"), kGuest);
    EXPECT_EQ(classify(false, "", "wsl"), kGuest);
}

TEST(Virtualization, TheNamesAreTheSchemaVocabulary) {
    EXPECT_STREQ(patick::virtualization_name(kNone), "none");
    EXPECT_STREQ(patick::virtualization_name(kGuest), "guest");
    EXPECT_STREQ(patick::virtualization_name(kHost), "host_hypervisor");

    const patick::virtualization records[] = {kNone, kGuest, kHost};
    for (const patick::virtualization record : records) {
        patick::virtualization parsed = kNone;
        ASSERT_TRUE(patick::virtualization_from_name(patick::virtualization_name(record), parsed));
        EXPECT_EQ(parsed, record);
    }

    patick::virtualization ignored = kNone;
    EXPECT_FALSE(patick::virtualization_from_name("", ignored));
    EXPECT_FALSE(patick::virtualization_from_name("GUEST", ignored)) << "the vocabulary is exact";
    EXPECT_FALSE(patick::virtualization_from_name("guest ", ignored));
}

TEST(Fingerprint, TheDefaultsSayNothingWasMeasured) {
    const patick::fingerprint record;
    EXPECT_EQ(record.hard.tsc_hz, 0ull);
    EXPECT_EQ(record.hard.virt, kNone);
    EXPECT_EQ(record.soft.logical_cpus, 0u);
    EXPECT_EQ(record.soft.tsc_drift_ppm, -1.0);
    EXPECT_EQ(record.soft.involuntary_context_switches, UINT64_MAX);
    EXPECT_EQ(record.soft.cpu_time_ratio, -1.0);
}
