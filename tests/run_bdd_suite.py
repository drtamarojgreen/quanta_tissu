"""Run the core BDD features in tests/features.

    python tests/run_bdd_suite.py [--feature datetime.feature] [--dry-run] [--allow-undefined]

This used to be a separate copy of the runner; it now delegates to
tests/bdd_runner.py so there is one implementation.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from bdd_runner import main  # noqa: E402

if __name__ == '__main__':
    sys.exit(main(description="QuantaTissu core BDD suite"))
