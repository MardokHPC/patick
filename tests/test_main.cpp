// Main for the host suite. Exit code 77 is ctest's SKIP_RETURN_CODE: a test that
// could not run on this hardware reports itself as skipped instead of writing a
// pass it did not measure. ctest still exits 0 on a skip — see the CI comment.

#include <gtest/gtest.h>

namespace patick_test {
bool hardware_skip = false;
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    const int rc = RUN_ALL_TESTS();
    if (rc == 0 && patick_test::hardware_skip) {
        return 77;
    }
    return rc;
}
