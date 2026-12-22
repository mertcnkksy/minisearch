#include "minisearch/index/inverted_index.hpp"
#include "minisearch/search/search_engine.hpp"
#include "minisearch/text/unicode_tokenizer.hpp"
#include "unicode_reference.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using minisearch::Analyzer;
using minisearch::BM25Scorer;
using minisearch::DocumentId;
using minisearch::InvertedIndex;
using minisearch::ScoredDocument;

constexpr auto all = std::numeric_limits<std::size_t>::max();

void add(InvertedIndex &index, std::initializer_list<std::string_view> documents) {
    for (const auto document : documents) {
        index.add_document(document);
    }
}

std::vector<ScoredDocument> ranked(const InvertedIndex &index, std::string_view query,
                                   std::size_t k = all) {
    const auto results = minisearch::search(index, query, k);
    return {results.begin(), results.end()};
}

std::vector<DocumentId> matches(const InvertedIndex &index, std::string_view query) {
    std::vector<DocumentId> ids;
    for (const auto &result : ranked(index, query)) {
        ids.push_back(result.document_id);
    }
    std::ranges::sort(ids);
    return ids;
}

using Ids = std::vector<DocumentId>;

TEST(UnicodeSearchIntegration, TurkishProfileMatchesTurkishCaseVariants) {
    InvertedIndex index(Analyzer::unicode_turkish);
    ASSERT_EQ(index.analyzer(), Analyzer::unicode_turkish);
    add(index, {"\u0130STANBUL Bo\u011Faz\u0131", "istanbul'da ya\u011Fmur",
                "I\u015EIK h\u0131z\u0131", "\u0131\u015F\u0131k ve g\u00F6lge", "isik"});

    for (const auto query : {"istanbul", "\u0130stanbul", "I\u0307STANBUL"}) {
        EXPECT_EQ(matches(index, query), (Ids{0, 1})) << query;
    }
    for (const auto query : {"\u0131\u015F\u0131k", "I\u015EIK", "I\u015F\u0131k"}) {
        EXPECT_EQ(matches(index, query), (Ids{2, 3})) << query;
    }
    EXPECT_EQ(matches(index, "isik"), Ids{4});
    EXPECT_EQ(matches(index, "BO\u011EAZI"), Ids{0});
}

TEST(UnicodeSearchIntegration, DefaultProfileUsesLanguageNeutralFolding) {
    InvertedIndex index(Analyzer::unicode_default);
    add(index, {"\u0130STANBUL", "istanbul", "Stra\u00DFe", "INDEX"});
    EXPECT_EQ(matches(index, "istanbul"), Ids{1});
    EXPECT_EQ(matches(index, "\u0130stanbul"), Ids{0});
    EXPECT_EQ(matches(index, "STRASSE"), Ids{2});
    EXPECT_EQ(matches(index, "index"), Ids{3});
}

TEST(UnicodeSearchIntegration, CanonicallyEquivalentTextGivesIdenticalScores) {
    const std::vector<std::string> documents{"\u00E7al\u0131\u015Fma \u00C7ALI\u015EMA d\u00FCzeni",
                                             "caf\u00E9 \u00E7al\u0131\u015Fma", "CAF\u00C9",
                                             "g\u00FCn"};
    for (const auto analyzer : {Analyzer::unicode_default, Analyzer::unicode_turkish}) {
        InvertedIndex composed(analyzer);
        InvertedIndex decomposed(analyzer);
        for (const auto &document : documents) {
            const auto variant = minisearch::test::decompose(document);
            ASSERT_NE(variant, document);
            composed.add_document(document);
            decomposed.add_document(variant);
        }
        EXPECT_EQ(composed.unique_term_count(), decomposed.unique_term_count());
        const std::string query = "\u00E7al\u0131\u015Fma caf\u00E9";
        const auto expected = ranked(composed, query);
        ASSERT_EQ(expected.size(), 3U);
        EXPECT_EQ(ranked(composed, minisearch::test::decompose(query)), expected);
        EXPECT_EQ(ranked(decomposed, query), expected);
    }
}

TEST(UnicodeSearchIntegration, InvalidDocumentsLeaveTheIndexAndNextIdUnchanged) {
    InvertedIndex index(Analyzer::unicode_turkish);
    add(index, {"\u0131\u015F\u0131k"});
    const auto before = ranked(index, "\u0131\u015F\u0131k");
    // A valid new term precedes the ill-formed sequence.
    EXPECT_THROW(index.add_document("yeni \xED\xA0\x80"), std::invalid_argument);
    EXPECT_EQ(index.document_count(), 1U);
    EXPECT_EQ(index.unique_term_count(), 1U);
    EXPECT_EQ(index.total_token_count(), 1U);
    EXPECT_TRUE(index.find_postings("yeni").empty());
    EXPECT_EQ(ranked(index, "\u0131\u015F\u0131k"), before);
    EXPECT_EQ(index.add_document("yeni"), 1U);
}

TEST(UnicodeSearchIntegration, EveryQueryPathUsesTheIndexAnalyzer) {
    InvertedIndex index(Analyzer::unicode_turkish);
    const InvertedIndex empty(Analyzer::unicode_turkish);
    add(index, {"I\u015EIK", "g\u00F6lge"});
    const std::string valid = "\u0131\u015F\u0131k";
    const std::string invalid = "ok \xC0\xAF";
    const BM25Scorer scorer;

    EXPECT_TRUE(ranked(index, valid, 0).empty());
    EXPECT_TRUE(ranked(empty, valid).empty());
    EXPECT_THROW(ranked(index, invalid, 0), std::invalid_argument);
    EXPECT_THROW(ranked(index, invalid), std::invalid_argument);
    EXPECT_THROW(ranked(empty, invalid), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(scorer.score_query(index, invalid)), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(scorer.score_document(index, 0, invalid)),
                 std::invalid_argument);

    const auto results = ranked(index, valid);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_GT(results[0].score, 0.0);
    EXPECT_EQ(scorer.score_document(index, 0, valid), results[0].score);
    const auto scores = scorer.score_query(index, valid);
    ASSERT_EQ(scores.size(), 1U);
    EXPECT_EQ(scores[0], results[0]);
}

TEST(UnicodeSearchIntegration, PostingsKeepTokenPositions) {
    InvertedIndex index(Analyzer::unicode_turkish);
    add(index, {"I\u015EIK, g\u00F6lge \u2014 \u0131\u015F\u0131k"});
    const auto postings = index.find_postings("\u0131\u015F\u0131k");
    ASSERT_EQ(postings.size(), 1U);
    ASSERT_EQ(postings[0].positions.size(), 2U);
    EXPECT_EQ(postings[0].positions[0], 0U);
    EXPECT_EQ(postings[0].positions[1], 2U);
}

TEST(UnicodeSearchIntegration, DefaultProfileMatchesAsciiSearchBitForBitOnAsciiText) {
    std::mt19937 random(0xB120013U);
    const std::string_view alphabet = "abcABCiI01 -_'";
    const auto text = [&](std::size_t limit) {
        std::string result(random() % limit, ' ');
        for (char &byte : result) {
            byte = alphabet[random() % alphabet.size()];
        }
        return result;
    };
    std::size_t matched = 0;
    for (int corpus = 0; corpus < 128; ++corpus) {
        InvertedIndex ascii;
        InvertedIndex unicode(Analyzer::unicode_default);
        for (int document = 0; document < 24; ++document) {
            const auto contents = text(64);
            ASSERT_EQ(ascii.add_document(contents), unicode.add_document(contents));
        }
        ASSERT_EQ(ascii.unique_term_count(), unicode.unique_term_count());
        for (int query = 0; query < 8; ++query) {
            const auto terms = text(24);
            const auto expected = ranked(ascii, terms, 10);
            ASSERT_EQ(ranked(unicode, terms, 10), expected) << terms;
            matched += expected.size();
        }
    }
    EXPECT_GT(matched, 0U);
}

} // namespace
