# Builds the SDD card runner and every verification card, then runs them.
#
#   make            compile card_runner and cards/*.cpp
#   make run        compile, then run all cards against facts/web_platform.facts
#   make run FACTS=facts/other.facts
#   make clean
#
# card_runner only runs cards that are compiled, so always build with make.

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O1 -Wall -Wextra

CARD_SOURCES := $(wildcard cards/*.cpp)
CARD_BINARIES := $(CARD_SOURCES:.cpp=)
FACTS ?= facts/web_platform.facts

all: card_runner $(CARD_BINARIES)

card_runner: card_runner.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

cards/%: cards/%.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

run: all
	./card_runner $(FACTS)

clean:
	rm -f card_runner $(CARD_BINARIES)

.PHONY: all run clean
