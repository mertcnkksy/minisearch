#include "minisearch/text/unicode_tokenizer.hpp"

#include "token_position.hpp"

#include <unicode/uchar.h>
#include <unicode/unorm2.h>
#include <unicode/ustring.h>
#include <unicode/utf16.h>
#include <unicode/utf8.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace minisearch {

namespace {

void check_icu(UErrorCode status) {
    if (U_SUCCESS(status)) {
        return;
    }
    if (status == U_MEMORY_ALLOCATION_ERROR) {
        throw std::bad_alloc{};
    }
    if (status == U_INDEX_OUTOFBOUNDS_ERROR) {
        throw std::length_error("Unicode term exceeds the ICU length limit");
    }
    throw std::runtime_error(std::string("ICU failure: ") + u_errorName(status));
}

std::int32_t icu_length(std::size_t length) {
    if (length > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        throw std::length_error("Unicode term exceeds the ICU length limit");
    }
    return static_cast<std::int32_t>(length);
}

// Calls an ICU function that reports the required length when its output buffer is too small.
template <typename String, typename Function>
String icu_transform(const std::u16string &input, Function function) {
    const auto input_length = icu_length(input.size());
    String output(input.size(), typename String::value_type{});
    for (;;) {
        UErrorCode status = U_ZERO_ERROR;
        const std::int32_t length =
            function(output.data(), icu_length(output.size()), input.data(), input_length, &status);
        if (status != U_BUFFER_OVERFLOW_ERROR) {
            check_icu(status);
            output.resize(static_cast<std::size_t>(length));
            return output;
        }
        output.resize(static_cast<std::size_t>(length));
    }
}

std::u16string to_nfc(const UNormalizer2 *nfc, const std::u16string &text) {
    return icu_transform<std::u16string>(text, [nfc](UChar *output, std::int32_t capacity,
                                                     const UChar *input, std::int32_t length,
                                                     UErrorCode *status) {
        return unorm2_normalize(nfc, input, length, output, capacity, status);
    });
}

std::string normalize_term(const UNormalizer2 *nfc, const std::u16string &source,
                           std::uint32_t fold_options) {
    // Composing first lets the Turkish mapping see I followed by a combining dot as U+0130.
    const auto folded = icu_transform<std::u16string>(
        to_nfc(nfc, source),
        [fold_options](UChar *output, std::int32_t capacity, const UChar *input,
                       std::int32_t length, UErrorCode *status) {
            return u_strFoldCase(output, capacity, input, length, fold_options, status);
        });
    return icu_transform<std::string>(
        to_nfc(nfc, folded), [](char *output, std::int32_t capacity, const UChar *input,
                                std::int32_t length, UErrorCode *status) {
            std::int32_t required = 0;
            u_strToUTF8(output, capacity, &required, input, length, status);
            return required;
        });
}

// Advances the cursor past one sequence. Returns a negative value if it is ill-formed.
UChar32 next_code_point(std::string_view text, std::size_t &cursor) {
    UChar32 code_point = 0;
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion" // The ICU macro narrows masked bytes.
#endif
    U8_NEXT(text.data(), cursor, text.size(), code_point);
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
    return code_point;
}

void append_utf16(std::u16string &text, UChar32 code_point) {
    if (U_IS_BMP(code_point)) {
        text.push_back(static_cast<char16_t>(code_point));
    } else {
        text.push_back(static_cast<char16_t>(U16_LEAD(code_point)));
        text.push_back(static_cast<char16_t>(U16_TRAIL(code_point)));
    }
}

// Decomposes marks and puts each run of them into canonical order. ICU inserts out-of-order marks
// one at a time, which takes quadratic time on long runs. The result is canonically equivalent.
std::u16string order_marks(const std::u16string &source) {
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2 *nfd = unorm2_getNFDInstance(&status);
    check_icu(status);

    std::u16string output;
    output.reserve(source.size());
    // Each key holds an 8-bit class, a 35-bit arrival index, and a 21-bit code point, so sorting
    // is stable by class. The 32-bit source limit and bounded decompositions fit the index.
    std::vector<std::uint64_t> run;
    const auto flush = [&] {
        std::ranges::sort(run);
        for (const auto key : run) {
            append_utf16(output, static_cast<UChar32>(key & 0x1FFFFFU));
        }
        run.clear();
    };
    const auto append = [&](UChar32 code_point) {
        const std::uint64_t combining_class = u_getCombiningClass(code_point);
        if (combining_class == 0) {
            flush();
            append_utf16(output, code_point);
        } else {
            run.push_back(combining_class << 56U | static_cast<std::uint64_t>(run.size()) << 21U |
                          static_cast<std::uint64_t>(code_point));
        }
    };

    const auto length = icu_length(source.size());
    for (std::int32_t cursor = 0; cursor < length;) {
        UChar32 code_point = 0;
        U16_NEXT(source.data(), cursor, length, code_point);
        std::array<UChar, 32> decomposition{}; // Canonical mappings are much shorter.
        const bool is_mark = (U_GET_GC_MASK(code_point) & U_GC_M_MASK) != 0;
        const auto mapped =
            is_mark
                ? unorm2_getDecomposition(nfd, code_point, decomposition.data(),
                                          static_cast<std::int32_t>(decomposition.size()), &status)
                : -1;
        check_icu(status);
        if (mapped < 0) {
            append(code_point);
        }
        for (std::int32_t index = 0; index < mapped;) {
            U16_NEXT(decomposition.data(), index, mapped, code_point);
            append(code_point);
        }
    }
    flush();
    return output;
}

} // namespace

std::vector<Token> UnicodeTokenizer::tokenize(std::string_view text,
                                              UnicodeTokenizerConfig config) {
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2 *nfc = unorm2_getNFCInstance(&status);
    check_icu(status);
    const std::uint32_t fold_options = config.profile == UnicodeProfile::turkish
                                           ? U_FOLD_CASE_EXCLUDE_SPECIAL_I
                                           : U_FOLD_CASE_DEFAULT;

    std::vector<Token> tokens;
    std::u16string source; // The open token's code points. Empty between tokens.
    std::size_t start = 0;
    bool previous_was_mark = false;
    bool has_mark_run = false;
    const auto close_token = [&](std::size_t end) {
        if (!source.empty()) {
            const auto position = detail::checked_token_position(tokens.size());
            if (has_mark_run) {
                source = order_marks(source);
            }
            tokens.push_back({normalize_term(nfc, source, fold_options), position, start, end});
            source.clear();
            has_mark_run = false;
        }
    };

    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const auto offset = cursor;
        const auto code_point = next_code_point(text, cursor);
        if (code_point < 0) {
            throw std::invalid_argument("Invalid UTF-8 at byte offset " + std::to_string(offset));
        }

        const auto category = U_GET_GC_MASK(code_point);
        if ((category & (U_GC_L_MASK | U_GC_ND_MASK)) != 0) {
            if (source.empty()) {
                start = offset;
            }
            append_utf16(source, code_point);
            previous_was_mark = false;
        } else if ((category & U_GC_M_MASK) != 0 && !source.empty()) {
            append_utf16(source, code_point);
            has_mark_run = has_mark_run || previous_was_mark;
            previous_was_mark = true;
        } else {
            close_token(offset);
        }
    }
    close_token(text.size());
    return tokens;
}

} // namespace minisearch
