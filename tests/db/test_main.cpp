#include <cstdint>
#include "test_framework.h"

// Include individual test files here
#include "test_document.cpp"
#include "test_wal.cpp"

#include "test_memtable_extended.cpp"
#include "test_sstable.cpp"
#include "test_native_b_tree.cpp"
#include "test_indexer.cpp"
#include "test_collection.cpp"
#include "test_constraints.cpp"
#include "test_lsm_tree.cpp"
#include "test_parser.cpp"
#include "test_executor.cpp"
#include "test_serialization.cpp"
#include "test_json.cpp"
#include "test_transactions.cpp"
#include "test_stddev.cpp"
#include "test_query_executor.cpp"
#include "test_timestamp.cpp"
#include "test_rdf.cpp"
#include "test_sparql.cpp"
#include "test_query_regression.cpp"
#include "test_robustness.cpp"
#include "test_sql_features.cpp"

#include "test_tissdb_client.cpp"

// Tissu Sinew Client Library Tests
#include "../test_tissu_sinew.cpp"
#include "../test_tissu_client.cpp"

int main() {
    // Non-zero exit status when any test fails, so make/CI notice failures.
    return TestFramework::run_all_tests() == 0 ? 0 : 1;
}
