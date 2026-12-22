#include "minisearch/index/inverted_index.hpp"
#include "minisearch/text/analyzer.hpp"
#include "minisearch/text/tokenizer.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <type_traits>

namespace {

using minisearch::analyze;
using minisearch::Analyzer;
using minisearch::InvertedIndex;

static_assert(!std::is_convertible_v<Analyzer, InvertedIndex>);

TEST(AnalyzerTest, AsciiIsTheIndexDefaultAndMatchesTheTokenizer) {
    EXPECT_EQ(InvertedIndex{}.analyzer(), Analyzer::ascii);
    EXPECT_EQ(InvertedIndex{Analyzer::ascii}.analyzer(), Analyzer::ascii);
    EXPECT_EQ(analyze("C++20 Don't", Analyzer::ascii),
              minisearch::Tokenizer::tokenize("C++20 Don't"));
    EXPECT_THROW(static_cast<void>(analyze("\u0131", Analyzer::ascii)), std::invalid_argument);
}

TEST(AnalyzerTest, RejectsUnknownAnalyzersBeforeReadingText) {
    // The fixed underlying type makes this value well defined.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    const auto unknown = static_cast<Analyzer>(0xFF);
    EXPECT_THROW(static_cast<void>(InvertedIndex{unknown}), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(analyze("", unknown)), std::invalid_argument);
}

#ifndef MINISEARCH_TEST_UNICODE
TEST(AnalyzerTest, UnicodeAnalyzersAreRejectedWhenTheBuildOmitsThem) {
    for (const auto analyzer : {Analyzer::unicode_default, Analyzer::unicode_turkish}) {
        EXPECT_THROW(static_cast<void>(InvertedIndex{analyzer}), std::invalid_argument);
        EXPECT_THROW(static_cast<void>(analyze("", analyzer)), std::invalid_argument);
    }
}
#endif

} // namespace
