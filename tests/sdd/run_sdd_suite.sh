#!/bin/bash
set -e
cd "$(dirname "$0")"

# 1. Build and run the unified application SDD suite (tests/sdd)
make test

# 2. Build and run the SORREL decorator card runner suite (tests/sorrel/sdd)
make -C ../sorrel/sdd run FACTS=facts/environment.facts

echo "SDD SUITE PASSED"
