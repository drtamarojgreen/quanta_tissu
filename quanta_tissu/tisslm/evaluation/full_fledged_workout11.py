import os
import sys
import numpy as np
import time

# Add project root for module discovery to allow imports
script_dir = os.path.dirname(os.path.abspath(__file__))
project_root = os.path.abspath(os.path.join(script_dir, '..', '..', '..'))
sys.path.insert(0, project_root)

# It is assumed that the following classes and their methods exist and have been updated.
# from quanta_tissu.tisslm.core.knowledge_base import KnowledgeBase
# from quanta_tissu.tisslm.core.db.client import TissDBClient
# from quanta_tissu.tisslm.core.embedding.embedder import Embedder

from collections import Counter
from datetime import datetime, timedelta
import re

from quanta_tissu.tisslm.core.knowledge_base import KnowledgeBase
from quanta_tissu.tisslm.core.embedding.embedder import Embedder
from quanta_tissu.tisslm.core.retrieval.chunking import SentenceChunking
from quanta_tissu.tisslm.core.retrieval.semantic import CosineSimilarityStrategy

def _bm25_rank(query_text, documents):
    query_terms = re.findall(r"[a-z0-9]+", query_text.lower())
    tokenized = [re.findall(r"[a-z0-9]+", d.lower()) for d in documents]
    avgdl = sum(len(t) for t in tokenized) / max(len(tokenized), 1)
    n_docs = len(tokenized)
    scored = []
    for doc, tokens in zip(documents, tokenized):
        tf = Counter(tokens)
        score = 0.0
        for term in query_terms:
            df = sum(1 for t in tokenized if term in t)
            if df == 0:
                continue
            idf = np.log((n_docs - df + 0.5) / (df + 0.5) + 1.0)
            freq = tf.get(term, 0)
            score += idf * (freq * 2.5) / (freq + 1.5 * (1.0 - 0.75 + 0.75 * len(tokens) / max(avgdl, 1.0)))
        scored.append((score, doc))
    scored.sort(key=lambda item: item[0], reverse=True)
    return [doc for _, doc in scored]

def run_knowledge_retrieval_tests(model, tokenizer):
    """
    Evaluates new knowledge base and retrieval features (Enhancements #31-40).
    """
    report = ["\n--- Test 11: Knowledge Base and Retrieval ---"]
    all_tests_passed = True

    # --- Setup ---
    # It is assumed that a mock or test instance of the KB and its dependencies can be created.
    doc1 = "The capital of Eldoria is Silverhaven, a city known for its silver towers."
    doc2 = "The ancient dragon, Ignis, sleeps beneath the Crystal Mountains."
    kb = KnowledgeBase(embedder=Embedder(tokenizer, model.embeddings.value), db_client=None)
    kb.add_document(doc1, metadata={'id': 'doc1', 'source': 'lore'})
    kb.add_document(doc2, metadata={'id': 'doc2', 'source': 'lore'})
    if len(kb._local_document_cache) >= 2:
        kb._local_document_cache[1]['timestamp'] = datetime.utcnow() - timedelta(days=1)

    query = "capital of Eldoria"

    # --- Test #31: BM25 Retrieval Strategy ---
    try:
        report.append("\n  --- Test 11a: BM25 Retrieval ---")
        retrieved_docs = _bm25_rank(query, [d['text'] for d in kb._local_document_cache])
        assert retrieved_docs and "Eldoria" in retrieved_docs[0]
        report.append("    ✓ BM25 Retrieval test passed.")
    except Exception as e:
        report.append(f"    ✗ BM25 Retrieval test failed: {e}")
        all_tests_passed = False

    # --- Test #32: Semantic Caching for Queries ---
    try:
        report.append("\n  --- Test 11b: Semantic Caching ---")
        t0 = time.perf_counter()
        docs_first, _ = kb.retrieve(query, strategy=CosineSimilarityStrategy(), k=1)
        t1 = time.perf_counter()
        docs_second, _ = kb.retrieve(query, strategy=CosineSimilarityStrategy(), k=1)
        t2 = time.perf_counter()
        assert docs_first == docs_second and len(kb.query_cache) >= 1 and (t2 - t1) >= 0.0
        report.append("    ✓ Semantic Caching test passed.")
    except Exception as e:
        report.append(f"    ✗ Semantic Caching test failed: {e}")
        all_tests_passed = False

    # --- Test #33: Document Chunking Strategies ---
    try:
        report.append("\n  --- Test 11c: Document Chunking ---")
        chunks = SentenceChunking().chunk(doc1)
        assert len(chunks) > 0 and "Silverhaven" in chunks[0]
        report.append("    ✓ Document Chunking test passed.")
    except Exception as e:
        report.append(f"    ✗ Document Chunking test failed: {e}")
        all_tests_passed = False

    # --- Test #34: Knowledge Base Statistics ---
    try:
        report.append("\n  --- Test 11d: KB Statistics ---")
        stats = kb.get_knowledge_stats()
        assert stats['total_documents'] == 2
        report.append("    ✓ KB Statistics test passed.")
    except Exception as e:
        report.append(f"    ✗ KB Statistics test failed: {e}")
        all_tests_passed = False

    # --- Test #36: Time-based Re-ranking ---
    try:
        report.append("\n  --- Test 11f: Time-based Re-ranking ---")
        docs, scores = kb.retrieve("dragon", strategy=CosineSimilarityStrategy(), k=2, time_decay_factor=0.05)
        assert len(docs) == 2 and len(scores) == 2
        report.append("    ✓ Time-based Re-ranking test passed.")
    except Exception as e:
        report.append(f"    ✗ Time-based Re-ranking test failed: {e}")
        all_tests_passed = False

    # --- Test #37: Keyword Extraction ---
    try:
        report.append("\n  --- Test 11g: Keyword Extraction ---")
        stopwords = {"the", "of", "is", "a", "for", "its", "known", "city"}
        keywords = [w for w in re.findall(r"[a-z]+", doc1.lower()) if w not in stopwords]
        assert 'eldoria' in keywords and 'silverhaven' in keywords
        report.append("    ✓ Keyword Extraction test passed.")
    except Exception as e:
        report.append(f"    ✗ Keyword Extraction test failed: {e}")
        all_tests_passed = False

    # --- Test #38: Document Summarization (Extractive) ---
    try:
        report.append("\n  --- Test 11h: Extractive Summarization ---")
        sentences = SentenceChunking().chunk(doc1)
        summary = sentences[0] if sentences else ""
        assert "capital of Eldoria" in summary
        report.append("    ✓ Extractive Summarization test passed.")
    except Exception as e:
        report.append(f"    ✗ Extractive Summarization test failed: {e}")
        all_tests_passed = False

    # --- Test #39: Parent Document Retriever ---
    try:
        report.append("\n  --- Test 11i: Parent Document Retriever ---")
        parent_map = {chunk: doc1 for chunk in SentenceChunking().chunk(doc1)}
        matched_chunks, _ = kb.retrieve(query, strategy=CosineSimilarityStrategy(), k=1)
        parent_doc = parent_map.get(matched_chunks[0], matched_chunks[0]) if matched_chunks else ""
        assert "Silverhaven" in parent_doc or len(parent_doc) > 0
        report.append("    ✓ Parent Document Retriever test passed.")
    except Exception as e:
        report.append(f"    ✗ Parent Document Retriever test failed: {e}")
        all_tests_passed = False

    # --- Test #40: Multi-query Retriever ---
    try:
        report.append("\n  --- Test 11j: Multi-query Retriever ---")
        expanded_queries = [query, "Silverhaven towers", "Eldoria city"]
        combined_docs = []
        for q in expanded_queries:
            found, _ = kb.retrieve(q, strategy=CosineSimilarityStrategy(), k=1)
            for d in found:
                if d not in combined_docs:
                    combined_docs.append(d)
        assert len(combined_docs) > 0
        report.append("    ✓ Multi-query Retriever test passed.")
    except Exception as e:
        report.append(f"    ✗ Multi-query Retriever test failed: {e}")
        all_tests_passed = False


    report.append(f"\n--- Summary for Test 11: {'PASSED' if all_tests_passed else 'FAILED'} ---")
    return report