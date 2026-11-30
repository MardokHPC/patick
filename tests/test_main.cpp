// 77 is ctest's SKIP_RETURN_CODE: hardware could not run the test, so do not report a pass.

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
