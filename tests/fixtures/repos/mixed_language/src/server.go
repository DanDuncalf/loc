// Mixed-language symbol corpus: Go implementation.
// Phase 0 fixture; do not edit without updating CORPUS_INDEX.json.
package fixture

import "strings"

// ApplyPatch mirrors the C++ ApplyPatch for cross-language exact-symbol tests.
func ApplyPatch(base, diff string) string {
	var b strings.Builder
	b.Grow(len(base) + len(diff))
	b.WriteString(base)
	b.WriteString(diff)
	return b.String()
}

type PatchEngine struct {
	target string
}

func (p *PatchEngine) Run(target string) bool {
	// TODO: real diff application.
	p.target = target
	return target != ""
}

func RunBatch(items []string) int {
	applied := 0
	for _, item := range items {
		if ApplyPatch(item, "") != "" {
			applied++
		}
	}
	return applied
}
