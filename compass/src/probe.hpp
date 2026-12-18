// Finds the player's position, the camera and whether a game menu is open at runtime,
// logs what it finds, and hands the compass what to draw.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct Vec3 { float x = 0, y = 0, z = 0; };

struct ProbeView // what the overlay draws; copied under the lock
{
	std::string status = "starting";
	bool have_position = false;
	Vec3 position;
	bool have_heading = false;
	uintptr_t camera_matrix = 0; // address of the chosen 4x4 matrix
	int camera_variant = 0;      // which axis/sign of the matrix is "forward" (see probe.cpp)
	bool variant_confirmed = false;
	bool in_game = false;   // a character is loaded and the position is readable
	bool menu_open = false; // a game menu is open (learnt flag; false until learnt)
	int marks = 0;
	double mark_time = -10;
};

namespace probe
{
	void start(const std::wstring &log_path);
	void stop();
	ProbeView view();
	void request_mark();
	// Heading in degrees (0 = +Z, 90 = +X) from a camera matrix for a variant; false if unreadable.
	bool heading_from(uintptr_t matrix, int variant, float &deg);
	std::vector<std::string> debug_lines();
	void note(const char *text);
	// Player position read now (FieldArea+0x110); false until the game has one.
	bool live_position(Vec3 &p);
	// The current PlayerIns object, 0 while none is loaded.
	uintptr_t player_object();
}
