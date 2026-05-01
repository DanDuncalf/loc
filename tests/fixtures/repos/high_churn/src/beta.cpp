// High-churn fixture base file. Phase 0.
#include <string>

namespace churn {

int Beta(const std::string& s) {
    return static_cast<int>(s.size()) * 2;
}

}  // namespace churn
