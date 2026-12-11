# TissDB Makefile
# Uses user-provided g++ command and builds in the build/ directory

CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -g -march=native -I. -I../quanta_tissu/tisslm/program -I..
LDFLAGS = -latomic -lpthread

BUILD_DIR = build
TARGET = $(BUILD_DIR)/tissdb
TEST_TARGET = $(BUILD_DIR)/test_tissdb

# Source files for the main binary
SRCS = main.cpp \
       api/http_server.cpp \
       audit/audit_logger.cpp \
       auth/rbac.cpp \
       auth/token_manager.cpp \
       common/binary_stream_buffer.cpp \
       common/checksum.cpp \
       common/document.cpp \
       common/ntriples.cpp \
       common/rdf.cpp \
       common/schema_validator.cpp \
       common/serialization.cpp \
       crypto/kms.cpp \
       json/json.cpp \
       query/executor.cpp \
       query/executor_common.cpp \
       query/executor_delete.cpp \
       query/executor_insert.cpp \
       query/executor_select.cpp \
       query/executor_sparql.cpp \
       query/executor_update.cpp \
       query/join_algorithms.cpp \
       query/parser.cpp \
       query/sparql_parser.cpp \
       storage/collection.cpp \
       storage/database_manager.cpp \
       storage/indexer.cpp \
       storage/lsm_tree.cpp \
       storage/memtable.cpp \
       storage/native_b_tree.cpp \
       storage/sstable.cpp \
       storage/transaction_manager.cpp \
       storage/triple_store.cpp \
       storage/wal.cpp \
       ../quanta_tissu/tisslm/program/ddl_parser.cpp \
       ../quanta_tissu/tisslm/program/schema_manager.cpp \
       ../quanta_tissu/tisslm/program/tissu_sinew.cpp \
       ../tests/db/http_client.cpp

# Filter out main components to build the test suite
TEST_SRCS = $(filter-out main.cpp api/http_server.cpp, $(SRCS)) \
	../quanta_tissu/tisslm/program/db/http_client.cpp \
	../quanta_tissu/tisslm/program/db/tissdb_client.cpp \
	../tests/db/test_main.cpp

# Default target
all: $(TARGET)

# Build the main database binary
$(TARGET): $(SRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(SRCS) $(LDFLAGS) -o $(TARGET)

# Run the database
run: all
	./$(TARGET)

# Build and run tests. Tests create data directories (and a wal.log) in their
# working directory, so each run starts in a fresh directory; otherwise data left
# by a previous run is recovered and changes the results.
TEST_RUN_DIR = $(BUILD_DIR)/test_run

test: $(TEST_TARGET)
	rm -rf $(TEST_RUN_DIR)
	mkdir -p $(TEST_RUN_DIR)
	cd $(TEST_RUN_DIR) && ../test_tissdb

$(TEST_TARGET): $(TEST_SRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(TEST_SRCS) $(LDFLAGS) -o $(TEST_TARGET)

# HTTP-level tests (tests/db/http_test_main.cpp) against a throwaway server on
# TEST_HTTP_PORT with a temporary data directory.
HTTP_TEST_TARGET = $(BUILD_DIR)/test_http
TEST_HTTP_PORT ?= 19876

$(HTTP_TEST_TARGET): ../tests/db/http_test_main.cpp ../tests/db/test_bdd_crud.cpp ../tests/db/http_client.cpp
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) ../tests/db/http_test_main.cpp ../tests/db/http_client.cpp $(LDFLAGS) -o $@

test-http: $(TARGET) $(HTTP_TEST_TARGET)
	@dir=$$(mktemp -d) || exit 1; \
	(cd "$$dir" && exec $(CURDIR)/$(TARGET) --port $(TEST_HTTP_PORT) --data-dir "$$dir/data" > "$$dir/server.log" 2>&1) & pid=$$!; \
	for i in $$(seq 1 50); do grep -q "started successfully" "$$dir/server.log" && break; sleep 0.2; done; \
	status=0; TISSDB_TEST_PORT=$(TEST_HTTP_PORT) ./$(HTTP_TEST_TARGET) || status=$$?; \
	kill $$pid; wait $$pid 2>/dev/null; rm -rf -- "$${dir:?}"; exit $$status

# Clean the build directory
clean:
	rm -rf $(BUILD_DIR)

.PHONY: all clean run test test-http analysis

# Analysis rule
ANALYSIS_SRCS = analysis/ACID_analysis.cpp \
                analysis/relational_analysis.cpp \
                analysis/schema_analysis.cpp \
                analysis/transaction_analysis.cpp
ANALYSIS_TARGETS = $(patsubst analysis/%.cpp, $(BUILD_DIR)/%, $(ANALYSIS_SRCS))

analysis: $(ANALYSIS_TARGETS)
	@echo "\n\n--- Running TissDB Analysis ---"
	@for target in $(ANALYSIS_TARGETS); do ./$$target; done
	@echo "\n--- Analysis Complete ---\n"

$(BUILD_DIR)/%: analysis/%.cpp
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@
