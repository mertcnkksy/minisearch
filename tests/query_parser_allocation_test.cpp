#include "minisearch/query/query.hpp"
#include "query_reference.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace {

thread_local bool recording = false;
thread_local std::size_t allocations = 0;
thread_local std::size_t fail_at = 0;

class ScopedAllocationProbe {
  public:
    explicit ScopedAllocationProbe(
        std::size_t failure_index = std::numeric_limits<std::size_t>::max()) noexcept {
        allocations = 0;
        fail_at = failure_index;
        recording = true;
    }

    ~ScopedAllocationProbe() { recording = false; }

    ScopedAllocationProbe(const ScopedAllocationProbe &) = delete;
    ScopedAllocationProbe &operator=(const ScopedAllocationProbe &) = delete;

    [[nodiscard]] std::size_t count() const noexcept { return allocations; }
};

} // namespace

// Only the isolated query allocation-test process uses these replacements.
void *operator new(std::size_t bytes) {
    if (recording && allocations++ == fail_at) {
        throw std::bad_alloc{};
    }
    if (void *memory = std::malloc(bytes == 0 ? 1 : bytes)) {
        return memory;
    }
    throw std::bad_alloc{};
}

// Route nothrow allocations through the same allocator as ordinary scalar deletes.
void *operator new(std::size_t bytes, const std::nothrow_t &) noexcept {
    try {
        return ::operator new(bytes);
    } catch (const std::bad_alloc &) {
        return nullptr;
    }
}

void operator delete(void *memory) noexcept { std::free(memory); }
void operator delete(void *memory, std::size_t) noexcept { ::operator delete(memory); }
void operator delete(void *memory, const std::nothrow_t &) noexcept { ::operator delete(memory); }

namespace {

TEST(QueryParserAllocationTest, EveryInjectedAllocationFailurePropagatesAndAllowsRetry) {
    using minisearch::Analyzer;
    using minisearch::parse_query;
    using minisearch::QuerySyntaxError;

    const std::string text =
        "(averyveryverylongqueryterm AND (\"another quite long phrase of words\" "
        "OR (b c))) NOT (d NOT (e f g)) h i j";
    const std::string invalid = text + " AND";
    std::string expected;
    std::size_t count = 0;
    {
        const ScopedAllocationProbe probe;
        const auto query = parse_query(text, Analyzer::ascii);
        count = probe.count();
        expected = minisearch::test::render(query);
    }
    ASSERT_EQ(expected, "(| (- (& averyveryverylongqueryterm (| \"another quite long phrase of "
                        "words\" (| b c))) (- d (| e f g))) h i j)");
    ASSERT_GT(count, 4U);

    for (std::size_t index = 0; index < count; ++index) {
        SCOPED_TRACE(index);
        // The invalid query repeats the same work and then also builds an error message.
        for (const auto &input : {text, invalid}) {
            EXPECT_THROW(
                {
                    const ScopedAllocationProbe probe(index);
                    static_cast<void>(parse_query(input, Analyzer::ascii));
                },
                std::bad_alloc);
        }
        EXPECT_EQ(minisearch::test::render(parse_query(text, Analyzer::ascii)), expected);
        EXPECT_THROW(static_cast<void>(parse_query(invalid, Analyzer::ascii)), QuerySyntaxError);
    }
}

} // namespace
