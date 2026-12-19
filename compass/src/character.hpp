// The character panel's data: name, equip load and active status effects, found in the game's memory
// at runtime (test build 4a: searched for, logged, not yet confirmed in game). Reads only.
#pragma once
#include <string>
#include <vector>
#include "probe.hpp" // Vec3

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
	// state: EnemyIns +0x26C per character (int): -1 for NPCs that are there, 1 for ones the game keeps loaded
	// at their spot but absent (7d dumps at Firelink), 0 if unread.
	struct Live { bool ready = false; std::vector<float> xyz; std::vector<int> state; };
	Live live_characters();
	// Deep search for an NPC who stands at spot but wasn't found among the loaded characters (logged; the
	// scan then also collects what it finds). Runs once on the character thread.
	void look_for(const std::string &name, const Vec3 &spot);

	// base = "...\FirekeeperCompass"; reads -effects.tsv and -equipment.tsv written by Firekeeper.
	void start(const std::wstring &base);
	void stop();
	View view();
}
