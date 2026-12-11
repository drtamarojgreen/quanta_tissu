// Entry point for HTTP-level tests that need a running TissDB server
// (see the test-http target in tissdb/Makefile).
#include "test_framework.h"
#include "test_bdd_crud.cpp"

int main() {
    return TestFramework::run_all_tests() == 0 ? 0 : 1;
}
