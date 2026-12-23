#include "minisearch/query/query.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace minisearch {

namespace {

// Every analyzer treats these bytes as separators, so no token crosses a lexeme boundary.
constexpr std::string_view spaces = " \t\n\r\v\f";
constexpr std::string_view word_ends = " \t\n\r\v\f()\"";

enum class Operator : std::uint8_t { none, all, any, exclude };

Operator to_operator(std::string_view word) noexcept {
    if (word == "AND") {
        return Operator::all;
    }
    if (word == "OR") {
        return Operator::any;
    }
    return word == "NOT" ? Operator::exclude : Operator::none;
}

// One open group. Its finished alternatives and required operands are already in the node list.
struct Group {
    std::size_t offset = 0;
    std::size_t alternatives = 0;
    std::size_t required = 0; // Operands of the current AND chain that await their parent.
    std::size_t pending_offset = 0;
    std::optional<std::size_t> blank_word{}; // Set while the previous item had no terms.
    Operator pending = Operator::none;
};

class Parser {
  public:
    Parser(std::string_view text, Analyzer analyzer)
        : text_(text), tokens_(analyze(text, analyzer)), groups_(1) {}

    void parse() {
        while (cursor_ < text_.size()) {
            const char byte = text_[cursor_];
            if (spaces.find(byte) != std::string_view::npos) {
                ++cursor_;
            } else if (byte == '(') {
                begin_operand();
                groups_.push_back({.offset = cursor_++});
            } else if (byte == ')') {
                close_group();
            } else if (byte == '"') {
                parse_phrase();
            } else {
                parse_word();
            }
        }
        finish_alternatives();
        if (groups_.size() > 1) {
            throw QuerySyntaxError("Unclosed parenthesis", groups_.back().offset);
        }
    }

    std::vector<QueryNode> nodes;
    std::vector<std::string> terms;

  private:
    void parse_word() {
        const auto start = cursor_;
        const auto end = std::min(text_.find_first_of(word_ends, start), text_.size());
        cursor_ = end;
        if (const auto operation = to_operator(text_.substr(start, end - start));
            operation != Operator::none) {
            ++next_token_; // The operator's own token is not a term.
            apply_operator(operation, start);
            return;
        }

        const auto first = terms.size();
        const auto count = take_terms(end);
        auto &group = groups_.back();
        if (count == 0) {
            if (group.pending != Operator::none) {
                throw QuerySyntaxError("Operand has no searchable terms", start);
            }
            group.blank_word = start;
            return;
        }
        begin_operand();
        for (std::size_t index = 0; index < count; ++index) {
            nodes.push_back({QueryNodeKind::term, 1, first + index});
        }
        if (count > 1) {
            nodes.push_back({QueryNodeKind::any_of, count, 0});
        }
        end_operand();
    }

    void parse_phrase() {
        const auto start = cursor_;
        const auto close = text_.find('"', start + 1);
        if (close == std::string_view::npos) {
            throw QuerySyntaxError("Unclosed quote", start);
        }
        cursor_ = close + 1;
        const auto first = terms.size();
        const auto count = take_terms(close);
        if (count == 0) {
            throw QuerySyntaxError("Phrase has no searchable terms", start);
        }
        begin_operand();
        nodes.push_back({count == 1 ? QueryNodeKind::term : QueryNodeKind::phrase, count, first});
        end_operand();
    }

    // Moves the terms of tokens that start before the source offset.
    std::size_t take_terms(std::size_t end) {
        const auto first = next_token_;
        for (; next_token_ < tokens_.size() && tokens_[next_token_].start_offset < end;
             ++next_token_) {
            terms.push_back(std::move(tokens_[next_token_].term));
        }
        return next_token_ - first;
    }

    void apply_operator(Operator operation, std::size_t offset) {
        auto &group = groups_.back();
        if (group.blank_word) {
            throw QuerySyntaxError("Operand has no searchable terms", *group.blank_word);
        }
        const bool and_not = group.pending == Operator::all && operation == Operator::exclude;
        if (group.required == 0 || (group.pending != Operator::none && !and_not)) {
            throw QuerySyntaxError(operation == Operator::exclude
                                       ? "NOT must follow the operand it filters"
                                       : "Operator has no left operand",
                                   offset);
        }
        group.pending = operation;
        group.pending_offset = offset;
    }

    // Emits every parent that must precede the next operand in post-order.
    void begin_operand() {
        auto &group = groups_.back();
        group.blank_word.reset();
        if (group.pending == Operator::exclude) {
            join_required(group);
        } else if (group.pending != Operator::all) {
            finish_chain(group);
        }
    }

    void end_operand() {
        auto &group = groups_.back();
        if (group.pending == Operator::exclude) {
            nodes.push_back({QueryNodeKind::exclude, 2, 0});
        } else {
            ++group.required;
        }
        group.pending = Operator::none;
    }

    void join_required(Group &group) {
        if (group.required > 1) {
            nodes.push_back({QueryNodeKind::all_of, group.required, 0});
            group.required = 1;
        }
    }

    void finish_chain(Group &group) {
        join_required(group);
        group.alternatives += group.required;
        group.required = 0;
    }

    void finish_alternatives() {
        auto &group = groups_.back();
        if (group.pending != Operator::none) {
            throw QuerySyntaxError("Operator has no right operand", group.pending_offset);
        }
        finish_chain(group);
        if (group.alternatives > 1) {
            nodes.push_back({QueryNodeKind::any_of, group.alternatives, 0});
        }
    }

    void close_group() {
        finish_alternatives();
        if (groups_.size() == 1) {
            throw QuerySyntaxError("Unmatched closing parenthesis", cursor_);
        }
        if (groups_.back().alternatives == 0) {
            throw QuerySyntaxError("Group has no searchable terms", groups_.back().offset);
        }
        groups_.pop_back();
        end_operand();
        ++cursor_;
    }

    std::string_view text_;
    std::vector<Token> tokens_;
    std::vector<Group> groups_; // The first entry is the query itself.
    std::size_t next_token_ = 0;
    std::size_t cursor_ = 0;
};

} // namespace

QuerySyntaxError::QuerySyntaxError(const std::string &message, std::size_t offset)
    : std::invalid_argument(message + " at byte offset " + std::to_string(offset)),
      offset_(offset) {}

Query parse_query(std::string_view text, Analyzer analyzer) {
    Parser parser(text, analyzer);
    parser.parse();
    return {std::move(parser.nodes), std::move(parser.terms), analyzer};
}

} // namespace minisearch
