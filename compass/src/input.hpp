// Controller input for the compass's pin list.
// The game reads the controller through XInputGetState (XINPUT1_3.dll, imported by ordinal 2).
// input::install() swaps that import for our function, which:
//  - always hides the Back button from the game (Back opens the pin list; the player chose to give
//    up the gestures menu for it);
//  - hides the whole controller from the game while the pin list is open, and buttons still held
//    when it closes (the B that closed it) until they are released.
// ReShade and the probe read the controller through their own imports and are not affected.
#pragma once
#include <cstdint>

namespace input
{
	bool install();          // false if the game's import wasn't found (then L3+R3 / F7 still work)
	bool installed();
	void set_menu_open(bool open);
	bool menu_open();

	// Buttons pressed since the last call (XInput bit masks), from the game's own polling.
	uint16_t take_pressed();
	uint16_t held();

	constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010, kBack = 0x0020,
		kL3 = 0x0040, kR3 = 0x0080, kLB = 0x0100, kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000;
}
