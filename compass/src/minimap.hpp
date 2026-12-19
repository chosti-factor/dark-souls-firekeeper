// The minimap's floor map: FirekeeperCompass-minimap.bin, written by Firekeeper from the game's
// collision floors (python -m firekeeper.compass; format in firekeeper/compass.py, write_minimap).
// Every 1 m cell holds every floor height in it (Dark Souls stacks floors), each with its map.
#pragma once
#include <cstdint>
#include <string>

namespace minimap
{
	struct Floor { int16_t h; uint8_t map; uint8_t pad; }; // h in decimetres
	inline float height(const Floor &f) { return f.h * 0.1f; }

	// path = "...\FirekeeperCompass-minimap.bin"; returns a line for the log.
	std::string load(const std::wstring &path);
	bool loaded();
	float cell();
	// Floors in cell (ix, iz), lowest first; count = 0 where there's no floor.
	const Floor *floors(int ix, int iz, int &count);
	// Maps the game loads together (connect collisions); a map is linked to itself.
	bool linked(int a, int b);
	const char *map_name(int map);
	int map_count();
}
