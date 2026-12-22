#pragma once

#include "minisearch/text/analyzer.hpp"

namespace minisearch::detail {

// Returns the analyzer, or throws invalid_argument if this build does not provide it.
Analyzer require_analyzer(Analyzer analyzer);

} // namespace minisearch::detail
