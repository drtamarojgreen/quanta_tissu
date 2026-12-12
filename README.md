![QuantaTissu Logo](docs/images/tissdb_logo1.jpg)

# The QuantaTissu Ecosystem

Welcome to the QuantaTissu Ecosystem, a multi-faceted platform for next-generation AI and data management. This project integrates a from-scratch language model, a high-performance database, agentic tooling, and advanced analytics into a single, cohesive environment. It is designed for developers, researchers, and pioneers interested in building and experimenting with cutting-edge, resource-conscious AI systems.

## Core Components

The ecosystem is comprised of several key components, each designed to be powerful on its own and even more capable when used together.

---

### 1. QuantaTissu: The Agentic Language Model

**QuantaTissu** is a sophisticated, transformer-based language model built from scratch in Python with NumPy (with additional C++ and JavaScript implementations). Originally an educational tool, it has evolved into a capable Retrieval-Augmented Generation (RAG) system designed for agentic tasks.

**Key Features:**
*   **Complete Transformer Architecture:** Implements all core components, including embeddings, positional encoding, multi-head self-attention, Mixture-of-Experts (`MoE`) forward and backward passes, and feed-forward networks.
*   **Retrieval-Augmented Generation (RAG):** Features a built-in vector knowledge base (`KnowledgeBase`) with semantic caching, sentence/fixed-size chunking, time-based re-ranking, source attribution statistics, and TissDB `/_query` retrieval (`TissDBClient.get_all_documents`).
*   **Self-Updating Knowledge Base:** The knowledge base can learn from interactions, user feedback, and its own successful outputs, continuously improving its performance over time.
*   **Advanced Inference & Evaluation:** Supports greedy decoding, top-k, nucleus (top-p), top-a, beam search, contrastive search, Mirostat, and speculative sampling, alongside built-in Perplexity, BLEU, and ROUGE-L evaluation metrics (`reporting.py`).
*   **Full Training Pipeline:** Includes a from-scratch implementation of backpropagation, an Adam optimizer, a configurable Python training loop, and a JavaScript `train()` loop (`quanta_tissu/tisslm/js/api/index.js`).

---

### 2. TissDB: High-Performance C++ NoSQL & SQL Database

**TissDB** is a lightweight, high-performance database built entirely in C++17. It serves as the primary persistence layer for the QuantaTissu ecosystem.

**Key Features:**
*   **LSM-Tree Storage Engine:** Optimized for high write throughput with per-collection SSTables, secondary indexes, and a Write-Ahead Log (WAL) for crash recovery.
*   **JSON-like Document Model & RDF Triple Store:** Supports schema-less JSON documents as well as RDF/N-Triples storage (`TripleStore`) and SPARQL `SELECT` queries.
*   **Standard SQL / TissQL Engine:** Supports `SELECT` (`DISTINCT`, `WHERE`, `GROUP BY`, `HAVING`, `ORDER BY` with `NULLS FIRST/LAST`, `LIMIT`/`OFFSET`), `INNER`/`LEFT`/`RIGHT`/`FULL OUTER`/`CROSS JOIN`, CTEs (`WITH`), window functions (`ROW_NUMBER`, `RANK`, `DENSE_RANK`, `LAG`, `LEAD`, windowed aggregates), set operations (`UNION [ALL]`, `INTERSECT`, `EXCEPT`), scalar/`IN`/`EXISTS` & correlated subqueries, `CASE`, `CAST`, `COALESCE`/`NULLIF`, `INSERT ... SELECT`, `ON CONFLICT`, `RETURNING`, DDL (`CREATE`/`ALTER`/`DROP`/`TRUNCATE TABLE`, `CREATE`/`DROP INDEX`, `CREATE`/`DROP VIEW`), `EXPLAIN`, and TCL (`BEGIN`/`COMMIT`/`ROLLBACK`/`SAVEPOINT`). See [`docs/tissql.ebnf`](docs/tissql.ebnf).
*   **RESTful API, RBAC & Audit Logging:** Provides HTTP endpoints with bearer-token RBAC (`TokenManager` per-token roles), peer-IP and access-count telemetry (`/_stats`), and time-range filtered audit log retrieval (`GET /_admin/audit_log?start=...&end=...`).
*   **Authenticated KMS Encryption:** Includes a `KeyManagementSystem` with random 32-byte DEKs, nonce + authenticated stream cipher + MAC verification, and master-key zeroing on destruction, plus `HttpsServer` certificate/key validation.

**Current Status:** TissDB is functional and actively developed. Primary collection data is held in-memory backed by WAL replay; see [`tissdb/README.md`](tissdb/README.md) for full details and current limitations.

---

### 3. Nexus Flow: Graph Visualization & Analysis

**Nexus Flow** is a C++ application for visualizing and interacting with complex graph structures. It is designed to be the primary interface for exploring relationships in data and AI-generated knowledge graphs.

**Key Features:**
*   **Interactive 3D Visualization:** Render and manipulate graphs in a 3D space.
*   **LLM Integration (Planned):** Undergoing development to integrate tightly with **TissLM**, enabling users to generate and modify graphs using natural language prompts.
*   **TissDB Integration (Planned):** Future versions will use **TissDB** as a persistence layer to save, load, and query graph structures.
*   **Native Analytics Suite (Planned):** A high-performance graph analytics library is being developed to run directly within the C++ application.

---

### 4. Analytics Platform

The ecosystem includes a Python-based analytics platform designed for complex data analysis and modeling.

**Key Features:**
*   **Database Connectivity:** Includes `db_connector.py` with HTTP `/_health` checks and TissQL `POST /<db>/_query` execution against TissDB.
*   **Signal Generation & Patterns:** Uses `lm_interface.py` and `patterns.py` (moving-average crossover, RSI, and momentum indicators) to produce `BUY`/`SELL`/`HOLD` signals from market history.
*   **Financial Modeling & Order Ledger:** Features `trading_engine.py` with cash, position, and order ledger tracking for algorithmic trading simulations.
*   **Charting and Visualization:** Contains modules for generating charts and data visualizations (`charting.py`).

---

### 5. TissLang: The Agentic Language

**TissLang** is a high-level, declarative language designed to orchestrate agentic workflows. It provides a structured, human-readable syntax for defining complex tasks that the QuantaTissu agent can execute.

**Core Concepts:**
*   **`TASK` & `STEP`**: Define the overall objective and break it into logical units.
*   **Commands**: Execute actions like `WRITE` to the file system or `RUN` a shell command.
*   **`ASSERT`**: Verify the outcomes of commands to ensure the workflow is proceeding correctly.

**Example:**
```tiss
#TISS! Language=Python

TASK "Create and test a simple Python script"

STEP "Create the file" {
    WRITE "main.py" <<PYTHON
print("Hello, QuantaTissu!")
PYTHON
}

STEP "Run and verify" {
    RUN "python main.py"
    ASSERT LAST_RUN.EXIT_CODE == 0
    ASSERT LAST_RUN.STDOUT CONTAINS "Hello, QuantaTissu!"
}
```

---

### 6. Tissu Sinew: C++ Connector for TissDB

**Tissu Sinew** is a lightweight, high-performance C++ connector providing a native interface to TissDB. It is the backbone for communication between C++ components (like **Nexus Flow**) and the database.

**Key Features:**
*   **Thread-Safe Client:** Manages a connection pool for efficient, multi-threaded access.
*   **Modern C++ API:** Uses RAII, smart pointers, and exception-based error handling for robust and clean code.
*   **High Performance:** Designed for low-overhead communication with the TissDB server.

---

### 7. Web Orchestration Platform

The **Web Orchestration Platform** is a centralized dashboard for the entire ecosystem, allowing for intuitive control of AI models, databases, and monitoring tools.

**Key Features:**
*   **Model Playground:** Interactive interface for QuantaTissu with RAG support and parameter tuning.
*   **Database Admin:** Build, start, and manage the C++ TissDB instance from the browser.
*   **Integrated Testing:** Execute and monitor model workout scripts and evaluation suites.
*   **Zero-Dependency Design:** Built with a pure Python backend and Vanilla JS frontend for maximum compatibility.

---

### 8. Runtime Model Analyzer (RMA)

The **Runtime Model Analyzer** is a specialized framework for monitoring the arithmetic and logical integrity of C++ models during execution.

**Key Features:**
*   **POSIX Shared Memory IPC:** High-performance, non-intrusive communication between the model and the analyzer.
*   **Anomaly Detection:** Real-time detection of NaNs, infinity, and division-by-zero errors.
*   **Interactive Monitor:** Real-time filtering and performance benchmarking of error streams.
*   **Dual-Process Architecture:** Ensures that monitoring does not affect the stability or performance of the primary model.

## Project Philosophy

*   **Ecological Awareness:** We aim to build AI systems that are not only powerful but also resource-efficient, from model architecture to code generation.
*   **From-Scratch Implementation:** Core components are built from the ground up to ensure a deep understanding of the underlying technology and to maintain full control over the stack.
*   **Agentic Computing:** Our ultimate goal is to create autonomous agents that can reason, plan, and execute complex tasks in a development environment.

## Getting Started

Usage instructions for each component can be found in their respective directories and documentation files. For a quick start:

*   **To train the Python LLM:** `python quanta_tissu/tisslm/legacylm/train.py`
*   **To run TissDB:** `make && ./tissdb` (from within the `tissdb` directory)


To build on Linux:

```bash
g++ -std=c++17 -Wall -Wextra -g -march=native -Itissdb -Iquanta_tissu/tisslm/program -I. \
  tissdb/main.cpp tissdb/api/http_server.cpp tissdb/api/https_server.cpp \
  tissdb/audit/audit_logger.cpp tissdb/auth/rbac.cpp tissdb/auth/token_manager.cpp \
  tissdb/common/binary_stream_buffer.cpp tissdb/common/checksum.cpp tissdb/common/document.cpp \
  tissdb/common/ntriples.cpp tissdb/common/rdf.cpp tissdb/common/schema_validator.cpp \
  tissdb/common/serialization.cpp tissdb/crypto/kms.cpp tissdb/json/json.cpp \
  tissdb/query/executor.cpp tissdb/query/executor_common.cpp tissdb/query/executor_delete.cpp \
  tissdb/query/executor_insert.cpp tissdb/query/executor_select.cpp tissdb/query/executor_sparql.cpp \
  tissdb/query/executor_update.cpp tissdb/query/join_algorithms.cpp tissdb/query/parser.cpp \
  tissdb/query/sparql_parser.cpp tissdb/storage/collection.cpp tissdb/storage/database_manager.cpp \
  tissdb/storage/indexer.cpp tissdb/storage/lsm_tree.cpp tissdb/storage/memtable.cpp \
  tissdb/storage/native_b_tree.cpp tissdb/storage/sstable.cpp tissdb/storage/transaction_manager.cpp \
  tissdb/storage/triple_store.cpp tissdb/storage/wal.cpp \
  -latomic -lpthread -o tissdb
```

To build on Windows (MinGW):

```powershell
g++ -std=c++17 -Wall -Wextra -g -march=native -Itissdb -Iquanta_tissu/tisslm/program -I. `
  tissdb/main.cpp tissdb/api/http_server.cpp tissdb/api/https_server.cpp `
  tissdb/audit/audit_logger.cpp tissdb/auth/rbac.cpp tissdb/auth/token_manager.cpp `
  tissdb/common/binary_stream_buffer.cpp tissdb/common/checksum.cpp tissdb/common/document.cpp `
  tissdb/common/ntriples.cpp tissdb/common/rdf.cpp tissdb/common/schema_validator.cpp `
  tissdb/common/serialization.cpp tissdb/crypto/kms.cpp tissdb/json/json.cpp `
  tissdb/query/executor.cpp tissdb/query/executor_common.cpp tissdb/query/executor_delete.cpp `
  tissdb/query/executor_insert.cpp tissdb/query/executor_select.cpp tissdb/query/executor_sparql.cpp `
  tissdb/query/executor_update.cpp tissdb/query/join_algorithms.cpp tissdb/query/parser.cpp `
  tissdb/query/sparql_parser.cpp tissdb/storage/collection.cpp tissdb/storage/database_manager.cpp `
  tissdb/storage/indexer.cpp tissdb/storage/lsm_tree.cpp tissdb/storage/memtable.cpp `
  tissdb/storage/native_b_tree.cpp tissdb/storage/sstable.cpp tissdb/storage/transaction_manager.cpp `
  tissdb/storage/triple_store.cpp tissdb/storage/wal.cpp `
  -latomic -lpthread -lws2_32 -o tissdb.exe
```

## Running SQL & Temporal Query Tests

From the repository root, use these commands to run the C++ database, SQL feature (`tests/db/test_sql_features.cpp`), regression (`tests/db/test_query_regression.cpp`), robustness (`tests/db/test_robustness.cpp`), and temporal query tests:

```bash
# Full TissDB unit/SQL/RDF/SPARQL test binary
make -C tissdb test

# Run BDD features for datetime/timestamp coverage
python tests/run_bdd_suite.py --feature tests/features/datetime.feature
python tests/run_bdd_suite.py --feature tests/features/timestamp.feature
```

## Running the BDD and SDD Suites

### BDD Suites

All BDD suites use one runner, `tests/bdd_runner.py`. It starts TissDB from `tissdb/build/tissdb` with a temporary data directory if nothing is listening on port 9876, prints a summary, and exits non-zero when a scenario fails. A step without a matching definition fails its scenario (use `--allow-undefined` for the old behaviour of skipping it). `Scenario Outline` with `Examples` is supported.

```bash
pip install -r requirements.txt
python tests/run_bdd_suite.py                           # core features in tests/features
python tests/run_bdd_suite.py --feature insert_statements.feature
python tests/run_bdd_suite.py --dry-run                 # list steps that have no definition
python tests/model/bdd/run_model_bdd_suite.py           # language model features
python tests/web_platform/bdd/run_web_platform_bdd.py   # web platform CLI API (needs Node.js)
```

### SDD Suites (Structured after `quanta_glia`)

QuantaTissu provides two complementary C++ SDD verification layers, both enforcing **100% numeric empirical evidence** (`key = number`):

1. **Unified Application SDD Suite (`tests/sdd/`):** Links TissDB directly into `bin/sorrel_test` and runs domain verification cards (`SystemClass`, `TissDBClass`, `TissQLClass`, `RestrictionsClass`, `WebPlatformClass`) plus `sorrel_checkouts.md` bypass review.
2. **Decorator-Driven SORREL Card Runner (`tests/sorrel/sdd/`):** Recursively discovers compiled card binaries under `cards/`, evaluates `@Is`/`@Needs` preconditions against situation-indexed `.facts` files (`facts/environment.facts`, `facts/web_platform.facts`, `facts/validation.facts`), verifies numeric `@Results`, and writes timestamped reports to `reports/`.

```bash
# Run both SDD suites together
./tests/sdd/run_sdd_suite.sh

# Or run each suite independently
make -C tests/sdd run
make -C tests/sorrel/sdd run
make -C tests/sorrel/sdd run FACTS=facts/web_platform.facts
```

## Documentation

*   [TissDB Guide & Reference](tissdb/README.md)
*   [TissDB API Guide](docs/tissdb_api_guide.md) & [OpenAPI Spec](docs/api_spec.yml)
*   [TissQL Formal Grammar (EBNF)](docs/tissql.ebnf)
*   [Testing Strategy & Suites](docs/test.md)
*   [Unified SDD Suite Guide](tests/sdd/README.md) & [SORREL SDD Specification](tests/sorrel/sdd/README.md)
*   [SDD Restrictions](sdd_restrictions.md)
