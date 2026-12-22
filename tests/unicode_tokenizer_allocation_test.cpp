#include "minisearch/text/unicode_tokenizer.hpp"

#include <gtest/gtest.h>
#include <unicode/uclean.h>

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

TEST(UnicodeTokenizerAllocationTest, EveryInjectedAllocationFailureRollsBackAndAllowsRetry) {
    // The replacement functions must be installed before any other ICU call in the process.
    UErrorCode status = U_ZERO_ERROR;
    u_setMemoryFunctions(nullptr, icu_allocate, icu_reallocate, icu_free, &status);
    ASSERT_TRUE(U_SUCCESS(status)) << u_errorName(status);

    // ICU caches a failed one-time initialization, so load its data before injecting failures.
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

    std::vector<Token> expected;
    std::size_t count = 0;
    {
        const ScopedAllocationProbe probe;
        expected = UnicodeTokenizer::tokenize(input);
        count = probe.count();
    }
    ASSERT_EQ(expected.size(), 21U);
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

} // namespace
