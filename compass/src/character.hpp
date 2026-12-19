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
		struct Effect { std::string name, what; }; // what = what it does ("+50% equip load"), may be empty
		std::vector<Effect> effects; // active effects players know (an icon, or a ring gives it)
	};

	// Positions of the characters the game has loaded (EnemyIns objects; NPCs are enemies too), for
	// showing NPC markers only where someone stands. ready = false until the layout was learnt.
	struct Live { bool ready = false; std::vector<float> xyz; };
	Live live_characters();

	// base = "...\FirekeeperCompass"; reads -effects.tsv and -equipment.tsv written by Firekeeper.
	void start(const std::wstring &base);
	void stop();
	View view();
}
