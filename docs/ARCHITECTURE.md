# Architecture

MiniSearch is a C++20 library and terminal application. The `minisearch` executable
handles startup arguments and delegates the session to `minisearch_cli`. That target
handles bounded command and file reading, owns the session's index, and formats
results. It links to `minisearch_core`, which publishes the include directory and
C++20 requirement. The core owns the tokenizer, positional index, BM25 scorer,
and Top-K retrieval and has no terminal dependency.

## Document indexing

```mermaid
flowchart TD
    Raw["Document"] --> Tokenizer["Analyzer selected by the index"]
    Tokenizer --> Tokens["Owned normalized terms, positions, and byte offsets"]
    Tokens --> Group["Group positions by term in this document"]
    Group --> Prepare["Resolve term IDs and prepare storage"]
    Prepare --> Dictionary["Insert new terms into the term dictionary"]
    Dictionary --> Commit["Commit the document"]
    Commit --> Postings["Ordered positional posting lists"]
    Commit --> Stats["Document lengths and corpus statistics"]
```

The dictionary maps terms to stable internal IDs. Each posting owns a document ID
and a DynamicArray of zero-based positions. Posting lists are ordered by increasing
document ID. The index retains lengths and statistics for scoring. The tokenizer's
byte offsets are available to callers of the tokenizer. Posting lists retain token
positions.

Insertion stages the new document and reserves growth before committing postings and
statistics. If dictionary insertion fails, it erases the newly inserted dictionary
entries without allocating. A failed insertion preserves logical index state. Posting
views must be acquired again after any insertion attempt.

## Analyzers

An index fixes its `Analyzer` at construction. Insertion, BM25, and ranked search all call
`analyze` with that value, so documents and queries share one set of rules. ASCII is the default.
See [ADR 0011](adr/0011-analyzer-integration.md).

Builds with `MINISEARCH_ENABLE_UNICODE=ON` add `UnicodeTokenizer` to the core and link ICU
privately. It returns the same `Token` records as the ASCII tokenizer and backs the
`unicode_default` and `unicode_turkish` analyzers. Other builds reject those choices. See [ADR 0010](adr/0010-unicode-tokenizer.md).

## Query parsing

`parse_query` turns Boolean and phrase syntax into a `Query`, an immutable tree stored in
post-order with its normalized terms and analyzer. It has no dependency on an index and is not part
of ranked search yet. See [ADR 0012](adr/0012-query-language.md).

## Ranked search

```mermaid
flowchart TD
    Query["Query"] --> Tokens["Analyze with the index's analyzer"]
    Tokens -->|Zero limit| Empty["Empty result"]
    Tokens -->|Positive limit| Unique["Sort and deduplicate terms"]
    Unique --> Lookup["Look up term dictionary"]
    Lookup --> Postings["Traverse matching posting lists"]
    Postings --> Scores["Accumulate BM25 scores"]
    Stats["Corpus statistics and document lengths"] --> Scores
    Scores --> Heap["Select with bounded MinHeap"]
    Heap --> Results["Extract and reverse ranked Top-K"]
```

Both the BM25 scorer and ranked search call the same candidate accumulator. It
looks up each unique term, calculates its positive IDF from corpus and posting
counts, and walks the posting list to add a contribution for each matching
document. A hash table maps document IDs to rows of the score array.
`BM25Scorer::score_query` sorts the resulting array by document ID. The ranked
`search` path passes the unsorted candidates directly to the heap selector.

The ranked path scores all candidates for positive K. Of C candidates the heap
retains at most H = min(K, C). The root is the worst retained candidate, using
lower score first and larger document ID first on exact ties. Popping and
reversing yields the desired ranking. A zero limit still validates the query
but skips dictionary lookup and score accumulation.

With well-distributed hashes, the posting walk has expected O(M) accumulation
cost for M visited postings, in addition to tokenization, term comparisons,
and term hashing. Candidate storage is O(C). For H ≥ 1, heap selection takes
O(C log(H + 1)), and extraction takes O(H log(H + 1)). Heap and result buffers
each use O(H) storage. Peak additional search space is O(B + T + C + H + 1) for
B query bytes and T tokens. See [ADR 0008](adr/0008-top-k-retrieval.md) for the
dictionary, string comparison, and collision costs.

## Test architecture

```mermaid
flowchart LR
    Unit["Unit tests"] --> Core["Core and CLI targets"]
    Integration["Stateful and metamorphic integration tests"] --> Core
    Integration --> Oracle["Independent raw-text reference model"]
    Executable["Executable session tests"] --> CLI["MiniSearch process"]
    Executable --> Oracle
    Faults["Allocation and I/O regressions"] --> Core
    Faults --> CLI
    Sanitizers["ASan and UBSan builds"] --> Unit
    Sanitizers --> Integration
    Sanitizers --> Executable
    Sanitizers --> Faults
    Fuzz["Opt-in libFuzzer targets"] --> Instrumented["Instrumented core and parser"]
    Fuzz --> Oracle
```

The core and session tests use GoogleTest. CTest discovers them and also runs
subprocess tests against the executable. The C++ reference model is used by
tests and fuzzers. Fuzzing compiles separate instrumented core and parser targets
and links libFuzzer into the harnesses. See [Testing](TESTING.md) for verification.

## Design records

- [ADR 0001](adr/0001-project-architecture.md) covers CMake target boundaries.
- [ADR 0002](adr/0002-dynamic-array.md), [ADR 0003](adr/0003-open-addressing-hash-table.md),
  and [ADR 0004](adr/0004-binary-min-heap.md) cover type requirements, exception
  guarantees, invalidation, and operation costs for the custom containers.
- [ADR 0005](adr/0005-ascii-tokenizer.md) defines token positions and offsets.
- [ADR 0006](adr/0006-positional-inverted-index.md) covers index storage, insertion
  rollback, and complexity.
- [ADR 0007](adr/0007-bm25-ranking.md) covers BM25 and its numeric contract.
- [ADR 0008](adr/0008-top-k-retrieval.md) covers ranked retrieval and exact ties.
- [ADR 0009](adr/0009-interactive-cli.md) covers CLI grammar, I/O, and resource limits.
- [ADR 0010](adr/0010-unicode-tokenizer.md) covers Unicode boundaries, normalization, and the
  optional ICU dependency.
- [ADR 0011](adr/0011-analyzer-integration.md) covers analyzer selection for indexes and queries.
- [ADR 0012](adr/0012-query-language.md) covers the query grammar, syntax tree, and errors.

The [roadmap](../ROADMAP.md) records the remaining v0.2.0 work.
