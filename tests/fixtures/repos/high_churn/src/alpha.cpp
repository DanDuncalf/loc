// High-churn fixture base file. Phase 0.
// The events.ndjson trace mutates this file; tests should treat the
// committed contents as the t=0 baseline.
#include <string>

namespace churn {

int Alpha(const std::string& s) {
    return static_cast<int>(s.size());
}

}  // namespace churn
