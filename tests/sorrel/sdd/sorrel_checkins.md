# Sorrel SDD Checkins

## Active Task: Web Platform CLI API & Process Management

### Requirements
- Expose frontend modules as a CLI API in `web_platform/frontend/js/api/`.
- API must accept JSON and execute platform commands.
- API must mock platform state and tab navigation.
- Fix process management issue: loss of training/analyzer output during tab navigation.
- Add `platform_logs` collection to TissDB via the API.
- Implement unit, BDD, and E2E tests in `/tests/web_platform/`.
- Implement SDD tests in `tests/sorrel/sdd/`.

### Deferred Work
- E2E testing of full C++ model training (currently using minimal parameters).
- Full browser environment simulation (currently using basic DOM mock).

### Current Sip: SDD Completion & Cleanup
- [x] Create checkin/checkout files.
- [x] Refine Restrictions in `sdd_restrictions.md`.
- [x] Design C++ Verification Cards.
- [x] Fix JSON parsing errors in `UnitTestsClass.cpp`.
- [x] Ensure `platform_api.js` handles non-JSON responses from backend.
- [x] Implement all unit/BDD tests as SDD cards.

## Earlier Tasks

Moved from tests/sdd/sorrel_checkins.md ("Process Management Unified Orchestrator"), which is no longer used.

### 2023-10-27 - Initial Baseline Capture
- **Symptom**: Analyzer module uses local `setInterval` and local state for polling logs/status. Switching tabs or reloading loses this local state, leading to "lost process" visibility even if the backend process is still running.
- **Symptom**: `task_manager.py` only returns the last 50 lines of logs, leading to gaps if polling is interrupted.
- **Symptom**: No unified `task_id` for analyzer vs generic tasks.
- **Constraint**: Java Orchestrator exists but currently only proxies back to Python for task listing.
- **Goal**: Move canonical lifecycle ownership to Java, provide cursor-based logs, and unified API.

### 2024-05-20 - C++ Trainer Compilation Failure
- **Symptom**: `run_integration_api.py` fails at step [5/8] with "undefined reference to TissLM::Training::TokenDataset::TokenDataset".
- **Root Cause**: `quanta_tissu/tisslm/program/training/dataset.cpp` is missing from the `g++` compilation command in `run_integration_api.py`.
- **Goal**: Fix the compilation command to include the missing source file and verify full integration.
- **Restrictions**:
  - **Tooling**: Must use `g++` with `-std=c++17`.
  - **Dependencies**: All TissLM program source files used in `train_model.cpp` must be explicitly listed in the compilation command.
  - **Minimalism**: The compilation command must only include necessary files and flags to achieve a successful build.
