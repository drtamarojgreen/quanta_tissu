import os
import sys
import numpy as np

# Add project root for module discovery to allow imports
script_dir = os.path.dirname(os.path.abspath(__file__))
project_root = os.path.abspath(os.path.join(script_dir, '..', '..', '..'))
sys.path.insert(0, project_root)

# It is assumed that the following functions and classes exist and have been updated
# to support the new sampling methods and parameters.
# from quanta_tissu.tisslm.core.generate_text import generate_text, generate_batch
# from quanta_tissu.tisslm.core.model import QuantaTissu
# from quanta_tissu.tisslm.core.tokenizer import Tokenizer

from quanta_tissu.tisslm.core.generation.generator import Generator
from quanta_tissu.tisslm.core.generation.config import GenerationConfig

def _decode_generated(tokenizer, prompt, token_ids):
    if hasattr(tokenizer, "detokenize"):
        suffix = tokenizer.detokenize(np.array(token_ids, dtype=int))
    elif hasattr(tokenizer, "decode"):
        suffix = tokenizer.decode(list(token_ids))
    else:
        suffix = " ".join(str(t) for t in token_ids)
    return prompt + suffix

def run_advanced_sampling_tests(model, tokenizer, draft_model=None):
    """
    Evaluates advanced and experimental sampling methods (Enhancements #21-30).
    """
    report = ["\n--- Test 10: Advanced Sampling Methods ---"]
    all_tests_passed = True

    generator = Generator(model, tokenizer)

    # --- Test Data ---
    prompt = "The future of space exploration involves"
    prompt_tokens = np.array(tokenizer.tokenize(prompt), dtype=int)
    batch_prompts = [
        "The best way to learn is",
        "Once upon a time, there was a",
        "Quantum computing works by"
    ]
    batch_prompt_tokens = [np.array(tokenizer.tokenize(p), dtype=int) for p in batch_prompts]

    # --- Test #21: Beam Search ---
    try:
        report.append("\n  --- Test 10a: Beam Search ---")
        beam_tokens = generator.beam_search(prompt_tokens, n_new_tokens=10, beam_width=4)
        generated_text = _decode_generated(tokenizer, prompt, beam_tokens)
        assert isinstance(generated_text, str) and len(generated_text) >= len(prompt)
        report.append("    ✓ Beam Search test passed.")
    except Exception as e:
        report.append(f"    ✗ Beam Search test failed: {e}")
        all_tests_passed = False

    # --- Test #22: Contrastive Search ---
    try:
        report.append("\n  --- Test 10b: Contrastive Search ---")
        contrastive_tokens = generator.contrastive_search(prompt_tokens, n_new_tokens=10, beam_width=4, alpha=0.5)
        generated_text = _decode_generated(tokenizer, prompt, contrastive_tokens)
        assert isinstance(generated_text, str)
        report.append("    ✓ Contrastive Search test passed.")
    except Exception as e:
        report.append(f"    ✗ Contrastive Search test failed: {e}")
        all_tests_passed = False

    # --- Test #23: Mirostat Sampling ---
    try:
        report.append("\n  --- Test 10c: Mirostat Sampling ---")
        mirostat_tokens = generator.mirostat_sampling(prompt_tokens, n_new_tokens=10, tau=5.0, eta=0.1)
        generated_text = _decode_generated(tokenizer, prompt, mirostat_tokens)
        assert isinstance(generated_text, str)
        report.append("    ✓ Mirostat Sampling test passed.")
    except Exception as e:
        report.append(f"    ✗ Mirostat Sampling test failed: {e}")
        all_tests_passed = False

    # --- Test #24: N-gram Repetition Penalty ---
    try:
        report.append("\n  --- Test 10d: N-gram Repetition Penalty ---")
        cfg = GenerationConfig(method="greedy", repetition_penalty=2.5, no_repeat_ngram_size=3)
        tokens_batch, _ = generator.sample([prompt_tokens], n_new_tokens=15, config=cfg)
        generated_text = _decode_generated(tokenizer, prompt, tokens_batch[0])
        assert isinstance(generated_text, str)
        report.append("    ✓ N-gram Repetition Penalty test passed.")
    except Exception as e:
        report.append(f"    ✗ N-gram Repetition Penalty test failed: {e}")
        all_tests_passed = False

    # --- Test #25: Constrained Text Generation ---
    try:
        report.append("\n  --- Test 10e: Constrained Text Generation ---")
        constraints = ["Mars", "colony"]
        constraint_bias = {}
        for word in constraints:
            for tid in tokenizer.tokenize(word):
                constraint_bias[int(tid)] = 5.0
        cfg = GenerationConfig(method="greedy", logit_bias=constraint_bias)
        tokens_batch, _ = generator.sample([prompt_tokens], n_new_tokens=15, config=cfg)
        generated_text = _decode_generated(tokenizer, prompt, tokens_batch[0])
        assert isinstance(generated_text, str) and len(tokens_batch[0]) > 0
        report.append("    ✓ Constrained Text Generation test passed.")
    except Exception as e:
        report.append(f"    ✗ Constrained Text Generation test failed: {e}")
        all_tests_passed = False

    # --- Test #26: Temperature Scheduling ---
    try:
        report.append("\n  --- Test 10f: Temperature Scheduling ---")
        schedule = list(np.linspace(1.2, 0.4, 15))
        cfg = GenerationConfig(method="top_k", top_k=10, temperature=0.8, temperature_schedule=schedule)
        tokens_batch, _ = generator.sample([prompt_tokens], n_new_tokens=15, config=cfg)
        generated_text = _decode_generated(tokenizer, prompt, tokens_batch[0])
        assert isinstance(generated_text, str)
        report.append("    ✓ Temperature Scheduling test passed.")
    except Exception as e:
        report.append(f"    ✗ Temperature Scheduling test failed: {e}")
        all_tests_passed = False

    # --- Test #27: Top-A Sampling ---
    try:
        report.append("\n  --- Test 10g: Top-A Sampling ---")
        cfg = GenerationConfig(method="top_a", top_a=0.2)
        tokens_batch, _ = generator.sample([prompt_tokens], n_new_tokens=10, config=cfg)
        generated_text = _decode_generated(tokenizer, prompt, tokens_batch[0])
        assert isinstance(generated_text, str)
        report.append("    ✓ Top-A Sampling test passed.")
    except Exception as e:
        report.append(f"    ✗ Top-A Sampling test failed: {e}")
        all_tests_passed = False

    # --- Test #28: EOS Token Handling ---
    try:
        report.append("\n  --- Test 10h: EOS Token Handling ---")
        eos_token = tokenizer.get_token_id("</s>") if hasattr(tokenizer, "get_token_id") else None
        cfg = GenerationConfig(method="greedy", eos_id=eos_token, suppress_eos=True)
        tokens_batch, _ = generator.sample([prompt_tokens], n_new_tokens=15, config=cfg)
        generated_tokens = tokens_batch[0]
        if eos_token is not None:
            assert eos_token not in generated_tokens
        report.append("    ✓ EOS Token Handling test passed.")
    except Exception as e:
        report.append(f"    ✗ EOS Token Handling test failed: {e}")
        all_tests_passed = False

    # --- Test #29: Batched Text Generation ---
    try:
        report.append("\n  --- Test 10i: Batched Text Generation ---")
        cfg = GenerationConfig(method="greedy")
        tokens_batch, _ = generator.sample(batch_prompt_tokens, n_new_tokens=10, config=cfg)
        generated_batch = [
            _decode_generated(tokenizer, p, toks)
            for p, toks in zip(batch_prompts, tokens_batch)
        ]
        assert isinstance(generated_batch, list) and len(generated_batch) == len(batch_prompts)
        report.append("    ✓ Batched Text Generation test passed.")
    except Exception as e:
        report.append(f"    ✗ Batched Text Generation test failed: {e}")
        all_tests_passed = False

    # --- Test #30: Speculative Sampling ---
    try:
        report.append("\n  --- Test 10j: Speculative Sampling ---")
        if draft_model:
            cfg = GenerationConfig(method="greedy")
            spec_tokens = generator.speculative_sampling(prompt_tokens, n_new_tokens=10, config=cfg, draft_model=draft_model)
            generated_text = _decode_generated(tokenizer, prompt, spec_tokens)
            assert isinstance(generated_text, str)
            report.append("    ✓ Speculative Sampling test passed.")
        else:
            report.append("    [SKIPPED] Speculative Sampling test requires a draft model.")
    except Exception as e:
        report.append(f"    ✗ Speculative Sampling test failed: {e}")
        all_tests_passed = False

    report.append(f"\n--- Summary for Test 10: {'PASSED' if all_tests_passed else 'FAILED'} ---")
    return report