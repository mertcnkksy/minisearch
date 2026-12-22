#include "check.hpp"
#include "minisearch/text/tokenizer.hpp"
#include "minisearch/text/unicode_tokenizer.hpp"
#include "reference_search.hpp"

#include <unicode/unorm2.h>
#include <unicode/ustring.h>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using minisearch::test::must;

// Decodes numerically, without ICU. Returns the first invalid sequence offset or npos.
std::size_t first_invalid_sequence(std::string_view text) {
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const auto lead = static_cast<unsigned char>(text[cursor]);
        std::size_t length = 1;
        std::uint32_t value = lead;
        std::uint32_t minimum = 0;
        if (lead >= 0x80) {
            if ((lead & 0xE0U) == 0xC0U) {
                length = 2;
                value = lead & 0x1FU;
                minimum = 0x80;
            } else if ((lead & 0xF0U) == 0xE0U) {
                length = 3;
                value = lead & 0x0FU;
                minimum = 0x800;
            } else if ((lead & 0xF8U) == 0xF0U) {
                length = 4;
                value = lead & 0x07U;
                minimum = 0x10000;
            } else {
                return cursor;
            }
        }
        if (length > text.size() - cursor) {
            return cursor;
        }
        for (std::size_t index = 1; index < length; ++index) {
            const auto byte = static_cast<unsigned char>(text[cursor + index]);
            if ((byte & 0xC0U) != 0x80U) {
                return cursor;
            }
            value = (value << 6U) | (byte & 0x3FU);
        }
        if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
            return cursor;
        }
        cursor += length;
    }
    return std::string_view::npos;
}

std::string decompose(std::string_view text) {
    UErrorCode status = U_ZERO_ERROR;
    const auto *nfd = unorm2_getNFDInstance(&status);
    // A code point has at least one byte per UTF-16 unit, and NFD at most quadruples the units.
    std::u16string source(text.size() + 1, u'\0');
    std::int32_t length = 0;
    u_strFromUTF8(source.data(), static_cast<std::int32_t>(source.size()), &length, text.data(),
                  static_cast<std::int32_t>(text.size()), &status);
    std::u16string normalized(source.size() * 4, u'\0');
    length = unorm2_normalize(nfd, source.data(), length, normalized.data(),
                              static_cast<std::int32_t>(normalized.size()), &status);
    std::string result(normalized.size() * 3, '\0');
    std::int32_t bytes = 0;
    u_strToUTF8(result.data(), static_cast<std::int32_t>(result.size()), &bytes, normalized.data(),
                length, &status);
    must(U_SUCCESS(status), "Harness NFD conversion");
    result.resize(static_cast<std::size_t>(bytes));
    return result;
}

void check_profile(std::string_view input, minisearch::UnicodeTokenizerConfig config) {
    using minisearch::UnicodeTokenizer;
    const auto tokens = UnicodeTokenizer::tokenize(input, config);
    const auto equivalent = UnicodeTokenizer::tokenize(decompose(input), config);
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
    const auto invalid = first_invalid_sequence(input);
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
