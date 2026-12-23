#include "minisearch/query/query.hpp"
#include "query_reference.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using minisearch::analyze;
using minisearch::Analyzer;
using minisearch::parse_query;
using minisearch::QueryNode;
using minisearch::QueryNodeKind;
using minisearch::QuerySyntaxError;

std::string tree(std::string_view text, Analyzer analyzer = Analyzer::ascii) {
    return minisearch::test::render(parse_query(text, analyzer));
}

using Cases = std::vector<std::pair<std::string_view, std::string_view>>;

void expect_trees(const Cases &cases) {
    for (const auto &[text, expected] : cases) {
        SCOPED_TRACE(text);
        EXPECT_EQ(tree(text), expected);
    }
}

void expect_errors(const std::vector<std::pair<std::string_view, std::size_t>> &cases) {
    for (const auto &[text, offset] : cases) {
        SCOPED_TRACE(text);
        try {
            const auto query = parse_query(text, Analyzer::ascii);
            ADD_FAILURE() << "Accepted as " << minisearch::test::render(query);
        } catch (const QuerySyntaxError &error) {
            EXPECT_EQ(error.offset(), offset) << error.what();
            EXPECT_NE(std::string_view{error.what()}.find("byte offset " + std::to_string(offset)),
                      std::string_view::npos)
                << error.what();
        }
    }
}

TEST(QueryParserTest, StoresNodesInPostOrderWithTermRanges) {
    const auto query = parse_query("Data AND \"search Engine\" NOT java", Analyzer::ascii);
    EXPECT_FALSE(query.empty());
    EXPECT_EQ(query.analyzer(), Analyzer::ascii);
    const std::vector<std::string> terms{"data", "search", "engine", "java"};
    const std::vector<QueryNode> nodes{{QueryNodeKind::term, 1, 0},
                                       {QueryNodeKind::phrase, 2, 1},
                                       {QueryNodeKind::all_of, 2, 0},
                                       {QueryNodeKind::term, 1, 3},
                                       {QueryNodeKind::exclude, 2, 0}};
    EXPECT_EQ(std::vector(query.terms().begin(), query.terms().end()), terms);
    EXPECT_EQ(std::vector(query.nodes().begin(), query.nodes().end()), nodes);
}

TEST(QueryParserTest, AdjacentOperandsAreAlternatives) {
    expect_trees({{"data", "data"},
                  {"data search", "(| data search)"},
                  {"a b OR c", "(| a b c)"},
                  {"a \"b c\"(d)", "(| a \"b c\" d)"},
                  {"a\t\n\r\v\fb", "(| a b)"}});
}

TEST(QueryParserTest, AndAndNotBindLeftToRightAndTighterThanOr) {
    expect_trees({{"a b AND c", "(| a (& b c))"},
                  {"a AND b c", "(| (& a b) c)"},
                  {"a OR b AND c OR d", "(| a (& b c) d)"},
                  {"a AND b AND c", "(& a b c)"},
                  {"a NOT b", "(- a b)"},
                  {"a AND NOT b", "(- a b)"},
                  {"a NOT b NOT c", "(- (- a b) c)"},
                  {"a AND b NOT c AND d AND e", "(& (- (& a b) c) d e)"},
                  {"a NOT b c", "(| (- a b) c)"},
                  {"python AND (data OR search) NOT java", "(- (& python (| data search)) java)"}});
}

TEST(QueryParserTest, ParenthesesGroupWithoutAddingNodes) {
    expect_trees({{"(a b) AND c", "(& (| a b) c)"},
                  {"((a))", "a"},
                  {"a NOT (b OR c)", "(- a (| b c))"},
                  {"a (b c)", "(| a (| b c))"},
                  {"(a)AND(b)", "(& a b)"}});
}

TEST(QueryParserTest, PhrasesKeepOrderAndCollapseToTerms) {
    expect_trees({{"\"data structures\"", "\"data structures\""},
                  {"\"data\"", "data"},
                  {"\"a - (b) AND\"", "\"a b and\""},
                  {"x\"a b\"y", "(| x \"a b\" y)"}});
}

TEST(QueryParserTest, OnlyWholeUppercaseWordsAreOperators) {
    expect_trees({{"a and b", "(| a and b)"},
                  {"a \"AND\" b", "(| a and b)"},
                  {"a ANDb", "(| a andb)"},
                  {"a AND-b", "(| a (| and b))"},
                  {"Or Not", "(| or not)"}});
}

TEST(QueryParserTest, WordsWithSeveralTermsAreAlternativesInOneOperand) {
    expect_trees({{"C++20", "(| c 20)"},
                  {"a AND C++20", "(& a (| c 20))"},
                  {"a NOT don't", "(- a (| don t))"}});
}

TEST(QueryParserTest, UnsearchableWordsAreSkippedAwayFromOperators) {
    expect_trees({{"", ""},
                  {" \t", ""},
                  {"++ --", ""},
                  {"a ++ b", "(| a b)"},
                  {"(++ a) AND b", "(& a b)"},
                  {"++ a AND b --", "(& a b)"}});
    EXPECT_TRUE(parse_query("++", Analyzer::ascii).empty());
}

TEST(QueryParserTest, ReportsMisplacedOperatorsAtTheirOffset) {
    expect_errors({{"NOT java", 0},
                   {"a OR NOT b", 5},
                   {"a (NOT b)", 3},
                   {"AND a", 0},
                   {" OR a", 1},
                   {"a AND", 2},
                   {"a OR ", 2},
                   {"a AND NOT", 6},
                   {"a AND AND b", 6},
                   {"a OR AND b", 5},
                   {"a NOT NOT b", 6},
                   {"(a AND) b", 3},
                   {"(a OR", 3}});
}

TEST(QueryParserTest, ReportsUnsearchableOperandsAtTheirOffset) {
    expect_errors({{"a AND ++", 6},
                   {"a NOT ++ b", 6},
                   {"++ AND a", 0},
                   {"a ++ OR b", 2},
                   {"a \"\"", 2},
                   {"\"++\"", 0},
                   {"a ()", 2},
                   {"a AND (++)", 6}});
}

TEST(QueryParserTest, ReportsUnbalancedDelimitersAtTheirOffset) {
    expect_errors({{"a)", 1},
                   {")", 0},
                   {"a AND )", 2},
                   {"(a", 0},
                   {"((a)", 0},
                   {"(a (b", 3},
                   {"a \"b c", 2},
                   {"a\"", 1}});
}

TEST(QueryParserTest, AnalysisErrorsPrecedeSyntaxErrors) {
    try {
        static_cast<void>(parse_query("AND ( \x80", Analyzer::ascii));
        ADD_FAILURE() << "Accepted a non-ASCII byte";
    } catch (const QuerySyntaxError &) {
        ADD_FAILURE() << "Reported a syntax error first";
    } catch (const std::invalid_argument &error) {
        EXPECT_EQ(std::string_view{error.what()}, "Non-ASCII byte at offset 6");
    }
    EXPECT_THROW(static_cast<void>(parse_query("", static_cast<Analyzer>(0x7F))), // NOLINT
                 std::invalid_argument);
}

TEST(QueryParserTest, PlainQueriesKeepExactlyTheAnalyzedTerms) {
    std::mt19937 random(0xB130013U);
    const std::string_view alphabet = "abANDORT09 +-'._\t";
    for (int sample = 0; sample < 2048; ++sample) {
        std::string text(random() % 48U, ' ');
        for (char &byte : text) {
            byte = alphabet[random() % alphabet.size()];
        }
        // A lowercase suffix on every word leaves no operators.
        std::string plain;
        for (const char byte : text) {
            plain += byte;
            plain += byte == ' ' || byte == '\t' ? "" : "x";
        }
        std::vector<std::string> expected;
        for (const auto &token : analyze(plain, Analyzer::ascii)) {
            expected.push_back(token.term);
        }
        const auto query = parse_query(plain, Analyzer::ascii);
        ASSERT_EQ(std::vector(query.terms().begin(), query.terms().end()), expected) << plain;
        for (const auto &node : query.nodes()) {
            ASSERT_TRUE(node.kind == QueryNodeKind::term || node.kind == QueryNodeKind::any_of);
        }
    }
}

TEST(QueryParserTest, MatchesAnIndependentRecursiveParserOnRandomQueries) {
    std::mt19937 random(0xB130014U);
    const std::vector<std::string_view> pieces{"a", "b",  "C++20", "++",  "AND", "OR",  "NOT", "(",
                                               ")", "\"", "a",     "and", "b",   "AND", "NOT", "("};
    std::size_t accepted = 0;
    for (int sample = 0; sample < 50000; ++sample) {
        std::string text;
        for (auto count = random() % 12U; count != 0; --count) {
            text += pieces[random() % pieces.size()];
            text += random() % 8U == 0 ? "" : " ";
        }
        std::string expected;
        std::optional<std::size_t> expected_error;
        try {
            expected = minisearch::test::ReferenceParser(text, Analyzer::ascii).parse();
        } catch (const minisearch::test::ReferenceError &error) {
            expected_error = error.offset;
        }
        try {
            const auto actual = tree(text);
            ASSERT_FALSE(expected_error) << text << " accepted as " << actual;
            ASSERT_EQ(actual, expected) << text;
            ++accepted;
        } catch (const QuerySyntaxError &error) {
            ASSERT_TRUE(expected_error) << text << ": " << error.what();
            ASSERT_EQ(error.offset(), *expected_error) << text << ": " << error.what();
        }
    }
    EXPECT_GT(accepted, 1000U);
    EXPECT_LT(accepted, 49000U);
}

TEST(QueryParserTest, HandlesOneMebibyteOfNestingAndOperators) {
    constexpr std::size_t half = 512U * 1024U;
    const std::string open(half, '(');
    EXPECT_EQ(tree(open + "a" + std::string(half, ')')), "a");
    expect_errors({{open, half - 1}});

    std::string chain = "a";
    std::size_t operators = 0;
    while (chain.size() < 2 * half) {
        chain += " NOT b";
        ++operators;
    }
    const auto query = parse_query(chain, Analyzer::ascii);
    EXPECT_EQ(query.nodes().size(), 2 * operators + 1);
    EXPECT_EQ(query.terms().size(), operators + 1);
}

#ifdef MINISEARCH_TEST_UNICODE
TEST(QueryParserTest, UnicodeAnalyzersNormalizeTermsAndKeepSourceOffsets) {
    const auto turkish = Analyzer::unicode_turkish;
    EXPECT_EQ(parse_query("a", turkish).analyzer(), turkish);
    EXPECT_EQ(tree("I\u015EIK AND \"\u0130stanbul Bo\u011FAZI\" NOT I", turkish),
              "(- (& \u0131\u015F\u0131k \"istanbul bo\u011Faz\u0131\") \u0131)");
    try {
        static_cast<void>(parse_query("\u0131\u015F\u0131k AND \u2014", turkish));
        ADD_FAILURE() << "Accepted an unsearchable operand";
    } catch (const QuerySyntaxError &error) {
        EXPECT_EQ(error.offset(), 12U);
    }
    try {
        static_cast<void>(parse_query("\u0131 AND \xC3", turkish));
        ADD_FAILURE() << "Accepted invalid UTF-8";
    } catch (const std::invalid_argument &error) {
        EXPECT_EQ(std::string_view{error.what()}, "Invalid UTF-8 at byte offset 7");
    }
}
#endif

} // namespace
