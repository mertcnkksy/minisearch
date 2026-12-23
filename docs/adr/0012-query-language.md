# ADR 0012 — Query language and syntax tree

**Status** Accepted in MS-013

## Context

Ranked search treats a query as a bag of terms. Boolean and phrase retrieval need a structured
query that keeps operators, grouping, and word order. Parsing is separate from execution, so
MS-014 and MS-015 can evaluate one tested representation.

## Decision

`parse_query(text, analyzer)` returns an immutable `Query`. The existing `search` function and the
CLI do not use it, so `AND` and quotes remain ordinary text there.

```text
query        = [ alternatives ]
alternatives = chain { [ "OR" ] chain }
chain        = operand { ( "AND" | "NOT" | "AND" "NOT" ) operand }
operand      = word | '"' text '"' | "(" alternatives ")"
```

| Query | Meaning |
| --- | --- |
| `data search` | `data OR search` |
| `a b AND c` | `a OR (b AND c)` |
| `a NOT b`, `a AND NOT b` | Matches `a` without `b` |
| `a NOT b NOT c` | `(a NOT b) NOT c` |
| `"data structures"` | Both terms in order |
| `C++20` | `c OR 20`, as one operand |

- Operators are whole uppercase words delimited by ASCII whitespace, parentheses, or quotes.
  `and` and `"AND"` are ordinary text. Quotes have no escape sequence.
- Adjacent operands are alternatives, which matches ranked search. A query without operators,
  parentheses, or quotes keeps exactly the terms that `search` would use.
- `NOT` filters the operand before it. A query such as `NOT java` or `a OR NOT b` would match most
  of the corpus without a term to rank by, so it is an error.
- A word without searchable terms, such as `++`, is skipped between alternatives. Next to an
  operator it is an error, because dropping it would silently change the result.
- An empty query, or one with only unsearchable words, is valid and matches nothing.

## Syntax tree

Nodes are stored in one vector in post-order and terms in another. A leaf refers to a range of
terms, and a parent records its number of children. The root is last. Evaluation can therefore walk
the nodes once with a stack of operand results. Chains of `AND` and lists of alternatives become
single nodes with several children. Parentheses add no node of their own.

`Query` keeps its analyzer so that execution can reject an index that uses a different one.

## Errors

`QuerySyntaxError` derives from `std::invalid_argument` and carries the byte offset of the
construct that caused it. The whole text is analyzed first. Unsupported bytes and invalid UTF-8 are
therefore reported by the analyzer, with offsets into the complete query, before syntax errors.

## Alternatives

- **Recursive descent** is shorter, but its stack depth depends on the input and would need an
  arbitrary nesting limit. The parser keeps its open groups in a vector instead.
- **Heap-allocated nodes with owning pointers** need one allocation per node and recursive or
  specially written destruction.
- **Adjacent operands as AND** is common in web search, but would give the same words different
  matches here and in `search`.
- **Unary NOT** needs the complement of a result set and has no useful ranking on its own.

## Memory ownership, exception safety, and complexity

The query owns its terms and borrows nothing from the source text or an index. Parsing has no shared
state. Any failure, including a failed allocation, destroys the partial tree and propagates.

After analysis, parsing takes O(B + T) time and space for `B` bytes and `T` tokens. Each byte belongs
to one lexeme, each token moves once, and each operand adds at most a constant number of nodes.

## Known limitations

- The tree is not executed yet. Boolean retrieval is MS-014, and phrase matching is MS-015.
- `a b AND c` groups as `a OR (b AND c)`. Use parentheses to combine adjacent words first.
- Non-ASCII whitespace, such as a no-break space, does not delimit operators.
- There are no field filters, wildcards, proximity operators, or term weights.
