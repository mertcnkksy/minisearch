#include "minisearch/text/tokenizer.hpp"
#include "minisearch/text/unicode_tokenizer.hpp"
#include "unicode_reference.hpp"

#include <gtest/gtest.h>

#include <clocale>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using minisearch::Token;
using minisearch::Tokenizer;
using minisearch::UnicodeProfile;
using minisearch::UnicodeTokenizer;

constexpr minisearch::UnicodeTokenizerConfig turkish{UnicodeProfile::turkish};

std::vector<std::string> terms(std::string_view text,
                               minisearch::UnicodeTokenizerConfig config = {}) {
    std::vector<std::string> result;
    for (const auto &token : UnicodeTokenizer::tokenize(text, config)) {
        result.push_back(token.term);
    }
    return result;
}

using Terms = std::vector<std::string>;

TEST(UnicodeTokenizerTest, FoldsDottedAndDotlessIPerProfile) {
    struct Case {
        std::string_view input;
        std::string default_term;
        std::string turkish_term;
    };
    const std::vector<Case> cases{
        {"I", "i", "\u0131"},
        {"\u0130", "i\u0307", "i"},
        {"I\u0307", "i\u0307", "i"},
        {"i", "i", "i"},
        {"\u0131", "\u0131", "\u0131"},
        {"I\u015EIK", "i\u015Fik", "\u0131\u015F\u0131k"},
        {"\u0130STANBUL", "i\u0307stanbul", "istanbul"},
        {"Stra\u00DFe", "strasse", "strasse"},
    };
    for (const auto &[input, default_term, turkish_term] : cases) {
        SCOPED_TRACE(input);
        EXPECT_EQ(terms(input), Terms{default_term});
        EXPECT_EQ(terms(input, turkish), Terms{turkish_term});
    }
}

TEST(UnicodeTokenizerTest, FoldsBeyondSimpleLowercasing) {
    // Final sigma, capital sharp s, and the ffi ligature need full case folding.
    EXPECT_EQ(terms("\u039F\u0394\u039F\u03A3 \u03BF\u03B4\u03BF\u03C2"),
              (Terms{"\u03BF\u03B4\u03BF\u03C3", "\u03BF\u03B4\u03BF\u03C3"}));
    EXPECT_EQ(terms("\u1E9E \uFB03"), (Terms{"ss", "ffi"}));
}

TEST(UnicodeTokenizerTest, CanonicallyEquivalentInputsShareTermsAndKeepTheirOwnOffsets) {
    const auto composed = UnicodeTokenizer::tokenize("caf\u00E9 x");
    const auto decomposed = UnicodeTokenizer::tokenize("cafe\u0301 x");
    EXPECT_EQ(composed, (std::vector<Token>{{"caf\u00E9", 0, 0, 5}, {"x", 1, 6, 7}}));
    EXPECT_EQ(decomposed, (std::vector<Token>{{"caf\u00E9", 0, 0, 6}, {"x", 1, 7, 8}}));

    // Differently ordered marks and conjoining Hangul jamo are also equivalent.
    EXPECT_EQ(terms("q\u0307\u0323"), terms("q\u0323\u0307"));
    EXPECT_EQ(terms("\u1112\u1161\u11AB"), Terms{"\uD55C"});
}

TEST(UnicodeTokenizerTest, RecomposesAfterFolding) {
    // Folding sharp s exposes an s that composes with the following mark.
    EXPECT_EQ(terms("\u00DF\u0307"), Terms{"s\u1E61"});
}

TEST(UnicodeTokenizerTest, LettersAndDecimalDigitsStartTokensAndOthersSeparate) {
    EXPECT_EQ(terms("\u0663\u0664 \u6F22\u5B57 \U0001D7D9"),
              (Terms{"\u0663\u0664", "\u6F22\u5B57", "\U0001D7D9"}));
    // Letter numbers, other numbers, symbols, emoji, and underscores separate.
    EXPECT_EQ(terms("a\u2167b\u00BDc\u20ACd\U0001F600e_f"), (Terms{"a", "b", "c", "d", "e", "f"}));
    EXPECT_EQ(terms("don't na\u00EFve\u2014ok"), (Terms{"don", "t", "na\u00EFve", "ok"}));
}

TEST(UnicodeTokenizerTest, CombiningMarksAttachOnlyToOpenTokens) {
    EXPECT_EQ(UnicodeTokenizer::tokenize("\u0301a \u0301b\u20DD"),
              (std::vector<Token>{{"a", 0, 2, 3}, {"b\u20DD", 1, 6, 10}}));
    EXPECT_TRUE(UnicodeTokenizer::tokenize("\u0301\u0302").empty());
}

TEST(UnicodeTokenizerTest, NulBomAndControlsSeparateAndCountTowardOffsets) {
    const std::string input = std::string("\uFEFFa") + '\0' + "b\x7F" + "c\u200Dd";
    EXPECT_EQ(
        UnicodeTokenizer::tokenize(input),
        (std::vector<Token>{{"a", 0, 3, 4}, {"b", 1, 5, 6}, {"c", 2, 7, 8}, {"d", 3, 11, 12}}));
}

TEST(UnicodeTokenizerTest, EmptyAndSeparatorOnlyInputProduceNoTokens) {
    EXPECT_TRUE(UnicodeTokenizer::tokenize({}).empty());
    EXPECT_TRUE(UnicodeTokenizer::tokenize(" \u2014\u3000\uFEFF").empty());
}

TEST(UnicodeTokenizerTest, OffsetsCoverSourceBytesWhenNormalizationChangesLength) {
    const std::string_view input = "\u0130z \U00010400!Stra\u00DFe";
    EXPECT_EQ(
        UnicodeTokenizer::tokenize(input, turkish),
        (std::vector<Token>{{"iz", 0, 0, 3}, {"\U00010428", 1, 4, 8}, {"strasse", 2, 9, 16}}));
}

TEST(UnicodeTokenizerTest, RejectsInvalidUtf8AtTheFirstInvalidSequence) {
    struct Case {
        const char *name;
        std::string bytes;
    };
    const std::vector<Case> cases{
        {"lone continuation", "\x80"},           {"two-byte overlong", "\xC0\xAF"},
        {"three-byte overlong", "\xE0\x80\x80"}, {"four-byte overlong", "\xF0\x80\x80\x80"},
        {"surrogate", "\xED\xA0\x80"},           {"above U+10FFFF", "\xF4\x90\x80\x80"},
        {"invalid lead", "\xF5\x80\x80\x80"},    {"bad continuation", "\xE2\x28\xA1"},
        {"truncated two-byte", "\xC3"},          {"truncated three-byte", "\xE2\x82"},
        {"truncated four-byte", "\xF0\x9F\x98"},
    };
    for (const auto &[name, bytes] : cases) {
        // A valid multibyte prefix distinguishes byte offsets from code point offsets.
        for (const std::string prefix : {"", "\u015Fa ", "\u015Fa"}) {
            SCOPED_TRACE(name);
            try {
                static_cast<void>(UnicodeTokenizer::tokenize(prefix + bytes));
                ADD_FAILURE() << "Accepted invalid UTF-8";
            } catch (const std::invalid_argument &error) {
                EXPECT_EQ(std::string_view{error.what()},
                          "Invalid UTF-8 at byte offset " + std::to_string(prefix.size()));
            }
        }
    }
}

TEST(UnicodeTokenizerTest, AcceptsUtf8BoundaryCodePoints) {
    const std::string_view input = "\x7F\u0080\u07FF\u0800\uD7FF\uE000\uFFFF\U00010000\U0010FFFF";
    // Only U+0800 and U+10000 are letters here.
    EXPECT_EQ(terms(input), (Terms{"\u0800", "\U00010000"}));
}

TEST(UnicodeTokenizerTest, DefaultProfileMatchesAsciiTokenizerOnRandomAscii) {
    std::mt19937 random(0xB110011U);
    for (int sample = 0; sample < 2048; ++sample) {
        std::string input(random() % 65U, '\0');
        for (char &byte : input) {
            byte = static_cast<char>(random() % 128U);
        }
        ASSERT_EQ(UnicodeTokenizer::tokenize(input), Tokenizer::tokenize(input))
            << "sample " << sample;
    }
}

TEST(UnicodeTokenizerTest, NormalizedTermsAreStable) {
    const std::string_view input =
        "I\u0307 \u0130 \u00DF\u0307 \u1FB3\u0301 \u0149 \u01F0 \uFB03 \u0390 \u0958 e\u0323\u0302";
    for (const auto config : {minisearch::UnicodeTokenizerConfig{}, turkish}) {
        const auto first = terms(input, config);
        ASSERT_EQ(first.size(), 10U);
        for (const auto &term : first) {
            SCOPED_TRACE(term);
            EXPECT_EQ(terms(term, config), Terms{term});
        }
    }
}

TEST(UnicodeTokenizerTest, MarkRunsMatchDirectIcuNormalization) {
    // Mixed classes, marks that decompose, class-zero marks, and a mark that folds to a letter.
    const std::vector<std::string_view> pieces{
        "\u0301", "\u0323", "\u0327", "\u0344", "\u0345", "\u0F73", "\u0F81",     "\u0F39",
        "\u0903", "\u093C", "\u3099", "\u0307", "\u20DD", "I",      "\U0001D165", "\u00E9"};
    std::mt19937 random(0xB120012U);
    for (int sample = 0; sample < 4096; ++sample) {
        std::string input = "I";
        for (auto count = random() % 24U; count != 0; --count) {
            input += pieces[random() % pieces.size()];
        }
        for (const auto profile : {UnicodeProfile::default_profile, UnicodeProfile::turkish}) {
            ASSERT_EQ(terms(input, {profile}),
                      Terms{minisearch::test::reference_term(input, profile)})
                << "sample " << sample;
        }
    }
}

TEST(UnicodeTokenizerTest, ResultsDoNotDependOnOrChangeTheProcessLocale) {
    const std::string before = std::setlocale(LC_ALL, nullptr);
    const auto expected = terms("I\u015EIK");
    ASSERT_EQ(expected, Terms{"i\u015Fik"});
    // The Turkish locale may be missing, in which case the current locale stays active.
    static_cast<void>(std::setlocale(LC_ALL, "tr_TR.UTF-8"));
    const std::string active = std::setlocale(LC_ALL, nullptr);
    EXPECT_EQ(terms("I\u015EIK"), expected);
    static_cast<void>(terms("I\u015EIK", turkish));
    EXPECT_EQ(std::string_view{std::setlocale(LC_ALL, nullptr)}, active);
    std::setlocale(LC_ALL, before.c_str());
}

TEST(UnicodeTokenizerTest, LongTokensNormalizeWithoutTruncation) {
    std::string input;
    std::string expected;
    for (int index = 0; index < 5000; ++index) {
        input += "\u0958\u00DF"; // Both expand, in NFC and in folding respectively.
        expected += "\u0915\u093Css";
    }
    EXPECT_EQ(UnicodeTokenizer::tokenize(input),
              (std::vector<Token>{{expected, 0, 0, input.size()}}));
}

} // namespace
