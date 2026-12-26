#pragma once
// Loads the active pack's data tables off flash.
//
// The flash root IS the active pack: /flash/pack.json, /flash/faces/…,
// /flash/reflexes/main.be. That mirrors where the Berry host already looks,
// and it is the layout the build flashes from packs/zero. Selecting between
// several installed packs is #21; this loads the one that is there.
//
// Never fatal. A missing, unreadable or malformed pack leaves the built-in
// tables in place and the buddy boots with a face.
#include <string>

namespace buddy {

// Reads <root>/pack.json (moods, markov, pools, brain), <root>/faces/expressions.json
// and the sentences in <root>/lines/.
// Returns true if any of them took effect.
bool pack_load(const char* root = "/flash");

// Who the pack says the buddy is, for the brain. Empty if it does not say.
// Only pack_load() writes it.
const std::string& pack_system_prompt();

}  // namespace buddy
