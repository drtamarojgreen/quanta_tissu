import math
from collections import Counter
import numpy as np


def calculate_knowledge_base_statistics(knowledge_base):
    """
    Calculates statistics about the knowledge base.
    """
    documents = [d['text'] for d in knowledge_base._local_document_cache]
    num_documents = len(documents)

    if num_documents == 0:
        return {
            "num_documents": 0,
            "avg_doc_length": 0,
            "total_tokens": 0,
            "vocabulary_size": 0
        }

    doc_lengths = [len(doc.split()) for doc in documents]
    avg_doc_length = np.mean(doc_lengths)
    total_tokens = np.sum(doc_lengths)

    vocabulary = set()
    for doc in documents:
        vocabulary.update(doc.split())

    return {
        "num_documents": num_documents,
        "avg_doc_length": avg_doc_length,
        "total_tokens": total_tokens,
        "vocabulary_size": len(vocabulary)
    }


def calculate_perplexity(model, dataset):
    """
    Calculates the perplexity of a model on a dataset.
    """
    # This is a placeholder.
    # A full implementation would require iterating over the dataset and calculating the loss.
    if not dataset:
        return 0.0
    total_nll = 0.0
    total_tokens = 0
    for item in dataset:
        if isinstance(item, tuple) and len(item) == 2:
            inputs, targets = item
        else:
            seq = list(item)
            if len(seq) < 2:
                continue
            inputs, targets = np.array([seq[:-1]]), np.array([seq[1:]])
        out = model.forward(inputs)
        logits = out[0] if isinstance(out, tuple) else out
        logits = np.asarray(logits, dtype=np.float64)
        shifted = logits - np.max(logits, axis=-1, keepdims=True)
        log_probs = shifted - np.log(np.sum(np.exp(shifted), axis=-1, keepdims=True))
        flat_targets = np.asarray(targets).reshape(-1)
        flat_log_probs = log_probs.reshape(-1, log_probs.shape[-1])
        for idx, tgt in enumerate(flat_targets):
            if 0 <= int(tgt) < flat_log_probs.shape[-1]:
                total_nll -= float(flat_log_probs[idx, int(tgt)])
                total_tokens += 1
    if total_tokens == 0:
        return 0.0
    return float(math.exp(min(total_nll / total_tokens, 700.0)))


def _ngrams(tokens, n):
    return Counter(tuple(tokens[i:i + n]) for i in range(len(tokens) - n + 1))


def calculate_bleu_score(references, candidates, max_n=4):
    """
    Calculates the BLEU score.
    """
    # This is a placeholder.
    # A full implementation would require a more complex algorithm.
    if not references or not candidates:
        return 0.0
    clipped_counts = [0] * max_n
    total_counts = [0] * max_n
    ref_len = 0
    cand_len = 0

    for ref, cand in zip(references, candidates):
        ref_tokens = ref.split() if isinstance(ref, str) else list(ref)
        cand_tokens = cand.split() if isinstance(cand, str) else list(cand)
        ref_len += len(ref_tokens)
        cand_len += len(cand_tokens)
        for n in range(1, max_n + 1):
            c_ngrams = _ngrams(cand_tokens, n)
            r_ngrams = _ngrams(ref_tokens, n)
            for ng, count in c_ngrams.items():
                clipped_counts[n - 1] += min(count, r_ngrams.get(ng, 0))
                total_counts[n - 1] += count

    if cand_len == 0:
        return 0.0
    bp = 1.0 if cand_len > ref_len else math.exp(1.0 - (ref_len / cand_len))
    log_prec = 0.0
    active_n = min(max_n, cand_len)
    for n in range(active_n):
        # Add-1 smoothing for higher-order n-grams when zero
        num = clipped_counts[n] + (1.0 if n > 0 and clipped_counts[n] == 0 else 0.0)
        den = total_counts[n] + (1.0 if n > 0 and clipped_counts[n] == 0 else 0.0)
        if num == 0.0 or den == 0.0:
            return 0.0
        log_prec += math.log(num / den) / active_n
    return float(bp * math.exp(log_prec))


def _lcs_length(a, b):
    if not a or not b:
        return 0
    prev = [0] * (len(b) + 1)
    for x in a:
        curr = [0] * (len(b) + 1)
        for j, y in enumerate(b, 1):
            curr[j] = prev[j - 1] + 1 if x == y else max(prev[j], curr[j - 1])
        prev = curr
    return prev[-1]


def calculate_rouge_score(references, candidates):
    """
    Calculates the ROUGE score.
    """
    # This is a placeholder.
    # A full implementation would require a more complex algorithm.
    if not references or not candidates:
        return 0.0
    f1_scores = []
    for ref, cand in zip(references, candidates):
        ref_tokens = ref.split() if isinstance(ref, str) else list(ref)
        cand_tokens = cand.split() if isinstance(cand, str) else list(cand)
        if not ref_tokens or not cand_tokens:
            f1_scores.append(0.0)
            continue
        lcs = _lcs_length(ref_tokens, cand_tokens)
        precision = lcs / len(cand_tokens)
        recall = lcs / len(ref_tokens)
        f1 = (2.0 * precision * recall / (precision + recall)) if (precision + recall) > 0 else 0.0
        f1_scores.append(f1)
    return float(np.mean(f1_scores)) if f1_scores else 0.0
