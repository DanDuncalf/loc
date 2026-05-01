// High-churn fixture base file. Phase 0.
#include <string>

namespace churn {

int Gamma(const std::string& s) {
    return static_cast<int>(s.size()) * 3;
}

}  // namespace churn
