"""Behaviour-driven test runner for QuantaTissu.

This is the single BDD runner. tests/run_bdd_suite.py (core features),
tests/model/bdd/run_model_bdd_suite.py and tests/web_platform/bdd/run_web_platform_bdd.py
are thin wrappers around it, and tests/run_tests.py / tests/run_unit_suite.py
import BDDRunner from here.

Feature files use Gherkin: Feature, Background, Scenario, Scenario Outline (or
Scenario Template) with Examples, Given/When/Then/And/But steps, | tables |,
\"\"\" docstrings \"\"\", # comments and @tags (tags are accepted and ignored).

Step modules expose register_steps(runner) and decorate functions with
@runner.step(<regex>). A step function receives (context, *regex_groups) and,
when the step has a table, the table as a list of raw "| a | b |" lines. A
docstring is placed in context['text']. When several patterns match a step,
the longest pattern wins.

A step without a matching definition FAILS the scenario (it used to be skipped
with a warning and counted as passed). Use --allow-undefined to get the old
behaviour, or --dry-run to list undefined steps without running anything.
"""

import argparse
import datetime
import glob
import importlib
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import traceback

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(TESTS_DIR)
sys.path.insert(0, REPO_ROOT)

# Step modules of the core suite (tests/features). Add new modules here.
CORE_STEP_MODULES = [
    "tests.features.steps.test_kv_cache_steps",
    "tests.features.steps.test_tokenizer_steps",
    "tests.features.steps.test_predict_steps",
    "tests.features.steps.test_generate_steps",
    "tests.features.steps.test_knowledge_base_steps",
    "tests.features.steps.test_database_steps",
    "tests.features.steps.test_more_database_steps",
    "tests.features.steps.test_extended_database_steps",
    "tests.features.steps.test_parser_steps",
    "tests.features.steps.test_model_integration_steps",
    "tests.features.steps.test_integration_steps",
    "tests.features.steps.test_update_delete_steps",
    "tests.features.steps.test_select_queries_steps",
    "tests.features.steps.test_common_steps",
    "tests.features.steps.test_security_steps",
    "tests.features.steps.test_ide_steps",
    "tests.features.steps.test_insert_steps",
    "tests.features.steps.test_model_updates_steps",
    "tests.features.steps.test_timestamp_steps",
    "tests.nexus_flow.test_nexus_flow_bdd",
    "tests.features.steps.test_datetime_steps",
    "tests.features.steps.test_block_steps",
    "tests.features.steps.test_tissu_sinew_steps",
    "tests.features.steps.test_cllm_steps",
    "tests.features.steps.test_ctisslm_steps",
    "tests.features.steps.language_model_bdd_steps",
    "tests.features.steps.test_rdf_sparql_steps",
]

STEP_KEYWORDS = ("Given", "When", "Then", "And", "But")
DB_PORT = 9876


# ------------------------------------------------------------------ parsing
class Step:
    def __init__(self, text, table=None, docstring=None, line=0):
        self.text = text            # stripped step line, keyword included
        self.table = table          # list of stripped "| a | b |" lines, or None
        self.docstring = docstring  # list of raw lines between the quotes, or None
        self.line = line

    def substituted(self, values):
        def sub(s):
            for key, val in values.items():
                s = s.replace(f"<{key}>", val)
            return s
        return Step(sub(self.text),
                    [sub(r) for r in self.table] if self.table else None,
                    [sub(d) for d in self.docstring] if self.docstring else None,
                    self.line)


class Scenario:
    def __init__(self, title, steps, line=0):
        self.title = title
        self.steps = steps
        self.line = line


class Feature:
    def __init__(self, path):
        self.path = path
        self.name = os.path.basename(path)
        self.background = []
        self.scenarios = []


def _table_cells(row):
    return [c.strip() for c in row.strip().strip("|").split("|")]


def parse_feature(path):
    """Parse a feature file into a Feature with Background and Scenario lists.

    Scenario Outlines are expanded into one scenario per Examples row, with
    <placeholders> replaced in step text, tables and docstrings.
    """
    with open(path, encoding="utf-8") as f:
        lines = f.read().splitlines()

    feature = Feature(path)
    section = None      # "background" | "scenario" | "outline" | "examples"
    current_steps = None
    outline = None      # dict(title, steps, examples=[rows...], header, line)
    i, n = 0, len(lines)

    def finish_outline():
        nonlocal outline
        if outline is None:
            return
        if not outline["examples"]:
            raise ValueError(f"{path}:{outline['line']}: Scenario Outline "
                             f"'{outline['title']}' has no Examples rows")
        for idx, (header, row) in enumerate(outline["examples"], 1):
            values = dict(zip(header, row))
            title = f"{outline['title']} (example {idx}: " + \
                ", ".join(f"{k}={v}" for k, v in values.items()) + ")"
            feature.scenarios.append(
                Scenario(title, [s.substituted(values) for s in outline["steps"]], outline["line"]))
        outline = None

    while i < n:
        raw = lines[i]
        line = raw.strip()
        lineno = i + 1
        if not line or line.startswith("#") or line.startswith("@"):
            i += 1
            continue
        if line.startswith("Feature:"):
            i += 1
            continue
        if line.startswith("Background:"):
            finish_outline()
            section, current_steps = "background", feature.background
            i += 1
            continue
        m = re.match(r"^Scenario (?:Outline|Template):\s*(.*)$", line)
        if m:
            finish_outline()
            outline = {"title": m.group(1).strip(), "steps": [], "examples": [],
                       "header": None, "line": lineno}
            section, current_steps = "outline", outline["steps"]
            i += 1
            continue
        if line.startswith("Scenario:"):
            finish_outline()
            scenario = Scenario(line[len("Scenario:"):].strip(), [], lineno)
            feature.scenarios.append(scenario)
            section, current_steps = "scenario", scenario.steps
            i += 1
            continue
        if line.startswith(("Examples:", "Scenarios:")):
            if outline is None:
                raise ValueError(f"{path}:{lineno}: Examples without a Scenario Outline")
            section = "examples"
            outline["header"] = None
            i += 1
            continue
        if section == "examples" and line.startswith("|"):
            cells = _table_cells(line)
            if outline["header"] is None:
                outline["header"] = cells
            else:
                if len(cells) != len(outline["header"]):
                    raise ValueError(f"{path}:{lineno}: Examples row has {len(cells)} cells, "
                                     f"header has {len(outline['header'])}")
                outline["examples"].append((outline["header"], cells))
            i += 1
            continue
        if line.startswith(STEP_KEYWORDS) and current_steps is not None and section != "examples":
            table = []
            j = i + 1
            while j < n and lines[j].strip().startswith("|"):
                table.append(lines[j].strip())
                j += 1
            while j < n and not lines[j].strip():
                j += 1
            docstring = None
            if j < n and lines[j].strip().startswith('"""'):
                docstring = []
                j += 1
                while j < n and not lines[j].strip().endswith('"""'):
                    docstring.append(lines[j])
                    j += 1
                j += 1  # closing quotes
            current_steps.append(Step(line, table or None, docstring or None, lineno))
            i = j
            continue
        # Free text (feature/scenario descriptions) is ignored.
        i += 1
    finish_outline()
    return feature


# ------------------------------------------------------------------- runner
class BDDRunner:
    def __init__(self, features_path, summary=False, step_modules=None, step_dirs=None,
                 strict=True, start_db=True, workdir=None):
        """
        features_path: a .feature file or a directory of them.
        step_modules:  importable module names; defaults to CORE_STEP_MODULES
                       when step_dirs is not given.
        step_dirs:     directories whose *.py modules define register_steps.
        strict:        undefined steps fail the scenario.
        start_db:      start TissDB on port 9876 if nothing is listening there.
        workdir:       directory to run steps from (default: repository root).
        """
        self.features_path = features_path
        self.summary = summary
        self.step_modules = step_modules if step_modules is not None else (
            [] if step_dirs else list(CORE_STEP_MODULES))
        self.step_dirs = step_dirs or []
        self.strict = strict
        self.start_db_enabled = start_db
        self.workdir = workdir or REPO_ROOT
        self.steps = []
        self.db_process = None
        self.db_was_running = False
        self.db_data_dir = None
        self.undefined_steps = []
        self.report_data = {
            'start_time': None, 'end_time': None, 'compilation_skipped': False,
            'db_start_error': None, 'fatal_error': None,
            'scenarios_run': 0, 'scenarios_passed': 0, 'scenarios_failed': 0,
            'steps_run': 0, 'steps_passed': 0, 'steps_failed': 0, 'steps_skipped': 0,
            'steps_undefined': 0, 'step_failures': [],
        }

    def step(self, pattern):
        def decorator(func):
            self.steps.append((re.compile(pattern), func))
            return func
        return decorator

    # ------------------------------------------------------ step registry
    def register_steps(self):
        for name in self.step_modules:
            importlib.import_module(name).register_steps(self)
        for directory in self.step_dirs:
            if directory not in sys.path:
                sys.path.insert(0, directory)
            for path in sorted(glob.glob(os.path.join(directory, "*.py"))):
                module_name = os.path.splitext(os.path.basename(path))[0]
                if module_name == "__init__":
                    continue
                module = importlib.import_module(module_name)
                if hasattr(module, "register_steps"):
                    module.register_steps(self)
        print(f"BDD Runner: {len(self.steps)} step definitions registered.")
        sys.stdout.flush()

    def find_step(self, text):
        matches = [(p, f, p.search(text)) for p, f in self.steps]
        matches = [m for m in matches if m[2]]
        if not matches:
            return None
        matches.sort(key=lambda m: len(m[0].pattern), reverse=True)
        return matches[0]

    def feature_files(self):
        if os.path.isfile(self.features_path):
            return [self.features_path]
        return sorted(glob.glob(os.path.join(self.features_path, "*.feature")))

    # ------------------------------------------------------------ database
    def is_server_running(self, host='127.0.0.1', port=DB_PORT):
        try:
            with socket.create_connection((host, port), timeout=1):
                return True
        except OSError:
            return False

    def find_db_executable(self):
        name = 'tissdb.exe' if sys.platform == 'win32' else 'tissdb'
        for candidate in (os.path.join(REPO_ROOT, 'tissdb', 'build', name),
                          os.path.join(REPO_ROOT, 'tissdb', name)):
            if os.path.exists(candidate):
                return candidate
        return None

    def start_db(self):
        if self.is_server_running():
            print(f"BDD Runner: Detected existing database server on port {DB_PORT}; using it.")
            self.db_was_running = True
            return
        db_path = self.find_db_executable()
        if not db_path:
            msg = ("TissDB executable not found (build it with: make -C tissdb). "
                   "Database scenarios will fail.")
            self.report_data['db_start_error'] = msg
            self.report_data['compilation_skipped'] = True
            print(f"BDD Runner: ERROR - {msg}")
            return
        # A fresh data directory per run, so results do not depend on earlier runs.
        self.db_data_dir = tempfile.mkdtemp(prefix="tissdb_bdd_")
        print(f"BDD Runner: Starting {db_path} on port {DB_PORT} (data: {self.db_data_dir})")
        sys.stdout.flush()
        try:
            self.db_process = subprocess.Popen(
                [db_path, '--port', str(DB_PORT), '--data-dir', os.path.join(self.db_data_dir, 'data')],
                cwd=self.db_data_dir, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            deadline = time.time() + 10
            while time.time() < deadline:
                if self.is_server_running():
                    print("BDD Runner: Database server started.")
                    return
                if self.db_process.poll() is not None:
                    break
                time.sleep(0.2)
            msg = "Database server did not start."
            self.report_data['db_start_error'] = msg
            print(f"BDD Runner: ERROR - {msg}")
        except OSError as e:
            self.report_data['db_start_error'] = f"Failed to start database process: {e}"
            print(f"BDD Runner: ERROR - {self.report_data['db_start_error']}")

    def stop_db(self):
        if self.db_process and not self.db_was_running:
            print("BDD Runner: Stopping database.")
            self.db_process.terminate()
            try:
                self.db_process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                self.db_process.kill()
                self.db_process.wait()
        if self.db_data_dir:
            shutil.rmtree(self.db_data_dir, ignore_errors=True)
            self.db_data_dir = None

    # ------------------------------------------------------------- running
    def _execute_step(self, context, step, feature_name, scenario_title):
        """Returns True if the step passed."""
        self.report_data['steps_run'] += 1
        match = self.find_step(step.text)
        if match is None:
            self.report_data['steps_undefined'] += 1
            self.undefined_steps.append((feature_name, step.line, step.text))
            if self.strict:
                print(f"    UNDEFINED step (fails the scenario): {step.text}")
                self.report_data['steps_failed'] += 1
                self.report_data['step_failures'].append({
                    'feature': feature_name, 'scenario': scenario_title, 'step': step.text,
                    'traceback': 'No step definition matches this step.'})
                return False
            print(f"    WARNING - No step definition found for line: {step.text}")
            return True

        pattern, func, m = match
        print(f"    Executing step: {step.text}")
        sys.stdout.flush()
        try:
            args = list(m.groups())
            if step.table:
                args.append(step.table)
            if step.docstring:
                context['text'] = "\n".join(step.docstring)
            func(context, *args)
            self.report_data['steps_passed'] += 1
            return True
        except Exception as e:  # noqa: BLE001 - any error fails the step
            tb = traceback.format_exc()
            print(f"      ERROR executing step: {e}\n{tb}")
            sys.stdout.flush()
            self.report_data['steps_failed'] += 1
            self.report_data['step_failures'].append({
                'feature': feature_name, 'scenario': scenario_title, 'step': step.text,
                'traceback': tb})
            return False

    def _run_scenario(self, feature, scenario):
        self.report_data['scenarios_run'] += 1
        print(f"  Running Scenario: {scenario.title}")
        context = {}
        steps = [("Background", s) for s in feature.background] + \
                [(scenario.title, s) for s in scenario.steps]
        ok = True
        for title, step in steps:
            if not ok:
                print(f"    Skipping step due to previous failure: {step.text}")
                self.report_data['steps_skipped'] += 1
                continue
            if not self._execute_step(context, step, feature.name, title):
                ok = False
        self.report_data['scenarios_passed' if ok else 'scenarios_failed'] += 1
        return ok

    def dry_run(self):
        """Parse features and match steps without running them. Returns True
        if every step has a definition."""
        self.register_steps()
        for path in self.feature_files():
            feature = parse_feature(path)
            for scenario in feature.scenarios:
                for step in feature.background + scenario.steps:
                    if self.find_step(step.text) is None:
                        self.undefined_steps.append((feature.name, step.line, step.text))
        self._print_undefined()
        return not self.undefined_steps

    def _print_undefined(self):
        if not self.undefined_steps:
            return
        unique = sorted(set(self.undefined_steps))
        print(f"\nUndefined steps ({len(unique)}):")
        for name, line, text in unique:
            print(f"  {name}:{line}: {text}")

    def print_summary(self):
        r = self.report_data
        print("\n--- BDD Summary ---")
        print(f"Scenarios: {r['scenarios_run']} run, {r['scenarios_passed']} passed, "
              f"{r['scenarios_failed']} failed")
        print(f"Steps: {r['steps_run']} run, {r['steps_passed']} passed, {r['steps_failed']} failed, "
              f"{r['steps_skipped']} skipped, {r['steps_undefined']} undefined")
        if r['db_start_error']:
            print(f"Database: {r['db_start_error']}")
        if r['fatal_error']:
            print(f"Fatal error:\n{r['fatal_error']}")
        self._print_undefined()
        if r['step_failures']:
            print("\nFailed steps:")
            for f in r['step_failures']:
                print(f"  {f['feature']} / {f['scenario']}: {f['step']}")

    def run(self):
        """Runs all features; returns True only if every scenario passed."""
        self.report_data['start_time'] = datetime.datetime.now()
        overall_success = True
        old_cwd = os.getcwd()
        if self.start_db_enabled:
            self.start_db()
        try:
            os.chdir(self.workdir)
            self.register_steps()
            files = self.feature_files()
            if not files:
                raise FileNotFoundError(f"No feature files found at {self.features_path}")
            for path in files:
                feature = parse_feature(path)
                print(f"Running feature: {feature.name}")
                sys.stdout.flush()
                for scenario in feature.scenarios:
                    if not self._run_scenario(feature, scenario):
                        overall_success = False
        except Exception:  # noqa: BLE001 - reported as a fatal error
            self.report_data['fatal_error'] = traceback.format_exc()
            print(f"BDD Runner: FATAL ERROR\n{self.report_data['fatal_error']}")
            overall_success = False
        finally:
            os.chdir(old_cwd)
            if self.start_db_enabled:
                self.stop_db()
            self.report_data['end_time'] = datetime.datetime.now()
        self.print_summary()
        return overall_success


def main(argv=None, default_features=None, step_modules=None, step_dirs=None, start_db=True,
         description="BDD Test Runner"):
    default_features = default_features or os.path.join(TESTS_DIR, 'features')
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument('--feature', type=str,
                        help='Run a single feature file (a path, or a file name in the features directory).')
    parser.add_argument('--summary', action='store_true', help='Accepted for compatibility; a summary is always printed.')
    parser.add_argument('--allow-undefined', action='store_true',
                        help='Treat steps without a definition as passed (old behaviour).')
    parser.add_argument('--dry-run', action='store_true',
                        help='Only check that every step has a definition; run nothing.')
    parser.add_argument('--no-db', action='store_true', help='Do not start TissDB.')
    args = parser.parse_args(argv)

    features_path = default_features
    if args.feature:
        features_path = args.feature if os.path.isfile(args.feature) else \
            os.path.join(default_features, args.feature)

    runner = BDDRunner(features_path, summary=args.summary, step_modules=step_modules,
                       step_dirs=step_dirs, strict=not args.allow_undefined,
                       start_db=start_db and not args.no_db and not args.dry_run)
    ok = runner.dry_run() if args.dry_run else runner.run()
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
