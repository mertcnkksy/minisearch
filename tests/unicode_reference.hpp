#pragma once

#include "minisearch/text/unicode_tokenizer.hpp"

#include <unicode/unorm2.h>
#include <unicode/ustring.h>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

// Direct ICU conversions of short, valid UTF-8 for comparison with the tokenizer.
namespace minisearch::test {

inline void require_icu(UErrorCode status) {
    if (U_FAILURE(status)) {
        throw std::runtime_error(u_errorName(status));
    }
}

inline std::u16string to_utf16(std::string_view text) {
    UErrorCode status = U_ZERO_ERROR;
    std::u16string result(text.size() + 1, u'\0');
    std::int32_t length = 0;
    u_strFromUTF8(result.data(), static_cast<std::int32_t>(result.size()), &length, text.data(),
                  static_cast<std::int32_t>(text.size()), &status);
    require_icu(status);
    result.resize(static_cast<std::size_t>(length));
    return result;
}

inline std::string to_utf8(const std::u16string &text) {
    UErrorCode status = U_ZERO_ERROR;
    std::string result(text.size() * 3 + 1, '\0');
    std::int32_t length = 0;
    u_strToUTF8(result.data(), static_cast<std::int32_t>(result.size()), &length, text.data(),
                static_cast<std::int32_t>(text.size()), &status);
    require_icu(status);
    result.resize(static_cast<std::size_t>(length));
    return result;
}

inline std::u16string normalize(const UNormalizer2 *normalizer, const std::u16string &text) {
    UErrorCode status = U_ZERO_ERROR;
    std::u16string result(text.size() * 4 + 1, u'\0'); // Sufficient for NFC and NFD.
    const auto length =
        unorm2_normalize(normalizer, text.data(), static_cast<std::int32_t>(text.size()),
                         result.data(), static_cast<std::int32_t>(result.size()), &status);
    require_icu(status);
    result.resize(static_cast<std::size_t>(length));
    return result;
}

inline std::string decompose(std::string_view text) {
    UErrorCode status = U_ZERO_ERROR;
    const auto *nfd = unorm2_getNFDInstance(&status);
    require_icu(status);
    return to_utf8(normalize(nfd, to_utf16(text)));
}

// NFC, full case folding, NFC, without reordering marks ahead of ICU.
inline std::string reference_term(std::string_view source, UnicodeProfile profile) {
    UErrorCode status = U_ZERO_ERROR;
    const auto *nfc = unorm2_getNFCInstance(&status);
    require_icu(status);
    const auto composed = normalize(nfc, to_utf16(source));
    std::u16string folded(composed.size() * 3 + 1, u'\0');
    const auto length = u_strFoldCase(
        folded.data(), static_cast<std::int32_t>(folded.size()), composed.data(),
        static_cast<std::int32_t>(composed.size()),
        profile == UnicodeProfile::turkish ? U_FOLD_CASE_EXCLUDE_SPECIAL_I : U_FOLD_CASE_DEFAULT,
        &status);
    require_icu(status);
    folded.resize(static_cast<std::size_t>(length));
    return to_utf8(normalize(nfc, folded));
}

} // namespace minisearch::test
