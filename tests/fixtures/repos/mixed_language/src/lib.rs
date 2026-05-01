// Mixed-language symbol corpus: Rust implementation.
// Phase 0 fixture; do not edit without updating CORPUS_INDEX.json.

pub fn apply_patch(base: &str, diff: &str) -> String {
    let mut result = String::with_capacity(base.len() + diff.len());
    result.push_str(base);
    result.push_str(diff);
    result
}

pub struct PatchEngine {
    target: String,
}

impl PatchEngine {
    pub fn new() -> Self {
        Self { target: String::new() }
    }

    pub fn run(&mut self, target: &str) -> bool {
        // TODO: real diff application.
        self.target = target.to_string();
        !target.is_empty()
    }
}

pub fn run_batch(items: &[String]) -> usize {
    let mut applied = 0usize;
    for item in items {
        if !apply_patch(item, "").is_empty() {
            applied += 1;
        }
    }
    applied
}
