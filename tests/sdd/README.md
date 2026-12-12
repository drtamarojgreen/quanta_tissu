# Unified Application SDD Suite (`tests/sdd/`)

This directory contains QuantaTissu's unified C++ Specification-Driven Development (SDD) suite, modeled after `drtamarojgreen/quanta_glia`. It links TissDB directly into a single `bin/sorrel_test` binary and verifies system layout, TissDB storage, TissQL SQL execution, SDD structural restrictions, and web-platform markers using **numeric empirical evidence** (`key = number`).

## Layout

```text
tests/sdd/
├── Makefile                    # Builds bin/sorrel_test (or bin/sorrel_test.exe on Windows)
├── run_sdd_suite.sh            # Runs both tests/sdd and tests/sorrel/sdd
├── sorrel_checkins.md          # Planned / active sips
├── sorrel_checkouts.md         # Structured checkout history & bypass review log
├── cpp/util/
│   ├── fact_utils.h            # Sorrel::Sdd::Util::FactReader
│   └── shell_utils.h           # Cross-platform shell execution utility
├── facts/
│   ├── environment.facts       # System / environment numeric expectations
│   ├── tissdb.facts            # TissDB & TissQL expected counts and scores
│   └── web_platform.facts      # Web platform & restrictions thresholds
└── cards/
    ├── TissuAppClass.cpp       # Suite runner, bypass review, and summary
    ├── SystemClass.{h,cpp}     # Core repository paths & fact loading
    ├── TissDBClass.{h,cpp}     # Direct LSM-tree / collection CRUD verification
    ├── TissQLClass.{h,cpp}     # DISTINCT, HAVING, window, INTERSECT, CTE, DROP TABLE
    ├── RestrictionsClass.{h,cpp} # Scans SDD cards for empty catches, deferred markers, lazy @Results
    └── WebPlatformClass.{h,cpp}  # Web platform structure verification
```

## Building and Running

From the repository root:

```bash
# Linux / macOS
make -C tests/sdd run

# Run both unified SDD and decorator-driven SORREL SDD suites
./tests/sdd/run_sdd_suite.sh
```

On Windows (MinGW):

```powershell
Push-Location tests\sdd
mingw32-make
.\bin\sorrel_test.exe
Pop-Location
```

## Empirical Output & Restrictions

- Every card prints numeric `key = value` metrics (scores, counts, exit codes) and returns `0` on pass.
- `TissuAppClass.cpp` performs a **Bypass Review** against `sorrel_checkouts.md` before executing cards.
- `RestrictionsClass.cpp` enforces `sdd_restrictions.md` across both `tests/sdd/cards/` and `tests/sorrel/sdd/cards/` (`total_restrictions_violations == 0`, `restrictions_health_index == 100`).

For the companion decorator-driven card runner (`// @Card`, `// @Is`, `// @Needs`, `// @Results`), see [`../sorrel/sdd/README.md`](../sorrel/sdd/README.md).
