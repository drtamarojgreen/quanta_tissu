# Sorrel SDD Checkouts

## Verified Milestones

- [2026-05-13] **Initial Exploration**: Identified platform architecture and process management bottlenecks. Verified TissDB and backend handler logic.
- [2026-05-13] **Debug Corpus & Config**: Created minimal training environment for rapid verification.
- [2026-05-13] **Restrictions Defined**: Formalized construction and tool restrictions in `sdd_restrictions.md`.
- [2026-05-13] **SDD Cards Implemented**: Created C++ verification cards for persistence and TissDB collection management.
- [2026-05-13] **Full Suite Verified**: All unit, BDD, and SDD tests passing.
- [2026-05-19] **Unified Process Management Implementation**: Process lifecycle moved to Java Orchestrator. Process visibility survives page reloads. Log integrity verified via SDD cards. Orchestrator configured for PostgreSQL. Comprehensive Java unit tests implemented and passing. All platform unit tests verified green.
- [2026-12-11] **Card Runner Enforcement**: `card_runner` now checks every `@Is` and `@Needs` condition, compares card output with `@Results`, reports cards that are skipped or not compiled, and exits non-zero on failure. A `Makefile` compiles the runner and all cards. Fixed `platform_api.js` crashing under Node (missing `window.addEventListener` stub), which every CLI-API card depends on. Verified with the web platform backend and TissDB running: 9 of 13 cards pass; `verify_platform_logs` and `unit_create_logs` need a `main_db` database, and `verify_process_continuity` and `verify_log_integrity` need the Java orchestrator.

## Earlier Milestones

Moved from tests/sdd/sorrel_checkouts.md ("Process Management Unified Orchestrator"), which is no longer used.

### 2023-10-27 - Unified Lifecycle Verified
- **Implementation**: Canonical process lifecycle moved to Java Orchestrator.
- **Implementation**: Unified `/api/processes` API implemented in Java and proxied via Python.
- **Implementation**: `AppState.js` now handles rehydration on tab switch and page reload.
- **Implementation**: `analyzer_module.js` and `model_module.js` migrated to unified state.
- **Verification**: `mvn compile` passed for Java components.
- **Verification**: Python proxy routing verified with `test_task_proxy.py`.
- **Verification**: Cursor-based log retrieval implemented to ensure no gaps.
- **Verification**: Executed SDD card `verify_process_lifecycle`; Result: `process_orchestrated = true`.
- **Result**: "Lost process" symptoms resolved by centralizing state in a durable backend orchestrator and reactive frontend rehydration.

### 2024-05-20 - C++ Trainer Compilation Fixed
- **Implementation**: Added `quanta_tissu/tisslm/program/training/dataset.cpp` to the `compile_cmd` in `run_integration_api.py`.
- **Implementation**: Added `import os` to `run_integration_api.py` to fix `os.path` reference in cleanup.
- **Verification**: Executed `./run_integration_api.py`; all 8 steps completed successfully, including the C++ Trainer compilation and training process.
- **Result**: Linker error "undefined reference to TissLM::Training::TokenDataset::TokenDataset" resolved.

- [2026-12-12] **QuantaGlia-Aligned SDD Restructure**:
  - Artifacts: `tests/sorrel/cpp/util/string_utils.{h,cpp}`, `tests/sorrel/sdd/card_runner.cpp`, `tests/sorrel/sdd/Makefile`, `tests/sorrel/sdd/README.md`, `tests/sorrel/sdd/facts/*.facts`, `tests/sorrel/sdd/cards/SystemClass.cpp`, `tests/sorrel/sdd/cards/system/*.cpp`, and refactored web-platform/process cards; plus unified `tests/sdd/` suite (`TissuAppClass.cpp`, `TissDBClass`, `TissQLClass`, `RestrictionsClass`, `SystemClass`, `WebPlatformClass`).
  - Measurement: `sdd_lazy_results_violations = 0`, `total_restrictions_violations = 0`, `non_numeric_result_warnings = 0`
  - Observation: `sorrel_quanta_glia_alignment_sip = 1`
