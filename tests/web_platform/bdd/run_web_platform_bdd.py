"""Run the web platform BDD features in tests/web_platform/bdd/features.

    python tests/web_platform/bdd/run_web_platform_bdd.py [--dry-run]

Needs Node.js: the steps drive web_platform/frontend/js/api/platform_api.js.
Steps run from the repository root. These scenarios were previously not run by
any runner. The runner itself is tests/bdd_runner.py.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(os.path.dirname(HERE)))  # tests/

from bdd_runner import main  # noqa: E402

if __name__ == '__main__':
    sys.exit(main(default_features=os.path.join(HERE, 'features'),
                  step_dirs=[os.path.join(HERE, 'steps')],
                  start_db=False,
                  description="QuantaTissu web platform BDD suite"))
