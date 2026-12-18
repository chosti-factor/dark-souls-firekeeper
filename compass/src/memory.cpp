#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <mutex>
#include "memory.hpp"

namespace mem
{
	static bool seh_copy(const void *src, void *dst, size_t n)
	{
		__try { std::memcpy(dst, src, n); return true; }
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	bool copy(uintptr_t src, void *dst, size_t n)
	{
		if (!plausible_ptr(src & ~uintptr_t(7)))
			return false;
		return seh_copy(reinterpret_cast<const void *>(src), dst, n);
	}

	static std::mutex g_regions_lock;
	static std::vector<Range> g_regions;

	void snapshot()
	{
		std::vector<Range> out;
		MEMORY_BASIC_INFORMATION mbi;
		uintptr_t p = 0x10000;
		constexpr DWORD readable_mask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
		while (p < 0x7FFF'FFFF'0000ull && VirtualQuery(reinterpret_cast<void *>(p), &mbi, sizeof(mbi)) == sizeof(mbi))
		{
			const uintptr_t lo = reinterpret_cast<uintptr_t>(mbi.BaseAddress), hi = lo + mbi.RegionSize;
			if (mbi.State == MEM_COMMIT && (mbi.Protect & readable_mask) && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
			{
				if (!out.empty() && out.back().hi == lo) out.back().hi = hi;
				else out.push_back({ lo, hi });
			}
			if (hi <= p) break;
			p = hi;
		}
		std::lock_guard lock(g_regions_lock);
		g_regions.swap(out);
	}

	bool readable(uintptr_t p, size_t n)
	{
		std::lock_guard lock(g_regions_lock);
		auto it = std::upper_bound(g_regions.begin(), g_regions.end(), p, [](uintptr_t v, const Range &r) { return v < r.lo; });
		if (it == g_regions.begin()) return false;
		--it;
		return it->contains(p, n);
	}

	bool Module::init()
	{
		base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
		auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
		auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + dos->e_lfanew);
		image = { base, base + nt->OptionalHeader.SizeOfImage };
		auto sec = IMAGE_FIRST_SECTION(nt);
		for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
		{
			char name[9] = {}; std::memcpy(name, sec->Name, 8);
			const Range r{ base + sec->VirtualAddress, base + sec->VirtualAddress + sec->Misc.VirtualSize };
			if (!std::strcmp(name, ".rdata")) rdata = r;
			else if (!std::strcmp(name, ".data")) data = r;
			else if (!std::strcmp(name, ".text") && !text.lo) text = r;
		}
		return rdata.lo && data.lo;
	}

	struct Col { uint32_t sig, offset, cd_offset, td_rva, chd_rva, self_rva; };

	std::string Module::class_of(uintptr_t obj) const
	{
		uintptr_t vt = 0, colp = 0;
		if (!read(obj, vt) || !rdata.contains(vt, 8) || !read(vt - 8, colp) || !rdata.contains(colp, sizeof(Col)))
			return {};
		Col col{};
		if (!read(colp, col) || col.sig != 1)
			return {};
		char name[128] = {};
		if (!copy(base + col.td_rva + 0x10, name, sizeof(name) - 1) || std::strncmp(name, ".?AV", 4) != 0)
			return {};
		std::string s(name + 4);
		if (auto at = s.find("@@"); at != std::string::npos) s.resize(at);
		return s;
	}

	uintptr_t Module::vtable_of(const char *class_name) const
	{
		const std::string mangled = std::string(".?AV") + class_name + "@@";
		// Type descriptors live in .data (name at +0x10).
		for (const Range &where : { data, rdata })
		{
			const char *lo = reinterpret_cast<const char *>(where.lo), *hi = reinterpret_cast<const char *>(where.hi);
			const char *hit = std::search(lo, hi, mangled.begin(), mangled.end());
			if (hit == hi) continue;
			const uint32_t td_rva = uint32_t(reinterpret_cast<uintptr_t>(hit) - 0x10 - base);
			for (uintptr_t c = rdata.lo; c + sizeof(Col) <= rdata.hi; c += 4)
			{
				const Col &col = *reinterpret_cast<const Col *>(c);
				if (col.td_rva != td_rva || col.sig != 1 || col.offset != 0) continue;
				for (uintptr_t v = rdata.lo; v + 8 <= rdata.hi; v += 8)
					if (*reinterpret_cast<const uintptr_t *>(v) == c)
						return v + 8;
			}
		}
		return 0;
	}

	std::vector<uintptr_t> Module::slots_pointing_to(uintptr_t vtable) const
	{
		std::vector<uintptr_t> out;
		for (uintptr_t s = data.lo; s + 8 <= data.hi; s += 8)
		{
			const uintptr_t p = *reinterpret_cast<const uintptr_t *>(s);
			uintptr_t vt = 0;
			if (plausible_ptr(p) && readable(p, 8) && read(p, vt) && vt == vtable)
				out.push_back(s);
		}
		return out;
	}
}
