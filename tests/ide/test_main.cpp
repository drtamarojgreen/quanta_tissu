#include "../db/test_framework.h"

int main() {
    const int failures = TestFramework::run_all_tests();
    return failures == 0 ? 0 : 1;
}
