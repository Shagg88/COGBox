// Layer 0 (game-free): GitHub #500 - the button prompts follow the controller layout (the runtime's pad_remap, SDK patch
// 55). Given the layout, which button on the player's controller does each of the game's buttons? Our code (MIT).
#pragma once

#include <algorithm>
#include <cctype>
#include <map>
#include <string>

namespace xenos::renderer {

// The prompt cells' button names (prompt_atlas_catalog.cpp) and the remap's names (input_system.cpp PadInputIndex) for
// the 16 remappable inputs, in one order.
struct PromptRemapName { const char* remap; const char* glyph; };
inline constexpr PromptRemapName kPromptRemapNames[16] = {
    {"a", "a"},       {"b", "b"},         {"x", "x"},         {"y", "y"},          {"lb", "lb"},      {"rb", "rb"},
    {"lt", "lt"},     {"rt", "rt"},       {"ls", "lspress"},  {"rs", "rspress"},   {"back", "back"},  {"start", "start"},
    {"up", "dpad_up"}, {"down", "dpad_down"}, {"left", "dpad_left"}, {"right", "dpad_right"}};

// Game button glyph -> the controller button glyph that now does it, only for the ones that changed. Rules as the
// runtime applies the layout: "src=dst" makes the controller's src do the game's dst; a button never named as a source
// stays where it is; a later pair for the same source wins; "sticks=swap" swaps the two sticks (not their clicks). A game
// button several controller buttons do shows the one that stayed (if it did), else the first in the list order above;
// one nothing does any more keeps its own glyph. Spaces and case are ignored; unknown items are skipped.
inline std::map<std::string, std::string> PromptGlyphRemap(const std::string& spec) {
  std::map<std::string, std::string> out;
  int dst[16];
  for (int i = 0; i < 16; ++i) dst[i] = i;
  bool swap_sticks = false, any = false;
  auto index_of = [](const std::string& n) {
    for (int i = 0; i < 16; ++i)
      if (n == kPromptRemapNames[i].remap) return i;
    return -1;
  };
  size_t at = 0;
  while (at <= spec.size()) {
    size_t end = spec.find(',', at);
    if (end == std::string::npos) end = spec.size();
    std::string item = spec.substr(at, end - at);
    at = end + 1;
    item.erase(std::remove(item.begin(), item.end(), ' '), item.end());
    for (char& c : item) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (item == "sticks=swap") {
      swap_sticks = true;
      continue;
    }
    const size_t eq = item.find('=');
    if (eq == std::string::npos) continue;
    const int s = index_of(item.substr(0, eq)), d = index_of(item.substr(eq + 1));
    if (s < 0 || d < 0) continue;
    dst[s] = d;
    any = true;
  }
  if (any)
    for (int g = 0; g < 16; ++g) {
      if (dst[g] == g) continue;  // the controller's own button still does it
      int from = -1;
      for (int s = 0; s < 16 && from < 0; ++s)
        if (dst[s] == g) from = s;
      if (from >= 0) out[kPromptRemapNames[g].glyph] = kPromptRemapNames[from].glyph;
    }
  if (swap_sticks) {
    out["ls"] = "rs";
    out["rs"] = "ls";
  }
  return out;
}

}  // namespace xenos::renderer
