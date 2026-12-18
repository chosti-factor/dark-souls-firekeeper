// The character panel's data: name, equip load and active status effects, found in the game's memory
// at runtime (test build 4a: searched for, logged, not yet confirmed in game). Reads only.
#pragma once
#include <string>
#include <vector>

namespace character
{
	struct View
	{
		bool have = false;          // a character's data was found
		std::string name;           // "" until found
		float load = -1;            // current equip load (sum of equipped weights), -1 = unknown
		float max_load = -1;        // the game's maximum, -1 = not found yet
		bool load_from_game = false; // load is the game's own value (found next to the max), not our sum
		bool max_is_formula = false; // max_load = (40 + Endurance) x rings, not the game's own value
		std::vector<std::string> effects; // active effects that have an icon in the game
	};

	// base = "...\FirekeeperCompass"; reads -effects.tsv and -equipment.tsv written by Firekeeper.
	void start(const std::wstring &base);
	void stop();
	View view();
}
