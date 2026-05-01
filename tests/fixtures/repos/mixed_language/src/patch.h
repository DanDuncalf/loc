// Mixed-language symbol corpus: C++ header.
// Phase 0 fixture; do not edit without updating CORPUS_INDEX.json.
#ifndef LOC_FIXTURE_PATCH_H_
#define LOC_FIXTURE_PATCH_H_

#include <string>
#include <vector>

namespace loc_fixture {

std::string ApplyPatch(const std::string& base, const std::string& diff);
int RunBatch(const std::vector<std::string>& items);

}  // namespace loc_fixture

#endif  // LOC_FIXTURE_PATCH_H_
