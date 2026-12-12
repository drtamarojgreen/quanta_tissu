# SORREL SDD Technical Specification

This document describes the SORREL SDD test architecture used in QuantaTissu, structured after `drtamarojgreen/quanta_glia`.

## 1. Directory Structure

QuantaTissu maintains two complementary SDD layers:

```text
tests/
├── sdd/                        # Unified application SDD suite (direct C++ verification)
│   ├── Makefile                # Builds bin/sorrel_test linking TissDB + domain cards
│   ├── run_sdd_suite.sh        # Runs both tests/sdd and tests/sorrel/sdd suites
│   ├── sorrel_checkins.md      # Planned / active sips
│   ├── sorrel_checkouts.md     # Empirical checkout history (Artifacts/Measurement/Observation)
│   ├── cpp/util/
│   │   ├── fact_utils.h        # Sorrel::Sdd::Util::FactReader
│   │   └── shell_utils.h       # Cross-platform shell execution utility
│   ├── facts/
│   │   ├── environment.facts   # Environment numeric facts
│   │   ├── tissdb.facts        # TissDB & TissQL expected measurements
│   │   └── web_platform.facts  # Web platform & restrictions expectations
│   └── cards/
│       ├── TissuAppClass.cpp   # Unified card runner & bypass review
│       ├── SystemClass.{h,cpp}
│       ├── TissDBClass.{h,cpp}
│       ├── TissQLClass.{h,cpp}
│       ├── RestrictionsClass.{h,cpp}
│       └── WebPlatformClass.{h,cpp}
└── sorrel/
    ├── cpp/util/
    │   ├── string_utils.h      # Sorrel::Cpp::Util::trim, is_numeric
    │   └── string_utils.cpp
    └── sdd/                    # Decorator-driven SORREL card runner
        ├── README.md
        ├── Makefile
        ├── card_runner.cpp     # Recursive card discovery, preconditions, timestamped reports/
        ├── sorrel_checkins.md
        ├── sorrel_checkouts.md
        ├── facts/              # Situation-indexed .facts files
        └── cards/              # Compiled standalone card classes & subdirectories
```

## 2. Fact Files (`.facts`)

Fact files are grouped by **Situations** (`Situation: <name>`, defaulting to `Default`).

- **Levels:** `Is` (observed state), `Needs` (prerequisite; may also be satisfied by `Is`), `Results` (expected empirical measurement).
- **Numeric Evidence Rule:** `Results` facts and `@Results` decorators must use numeric measurements (scores, counts, byte sizes, exit codes)—never `true`/`false` or `pass`/`fail` strings.
- **Comments:** Lines starting with `#`.

## 3. Card Decorators (`.cpp`)

Logical cards in `tests/sorrel/sdd/cards/**/*.cpp` declare metadata via comment decorators:

- `// @Card: <name>` — starts a logical card block
- `// @Situation <name>` — selects fact situation (default: `Default`)
- `// @Is <key> == <value>` — precondition on system state
- `// @Needs <key> == <value>` — prerequisite check
- `// @Results <key> == <number>` — expected numeric measurement printed to stdout as `key = value`

## 4. Runner Workflow

1. Parse fact files into `situation -> level -> key -> value`.
2. Discover cards recursively under `cards/` (`*.cpp` and matching compiled binaries).
3. Evaluate all `@Is` and `@Needs` preconditions against the card's `@Situation`.
4. Execute matching compiled cards with `<card_name>` as `argv[1]`.
5. Validate stdout `key = value` lines against `@Results`, warn on any non-numeric `@Results`, write a timestamped report to `reports/run_YYYYMMDD_HHMMSS.report`, and exit non-zero on failure or missing binaries.
