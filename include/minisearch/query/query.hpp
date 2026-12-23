#pragma once

#include "minisearch/text/analyzer.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace minisearch {

enum class QueryNodeKind : std::uint8_t {
    term,    // One normalized term.
    phrase,  // At least two terms in order.
    all_of,  // At least two children, all required.
    any_of,  // At least two children, any sufficient.
    exclude, // Two children. Matches the first without the second.
};

struct QueryNode {
    QueryNodeKind kind;
    // Number of terms for term and phrase nodes, and of children for the others.
    std::size_t count;
    // Index of the first term in Query::terms(). Zero for nodes with children.
    std::size_t first_term;

    bool operator==(const QueryNode &) const = default;
};

// An immutable syntax tree in post-order. Children precede their parent and the root is last, so
// a stack of operand results evaluates it without recursion.
class Query {
  public:
    // An empty query has no nodes and matches nothing.
    [[nodiscard]] bool empty() const noexcept { return nodes_.empty(); }
    [[nodiscard]] std::span<const QueryNode> nodes() const noexcept { return nodes_; }
    // Normalized terms in source order, including duplicates.
    [[nodiscard]] std::span<const std::string> terms() const noexcept { return terms_; }
    // The analyzer that produced the terms. It must match the index being searched.
    [[nodiscard]] Analyzer analyzer() const noexcept { return analyzer_; }

  private:
    friend Query parse_query(std::string_view text, Analyzer analyzer);

    Query(std::vector<QueryNode> nodes, std::vector<std::string> terms, Analyzer analyzer) noexcept
        : nodes_(std::move(nodes)), terms_(std::move(terms)), analyzer_(analyzer) {}

    std::vector<QueryNode> nodes_;
    std::vector<std::string> terms_;
    Analyzer analyzer_;
};

class QuerySyntaxError : public std::invalid_argument {
  public:
    QuerySyntaxError(const std::string &message, std::size_t offset);

    // Byte offset in the query text of the construct that caused the error.
    [[nodiscard]] std::size_t offset() const noexcept { return offset_; }

  private:
    std::size_t offset_;
};

// Parses words, "phrases", parentheses, and the uppercase operators AND, OR, and NOT.
// AND and NOT bind equally from left to right and more tightly than OR. Adjacent operands are
// alternatives, and NOT must follow the operand it filters.
// Throws QuerySyntaxError for malformed queries. Errors from analyze() propagate and are reported
// before syntax errors.
[[nodiscard]] Query parse_query(std::string_view text, Analyzer analyzer);

} // namespace minisearch
