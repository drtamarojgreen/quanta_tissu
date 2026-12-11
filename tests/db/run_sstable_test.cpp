#include "test_framework.h"

// Include only the sstable test file
#include "test_sstable.cpp"

int main() {
    const int failures = TestFramework::run_all_tests();
    return failures == 0 ? 0 : 1;
}
