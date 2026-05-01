// Mixed-language symbol corpus: C++ implementation.
// Phase 0 fixture; do not edit without updating CORPUS_INDEX.json.
#include "patch.h"

#include <string>
#include <vector>

namespace loc_fixture {

std::string ApplyPatch(const std::string& base, const std::string& diff) {
    std::string result;
    result.reserve(base.size() + diff.size());
    result.append(base);
    result.append(diff);
    return result;
}

class PatchEngine {
public:
    PatchEngine() = default;
    bool Run(const std::string& target) {
        // TODO: real diff application.
        target_ = target;
        return !target.empty();
    }

private:
    std::string target_;
};

int RunBatch(const std::vector<std::string>& items) {
    int applied = 0;
    for (const auto& item : items) {
        if (!ApplyPatch(item, "").empty()) {
            ++applied;
        }
    }
    return applied;
}

}  // namespace loc_fixture
