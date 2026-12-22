#include "analyzer_support.hpp"
#include "minisearch/text/tokenizer.hpp"

#ifdef MINISEARCH_HAS_UNICODE
#include "minisearch/text/unicode_tokenizer.hpp"
#endif

#include <stdexcept>

namespace minisearch {

Analyzer detail::require_analyzer(Analyzer analyzer) {
    switch (analyzer) {
    case Analyzer::ascii:
        return analyzer;
    case Analyzer::unicode_default:
    case Analyzer::unicode_turkish:
#ifdef MINISEARCH_HAS_UNICODE
        return analyzer;
#else
        throw std::invalid_argument("Unicode analysis is not available in this build");
#endif
    }
    throw std::invalid_argument("Unknown analyzer");
}

std::vector<Token> analyze(std::string_view text, Analyzer analyzer) {
    if (detail::require_analyzer(analyzer) == Analyzer::ascii) {
        return Tokenizer::tokenize(text);
    }
#ifdef MINISEARCH_HAS_UNICODE
    return UnicodeTokenizer::tokenize(text, {analyzer == Analyzer::unicode_turkish
                                                 ? UnicodeProfile::turkish
                                                 : UnicodeProfile::default_profile});
#else
    throw std::logic_error("Analyzer support check failed");
#endif
}

} // namespace minisearch
