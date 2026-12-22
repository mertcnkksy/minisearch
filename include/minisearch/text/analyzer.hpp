#pragma once

#include "minisearch/text/token.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace minisearch {

// Selects how text becomes terms. Documents and queries must use the same analyzer.
// The Unicode analyzers need a build configured with MINISEARCH_ENABLE_UNICODE=ON.
enum class Analyzer : std::uint8_t { ascii, unicode_default, unicode_turkish };

// Tokenizes with Tokenizer or UnicodeTokenizer and propagates their exceptions.
// Throws invalid_argument if this build does not provide the analyzer.
[[nodiscard]] std::vector<Token> analyze(std::string_view text, Analyzer analyzer);

} // namespace minisearch
