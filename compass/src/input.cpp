#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstring>
#include "input.hpp"

namespace
{
	struct Gamepad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
	struct State { DWORD packet; Gamepad pad; };
	using GetState_t = DWORD(WINAPI *)(DWORD, State *);

	GetState_t g_original = nullptr;
	std::atomic<bool> g_installed{ false }, g_menu_open{ false };
	std::atomic<uint16_t> g_pressed{ 0 }, g_held{ 0 }, g_hold_back{ 0 };

	DWORD WINAPI hooked_get_state(DWORD index, State *state)
	{
		const DWORD r = g_original(index, state);
		if (r != ERROR_SUCCESS || index != 0 || !state)
			return r;
		const uint16_t now = state->pad.buttons;
		const uint16_t before = g_held.exchange(now);
		g_pressed.fetch_or(uint16_t(now & ~before));
		if (g_menu_open)
			std::memset(&state->pad, 0, sizeof(state->pad)); // the game sees an idle controller
		else
		{
			// Buttons still held from the pin list (B that closed it, say) stay hidden until released,
			// so the game doesn't see a fresh press (B = roll).
			const uint16_t hold = g_hold_back.load() & now;
			g_hold_back = hold;
			state->pad.buttons &= ~(input::kBack | hold);
		}
		return r;
	}
}

namespace input
{
	bool install()
	{
		if (g_installed) return true;
		const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
		auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
		auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + dos->e_lfanew);
		const auto &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		for (auto imp = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>(base + dir.VirtualAddress); imp->Name; ++imp)
		{
			const char *dll = reinterpret_cast<const char *>(base + imp->Name);
			if (_strnicmp(dll, "xinput", 6) != 0) continue;
			auto names = reinterpret_cast<const IMAGE_THUNK_DATA64 *>(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
			auto slots = reinterpret_cast<IMAGE_THUNK_DATA64 *>(base + imp->FirstThunk);
			for (; names->u1.AddressOfData; ++names, ++slots)
			{
				bool match = false;
				if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal))
					match = IMAGE_ORDINAL64(names->u1.Ordinal) == 2;
				else
					match = std::strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData)->Name, "XInputGetState") == 0;
				if (!match) continue;
				DWORD old = 0;
				if (!VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), PAGE_READWRITE, &old))
					return false;
				g_original = reinterpret_cast<GetState_t>(slots->u1.Function);
				slots->u1.Function = reinterpret_cast<ULONGLONG>(&hooked_get_state);
				VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), old, &old);
				g_installed = true;
				return true;
			}
		}
		return false;
	}

	bool installed() { return g_installed; }
	void set_menu_open(bool open)
	{
		if (!open && g_menu_open) g_hold_back = 0xFFFF; // whatever is held right now, until released
		g_menu_open = open;
	}
	bool menu_open() { return g_menu_open; }
	uint16_t take_pressed() { return g_pressed.exchange(0); }
	uint16_t held() { return g_held; }
}
