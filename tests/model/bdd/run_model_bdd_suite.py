"""Run the language model BDD features in tests/model/bdd/features.

    python tests/model/bdd/run_model_bdd_suite.py [--feature language_model.feature] [--dry-run]

Step modules are discovered in tests/model/bdd/features/steps. The runner itself
is tests/bdd_runner.py.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(os.path.dirname(HERE)))  # tests/

from bdd_runner import main  # noqa: E402

if __name__ == '__main__':
    sys.exit(main(default_features=os.path.join(HERE, 'features'),
                  step_dirs=[os.path.join(HERE, 'features', 'steps')],
                  description="QuantaTissu language model BDD suite"))
