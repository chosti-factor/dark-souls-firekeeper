// Guarded reads of the game's memory, its sections and its RTTI class names.
// Everything here only reads; nothing writes to the game.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace mem
{
	struct Range { uintptr_t lo = 0, hi = 0; bool contains(uintptr_t p, size_t n = 1) const { return p >= lo && p + n <= hi; } };

	// Copies n bytes from src; false (and nothing copied) if any byte can't be read.
	bool copy(uintptr_t src, void *dst, size_t n);
	template <typename T> bool read(uintptr_t src, T &out) { return copy(src, &out, sizeof(T)); }

	// Plausible user-mode heap/image pointer (no read).
	inline bool plausible_ptr(uintptr_t p) { return p >= 0x10000 && p < 0x7FFF'FFFF'0000ull && (p & 7) == 0; }

	// Readable committed memory, refreshed by snapshot(); readable() is a fast check before copy().
	void snapshot();
	bool readable(uintptr_t p, size_t n);

	struct Module
	{
		uintptr_t base = 0;
		Range image, text, rdata, data;
		bool init();
		// "PlayerIns@NS_FRPG" -> address of its vtable, or 0.
		uintptr_t vtable_of(const char *class_name) const;
		// Class name of the object at obj from its vtable's RTTI, or "" when it has none.
		std::string class_of(uintptr_t obj) const;
		// Static pointer slots in .data whose target object has this vtable.
		std::vector<uintptr_t> slots_pointing_to(uintptr_t vtable) const;
	};
}
