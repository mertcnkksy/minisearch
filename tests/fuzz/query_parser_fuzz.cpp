#include "check.hpp"
#include "minisearch/query/query.hpp"
#include "minisearch/text/analyzer.hpp"
#include "query_reference.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void check(std::string_view text, minisearch::Analyzer analyzer) {
    using minisearch::test::must;
    bool analyzable = true;
    try {
        static_cast<void>(minisearch::analyze(text, analyzer));
    } catch (const std::invalid_argument &) {
        analyzable = false;
    }

    std::string expected;
    std::optional<std::size_t> expected_error;
    if (analyzable) {
        try {
            expected = minisearch::test::ReferenceParser(text, analyzer).parse();
        } catch (const minisearch::test::ReferenceError &error) {
            expected_error = error.offset;
        }
    }
    try {
        const auto query = minisearch::parse_query(text, analyzer);
        must(analyzable && !expected_error, "Accepted an invalid query");
        must(query.analyzer() == analyzer, "Analyzer");
        must(minisearch::test::render(query) == expected, "Syntax tree differs");
    } catch (const minisearch::QuerySyntaxError &error) {
        must(analyzable && expected_error && *expected_error == error.offset(),
             "Syntax error or its offset differs");
    } catch (const std::invalid_argument &) {
        must(!analyzable, "Unexpected analysis error");
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *bytes, std::size_t size) {
    if (size > 1024) { // Bounds the reference parser's recursion.
        return 0;
    }
    const std::string_view text(reinterpret_cast<const char *>(bytes), size);
    check(text, minisearch::Analyzer::ascii);
#ifdef MINISEARCH_TEST_UNICODE
    check(text, minisearch::Analyzer::unicode_turkish);
#endif
    return 0;
}
