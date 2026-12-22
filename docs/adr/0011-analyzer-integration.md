# ADR 0011 — Analyzer integration

**Status** Accepted in MS-012

## Context

MS-011 added a Unicode tokenizer, but the index and every query path called the ASCII tokenizer
directly. A query matches only when it is analyzed like the documents. Choosing the analyzer in
several places would let the two sides drift apart without any visible error.

## Decision

`Analyzer` names the supported choices: `ascii`, `unicode_default`, and `unicode_turkish`.
`InvertedIndex` takes one at construction and keeps it for its lifetime. Insertion, `BM25Scorer`,
and `search` read it from the index. The scoring and search signatures take no analyzer argument,
so an index and its queries cannot be configured differently through these calls.

The default constructor still selects ASCII, and existing callers compile and behave as before. The
constructor taking an analyzer is explicit. The CLI keeps using the default. MS-017 covers a command-line option.

`analyze(text, analyzer)` is the single dispatch point. Callers that need normalized terms for
`find_postings` should call it with `index.analyzer()`.

## Builds without ICU

The enumeration is the same in every build. A build without `MINISEARCH_ENABLE_UNICODE` throws
`std::invalid_argument` when an index is constructed with a Unicode analyzer, so the problem
appears before any document is read. Unknown enumeration values are rejected in the same way.

## Alternatives

- **An analyzer argument on each search call** allows the mismatch this record sets out to prevent.
- **A virtual analyzer interface** supports user extensions, but adds ownership, lifetime, and
  indirect calls for a closed set of three choices.
- **A template parameter on the index** removes the branch but duplicates the index code and pushes
  the choice into every function that accepts an index.
- **Storing byte offsets in postings** would help snippets, but ranked, Boolean, and phrase search
  need only positions. The tokenizers still return offsets to direct callers.

## Memory ownership, exception safety, and complexity

The analyzer is a one-byte value stored in the index. Dispatch is one branch per call and allocates
nothing. Analysis finishes before the index changes, so invalid UTF-8 or a failed ICU allocation
preserves logical contents and does not consume a document ID. A zero-limit search still validates
its query. Analysis costs are those of the selected tokenizer in
[ADR 0005](0005-ascii-tokenizer.md) and [ADR 0010](0010-unicode-tokenizer.md).

## Known limitations

- The analyzer applies to the whole index. There is no language detection or per-document choice.
- The Turkish profile folds English capitals too, so `INDEX` becomes `ındex` and does not match
  `index`. Mixed-language collections need to choose the less harmful profile.
- Direct lookups such as `find_postings` take an already normalized term and cannot detect one
  produced by another analyzer.
- A persistent index format will need to store the analyzer and the ICU Unicode version.
