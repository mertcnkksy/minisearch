#include "check.hpp"
#include "minisearch/text/tokenizer.hpp"
#include "minisearch/text/unicode_tokenizer.hpp"
#include "reference_search.hpp"
#include "unicode_reference.hpp"
#include "utf8_validity.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using minisearch::test::must;

void check_profile(std::string_view input, minisearch::UnicodeTokenizerConfig config) {
    using minisearch::UnicodeTokenizer;
    const auto tokens = UnicodeTokenizer::tokenize(input, config);
    const auto equivalent = UnicodeTokenizer::tokenize(minisearch::test::decompose(input), config);
    must(tokens.size() == equivalent.size(), "Canonically equivalent token count");

    std::size_t previous_end = 0;
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        const auto &token = tokens[index];
        must(token.position == index, "Position");
        must(token.start_offset >= previous_end && token.start_offset < token.end_offset &&
                 token.end_offset <= input.size(),
             "Byte span");
        previous_end = token.end_offset;
        must(token.term == equivalent[index].term, "Canonically equivalent term");

        const auto source = input.substr(token.start_offset, token.end_offset - token.start_offset);
        must(token.term == minisearch::test::reference_term(source, config.profile),
             "Direct ICU normalization differs");
        for (const auto text : {source, std::string_view{token.term}}) {
            const auto again = UnicodeTokenizer::tokenize(text, config);
            must(again.size() == 1 && again[0].term == token.term && again[0].start_offset == 0 &&
                     again[0].end_offset == text.size(),
                 "Source span and term must each reproduce the token");
        }
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *bytes, std::size_t size) {
    if (size > 4096) {
        return 0;
    }
    using minisearch::UnicodeTokenizer;
    const std::string_view input(reinterpret_cast<const char *>(bytes), size);
    const auto invalid = minisearch::test::first_invalid_sequence(input);
    if (invalid != std::string_view::npos) {
        try {
            static_cast<void>(UnicodeTokenizer::tokenize(input));
        } catch (const std::invalid_argument &error) {
            must(error.what() == "Invalid UTF-8 at byte offset " + std::to_string(invalid),
                 "Invalid sequence offset");
            return 0;
        }
        must(false, "Accepted invalid UTF-8");
    }

    check_profile(input, {});
    check_profile(input, {minisearch::UnicodeProfile::turkish});
    if (minisearch::test::is_ascii(input)) {
        must(UnicodeTokenizer::tokenize(input) == minisearch::Tokenizer::tokenize(input),
             "ASCII differential");
    }
    return 0;
}
