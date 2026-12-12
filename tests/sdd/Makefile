# Builds and runs the unified QuantaTissu SDD suite (modeled on quanta_glia/tests/sdd/Makefile).
#
#   make          build bin/sorrel_test
#   make test     build and run all logical cards
#   make clean

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O1 -Wall -Wextra -I../../tissdb -Icpp/util -Icards
LDFLAGS  ?= -lpthread
EXT      ?=

ifeq ($(OS),Windows_NT)
  EXT = .exe
  LDFLAGS += -lws2_32
endif

BIN_DIR = bin
TARGET  = $(BIN_DIR)/sorrel_test$(EXT)

CARD_SRCS = \
	cards/TissuAppClass.cpp \
	cards/SystemClass.cpp \
	cards/TissDBClass.cpp \
	cards/TissQLClass.cpp \
	cards/RestrictionsClass.cpp \
	cards/WebPlatformClass.cpp

TISSDB_SRCS = \
	../../tissdb/common/binary_stream_buffer.cpp \
	../../tissdb/common/checksum.cpp \
	../../tissdb/common/document.cpp \
	../../tissdb/common/ntriples.cpp \
	../../tissdb/common/rdf.cpp \
	../../tissdb/common/schema_validator.cpp \
	../../tissdb/common/serialization.cpp \
	../../tissdb/crypto/kms.cpp \
	../../tissdb/json/json.cpp \
	../../tissdb/query/executor.cpp \
	../../tissdb/query/executor_common.cpp \
	../../tissdb/query/executor_delete.cpp \
	../../tissdb/query/executor_insert.cpp \
	../../tissdb/query/executor_select.cpp \
	../../tissdb/query/executor_sparql.cpp \
	../../tissdb/query/executor_update.cpp \
	../../tissdb/query/join_algorithms.cpp \
	../../tissdb/query/parser.cpp \
	../../tissdb/query/sparql_parser.cpp \
	../../tissdb/storage/collection.cpp \
	../../tissdb/storage/database_manager.cpp \
	../../tissdb/storage/indexer.cpp \
	../../tissdb/storage/lsm_tree.cpp \
	../../tissdb/storage/memtable.cpp \
	../../tissdb/storage/native_b_tree.cpp \
	../../tissdb/storage/sstable.cpp \
	../../tissdb/storage/transaction_manager.cpp \
	../../tissdb/storage/triple_store.cpp \
	../../tissdb/storage/wal.cpp

all: $(TARGET)

$(TARGET): $(CARD_SRCS) $(TISSDB_SRCS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $^ $(LDFLAGS) -o $@

test: all
	@./$(TARGET)

list: all
	@./$(TARGET) --list

clean:
	rm -rf $(BIN_DIR)

.PHONY: all test list clean
