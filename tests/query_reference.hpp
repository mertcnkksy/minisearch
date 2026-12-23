#pragma once

#include "minisearch/query/query.hpp"
#include "minisearch/text/analyzer.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A recursive model of the query language for short inputs. It shares only analyze() with the
// production parser and returns the same rendering as render().
namespace minisearch::test {

inline std::string combine(std::string_view symbol, const std::vector<std::string> &children) {
    std::string result = "(" + std::string(symbol);
    for (const auto &child : children) {
        result += " " + child;
    }
    return result + ")";
}

// Renders (& a b), (| a b), (- a b), and "a b" for the node kinds, or "" for an empty query.
inline std::string render(const Query &query) {
    std::vector<std::string> stack;
    for (const auto &node : query.nodes()) {
        if (node.kind == QueryNodeKind::term || node.kind == QueryNodeKind::phrase) {
            std::string text;
            for (const auto &term : query.terms().subspan(node.first_term, node.count)) {
                text += (text.empty() ? "" : " ") + term;
            }
            stack.push_back(node.kind == QueryNodeKind::term ? text : '"' + text + '"');
            continue;
        }
        const auto first = stack.end() - static_cast<std::ptrdiff_t>(node.count);
        const auto text = combine(node.kind == QueryNodeKind::all_of   ? "&"
                                  : node.kind == QueryNodeKind::any_of ? "|"
                                                                       : "-",
                                  {first, stack.end()});
        stack.erase(first, stack.end());
        stack.push_back(text);
    }
    return stack.empty() ? "" : stack.size() == 1 ? stack[0] : "malformed tree";
}

struct ReferenceError {
    std::size_t offset;
};

class ReferenceParser {
  public:
    ReferenceParser(std::string_view text, Analyzer analyzer) : analyzer_(analyzer) { scan(text); }

    std::string parse() {
        const auto result = alternatives();
        if (current().kind == ')') {
            throw ReferenceError{current().offset};
        }
        return result.value_or("");
    }

  private:
    // Kinds: w word, p phrase, u unclosed quote, & | - operators, ( ) and $ for the end.
    struct Lexeme {
        char kind;
        std::size_t offset;
        std::vector<std::string> terms{};
    };

    void scan(std::string_view text) {
        const std::string_view spaces = " \t\n\r\v\f";
        for (std::size_t at = 0; at < text.size();) {
            const char byte = text[at];
            if (spaces.find(byte) != std::string_view::npos) {
                ++at;
            } else if (byte == '(' || byte == ')') {
                lexemes_.push_back({byte, at++});
            } else if (byte == '"') {
                const auto close = text.find('"', at + 1);
                if (close == std::string_view::npos) {
                    lexemes_.push_back({'u', at});
                    break;
                }
                lexemes_.push_back({'p', at, terms(text.substr(at + 1, close - at - 1))});
                at = close + 1;
            } else {
                const auto word = text.substr(at, text.find_first_of(" \t\n\r\v\f()\"", at) - at);
                const char kind = word == "AND"   ? '&'
                                  : word == "OR"  ? '|'
                                  : word == "NOT" ? '-'
                                                  : 'w';
                lexemes_.push_back({kind, at, kind == 'w' ? terms(word) : Terms{}});
                at += word.size();
            }
        }
        lexemes_.push_back({'$', text.size()});
    }

    using Terms = std::vector<std::string>;

    Terms terms(std::string_view text) const {
        Terms result;
        for (const auto &token : analyze(text, analyzer_)) {
            result.push_back(token.term);
        }
        return result;
    }

    const Lexeme &current() const { return lexemes_[next_]; }
    static bool is_operator(char kind) { return kind == '&' || kind == '|' || kind == '-'; }
    bool at_blank_word() const { return current().kind == 'w' && current().terms.empty(); }

    // Blank words are skipped, but not beside an operator.
    void skip_blank_words() {
        while (at_blank_word()) {
            const auto offset = current().offset;
            ++next_;
            if (is_operator(current().kind)) {
                throw ReferenceError{offset};
            }
        }
    }

    std::optional<std::string> alternatives() {
        std::vector<std::string> children;
        for (skip_blank_words(); current().kind != ')' && current().kind != '$';
             skip_blank_words()) {
            if (current().kind == '|') {
                if (children.empty()) {
                    throw ReferenceError{current().offset};
                }
                const auto offset = current().offset;
                ++next_;
                require_operand(offset);
            }
            children.push_back(chain());
        }
        if (children.empty()) {
            return std::nullopt;
        }
        return children.size() == 1 ? children[0] : combine("|", children);
    }

    void require_operand(std::size_t operator_offset) const {
        if (current().kind == ')' || current().kind == '$') {
            throw ReferenceError{operator_offset};
        }
        if (is_operator(current().kind) || at_blank_word()) {
            throw ReferenceError{current().offset};
        }
    }

    std::string chain() {
        std::vector<std::string> required{operand()};
        const auto joined = [&] {
            return required.size() == 1 ? required[0] : combine("&", required);
        };
        while (current().kind == '&' || current().kind == '-') {
            auto offset = current().offset;
            bool negated = current().kind == '-';
            ++next_;
            if (!negated && current().kind == '-') {
                negated = true;
                offset = current().offset;
                ++next_;
            }
            require_operand(offset);
            const auto right = operand();
            if (negated) {
                required = {combine("-", {joined(), right})};
            } else {
                required.push_back(right);
            }
        }
        return joined();
    }

    std::string operand() {
        const auto lexeme = current();
        ++next_;
        if (lexeme.kind == '(') {
            const auto result = alternatives();
            if (current().kind != ')' || !result) {
                throw ReferenceError{lexeme.offset};
            }
            ++next_;
            return *result;
        }
        if (lexeme.terms.empty()) { // An operator, an unclosed quote, or an empty phrase.
            throw ReferenceError{lexeme.offset};
        }
        if (lexeme.terms.size() == 1) {
            return lexeme.terms[0];
        }
        if (lexeme.kind == 'w') {
            return combine("|", lexeme.terms);
        }
        std::string phrase;
        for (const auto &term : lexeme.terms) {
            phrase += (phrase.empty() ? "\"" : " ") + term;
        }
        return phrase + '"';
    }

    Analyzer analyzer_;
    std::vector<Lexeme> lexemes_;
    std::size_t next_ = 0;
};

} // namespace minisearch::test
