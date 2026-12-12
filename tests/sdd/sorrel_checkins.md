# SORREL Checkins - QuantaTissu SDD Governance

- tissu_sdd_structure_sip: Align `tests/sdd/` and `tests/sorrel/sdd/` with `quanta_glia` layout (`TissuAppClass`, modular `*Class.h/.cpp` cards, `cpp/util/` helpers, `facts/*.facts`, `Makefile`, `run_sdd_suite.sh`).
- tissu_numeric_evidence_sip: Refactor all SDD cards and facts to use 100% numeric empirical measurements (zero boolean/pass/fail strings in `@Results`).
- tissu_shell_consolidation_sip: Consolidate cross-platform shell execution into `tests/sdd/cpp/util/shell_utils.h`.
- tissu_tissdb_tissql_sdd_sip: Add direct C++ SDD verification cards for TissDB storage and TissQL standard SQL features (`TissDBClass`, `TissQLClass`).
- tissu_restrictions_audit_sip: Add `RestrictionsClass` to empirically verify zero empty catch blocks, placeholders, and lazy non-numeric `@Results` across all SDD cards.
- tissu_live_web_platform_sip: Deferred — execute `web_platform.facts` cards against a live Node/Java/TissDB stack in CI.
