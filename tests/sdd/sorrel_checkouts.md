# SORREL Checkouts - QuantaTissu SDD Governance

- Artifacts: tests/sdd/cpp/util/fact_utils.h, tests/sdd/cpp/util/shell_utils.h, tests/sorrel/cpp/util/string_utils.h, tests/sorrel/cpp/util/string_utils.cpp
- Measurement: shared_util_headers = 3, duplicated_exec_helpers = 0
- Observation: tissu_shell_consolidation_sip = 1

- Artifacts: tests/sdd/cards/TissuAppClass.cpp, tests/sdd/cards/SystemClass.{h,cpp}, tests/sdd/cards/TissDBClass.{h,cpp}, tests/sdd/cards/TissQLClass.{h,cpp}, tests/sdd/cards/RestrictionsClass.{h,cpp}, tests/sdd/cards/WebPlatformClass.{h,cpp}, tests/sdd/facts/*.facts, tests/sdd/Makefile, tests/sdd/run_sdd_suite.sh
- Measurement: cards_executed = 5, cards_failed = 0, tissdb_storage_score = 100, tissql_suite_score = 100
- Observation: tissu_sdd_structure_sip = 1, tissu_tissdb_tissql_sdd_sip = 1

- Artifacts: tests/sorrel/sdd/card_runner.cpp, tests/sorrel/sdd/Makefile, tests/sorrel/sdd/facts/*.facts, tests/sorrel/sdd/cards/**/*.cpp, sdd_restrictions.md
- Measurement: sdd_lazy_results_violations = 0, total_restrictions_violations = 0, restrictions_health_index = 100
- Observation: tissu_numeric_evidence_sip = 1, tissu_restrictions_audit_sip = 1
