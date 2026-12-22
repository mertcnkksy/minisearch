#include "minisearch/index/inverted_index.hpp"
#include "minisearch/search/search_engine.hpp"
#include "minisearch/text/unicode_tokenizer.hpp"

#include <gtest/gtest.h>
#include <unicode/uclean.h>

#include <algorithm>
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

thread_local std::size_t icu_allocations = 0;

bool should_fail() noexcept { return recording && allocations++ == fail_at; }

// ICU allocates outside operator new, so route it through the same failure counter.
void *icu_allocate(const void *, std::size_t bytes) {
    icu_allocations += recording ? 1U : 0U;
    return should_fail() ? nullptr : std::malloc(bytes);
}
void *icu_reallocate(const void *, void *memory, std::size_t bytes) {
    icu_allocations += recording ? 1U : 0U;
    return should_fail() ? nullptr : std::realloc(memory, bytes);
}
void icu_free(const void *, void *memory) { std::free(memory); }

} // namespace

// Only the isolated Unicode allocation-test process uses these replacements.
void *operator new(std::size_t bytes) {
    if (should_fail()) {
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

using minisearch::Token;
using minisearch::UnicodeTokenizer;

UErrorCode prepare_icu() {
    static const UErrorCode result = [] {
        // The replacements must be installed before any other ICU call in the process.
        UErrorCode status = U_ZERO_ERROR;
        u_setMemoryFunctions(nullptr, icu_allocate, icu_reallocate, icu_free, &status);
        // ICU caches a failed one-time initialization, so load its data before injecting failures.
        static_cast<void>(UnicodeTokenizer::tokenize("a\u0301\u0323"));
        return status;
    }();
    return result;
}

TEST(UnicodeTokenizerAllocationTest, EveryInjectedAllocationFailureRollsBackAndAllowsRetry) {
    ASSERT_TRUE(U_SUCCESS(prepare_icu()));
    const auto saved = UnicodeTokenizer::tokenize("\u0130lk sonu\u00E7");
    const std::vector<Token> saved_expected{{"i\u0307lk", 0, 0, 4}, {"sonu\u00E7", 1, 5, 11}};
    ASSERT_EQ(saved, saved_expected);

    std::string input;
    for (int index = 0; index < 512; ++index) {
        input += "\u0958\u00DF"; // Both expand, which forces every conversion buffer to grow.
    }
    for (int index = 0; index < 20; ++index) {
        input += " \u015F9";
    }
    input += " q\u0307\u0F73\u0323"; // Takes the mark-ordering path.

    std::vector<Token> expected;
    std::size_t count = 0;
    {
        const ScopedAllocationProbe probe;
        expected = UnicodeTokenizer::tokenize(input);
        count = probe.count();
    }
    ASSERT_EQ(expected.size(), 22U);
    ASSERT_GT(count, icu_allocations);
    ASSERT_GT(icu_allocations, 0U);

    for (std::size_t index = 0; index < count; ++index) {
        SCOPED_TRACE(index);
        EXPECT_THROW(
            {
                const ScopedAllocationProbe probe(index);
                static_cast<void>(UnicodeTokenizer::tokenize(input));
            },
            std::bad_alloc);
        EXPECT_EQ(saved, saved_expected);
        EXPECT_EQ(UnicodeTokenizer::tokenize(input), expected);
    }
}

TEST(UnicodeSearchAllocationTest, FailedInsertionsAndQueriesPreserveTheIndexAndAllowRetry) {
    ASSERT_TRUE(U_SUCCESS(prepare_icu()));
    const std::string document =
        "I\u015EIK g\u00F6lge \u0130stanbul'un uzunca\u0131\u015Fl\u0131kelimeleri a\u0301\u0323";
    const std::string query = "\u0131\u015F\u0131k g\u00F6lge";
    const auto seed = [](minisearch::InvertedIndex &index) {
        index.add_document("\u0131\u015F\u0131k");
    };

    minisearch::InvertedIndex reference(minisearch::Analyzer::unicode_turkish);
    seed(reference);
    const auto before = minisearch::search(reference, query, 10);
    std::size_t insertions = 0;
    {
        const ScopedAllocationProbe probe;
        reference.add_document(document);
        insertions = probe.count();
    }
    const auto terms = reference.unique_term_count();
    minisearch::DynamicArray<minisearch::ScoredDocument> after;
    std::size_t queries = 0;
    {
        const ScopedAllocationProbe probe;
        after = minisearch::search(reference, query, 10);
        queries = probe.count();
    }
    ASSERT_EQ(before.size(), 1U);
    ASSERT_EQ(after.size(), 2U);
    ASSERT_GT(insertions, 1U);
    ASSERT_GT(queries, 1U);

    for (std::size_t failure = 0; failure < insertions; ++failure) {
        SCOPED_TRACE(failure);
        minisearch::InvertedIndex index(minisearch::Analyzer::unicode_turkish);
        seed(index);
        EXPECT_THROW(
            {
                const ScopedAllocationProbe probe(failure);
                index.add_document(document);
            },
            std::bad_alloc);
        EXPECT_EQ(index.document_count(), 1U);
        EXPECT_EQ(index.unique_term_count(), 1U);
        EXPECT_TRUE(std::ranges::equal(minisearch::search(index, query, 10), before));
        ASSERT_EQ(index.add_document(document), 1U);
        EXPECT_EQ(index.unique_term_count(), terms);
        EXPECT_TRUE(std::ranges::equal(minisearch::search(index, query, 10), after));
    }
    for (std::size_t failure = 0; failure < queries; ++failure) {
        SCOPED_TRACE(failure);
        EXPECT_THROW(
            {
                const ScopedAllocationProbe probe(failure);
                static_cast<void>(minisearch::search(reference, query, 10));
            },
            std::bad_alloc);
        EXPECT_TRUE(std::ranges::equal(minisearch::search(reference, query, 10), after));
    }
}

} // namespace
