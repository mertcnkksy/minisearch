#pragma once

#include "minisearch/text/token.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace minisearch {

// The profiles differ only in how they fold dotted and dotless I.
enum class UnicodeProfile : std::uint8_t { default_profile, turkish };

struct UnicodeTokenizerConfig {
    UnicodeProfile profile = UnicodeProfile::default_profile;
};

// Available in builds configured with MINISEARCH_ENABLE_UNICODE=ON.
class UnicodeTokenizer {
  public:
    // Returns owned UTF-8 terms, zero-based positions, and half-open byte offsets into the input.
    // Throws invalid_argument with the offset of the first invalid UTF-8 sequence encountered.
    // Capacity and allocation exceptions propagate. A failed call returns no partial result.
    [[nodiscard]] static std::vector<Token> tokenize(std::string_view text,
                                                     UnicodeTokenizerConfig config = {});
};

} // namespace minisearch
