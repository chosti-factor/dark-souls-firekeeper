#include "minimap.hpp"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace minimap
{
	namespace
	{
		struct Chunk { std::vector<uint32_t> start; std::vector<Floor> floors; }; // start: side*side + 1
		std::unordered_map<long long, Chunk> g_chunks;
		std::vector<std::string> g_maps;
		std::set<std::pair<int, int>> g_links;
		float g_cell = 1.f;
		int g_side = 32;
		bool g_loaded = false;

		long long key(int cx, int cz) { return (static_cast<long long>(cx) << 32) ^ static_cast<unsigned int>(cz); }
		int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

		template <typename T> bool get(const std::vector<char> &raw, size_t &pos, T &out)
		{
			if (pos + sizeof(T) > raw.size()) return false;
			std::memcpy(&out, raw.data() + pos, sizeof(T));
			pos += sizeof(T);
			return true;
		}
	}

	std::string load(const std::wstring &path)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in) return "Minimap: no FirekeeperCompass-minimap.bin (run Firekeeper's compass export)";
		const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		size_t pos = 0;
		uint32_t version = 0, side = 0, nmaps = 0, nlinks = 0, nchunks = 0;
		if (raw.size() < 16 || std::memcmp(raw.data(), "FKMM", 4) != 0) return "Minimap: file is not a minimap";
		pos = 4;
		get(raw, pos, version); get(raw, pos, g_cell); get(raw, pos, side);
		if (version != 1 || side == 0 || side > 256) return "Minimap: unknown file version " + std::to_string(version);
		g_side = int(side);
		if (!get(raw, pos, nmaps)) return "Minimap: file cut short";
		for (uint32_t i = 0; i < nmaps && pos + 8 <= raw.size(); ++i, pos += 8)
			g_maps.emplace_back(raw.data() + pos, strnlen(raw.data() + pos, 8));
		if (!get(raw, pos, nlinks)) return "Minimap: file cut short";
		for (uint32_t i = 0; i < nlinks; ++i)
		{
			uint16_t a = 0, b = 0;
			if (!get(raw, pos, a) || !get(raw, pos, b)) return "Minimap: file cut short";
			g_links.insert({ a, b }); g_links.insert({ b, a });
		}
		if (!get(raw, pos, nchunks)) return "Minimap: file cut short";
		size_t total = 0;
		const size_t cells = size_t(side) * side;
		for (uint32_t c = 0; c < nchunks; ++c)
		{
			int32_t cx = 0, cz = 0; uint32_t n = 0;
			if (!get(raw, pos, cx) || !get(raw, pos, cz) || !get(raw, pos, n) || pos + cells + size_t(n) * 4 > raw.size())
				return "Minimap: file cut short";
			Chunk ch;
			ch.start.resize(cells + 1);
			uint32_t at = 0;
			for (size_t k = 0; k < cells; ++k) { ch.start[k] = at; at += uint8_t(raw[pos + k]); }
			ch.start[cells] = at;
			pos += cells;
			if (at != n) return "Minimap: floor counts don't add up";
			ch.floors.resize(n);
			std::memcpy(ch.floors.data(), raw.data() + pos, size_t(n) * 4);
			pos += size_t(n) * 4;
			total += n;
			g_chunks.emplace(key(cx, cz), std::move(ch));
		}
		g_loaded = true;
		char msg[200];
		std::snprintf(msg, sizeof(msg), "Minimap: %zu chunks, %zu floors, %zu maps, %u links, cell %.1f m",
			g_chunks.size(), total, g_maps.size(), nlinks, g_cell);
		return msg;
	}

	bool loaded() { return g_loaded; }
	float cell() { return g_cell; }
	int map_count() { return int(g_maps.size()); }
	const char *map_name(int map) { return map >= 0 && map < int(g_maps.size()) ? g_maps[map].c_str() : "?"; }
	bool linked(int a, int b) { return a == b || g_links.count({ a, b }) > 0; }

	const Floor *floors(int ix, int iz, int &count)
	{
		count = 0;
		const int cx = floor_div(ix, g_side), cz = floor_div(iz, g_side);
		const auto it = g_chunks.find(key(cx, cz));
		if (it == g_chunks.end()) return nullptr;
		const size_t k = size_t(iz - cz * g_side) * g_side + size_t(ix - cx * g_side);
		const Chunk &ch = it->second;
		count = int(ch.start[k + 1] - ch.start[k]);
		return count ? ch.floors.data() + ch.start[k] : nullptr;
	}
}
