#include "check.hpp"
#include "minisearch/index/inverted_index.hpp"
#include "minisearch/search/search_engine.hpp"
#include "minisearch/text/analyzer.hpp"
#include "unicode_reference.hpp"
#include "utf8_validity.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using minisearch::test::must;

bool is_valid(std::string_view text) {
    return minisearch::test::first_invalid_sequence(text) == std::string_view::npos;
}

std::set<std::string> distinct_terms(std::string_view text, minisearch::Analyzer analyzer) {
    std::set<std::string> terms;
    for (const auto &token : minisearch::analyze(text, analyzer)) {
        terms.insert(token.term);
    }
    return terms;
}

} // namespace

// The first byte selects the profile. Lines are documents, and the last line is the query.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *bytes, std::size_t size) {
    if (size < 1 || size > 1024) {
        return 0;
    }
    using namespace minisearch;
    const auto analyzer =
        bytes[0] % 2U == 0U ? Analyzer::unicode_default : Analyzer::unicode_turkish;
    std::string_view input(reinterpret_cast<const char *>(bytes + 1), size - 1);

    InvertedIndex index(analyzer);
    InvertedIndex decomposed(analyzer);
    std::vector<std::set<std::string>> documents;
    for (auto end = input.find('\n'); end != std::string_view::npos && documents.size() < 16;
         end = input.find('\n')) {
        const auto document = input.substr(0, end);
        input.remove_prefix(end + 1);
        const bool valid = is_valid(document);
        try {
            const auto id = index.add_document(document);
            must(valid, "Invalid document was accepted");
            must(id == documents.size(), "Document ID");
            decomposed.add_document(test::decompose(document));
            documents.push_back(distinct_terms(document, analyzer));
        } catch (const std::invalid_argument &) {
            must(!valid, "Valid document was rejected");
        }
        must(index.document_count() == documents.size() &&
                 index.unique_term_count() == decomposed.unique_term_count() &&
                 index.total_token_count() == decomposed.total_token_count(),
             "Corpus state differs");
    }

    constexpr auto all = std::numeric_limits<std::size_t>::max();
    if (!is_valid(input)) {
        for (const std::size_t limit : {std::size_t{0}, all}) {
            bool rejected = false;
            try {
                static_cast<void>(search(index, input, limit));
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            must(rejected, "Invalid query was accepted");
        }
        return 0;
    }

    const auto results = search(index, input, all);
    must(std::ranges::equal(results, search(decomposed, test::decompose(input), all)),
         "Canonically equivalent ranking");
    const auto query = distinct_terms(input, analyzer);
    std::vector<bool> returned(documents.size());
    for (const auto &result : results) {
        returned[result.document_id] = true;
    }
    for (std::size_t id = 0; id < documents.size(); ++id) {
        const bool expected = std::ranges::any_of(
            query, [&](const std::string &term) { return documents[id].contains(term); });
        must(returned[id] == expected, "Match set");
    }
    return 0;
}
