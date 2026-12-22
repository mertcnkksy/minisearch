# ADR 0010 — Unicode tokenizer

**Status** Accepted in MS-011

## Context

The ASCII tokenizer rejects every byte above `0x7F`, so MiniSearch cannot analyze Turkish or
other non-English text. The Query Engine milestone needs UTF-8 validation, Unicode term
boundaries, canonical normalization, and Turkish I handling. Unicode data tables are large and
versioned, and maintaining them by hand would add risk outside the retrieval focus of the project.

## Decision

Add `UnicodeTokenizer` beside the existing `Tokenizer` and use ICU4C for character properties,
normalization, and case folding. The feature is opt-in through `MINISEARCH_ENABLE_UNICODE`.
Default builds neither search for nor link ICU. The index, BM25, ranked search, and CLI still use
the ASCII tokenizer. MS-012 covers their integration.

## Public API contract

`UnicodeTokenizer::tokenize(text, config)` returns the same `Token` records as the ASCII
tokenizer. The public header contains no ICU types and can be included in any build. Calling the
function requires a build with the option enabled, and otherwise fails at link time.

- Input must be well-formed UTF-8. The first ill-formed sequence throws `std::invalid_argument`
  with the message `Invalid UTF-8 at byte offset N`, where `N` is where that sequence starts.
  Overlong forms, surrogates, values above U+10FFFF, and truncated sequences are ill-formed.
- Letters (general category L) and decimal digits (Nd) start or extend a token. Combining marks
  (M) extend an open token. Everything else separates, including marks without an open token,
  NUL, the byte order mark, controls, format characters, letter numbers, and emoji.
- Positions are contiguous and zero-based. Offsets are half-open byte ranges in the original
  input, so a term can be shorter or longer than its source range.
- Terms are owned, nonempty UTF-8.

## Normalization

Boundaries are found in the original text. Each token is then converted to NFC, case folded with
full mappings, and converted to NFC again. Composing first turns `I` followed by U+0307 into
U+0130 before folding. Composing afterwards restores NFC where folding exposes a new base letter,
as in sharp s followed by a dot above.

The profiles differ only in the mappings for dotted and dotless I. The Turkish profile passes
`U_FOLD_CASE_EXCLUDE_SPECIAL_I` to ICU. No process locale is read or changed.

| Input | Default | Turkish |
| --- | --- | --- |
| `I` | `i` | `ı` |
| `İ`, or `I` + U+0307 | `i` + U+0307 | `i` |
| `IŞIK` | `işik` | `ışık` |
| `İSTANBUL` | `i` + U+0307 + `stanbul` | `istanbul` |
| `Straße` | `strasse` | `strasse` |

On ASCII input the default profile produces the same tokens as the ASCII tokenizer.

## Alternatives

- **UAX #29 word segmentation** handles apostrophes and scripts without spaces better, but it
  needs a break iterator and would change existing ASCII boundaries such as `don't`.
- **A handwritten subset for Turkish** avoids ICU but leaves canonical equivalence incomplete.
- **A mandatory ICU dependency** simplifies the build matrix but burdens ASCII-only users.
- **NFKC** would merge compatibility forms such as superscripts, which loses distinctions that a
  source offset cannot explain to the user.

## Memory ownership and exception safety

All results and conversion buffers are local and owned. ICU's shared normalizer is immutable and
is never freed by the caller. Any failure destroys the partial result, and a later call starts
fresh. Allocation failures, including those inside ICU, surface as `std::bad_alloc`. A term that
exceeds ICU's 32-bit length limit, or a position outside `uint32_t`, throws `std::length_error`.
Other ICU errors, such as unusable data, throw `std::runtime_error`.

ICU caches the outcome of its one-time data initialization. If that first call fails, later calls
in the same process can keep failing. The allocation test therefore initializes ICU before it
injects failures at every observed C++ and ICU allocation.

Independent calls can run concurrently on unmodified input.

## Complexity

For `B` input bytes and `T` tokens, validation and classification take O(B), and the output uses
O(B + T) space because each mapping has bounded expansion. Each token also uses temporary UTF-16
buffers proportional to its length.

ICU puts combining marks into canonical order by inserting them one at a time, which takes O(r²)
time for a run of `r` marks in alternating classes. When a token contains adjacent marks, the
tokenizer first decomposes its marks and sorts each run by combining class, keeping the arrival
order within a class. Sorting alone is not enough, because marks such as U+0F73 have class zero but
decompose into marks that need reordering. The result is canonically equivalent, so terms do not
change. A run costs O(r log r) time and eight bytes per mark, and a call is O(B log B) at worst.

## Known limitations

- With the default profile `İSTANBUL` and `istanbul` are different terms. Use the Turkish profile
  for Turkish text, and the same profile for documents and queries.
- The Turkish mapping applies after composition. A capital I that composes with another mark, such
  as U+1ECA, folds to a dotted letter.
- Scripts written without spaces produce one token per uninterrupted run. There is no stemming.
- Zero-width joiners and non-joiners separate tokens.
- Classification follows the Unicode version of the linked ICU, so characters added in later
  versions can change terms. A persistent index will need to record that version.
- The build requires ICU 74 or newer, the oldest version covered by hosted CI.
