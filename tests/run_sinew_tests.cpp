#include "db/test_framework.h"

// Tissu Sinew Client Library Tests
#include "test_tissu_sinew.cpp"

int main() {
    const int failures = TestFramework::run_all_tests();
    return failures == 0 ? 0 : 1;
}
