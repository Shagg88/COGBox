// COGBox - the map a game's newest checkpoint save is in (r070 cold start, Shagg 28 Nov 11:53: "read the player's save
// files and load the shaders for those chapters"). The four games' checkpoints hold their persistent map's name as text
// (Gears 1 sp_embry_p, Gears 2 sp_hospital_p, Gears 3 sp_ravens_p, Judgment SP_00_Museum_P in Shagg's saves, job 2402).
#pragma once
#include <string>

// The most frequent "sp_..._p" / "spe_..._p" name in a checkpoint's bytes, lower case; "" if there is none.
std::string checkpoint_map_from_bytes(const std::string &bytes);
// The newest checkpoint of a game in its saves folder (<user>\B13EBABEBABEBABE\<title id>\...\*checkpoint*), its map; "".
std::string newest_checkpoint_map(const std::string &user_dir, const char *title_id);
// The map of the game's first chapter (Shagg 12:00), lower case: g = the launcher's game index (G2, G3, J, G1).
const char *first_chapter_map(int g);
