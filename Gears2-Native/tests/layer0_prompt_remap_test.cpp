// Unit tests for the button prompts following the controller layout (prompt_remap.h, GitHub #500). Game-free. Our code (MIT).
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "xenos/renderer/prompt_remap.h"

using xenos::renderer::PromptGlyphRemap;
using M = std::map<std::string, std::string>;

TEST_CASE("no layout: no prompt changes", "[prompt_remap]") {
  CHECK(PromptGlyphRemap("").empty());
  CHECK(PromptGlyphRemap("foo=bar,c").empty());
}

TEST_CASE("the launcher's layouts", "[prompt_remap]") {
  CHECK(PromptGlyphRemap("a=b,b=a") == M{{"a", "b"}, {"b", "a"}});
  CHECK(PromptGlyphRemap(" A = B , b=A") == M{{"a", "b"}, {"b", "a"}});  // spaces and case ignored, as the runtime
  CHECK(PromptGlyphRemap("sticks=swap") == M{{"ls", "rs"}, {"rs", "ls"}});
  CHECK(PromptGlyphRemap("lb=lt,lt=lb,rb=rt,rt=rb") == M{{"lb", "lt"}, {"lt", "lb"}, {"rb", "rt"}, {"rt", "rb"}});
  CHECK(PromptGlyphRemap("ls=rs,rs=ls") == M{{"lspress", "rspress"}, {"rspress", "lspress"}});  // clicks, not the sticks
}

TEST_CASE("Judgment's Original Gears buttons", "[prompt_remap]") {
  // D-pad up throws a grenade (game LB), LB opens the tactical display (game down), Y = point of interest (game up),
  // D-pad down switches weapon (game Y)
  CHECK(PromptGlyphRemap("up=lb,lb=down,y=up,down=y") ==
        M{{"lb", "dpad_up"}, {"dpad_down", "lb"}, {"dpad_up", "y"}, {"y", "dpad_down"}});
}

TEST_CASE("one-way moves follow the runtime's rules", "[prompt_remap]") {
  CHECK(PromptGlyphRemap("a=b").empty());                  // B still does B; nothing does A any more: A keeps its glyph
  CHECK(PromptGlyphRemap("a=b,b=x") == M{{"b", "a"}});     // X still does X; only A does B now
  CHECK(PromptGlyphRemap("a=x,a=b,b=a") == M{{"a", "b"}, {"b", "a"}});  // a later pair for the same button wins
}
