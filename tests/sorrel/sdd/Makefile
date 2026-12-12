# Builds the SORREL SDD card runner and every verification card recursively.
#
#   make                                 compile card_runner and all cards/**/*.cpp
#   make run                             compile and run against facts/environment.facts
#   make run FACTS=facts/web_platform.facts
#   make list                            list all discovered cards
#   make clean

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O1 -Wall -Wextra -I../cpp/util -I../../sdd/cpp/util
EXT      ?=

ifeq ($(OS),Windows_NT)
  EXT = .exe
endif

UTIL_SRCS     := ../cpp/util/string_utils.cpp
CARD_SOURCES  := $(wildcard cards/*.cpp) $(wildcard cards/*/*.cpp)
CARD_BINARIES := $(patsubst %.cpp,%$(EXT),$(CARD_SOURCES))
FACTS         ?= facts/environment.facts

all: card_runner$(EXT) $(CARD_BINARIES)

card_runner$(EXT): card_runner.cpp $(UTIL_SRCS)
	$(CXX) $(CXXFLAGS) $^ -o $@

cards/%$(EXT): cards/%.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

run: all
	./card_runner$(EXT) $(FACTS)

list: card_runner$(EXT)
	./card_runner$(EXT) --list

clean:
	rm -f card_runner$(EXT) $(CARD_BINARIES)

.PHONY: all run list clean
