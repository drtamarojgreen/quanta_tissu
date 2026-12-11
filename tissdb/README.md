# TissDB

TissDB is a lightweight, high-performance NoSQL database built from scratch in C++. It is designed to be a simple, embeddable database for C++ applications.

## Features

*   **Multi-Database Support:** TissDB can manage multiple, isolated databases on a single server instance. Each database has its own collections and data.
*   **Collection Management:** Create, delete, and list collections within each database.
*   **Write-Ahead Log (WAL):** Data is written to a WAL to ensure durability and allow for recovery upon restart.
*   **JSON-like Document Model:** TissDB stores data in a flexible, JSON-like document model.
*   **TissQL Query Language:** TissDB provides a simple, SQL-like query language called TissQL for querying data.
*   **RDF and N-Triples:** TissDB stores RDF triples (IRIs, blank nodes, and literals with XSD datatypes or language tags) and loads them from [N-Triples](https://www.w3.org/TR/n-triples/) over HTTP or from files at startup.
*   **SPARQL Queries:** RDF data can be queried with SPARQL `SELECT`, including joins across triple patterns, `FILTER`, `OPTIONAL`, `ORDER BY`, `LIMIT`, and `OFFSET`. A query is treated as SPARQL when it starts with the `PREFIX` keyword.
*   **RESTful API:** TissDB provides a RESTful API for interacting with the database.

## Building and Running

To build TissDB, you will need a C++17 compiler and `make`. You can build the project by running the `make` command from the `tissdb` directory:

```bash
# From the tissdb/ directory
make
```

This creates the executable `build/tissdb`. You can then run the database with:

```bash
./build/tissdb
```

By default, the database listens on 127.0.0.1 port 9876 (local connections only) and stores all its data in a directory named `tissdb_data`. Use `--bind 0.0.0.0` to accept connections from other machines or containers; the API tokens are fixed, well-known values, so only do that on a trusted network.

### Command-Line Options

| Option | Description |
| --- | --- |
| `-h`, `--help` | Show the help message and exit. |
| `--port <port>` | Port to listen on (default: `9876`). |
| `--bind <address>` | IPv4 address to listen on (default: `127.0.0.1`; `0.0.0.0` for all interfaces). |
| `--data-dir <path>` | Data directory (default: `tissdb_data`). |
| `--import-ntriples <file>` | Load an N-Triples file before the server starts. Can be repeated to load several files. |
| `--import-db <name>` | Database that `--import-ntriples` loads into (default: `main_db`). It is created if it does not exist. |

For example, to start the server with two N-Triples files loaded into a database called `graph`:

```bash
./build/tissdb --import-ntriples people.nt --import-ntriples places.nt --import-db graph
```

Each file is read and fully parsed before anything is stored, so a file with an error loads nothing. If a file cannot be read or contains an error, TissDB prints the problem (including the line number) and exits with status 1 instead of serving partially imported data; files listed before the failing one stay loaded.

## Querying

Queries are sent with `POST /<db>/_query` (or `POST /<db>/<collection>/_query`) and a JSON body of the form `{"query": "..."}`. All endpoints except `/_health` require an `Authorization: Bearer <token>` header.

```bash
curl -X POST -H "Authorization: Bearer static_test_token" \
     -d '{"query": "SELECT name, price FROM products WHERE price > 100"}' \
     http://localhost:9876/main_db/_query
```

The result is a JSON array with one object per row.

Values can be passed separately from the query text: each `?` in the query is replaced, in order, by an element of a `params` array (strings, numbers, booleans or `null`). This avoids quoting problems and query injection:

```bash
curl -X POST -H "Authorization: Bearer static_test_token" \
     -d '{"query": "SELECT * FROM products WHERE brand = ? AND price < ?", "params": ["AudioPhonic", 100]}' \
     http://localhost:9876/main_db/_query
```

A request holds exactly one statement (an optional trailing `;` is allowed). Malformed requests and invalid queries are answered with `400 Bad Request` and a message; requests for a database or collection that does not exist get `404 Not Found`.

### TissQL

TissQL is TissDB's SQL-like language for documents (`SELECT`, `INSERT`, `UPDATE`, `DELETE`, `WHERE`, `ORDER BY`, `LIMIT`, `GROUP BY`, aggregates, `JOIN`, `UNION`, and more). See [`docs/tissql.ebnf`](../docs/tissql.ebnf) for the grammar. String literals use single quotes (`'it''s'` for a quote inside a string); `--` starts a comment that runs to the end of the line; numbers may be negative. `INSERT INTO c (_id, ...) VALUES ('my-id', ...)` sets the document's ID (an `INSERT` with an `_id` that already exists fails); without `_id`, a random ID is assigned. A quoted ISO 8601 timestamp in a query, such as `'2026-12-01T10:00:00Z'`, is compared as a timestamp, including against string fields that hold ISO 8601 values. Adding SPARQL support did not change how TissQL queries are parsed or what they return; this is checked by regression tests (see [Testing](#testing)).

### SPARQL

A query whose first keyword is `PREFIX` (case-insensitive, after optional whitespace and `#` comments) is parsed as SPARQL; every other query is parsed as TissQL. SPARQL queries run over the database's RDF triples (see [Storing RDF](#storing-rdf)).

```sparql
PREFIX ex: <http://example.org/>
SELECT ?name ?email ?age
WHERE {
  ?person a ex:Person ;
          ex:name ?name .
  OPTIONAL { ?person ex:email ?email }
  OPTIONAL { ?person ex:age ?age FILTER(?age >= 18) }
  FILTER(regex(?name, "^A", "i"))
}
ORDER BY DESC(?age)
LIMIT 10
```

Supported:

*   **Prologue:** `PREFIX` declarations (including the empty prefix `:`) and `BASE` (relative IRIs are appended to the base).
*   **Projection:** `SELECT ?a ?b ...` or `SELECT *`, with optional `DISTINCT` (`REDUCED` is accepted and ignored).
*   **Triple patterns:** variables (`?x` or `$x`), IRIs (`<...>` or prefixed names), literals (strings with `@lang` or `^^datatype`, integers, decimals, doubles, `true`/`false`), blank nodes (`_:b`, which act as variables that are never projected), the `a` shorthand for `rdf:type`, and the `;` and `,` abbreviations.
*   **Joins:** triple patterns that share a variable are joined on it.
*   **`OPTIONAL { ... }`:** left join; solutions with no optional match are kept with the optional variables unbound. Optionals can be nested and repeated, and are evaluated in order, so `{ A OPTIONAL { B } C }` means "A, optionally B, then C". A `FILTER` inside an `OPTIONAL` only decides whether the optional part matches; a `FILTER` outside removes whole solutions. `OPTIONAL { ... } FILTER(!BOUND(?x))` finds solutions without a match.
*   **`FILTER`:** `=`, `!=`, `<`, `>`, `<=`, `>=`, `&&`, `||`, `!`, parentheses, and the functions `BOUND`, `STR`, `LANG`, `DATATYPE`, `isIRI`/`isURI`, `isBlank`, `isLiteral`, `isNumeric`, `REGEX` (with optional `"i"` flag), `CONTAINS`, `STRSTARTS`, `STRENDS`, `sameTerm`, and `langMatches`. Numbers compare by value, strings, dates and dateTimes lexically. As in SPARQL, an expression error (such as comparing a number with an IRI) makes the filter false.
*   **Solution modifiers:** `ORDER BY ?v`, `ASC(?v)`, `DESC(?v)` (several keys allowed), `LIMIT n`, `OFFSET n`.

Not supported: `UNION`, `MINUS`, `GRAPH`, `BIND`, `VALUES`, `SERVICE`, nested `{ ... }` groups other than `OPTIONAL`, expressions or aggregates in `SELECT`, `GROUP BY`/`HAVING`, arithmetic, property paths, and the `CONSTRUCT`, `ASK` and `DESCRIBE` query forms. These are rejected with an error that names the unsupported feature.

**Results.** Each solution is returned as one JSON object. Every bound, projected variable becomes a key (without the `?`) whose value is the term in N-Triples syntax, as in the SPARQL TSV results format: `<http://example.org/alice>`, `_:b0`, `"Alice"`, `"Bonjour"@fr`, `"34"^^<http://www.w3.org/2001/XMLSchema#integer>`. Unbound variables (for example from an `OPTIONAL` that did not match) are left out of that row. Each row also has an `_id` holding its position in the result.

```json
[
  {"_id": "0", "email": "\"alice@example.org\"", "name": "\"Alice\""},
  {"_id": "1", "name": "\"Bob\""}
]
```

**Errors.** An invalid SPARQL query is answered with `400 Bad Request` and a plain-text message that says what is wrong and where, using 1-based line and column numbers:

```text
SPARQL syntax error at line 4, column 6: undeclared prefix 'nope:'; declare it with PREFIX nope: <namespace-iri>
SPARQL syntax error at line 1, column 63: UNION is not supported
SPARQL syntax error at line 1, column 70: REGEX expects 2 or 3 arguments but got 1
SPARQL syntax error at line 1, column 63: missing '}' to close the '{' at line 1, column 50
```

In C++ the parser throws `TissDB::Query::SparqlSyntaxError` (derived from `std::runtime_error`), which also provides `line()`, `column()`, and `detail()` (the message without the position prefix).

## Storing RDF

### RDF datatypes

`common/rdf.h` defines the RDF data model: `Rdf::Term` (an IRI, blank node, or literal) and `Rdf::Triple`. Literals always carry a datatype IRI: a literal without one is an `xsd:string`, and a language-tagged literal is an `rdf:langString` with a lowercased tag, following RDF 1.1. Constants for common `xsd:` datatypes are provided in `Rdf::XSD`. Numeric literals (`xsd:integer`, `xsd:decimal`, `xsd:double`, `xsd:float`, and the derived integer types) can be read with `Term::numeric_value()`.

### N-Triples

`common/ntriples.h` parses and serializes N-Triples: one triple per line, `#` comments, blank lines, Windows (CRLF) line endings, string escapes (`\t \b \n \r \f \" \' \\`) and Unicode escapes (`\uXXXX`, `\UXXXXXXXX`). Malformed input throws `NTriples::ParseError`, whose message and `line()` give the 1-based line number.

### Triple store

Triples are stored in an ordinary collection named `rdf_triples` in each database, managed by `Storage::TripleStore` (`storage/triple_store.h`). Each triple is one document whose ID is the triple's N-Triples line, so loading the same triple twice stores it once, and whose `subject`, `predicate`, and `object` fields hold the N-Triples form of each term. The triples are therefore persisted and recovered through the WAL like any other documents.

### Loading N-Triples

*   **HTTP endpoint:** `POST /<db>/_ntriples` with an N-Triples document as the request body. The response is `{"loaded": n}`, where `n` is the number of triples that were not already present. Malformed input is rejected with `400 Bad Request` and the parse error, and nothing from that request is stored. The database must already exist.

    ```bash
    curl -X POST -H "Authorization: Bearer static_test_token" \
         --data-binary @people.nt http://localhost:9876/main_db/_ntriples
    ```

*   **File import at startup:** `--import-ntriples <file>` (see [Command-Line Options](#command-line-options)).
*   **From C++:** `TripleStore::load_ntriples(text)`, `TripleStore::load_ntriples_file(path)`, or `Storage::import_ntriples_file(manager, db_name, path)`, which creates the database if needed and only does so once the file has parsed successfully.

### Web platform

The QuantaTissu web platform (`web_platform/`) has a **Query Browser** tab that runs TissQL or SPARQL queries against a chosen database and shows the results in a sortable, paginated table, together with any error message. The same tab can import an N-Triples file into the selected database. It uses the platform endpoints `POST /api/db/query` (`{"db_name": ..., "query": ...}`) and `POST /api/db/ntriples` (`{"db_name": ..., "data": "<n-triples>"}`), which forward to the TissDB endpoints above. Uploads through the platform are limited to 10 MB; use `--import-ntriples` for larger files.

## Changes in Behavior

### Robustness and TissQL fixes

*   **Restarts no longer fail after certain writes.** A write to a collection that does not exist used to be logged to the write-ahead log before it failed; every later start then stopped with `Collection not found`. Such writes are now rejected without being logged. More generally, a write is applied first and logged only if it succeeded, so writes rejected by a primary, foreign or unique key are never replayed. When an older log does contain an entry that cannot be applied, recovery skips it with a warning instead of refusing to start, which reproduces the state the server had.
*   **Indexes survive restarts.** After creating an index, the server used to fail at the next start (`Failed to parse manifest file: map::at`). Index definitions (including timestamp indexes) are now restored, and their contents are rebuilt from the write-ahead log, so updated or deleted documents no longer leave stale index entries.
*   **Deleted collections stay deleted** after a restart (deletions were not replayed).
*   **`LIMIT` is applied** (after `ORDER BY`). It used to be parsed and ignored.
*   **`params` are used.** The HTTP API ignored the `params` array of a query request.
*   **One statement per query.** Text after the end of a statement used to be ignored silently, so in `SELECT ...; DELETE ...` only the `SELECT` ran, and unsupported clauses such as `HAVING` were dropped without an error (returning rows that do not satisfy them). Both are now syntax errors.
*   **Stricter tokenizer.** Unknown characters (for example `"`) and unterminated strings were silently dropped or accepted; they are now errors. `--` comments and negative numbers are supported.
*   **Comparisons.** A string is treated as a number only when the whole string is a number (`'2026-12-01'` used to equal `2026`). A timestamp literal compared with a string field holding an ISO 8601 value compares the two as timestamps; other comparisons between a timestamp and a non-timestamp are false.
*   **`INSERT` can set `_id`.** An `_id` column used to be stored as an ordinary field while the document got a random key. `UPDATE ... SET _id` is rejected.
*   **HTTP status codes.** Invalid queries and malformed bodies return `400` instead of `500`; a missing database or collection returns `404`.
*   **Local-only by default.** The server binds `127.0.0.1` unless `--bind` says otherwise (`docker-compose.yml` passes `--bind 0.0.0.0`).
*   **Tissu Sinew** now writes string parameters as TissQL single-quoted literals; it used to produce double-quoted strings, which TissQL does not support.

### RDF and SPARQL

The following changed along with the RDF and SPARQL support:

*   **Queries starting with `PREFIX`** are now parsed as SPARQL. Previously they failed with `Unsupported statement type`. No TissQL statement starts with `PREFIX`, so TissQL queries are unaffected; collections and fields whose names merely begin with "prefix" still work as before.
*   **JSON strings are now escaped.** API responses previously wrote `"`, `\`, and control characters inside strings unescaped, which produced invalid JSON for such values. They are now escaped (`\"`, `\\`, `\n`, `\u0001`, ...). Output for strings without these characters is byte-for-byte unchanged. The JSON parser also now accepts `\uXXXX` escapes (including surrogate pairs). As a side effect, index entries for document IDs that contain quotes are now stored correctly.

## Testing

The unit tests live in `tests/db/` and are built by `make test`. The tests for these features are:

*   `test_rdf.cpp`: RDF terms and datatypes, N-Triples parsing and serialization, the triple store, file import, and persistence across restarts.
*   `test_sparql.cpp`: detection by `PREFIX`, parsing, joins, `FILTER`, `OPTIONAL`, solution modifiers, and the exact error message (including line and column) for each kind of invalid query.
*   `test_query_regression.cpp`: runs a fixed set of existing TissQL queries (selects, filters, `LIKE`, `BETWEEN`, ordering, aggregates, grouping, joins, unions, parameters, dates and timestamps, inserts, updates, deletes, and invalid queries) and checks that they return exactly the results, value types, and error messages recorded from the code before SPARQL support was added. It also checks that JSON output for ordinary values is unchanged.
*   `test_json.cpp`: JSON string escaping and `\u` escapes.

*   `test_robustness.cpp`: restarts after writes to missing collections, constraint violations, collection deletion and index changes; recovery from older logs; `LIMIT`; statement, comment, negative-number and string handling; timestamp and numeric comparisons; `_id` in `INSERT` and `UPDATE`.

`make test` runs the tests in a fresh `build/test_run` directory (tests create data directories in their working directory, and leftovers from an earlier run used to change the results) and exits with a non-zero status when any test fails. Some older tests still fail; they are not related to the features above.

`make test-http` starts a throwaway server and runs `tests/db/test_bdd_crud.cpp`, a CRUD scenario over HTTP that also checks parameters and status codes.

## Current Limitations

*   **In-Memory Storage Model:** While a Write-Ahead Log ensures durability, the primary data structures (collections) are still held in-memory. The database must replay the WAL on startup to restore state.
*   **Index contents are rebuilt at startup:** index definitions are saved, and their contents are rebuilt while the write-ahead log is replayed.
*   **The write-ahead log is never compacted:** it holds every write since the database was created and is replayed in full on each start, so it grows without bound and startup time grows with it.
*   **Fixed API tokens:** `static_test_token` (full access) and `read_only_token` are hard-coded.
*   **In-Progress Transaction Support:** The API includes endpoints for transactions, but the implementation is not yet complete.
*   **No Replication or Sharding:** The database does not yet support replication or sharding.
*   **SPARQL Scale:** SPARQL queries scan the database's `rdf_triples` collection and join with nested loops, which suits modest graphs; large graphs would need triple indexes and hash joins. Only the `SELECT` subset described above is supported.
*   **Single RDF Graph per Database:** Each database has one default graph; named graphs are not supported.

## Documentation

For API details, see the [TissDB API Guide](../docs/tissdb_api_guide.md) and the [TissQL grammar](../docs/tissql.ebnf).
