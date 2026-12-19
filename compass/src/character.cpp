// Character panel data (test build 4d). Everything is searched for at runtime and logged, so one play
// session tells which offsets are right:
//  - PlayerGameData: an object with that class's vtable (RTTI), pointed to from PlayerIns (or GameDataMan);
//  - name: UTF-16 strings inside PlayerGameData (all candidates logged, the first shown);
//  - equipment: four consecutive armour ids (head, body, arms, legs; bare slots are armour rows too)
//    inside PlayerGameData or an EquipGameData it holds; weapons and rings in the ints around them.
//    Load = sum of their weights from FirekeeperCompass-equipment.tsv. The game's own load and maximum are
//    searched as floats equal to that sum, with a larger float beside it;
//  - effects: the SpecialEffect object pointed to from PlayerIns holds a linked list of active effects.
//    Its layout is found from effect 125000 (the merge's permanent effect, always on): the node holding
//    that id, then the node fields that point to other nodes holding valid effect ids.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include "character.hpp"
#include "memory.hpp"
#include "minimap.hpp"
#include "probe.hpp"

namespace
{
	std::atomic<bool> g_running = false;
	std::mutex g_lock;
	character::View g_view;
	mem::Module g_mod;

	struct Effect { int icon = -1; std::string name; bool shown = false; std::string what; };
	std::unordered_map<int, Effect> g_effects;
	struct Equip { char kind = 0; float weight = 0; std::string name; };
	std::unordered_map<long long, Equip> g_equip; // key: kind << 32 | id (weapon and armour ids overlap)
	long long equip_key(char kind, int id) { return (static_cast<long long>(kind) << 32) | static_cast<unsigned int>(id); }

	constexpr int kAnchorEffect = 125000;
	constexpr int kHavelsRing = 100, kRingOfFavor = 143;

	void logf(const char *fmt, ...)
	{
		char b[1600];
		va_list a; va_start(a, fmt); std::vsnprintf(b, sizeof(b), fmt, a); va_end(a);
		probe::note(b);
	}

	uintptr_t g_vt_pgd = 0, g_vt_se = 0, g_vt_egd = 0, g_vt_gdm = 0;
	uintptr_t g_player = 0, g_pgd = 0, g_se = 0;
	size_t g_pgd_off = 0, g_se_off = 0;
	bool g_logged_dump = false;

	// Equipment
	uintptr_t g_equip_base = 0; size_t g_armour_off = 0; bool g_equip_found = false;
	size_t g_game_load_off = 0; uintptr_t g_game_load_base = 0; bool g_game_load_found = false;
	double g_next_equip_search = 0;

	// Effects list layout
	bool g_list_found = false; size_t g_head_off = 0; int g_head_depth = 0; size_t g_head_off2 = 0;
	size_t g_id_off = 0; std::vector<size_t> g_link_offs;
	double g_next_list_search = 0;

	std::string utf8(const std::wstring &w)
	{
		if (w.empty()) return {};
		const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
		std::string s(n, '\0');
		WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
		return s;
	}

	bool vt_is(uintptr_t obj, uintptr_t vt) { uintptr_t v = 0; return vt && mem::plausible_ptr(obj) && mem::read(obj, v) && v == vt; }

	uintptr_t find_child(uintptr_t root, size_t size, uintptr_t vt, size_t &off)
	{
		std::vector<uintptr_t> buf(size / 8);
		if (!mem::copy(root, buf.data(), size)) return 0;
		for (size_t q = 1; q < buf.size(); ++q)
			if (vt_is(buf[q], vt)) { off = q * 8; return buf[q]; }
		return 0;
	}

	void load_tables(const std::wstring &base)
	{
		std::string line;
		std::ifstream fe(base + L"-effects.tsv");
		while (std::getline(fe, line))
		{
			// id, icon, name[, shown, what it does] (the last two since build 6; older files: shown = has an icon)
			std::istringstream ls(line); std::string id, icon, name, shown, what;
			if (std::getline(ls, id, '\t') && std::getline(ls, icon, '\t'))
			{
				std::getline(ls, name, '\t');
				const bool new_format = bool(std::getline(ls, shown, '\t'));
				std::getline(ls, what);
				if (!what.empty() && what.back() == '\r') what.pop_back();
				if (!name.empty() && name.back() == '\r') name.pop_back();
				const int ic = std::atoi(icon.c_str());
				g_effects[std::atoi(id.c_str())] = { ic, name, new_format ? shown == "1" : ic >= 0, what };
			}
		}
		std::ifstream fq(base + L"-equipment.tsv");
		while (std::getline(fq, line))
		{
			std::istringstream ls(line); std::string kind, id, w, name;
			if (std::getline(ls, kind, '\t') && std::getline(ls, id, '\t') && std::getline(ls, w, '\t') && !kind.empty())
			{
				std::getline(ls, name);
				g_equip[equip_key(kind[0], std::atoi(id.c_str()))] = { kind[0], float(std::atof(w.c_str())), name };
			}
		}
		logf("Character panel: %zu effects, %zu equipment weights loaded", g_effects.size(), g_equip.size());
	}

	const Equip *equip_of(int id, char kind)
	{
		auto it = g_equip.find(equip_key(kind, id));
		if (it == g_equip.end() && (kind == 'w' || kind == 'p') && id > 0) it = g_equip.find(equip_key(kind, id - id % 100)); // +1..+15 share the row (armour too: 353001)
		return it != g_equip.end() ? &it->second : nullptr;
	}

	// ---------- name ----------

	std::string find_name()
	{
		std::vector<uint16_t> b(0x1000 / 2);
		if (!mem::copy(g_pgd, b.data(), 0x1000)) return {};
		std::vector<std::pair<size_t, std::wstring>> found;
		for (size_t i = 1; i < b.size(); ++i)
		{
			if (b[i - 1] != 0) continue;
			std::wstring w; size_t j = i; bool letter = false;
			while (j < b.size() && b[j] && w.size() < 17)
			{
				const uint16_t c = b[j];
				if (!((c >= 0x20 && c < 0x7F) || (c >= 0xC0 && c < 0x250) || (c >= 0x3040 && c < 0x9FFF))) break;
				letter |= (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0xC0;
				w += wchar_t(c); ++j;
			}
			if (j < b.size() && b[j] == 0 && letter && w.size() >= 2 && w.size() <= 16) { found.push_back({ i * 2, w }); i = j; }
		}
		std::string all;
		for (auto &[off, w] : found) { char t[64]; std::snprintf(t, sizeof(t), " +0x%zX \"", off); all += t + utf8(w) + "\""; }
		logf("Name candidates in PlayerGameData (%zu):%s", found.size(), all.c_str());
		return found.empty() ? std::string() : utf8(found.front().second);
	}

	// ---------- equipment ----------

	struct Region { uintptr_t base; size_t size; const char *label; };

	std::vector<Region> equip_regions()
	{
		std::vector<Region> r = { { g_pgd, 0x1000, "PlayerGameData" } };
		size_t off = 0;
		if (const uintptr_t e = find_child(g_pgd, 0x1000, g_vt_egd, off)) r.push_back({ e, 0x800, "EquipGameData (pointer)" });
		return r;
	}

	bool search_equipment()
	{
		for (const Region &rg : equip_regions())
		{
			std::vector<int32_t> v(rg.size / 4);
			if (!mem::copy(rg.base, v.data(), rg.size)) continue;
			for (size_t i = 0; i + 4 <= v.size(); ++i)
				if (equip_of(v[i], 'p') && equip_of(v[i + 1], 'p') && equip_of(v[i + 2], 'p') && equip_of(v[i + 3], 'p'))
				{
					g_equip_base = rg.base; g_armour_off = i * 4; g_equip_found = true;
					std::string around;
					for (size_t k = i >= 16 ? i - 16 : 0; k < std::min(v.size(), i + 16); ++k)
					{
						char t[48]; std::snprintf(t, sizeof(t), " %+d:%d", int(k) - int(i), v[k]); around += t;
					}
					logf("Armour ids at %s+0x%zX: %d %d %d %d (%s, %s, %s, %s); ints around:%s", rg.label, g_armour_off, v[i], v[i + 1], v[i + 2], v[i + 3],
						equip_of(v[i], 'p')->name.c_str(), equip_of(v[i + 1], 'p')->name.c_str(), equip_of(v[i + 2], 'p')->name.c_str(), equip_of(v[i + 3], 'p')->name.c_str(), around.c_str());
					return true;
				}
		}
		return false;
	}

	// Our own sum: armour + any weapon ids in the 16 ints before it; ring ids in the 12 after it.
	float equipped_weight(float &ring_factor, std::string &items)
	{
		std::vector<int32_t> v(32);
		ring_factor = 1.f;
		if (!mem::copy(g_equip_base + g_armour_off - 64, v.data(), v.size() * 4)) return -1;
		float sum = 0;
		for (int k = 0; k < 16; ++k)
			if (const Equip *e = equip_of(v[k], 'w')) { sum += e->weight; if (e->weight > 0) items += e->name + ", "; }
		for (int k = 16; k < 20; ++k)
			if (const Equip *e = equip_of(v[k], 'p')) { sum += e->weight; if (e->weight > 0) items += e->name + ", "; }
		for (int k = 20; k < 32; ++k)
		{
			if (v[k] == kHavelsRing && equip_of(v[k], 'r')) ring_factor *= 1.5f;
			if (v[k] == kRingOfFavor && equip_of(v[k], 'r')) ring_factor *= 1.2f;
		}
		return sum;
	}

	// The game's own figures: a float equal to our sum, with a bigger whole-ish number (the maximum) near it.
	void search_game_load(float sum)
	{
		if (sum <= 0.5f) return;
		std::string seen;
		uintptr_t bases[3] = { g_pgd, g_player, g_equip_base };
		const char *labels[3] = { "PlayerGameData", "PlayerIns", "equipment block" };
		for (int b = 0; b < 3; ++b)
		{
			std::vector<float> f(0x2000 / 4);
			if (!mem::copy(bases[b], f.data(), f.size() * 4)) continue;
			for (size_t i = 0; i < f.size(); ++i)
				if (std::isfinite(f[i]) && std::fabs(f[i] - sum) < 0.15f)
				{
					char t[160]; std::snprintf(t, sizeof(t), " %s+0x%zX (next %.2f, prev %.2f)", labels[b], i * 4, i + 1 < f.size() ? f[i + 1] : 0.f, i ? f[i - 1] : 0.f);
					seen += t;
					for (int d : { 1, -1, 2, -2 })
					{
						const size_t k = i + d;
						if (k < f.size() && std::isfinite(f[k]) && f[k] >= 40.f && f[k] <= 400.f && f[k] >= sum && !g_game_load_found)
						{
							g_game_load_found = true; g_game_load_base = bases[b]; g_game_load_off = i * 4;
							logf("Game's equip load at %s+0x%zX = %.2f, maximum beside it at %+d = %.2f", labels[b], i * 4, f[i], d * 4, f[k]);
						}
					}
				}
		}
		logf("Floats equal to our equip-load sum %.2f:%s", sum, seen.empty() ? " none" : seen.c_str());
	}

	// ---------- effects ----------

	bool valid_effect(int id) { return id > 0 && g_effects.count(id); }

	bool node_has_anchor(uintptr_t node, size_t &id_off)
	{
		std::vector<int32_t> v(0x100 / 4);
		if (!mem::copy(node, v.data(), 0x100)) return false;
		for (size_t i = 0; i < v.size(); ++i)
			if (v[i] == kAnchorEffect) { id_off = i * 4; return true; }
		return false;
	}

	int read_id(uintptr_t node) { int32_t id = 0; return mem::plausible_ptr(node) && mem::read(node + g_id_off, id) ? id : 0; }

	bool search_effect_list()
	{
		std::vector<uintptr_t> top(0x100 / 8);
		if (!mem::copy(g_se, top.data(), 0x100)) return false;
		for (size_t q = 1; q < top.size(); ++q)
		{
			if (!mem::plausible_ptr(top[q])) continue;
			size_t id_off = 0;
			uintptr_t node = 0; int depth = 1; size_t q2 = 0;
			if (node_has_anchor(top[q], id_off)) node = top[q];
			else
			{
				std::vector<uintptr_t> mid(0x80 / 8);
				if (!mem::copy(top[q], mid.data(), 0x80)) continue;
				for (size_t r = 0; r < mid.size() && !node; ++r)
					if (mem::plausible_ptr(mid[r]) && node_has_anchor(mid[r], id_off)) { node = mid[r]; depth = 2; q2 = r * 8; }
			}
			if (!node) continue;
			// The anchor node may be anywhere in the list: find its link fields.
			g_id_off = id_off;
			std::vector<uintptr_t> nb(0x80 / 8);
			if (!mem::copy(node, nb.data(), 0x80)) continue;
			std::vector<size_t> links;
			for (size_t r = 0; r < nb.size(); ++r)
				if (nb[r] != node && valid_effect(read_id(nb[r]))) links.push_back(r * 8);
			g_head_off = q * 8; g_head_depth = depth; g_head_off2 = q2; g_link_offs = links; g_list_found = true;
			std::string ls; for (size_t l : links) { char t[48]; std::snprintf(t, sizeof(t), " +0x%zX (-> %d)", l, read_id(nb[l / 8])); ls += t; }
			logf("Effect list: SpecialEffect at PlayerIns+0x%zX; first node via SpecialEffect+0x%zX%s; effect id at node+0x%zX; links:%s",
				g_se_off, g_head_off, depth == 2 ? (" then +0x" + std::to_string(q2)).c_str() : "", g_id_off, ls.empty() ? " none found" : ls.c_str());
			return true;
		}
		return false;
	}

	// Build 4a found no 125000 within two steps of SpecialEffect's first 0x100 bytes. Build 4b searches
	// three pointer steps from PlayerIns (0x1000 bytes) and from SpecialEffect (0x400), and logs every path.
	std::vector<size_t> g_path; uintptr_t g_path_root_kind = 0; // 0 = PlayerIns, 1 = SpecialEffect
	uintptr_t g_anchor_node = 0; // the node holding 125000; the walk starts here (paths to it change per load)

	bool deep_search()
	{
		struct Item { uintptr_t at; std::vector<size_t> path; };
		std::vector<std::vector<size_t>> hits; std::vector<size_t> hit_id_off; std::vector<int> hit_root;
		for (int root = 0; root < 2; ++root)
		{
			const uintptr_t base = root == 0 ? g_player : g_se;
			if (!base) continue;
			std::set<uintptr_t> seen; std::vector<Item> layer = { { base, {} } };
			for (int depth = 0; depth <= 3 && !layer.empty(); ++depth)
			{
				std::vector<Item> next;
				for (const Item &it : layer)
				{
					const size_t size = depth == 0 ? (root == 0 ? 0x1000 : 0x400) : 0x200;
					std::vector<int32_t> v(size / 4);
					if (!mem::copy(it.at, v.data(), size)) continue;
					if (depth > 0)
						for (size_t i = 0; i < v.size(); ++i)
							if (v[i] == kAnchorEffect && hits.size() < 12) { hits.push_back(it.path); hit_id_off.push_back(i * 4); hit_root.push_back(root); }
					if (depth == 3) continue;
					for (size_t q = 0; q + 1 < v.size(); q += 2)
					{
						uintptr_t ptr = 0; std::memcpy(&ptr, &v[q], 8);
						if (mem::plausible_ptr(ptr) && seen.insert(ptr).second && seen.size() < 6000)
						{ Item n{ ptr, it.path }; n.path.push_back(q * 4); next.push_back(std::move(n)); }
					}
				}
				layer = std::move(next);
			}
		}
		std::string all;
		for (size_t h = 0; h < hits.size(); ++h)
		{
			all += hit_root[h] == 0 ? " PlayerIns" : " SpecialEffect";
			for (size_t o : hits[h]) { char t[24]; std::snprintf(t, sizeof(t), "->+0x%zX", o); all += t; }
			char t[32]; std::snprintf(t, sizeof(t), " [id at +0x%zX];", hit_id_off[h]); all += t;
		}
		logf("Deep search for effect %d: %zu hits:%s", kAnchorEffect, hits.size(), all.empty() ? " none" : all.c_str());
		if (hits.empty()) return false;
		// Prefer a path through SpecialEffect, then the shortest.
		size_t best = 0;
		for (size_t h = 1; h < hits.size(); ++h)
			if (hit_root[h] > hit_root[best] || (hit_root[h] == hit_root[best] && hits[h].size() < hits[best].size())) best = h;
		// 4c log: the effect nodes keep the id at +0x30 with next/prev at +0x40/+0x48 (nodes sit 0x50
		// apart in a pool, so fields past 0x50 belong to the neighbour). Prefer such a hit.
		for (size_t h = 0; h < hits.size(); ++h) if (hit_id_off[h] == 0x30 && hit_id_off[best] != 0x30) best = h;
		g_path = hits[best]; g_path_root_kind = hit_root[best]; g_id_off = hit_id_off[best];
		uintptr_t node = g_path_root_kind ? g_se : g_player;
		for (size_t o : g_path) if (!mem::read(node + o, node)) return false;
		std::vector<uintptr_t> nb(0x100 / 8);
		if (!mem::copy(node, nb.data(), 0x100)) return false;
		g_link_offs.clear();
		std::string ls;
		for (size_t r = 0; r < nb.size(); ++r)
			if (nb[r] != node && valid_effect(read_id(nb[r])) && (g_id_off != 0x30 || r * 8 < 0x50))
			{ g_link_offs.push_back(r * 8); char t[48]; std::snprintf(t, sizeof(t), " +0x%zX (-> %d)", r * 8, read_id(nb[r])); ls += t; }
		logf("Effect list from the deep search: anchor node %llX, id at +0x%zX, links:%s", node, g_id_off, ls.empty() ? " none (only the one effect node)" : ls.c_str());
		g_anchor_node = node; g_list_found = true; g_head_depth = -1;
		return true;
	}

	std::vector<int> read_effects()
	{
		std::vector<int> ids;
		uintptr_t node = 0;
		if (g_head_depth == -1)
		{
			node = g_anchor_node;
			if (read_id(node) != kAnchorEffect) { g_list_found = false; g_next_list_search = 0; logf("Effect list lost (anchor node changed): searching again"); return ids; }
		}
		else
		{
			if (!mem::read(g_se + g_head_off, node)) return ids;
			if (g_head_depth == 2 && !mem::read(node + g_head_off2, node)) return ids;
		}
		std::set<uintptr_t> seen;
		std::vector<uintptr_t> todo = { node };
		while (!todo.empty() && seen.size() < 200)
		{
			const uintptr_t n = todo.back(); todo.pop_back();
			if (!mem::plausible_ptr(n) || !seen.insert(n).second) continue;
			const int id = read_id(n);
			if (!valid_effect(id)) continue;
			ids.push_back(id);
			for (size_t l : g_link_offs) { uintptr_t next = 0; if (mem::read(n + l, next)) todo.push_back(next); }
		}
		return ids;
	}

	// ---------- live characters (build 4c) ----------
	// Position path: learnt on the player (a ChrIns too) as the pointer path from PlayerIns to a float
	// triple equal to the known position (FieldArea+0x110), checked again after the player moved.
	// EnemyIns objects: collected from WorldChrManImp, two pointer steps deep.
	uintptr_t g_vt_enemy = 0;
	std::vector<size_t> g_pos_path; size_t g_pos_off = 0; bool g_pos_learnt = false; int g_pos_checks = 0;
	// Every path from PlayerIns that holds the player's position. Build 6 used only the first (+0x7B8 +0x30),
	// and on EnemyIns that reads something else: every NPC spot came out empty, 100-220 m from any character,
	// with Siegmeyer and Andre standing next to the player (clips 2026-12-19). The characters' path is chosen
	// among these by which one stands the most characters on a floor.
	struct PosPath { std::vector<size_t> path; size_t off; };
	std::vector<PosPath> g_pos_cands;
	int g_enemy_path = -1, g_enemy_score = -1; // index into g_pos_cands
	std::string path_name(const PosPath &c)
	{
		std::string ps = "PlayerIns"; for (size_t x : c.path) { char t[24]; std::snprintf(t, sizeof(t), "->+0x%zX", x); ps += t; }
		char t[24]; std::snprintf(t, sizeof(t), " +0x%zX", c.off); return ps + t;
	}
	Vec3 g_pos_learnt_at;
	std::mutex g_live_lock; character::Live g_live;
	double g_next_enemy_scan = 0;

	bool read_path(uintptr_t root, const std::vector<size_t> &path, size_t off, Vec3 &out)
	{
		uintptr_t at = root;
		for (size_t o : path) if (!mem::read(at + o, at) || !mem::plausible_ptr(at)) return false;
		return mem::read(at + off, out) && std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
	}

	void learn_position_path()
	{
		Vec3 p; if (!probe::live_position(p)) return;
		if (g_pos_learnt)
		{
			Vec3 q;
			const float dx = p.x - g_pos_learnt_at.x, dz = p.z - g_pos_learnt_at.z;
			if (g_pos_checks < 3 && dx * dx + dz * dz > 4.f)
			{
				const bool ok = read_path(g_player, g_pos_path, g_pos_off, q) && std::fabs(q.x - p.x) + std::fabs(q.y - p.y) + std::fabs(q.z - p.z) < 0.3f;
				logf("Character position path check %d after moving: %s", g_pos_checks + 1, ok ? "still matches" : "NO MATCH, learning again");
				// Drop the candidates that no longer hold the player's position.
				const size_t before = g_pos_cands.size();
				std::erase_if(g_pos_cands, [&](const PosPath &c) { Vec3 r; return !(read_path(g_player, c.path, c.off, r) && std::fabs(r.x - p.x) + std::fabs(r.y - p.y) + std::fabs(r.z - p.z) < 0.3f); });
				if (g_pos_cands.size() != before) { logf("Character position paths: %zu of %zu still match after moving", g_pos_cands.size(), before); g_enemy_path = -1; }
				if (g_pos_cands.empty()) { g_pos_learnt = false; g_enemy_path = -1; }
				else { ++g_pos_checks; g_pos_learnt_at = p; g_pos_path = g_pos_cands[0].path; g_pos_off = g_pos_cands[0].off; (void)ok; }
			}
			return;
		}
		g_pos_cands.clear();
		struct Item { uintptr_t at; std::vector<size_t> path; };
		std::vector<Item> layer = { { g_player, {} } };
		std::set<uintptr_t> seen;
		for (int depth = 0; depth <= 2; ++depth)
		{
			std::vector<Item> next;
			for (const Item &it : layer)
			{
				const size_t size = depth == 0 ? 0x1000 : 0x400;
				std::vector<uint8_t> b(size);
				if (!mem::copy(it.at, b.data(), size)) continue;
				for (size_t o = 0; o + 12 <= size; o += 4)
				{
					Vec3 q; std::memcpy(&q, &b[o], 12);
					if (std::fabs(q.x - p.x) + std::fabs(q.y - p.y) + std::fabs(q.z - p.z) < 0.05f && std::fabs(p.x) + std::fabs(p.z) > 1.f
						&& g_pos_cands.size() < 64)
						g_pos_cands.push_back({ it.path, o });
				}
				if (depth == 2) continue;
				for (size_t o = 0; o + 8 <= size; o += 8)
				{
					uintptr_t ptr = 0; std::memcpy(&ptr, &b[o], 8);
					if (mem::plausible_ptr(ptr) && seen.insert(ptr).second && seen.size() < 3000) { Item n{ ptr, it.path }; n.path.push_back(o); next.push_back(std::move(n)); }
				}
			}
			layer = std::move(next);
		}
		if (g_pos_cands.empty()) return;
		g_pos_path = g_pos_cands[0].path; g_pos_off = g_pos_cands[0].off; g_pos_learnt = true; g_pos_checks = 0; g_pos_learnt_at = p;
		g_enemy_path = -1; g_enemy_score = -1;
		std::string all; for (const PosPath &c : g_pos_cands) all += "; " + path_name(c);
		logf("Character position learnt on the player: %zu paths%s", g_pos_cands.size(), all.c_str());
	}

	// A character position looks right if it is between 1 m under and 3 m over a collision floor (minimap
	// file, 1 m cells, the 3x3 cells around): standing characters stand on one.
	bool on_floor(const Vec3 &q)
	{
		const float c = minimap::cell();
		const int ix = int(std::floor(q.x / c)), iz = int(std::floor(q.z / c));
		for (int dz = -1; dz <= 1; ++dz)
			for (int dx = -1; dx <= 1; ++dx)
			{
				int n = 0; const minimap::Floor *f = minimap::floors(ix + dx, iz + dz, n);
				for (int k = 0; k < n; ++k) { const float d = q.y - minimap::height(f[k]); if (d > -1.f && d < 3.f) return true; }
			}
		return false;
	}

	// Picks the characters' position path: the player's candidate that puts the most loaded characters on a
	// floor at distinct spots (a path to a shared object gives one spot for all). Logged when it changes, with
	// the characters nearest to the player, so the next log settles it.
	void choose_enemy_path(const std::vector<uintptr_t> &enemies)
	{
		if (g_pos_cands.empty() || enemies.empty()) return;
		const bool floors = minimap::loaded();
		int best = -1, best_score = -1; std::string scores;
		for (int i = 0; i < int(g_pos_cands.size()); ++i)
		{
			std::set<std::pair<int, int>> spots; int good = 0, read = 0;
			for (uintptr_t e : enemies)
			{
				Vec3 q;
				if (!read_path(e, g_pos_cands[i].path, g_pos_cands[i].off, q) || std::fabs(q.x) + std::fabs(q.y) + std::fabs(q.z) > 5000.f) continue;
				++read;
				if (!spots.insert({ int(std::floor(q.x * 2)), int(std::floor(q.z * 2)) }).second) continue;
				if (!floors || on_floor(q)) ++good;
			}
			char t[48]; std::snprintf(t, sizeof(t), " #%d %d/%d", i, good, read); scores += t;
			if (good > best_score) { best_score = good; best = i; }
		}
		g_enemy_score = best_score;
		if (best == g_enemy_path) return;
		g_enemy_path = best;
		Vec3 p; probe::live_position(p);
		std::vector<std::pair<float, Vec3>> closest;
		for (uintptr_t e : enemies)
		{
			Vec3 q; if (!read_path(e, g_pos_cands[best].path, g_pos_cands[best].off, q)) continue;
			closest.push_back({ std::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y) + (q.z - p.z) * (q.z - p.z)), q });
		}
		std::sort(closest.begin(), closest.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		std::string ns;
		for (size_t k = 0; k < closest.size() && k < 6; ++k) { char t[80]; std::snprintf(t, sizeof(t), " %.1f m (%.1f %.1f %.1f)", closest[k].first, closest[k].second.x, closest[k].second.y, closest[k].second.z); ns += t; }
		// Test build 6d: says whether the choice matches the last one (steady across loads?).
		static std::string last_name;
		const std::string name = path_name(g_pos_cands[best]);
		const char *same = last_name.empty() ? " (first choice this session)" : name == last_name ? " (same as the last choice)" : " (CHANGED from the last choice)";
		logf("Characters' position path%s: #%d %s, %d of %zu characters on a floor at distinct spots%s; scores (on floor / read):%s; nearest to you:%s",
			same, best, name.c_str(), best_score, enemies.size(), floors ? "" : " (no minimap file: floors not checked)", scores.c_str(), ns.c_str());
		last_name = name;
	}

	std::vector<uintptr_t> g_enemies;
	// Classes and depth the scan accepts. EnemyIns two steps from WorldChrManImp at first; a deep search
	// (look_for, below) adds the class and depth where an NPC who wasn't found turns up (6b: Andre wasn't
	// among the 96 EnemyIns collected while the player stood 3 m from his spot).
	std::set<uintptr_t> g_extra_vts;
	int g_scan_depth = 2;
	constexpr size_t kScanCap = 60000; // objects looked at per scan (build 6b: 8000, maybe too few)
	// Human NPCs (Siegmeyer, Rhea, Lautrec, Oswald, Big Hat Logan) are PlayerIns objects, like the player
	// (6c deep search); collected from the start, the player's own one left out.
	bool is_character(uintptr_t p)
	{
		static const uintptr_t vt_player = g_mod.vtable_of("PlayerIns@NS_FRPG");
		uintptr_t v = 0;
		if (!mem::plausible_ptr(p) || p == g_player || !mem::read(p, v)) return false;
		return v == g_vt_enemy || (vt_player && v == vt_player) || g_extra_vts.count(v);
	}

	uintptr_t world_chr_man()
	{
		uintptr_t wcm = 0;
		static const auto slots = g_mod.slots_pointing_to(g_mod.vtable_of("WorldChrManImp@NS_FRPG"));
		if (slots.empty() || !mem::read(slots.front(), wcm)) return 0;
		return wcm;
	}

	void scan_enemies()
	{
		const uintptr_t wcm = world_chr_man();
		if (!wcm) return;
		std::set<uintptr_t> found, seen;
		std::vector<uintptr_t> layer = { wcm };
		bool capped = false;
		for (int depth = 0; depth <= g_scan_depth; ++depth)
		{
			std::vector<uintptr_t> next;
			for (uintptr_t at : layer)
			{
				// 0x2000 at depth 1: Andre's EnemyIns sits at WorldChrManImp->+0x7B8->+0x1DF8 (6c), past the 0x800
				// read before.
				const size_t size = depth == 0 ? 0x4000 : 0x2000;
				std::vector<uintptr_t> b(size / 8);
				if (!mem::copy(at, b.data(), size)) continue;
				for (uintptr_t ptr : b)
				{
					if (!mem::plausible_ptr(ptr) || seen.count(ptr)) continue;
					if (seen.size() >= kScanCap) { capped = true; break; }
					seen.insert(ptr);
					if (is_character(ptr)) found.insert(ptr);
					else if (depth < g_scan_depth) next.push_back(ptr);
				}
			}
			layer = std::move(next);
		}
		if (found.size() != g_enemies.size())
			logf("Loaded characters: %zu (%zu objects looked at%s, depth %d, %zu extra classes)", found.size(), seen.size(), capped ? ", CAP HIT" : "", g_scan_depth, g_extra_vts.size());
		g_enemies.assign(found.begin(), found.end());
	}

	// ---------- deep search for an NPC who wasn't found ----------
	// The compass asks when the player stands within 8 m of an NPC spot where no loaded character was found.
	// Everything reachable from WorldChrManImp in 3 pointer steps (bigger blocks) is checked with every
	// player position path: objects within 4 m of the spot (not the player) are logged with their class and
	// how they're reached, and their class and depth are added to the scan when it's a character class.
	std::mutex g_look_lock;
	std::vector<std::pair<std::string, Vec3>> g_look_queue;

	void deep_find(const std::string &name, const Vec3 &spot)
	{
		const uintptr_t wcm = world_chr_man();
		if (!wcm || g_pos_cands.empty()) return;
		Vec3 me; probe::live_position(me);
		struct Item { uintptr_t at; std::vector<size_t> path; };
		std::vector<Item> layer = { { wcm, {} } };
		std::set<uintptr_t> seen;
		std::string hits; int nhits = 0; size_t looked = 0;
		for (int depth = 0; depth <= 3 && seen.size() < 200000; ++depth)
		{
			std::vector<Item> next;
			for (const Item &it : layer)
			{
				const size_t size = depth == 0 ? 0x8000 : depth == 1 ? 0x2000 : 0x800;
				std::vector<uintptr_t> b(size / 8);
				if (!mem::copy(it.at, b.data(), size)) continue;
				for (size_t k = 0; k < b.size(); ++k)
				{
					const uintptr_t ptr = b[k];
					if (!mem::plausible_ptr(ptr) || ptr == g_player || !seen.insert(ptr).second) continue;
					uintptr_t vt = 0;
					if (mem::read(ptr, vt) && g_mod.rdata.contains(vt, 8))
					{
						++looked;
						for (int c = 0; c < int(g_pos_cands.size()); ++c)
						{
							Vec3 q;
							if (!read_path(ptr, g_pos_cands[c].path, g_pos_cands[c].off, q)) continue;
							const float dx = q.x - spot.x, dy = q.y - spot.y, dz = q.z - spot.z;
							const float mx = q.x - me.x, my = q.y - me.y, mz = q.z - me.z;
							if (dx * dx + dy * dy + dz * dz > 16.f || mx * mx + my * my + mz * mz < 0.25f) continue;
							const std::string cls = g_mod.class_of(ptr);
							std::string ps = "WorldChrManImp"; for (size_t x : it.path) { char t[24]; std::snprintf(t, sizeof(t), "->+0x%zX", x); ps += t; }
							char t[400];
							std::snprintf(t, sizeof(t), "; %s (%s->+0x%zX, depth %d), path #%d, %.1f m from the spot, at (%.1f %.1f %.1f)%s",
								cls.empty() ? "?" : cls.c_str(), ps.c_str(), k * 8, depth, c, std::sqrt(dx * dx + dy * dy + dz * dz), q.x, q.y, q.z,
								g_enemy_path == c ? " (the chosen path)" : "");
							if (nhits < 12) hits += t;
							++nhits;
							if (cls.find("Ins@") != std::string::npos && vt != g_vt_enemy && g_extra_vts.insert(vt).second) hits += " -> class added to the scan";
							if (cls.find("Ins@") != std::string::npos && depth > g_scan_depth && depth <= 3) { g_scan_depth = depth; hits += " -> scan depth raised"; }
							break;
						}
					}
					if (depth < 3 && next.size() < 20000) { Item n{ ptr, it.path }; n.path.push_back(k * 8); next.push_back(std::move(n)); } // bounded: ~40 MB read per step at most
				}
			}
			layer = std::move(next);
		}
		logf("Looking for %s at (%.1f %.1f %.1f), you %.1f m away: %zu objects with a vtable looked at (%zu in all), %d within 4 m%s",
			name.c_str(), spot.x, spot.y, spot.z, std::sqrt((me.x - spot.x) * (me.x - spot.x) + (me.y - spot.y) * (me.y - spot.y) + (me.z - spot.z) * (me.z - spot.z)),
			looked, seen.size(), nhits, nhits ? hits.c_str() : " (none)");
	}

	// ---------- navmesh classes (test build 6d, for the pathfinding work) ----------
	// Lists the game's navigation classes by RTTI name and counts their live objects reachable from
	// WorldChrManImp (3 steps); static slots too. Once a session, logged only.
	void navmesh_probe()
	{
		std::vector<std::string> names;
		const char *lo = reinterpret_cast<const char *>(g_mod.data.lo), *hi = reinterpret_cast<const char *>(g_mod.data.hi);
		for (const char *q = lo; q + 8 < hi && names.size() < 80; ++q)
		{
			if (q[0] != '.' || q[1] != '?' || q[2] != 'A' || q[3] != 'V') continue;
			std::string n;
			for (const char *c = q + 4; c < hi && *c && n.size() < 120; ++c) n += *c;
			if (n.rfind("?$", 0) == 0) continue;
			if (n.find("Navi") == std::string::npos && n.find("NavMesh") == std::string::npos && n.find("Nvm") == std::string::npos && n.find("hkai") == std::string::npos) continue;
			if (auto at = n.find("@@"); at != std::string::npos) n.resize(at);
			names.push_back(n);
		}
		std::unordered_map<uintptr_t, std::string> vts; std::string slots;
		for (const std::string &n : names)
			if (const uintptr_t vt = g_mod.vtable_of(n.c_str()))
			{
				vts[vt] = n;
				const auto sl = g_mod.slots_pointing_to(vt);
				if (!sl.empty()) { char t[200]; std::snprintf(t, sizeof(t), "; %s: %zu static slot(s), first exe+%llX", n.c_str(), sl.size(), (unsigned long long)(sl.front() - g_mod.base)); slots += t; }
			}
		struct Hit { int count = 0; std::string first; };
		std::map<std::string, Hit> hits;
		if (const uintptr_t wcm = world_chr_man())
		{
			struct Item { uintptr_t at; std::vector<size_t> path; };
			std::vector<Item> layer = { { wcm, {} } };
			std::set<uintptr_t> seen;
			for (int depth = 0; depth <= 3; ++depth)
			{
				std::vector<Item> next;
				for (const Item &it : layer)
				{
					const size_t size = depth == 0 ? 0x8000 : depth == 1 ? 0x2000 : 0x800;
					std::vector<uintptr_t> b(size / 8);
					if (!mem::copy(it.at, b.data(), size)) continue;
					for (size_t k = 0; k < b.size(); ++k)
					{
						const uintptr_t ptr = b[k];
						if (!mem::plausible_ptr(ptr) || !seen.insert(ptr).second) continue;
						uintptr_t vt = 0;
						if (mem::read(ptr, vt))
							if (auto f = vts.find(vt); f != vts.end())
							{
								Hit &h = hits[f->second];
								if (h.count++ == 0)
								{
									h.first = "WorldChrManImp";
									for (size_t x : it.path) { char t[24]; std::snprintf(t, sizeof(t), "->+0x%zX", x); h.first += t; }
									char t[24]; std::snprintf(t, sizeof(t), "->+0x%zX", k * 8); h.first += t;
								}
							}
						if (depth < 3 && next.size() < 20000) { Item n{ ptr, it.path }; n.path.push_back(k * 8); next.push_back(std::move(n)); }
					}
				}
				layer = std::move(next);
			}
		}
		std::string all; for (const std::string &n : names) all += " " + n;
		std::string live; for (auto &[n, h] : hits) { char t[300]; std::snprintf(t, sizeof(t), "; %s x%d (first at %s)", n.c_str(), h.count, h.first.c_str()); live += t; }
		logf("Navmesh classes (%zu):%s", names.size(), all.empty() ? " none" : all.c_str());
		logf("Navmesh static slots:%s", slots.empty() ? " none" : slots.c_str());
		logf("Navmesh objects reachable from WorldChrManImp (3 steps):%s", live.empty() ? " none" : live.c_str());
	}

	// ---------- the game's own equip load (test build 6d) ----------
	// Our panel shows a computed load ("*" when the maximum is the formula). The game shows its own figure in
	// the equipment menu, so when a game menu opens, everything reachable from MenuMan (3 steps) is searched
	// for floats equal to our sum and to our maximum; hits logged (at most 3 menu openings a session).
	float g_last_sum = -1, g_last_max = -1;
	void equip_load_probe()
	{
		static int runs = 0; static bool was_open = false;
		const bool open = probe::view().menu_open;
		const bool opened = open && !was_open;
		was_open = open;
		if (!opened || runs >= 3 || g_last_sum <= 0) return;
		++runs;
		static const auto slots = g_mod.slots_pointing_to(g_mod.vtable_of("MenuMan@NS_FRPG"));
		uintptr_t mm = 0;
		if (slots.empty() || !mem::read(slots.front(), mm)) { logf("Equip-load search in menus: MenuMan not found"); return; }
		std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // let the menu fill in
		struct Item { uintptr_t at; std::vector<size_t> path; };
		std::vector<Item> layer = { { mm, {} } };
		std::set<uintptr_t> seen; std::string found; int n = 0;
		for (int depth = 0; depth <= 3; ++depth)
		{
			std::vector<Item> next;
			for (const Item &it : layer)
			{
				const size_t size = depth == 0 ? 0x2000 : 0x1000;
				std::vector<uint8_t> b(size);
				if (!mem::copy(it.at, b.data(), size)) continue;
				for (size_t o = 0; o + 4 <= size; o += 4)
				{
					float f; std::memcpy(&f, &b[o], 4);
					const bool is_sum = std::fabs(f - g_last_sum) < 0.06f, is_max = g_last_max > 0 && std::fabs(f - g_last_max) < 0.06f;
					if ((is_sum || is_max) && n < 16)
					{
						std::string ps = "MenuMan"; for (size_t x : it.path) { char t[24]; std::snprintf(t, sizeof(t), "->+0x%zX", x); ps += t; }
						char t[240]; std::snprintf(t, sizeof(t), "; %s %.2f at %s +0x%zX (%s)", is_sum ? "load" : "max", f, ps.c_str(), o, g_mod.class_of(it.at).c_str());
						found += t; ++n;
					}
				}
				if (depth == 3) continue;
				for (size_t o = 0; o + 8 <= size; o += 8)
				{
					uintptr_t ptr; std::memcpy(&ptr, &b[o], 8);
					if (mem::plausible_ptr(ptr) && seen.insert(ptr).second && next.size() < 8000) { Item x{ ptr, it.path }; x.path.push_back(o); next.push_back(std::move(x)); }
				}
			}
			layer = std::move(next);
		}
		logf("Equip-load search in menus (menu opened, our load %.2f, our max %.2f): %zu objects, %d hits%s",
			g_last_sum, g_last_max, seen.size(), n, n ? found.c_str() : " (none: open the equipment screen itself next time)");
	}

	// ---------- absent-NPC probe (build 7d) ----------
	// The game keeps absent NPCs loaded at their spots (7c: Frampt, Siegmeyer). To find the flag that tells
	// them apart, each NPC's loaded character is written to a file twice, 30 s apart: the object's first
	// 0x1000 bytes and 0x200 bytes behind each pointer in its first 0x400. Compared offline.
	std::wstring g_base_w;
	std::mutex g_dump_lock;
	std::vector<std::pair<std::string, Vec3>> g_dump_spots;
	int g_dump_round = 0;
	double g_dump_next = 0;

	void hex(std::ofstream &f, const unsigned char *b, size_t n)
	{
		static const char *d = "0123456789abcdef";
		std::string line; line.reserve(n * 2 + 1);
		for (size_t i = 0; i < n; ++i) { line += d[b[i] >> 4]; line += d[b[i] & 15]; }
		f << line << "\n";
	}

	void dump_npcs(double t)
	{
		std::vector<std::pair<std::string, Vec3>> spots;
		{ std::lock_guard l(g_dump_lock); spots = g_dump_spots; }
		if (spots.empty() || g_dump_round >= 2 || t < g_dump_next || g_enemy_path < 0) return;
		++g_dump_round; g_dump_next = t + 30;
		wchar_t suffix[32]; std::swprintf(suffix, 32, L"-npcdump-%d.txt", g_dump_round);
		std::ofstream f(g_base_w + suffix);
		int found = 0;
		std::string names;
		for (const auto &[name, spot] : spots)
		{
			uintptr_t best = 0; float best_d = 1.5f;
			for (uintptr_t e : g_enemies)
			{
				if (!is_character(e)) continue;
				Vec3 q; if (!read_path(e, g_pos_cands[g_enemy_path].path, g_pos_cands[g_enemy_path].off, q)) continue;
				const float dx = q.x - spot.x, dy = q.y - spot.y, dz = q.z - spot.z, d = std::sqrt(dx * dx + dy * dy + dz * dz);
				if (d < best_d) { best_d = d; best = e; }
			}
			if (!best) continue;
			std::vector<unsigned char> obj(0x1000);
			if (!mem::copy(best, obj.data(), obj.size())) continue;
			++found; names += " " + name + ";";
			char head[300]; std::snprintf(head, sizeof(head), "NPC\t%s\t%.1f %.1f %.1f\t%llx\t%.2f m\n", name.c_str(), spot.x, spot.y, spot.z, (unsigned long long)best, best_d);
			f << head << "OBJ\t"; hex(f, obj.data(), obj.size());
			for (size_t o = 0; o < 0x400; o += 8)
			{
				uintptr_t ptr; std::memcpy(&ptr, &obj[o], 8);
				unsigned char sub[0x200];
				if (!mem::plausible_ptr(ptr) || !mem::copy(ptr, sub, sizeof(sub))) continue;
				char tag[32]; std::snprintf(tag, sizeof(tag), "P\t%zx\t", o);
				f << tag; hex(f, sub, sizeof(sub));
			}
		}
		logf("NPC dump %d: %d of %zu NPC spots matched a loaded character, written to FirekeeperCompass-npcdump-%d.txt:%s",
			g_dump_round, found, spots.size(), g_dump_round, names.c_str());
	}

	void update_live(double t)
	{
		dump_npcs(t);
		equip_load_probe();
		{ static bool probed = false; if (!probed && g_pos_learnt && !g_enemies.empty()) { navmesh_probe(); probed = true; } }
		learn_position_path();
		{
			std::pair<std::string, Vec3> job; bool have = false;
			{ std::lock_guard l(g_look_lock); if (!g_look_queue.empty()) { job = g_look_queue.front(); g_look_queue.erase(g_look_queue.begin()); have = true; } }
			if (have && g_pos_learnt) { deep_find(job.first, job.second); g_next_enemy_scan = 0; }
		}
		if (t >= g_next_enemy_scan)
		{
			scan_enemies(); g_next_enemy_scan = t + 5;
			if (g_pos_learnt && g_pos_checks >= 1) choose_enemy_path(g_enemies);
		}
		character::Live live;
		live.ready = g_pos_learnt && g_pos_checks >= 1 && !g_enemies.empty() && g_enemy_path >= 0 && g_enemy_score > 0;
		if (live.ready)
			for (uintptr_t e : g_enemies)
			{
				if (!is_character(e)) continue;
				// The chosen path; if it doesn't put this one on a floor, the first other path that does (6b: 8 of
				// 96 were off a floor with the chosen path).
				Vec3 q; bool ok = read_path(e, g_pos_cands[g_enemy_path].path, g_pos_cands[g_enemy_path].off, q);
				if ((!ok || (minimap::loaded() && !on_floor(q))))
					for (const PosPath &c : g_pos_cands) { Vec3 r; if (read_path(e, c.path, c.off, r) && on_floor(r)) { q = r; ok = true; break; } }
				if (ok) { live.xyz.push_back(q.x); live.xyz.push_back(q.y); live.xyz.push_back(q.z); }
			}
		std::lock_guard l(g_live_lock); g_live = std::move(live);
	}

	// ---------- loop ----------

	void reset()
	{
		g_pos_learnt = false; g_enemies.clear(); g_anchor_node = 0;
		g_pgd = g_se = 0; g_equip_found = g_game_load_found = g_list_found = false;
		g_next_equip_search = g_next_list_search = 0;
	}

	double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

	void tick()
	{
		const uintptr_t player = probe::player_object();
		if (player != g_player) { g_player = player; reset(); }
		static const uintptr_t vt_player = g_mod.vtable_of("PlayerIns@NS_FRPG");
		if (!player || !vt_is(player, vt_player)) { std::lock_guard l(g_lock); g_view = {}; return; }
		const double t = now_s();
		character::View v;

		if (!g_pgd || !vt_is(g_pgd, g_vt_pgd))
		{
			g_pgd = find_child(player, 0x2000, g_vt_pgd, g_pgd_off);
			if (g_pgd) logf("PlayerGameData at PlayerIns+0x%zX", g_pgd_off);
			else
			{
				for (uintptr_t slot : g_mod.slots_pointing_to(g_vt_gdm))
				{
					uintptr_t gdm = 0; size_t off = 0;
					if (mem::read(slot, gdm) && (g_pgd = find_child(gdm, 0x400, g_vt_pgd, off)))
					{ logf("PlayerGameData at GameDataMan(exe+%llX)+0x%zX", slot - g_mod.base, off); break; }
				}
			}
			if (!g_pgd) { std::lock_guard l(g_lock); g_view = {}; return; }
			static std::string name; name = find_name();
			std::lock_guard l(g_lock); g_view.name = name;
			if (!g_logged_dump)
			{
				g_logged_dump = true;
				std::vector<int32_t> d(0x400 / 4);
				if (mem::copy(g_pgd, d.data(), 0x400))
					for (size_t r = 0; r < d.size(); r += 16)
					{
						std::string row; for (size_t k = r; k < r + 16; ++k) { char t2[16]; std::snprintf(t2, sizeof(t2), " %d", d[k]); row += t2; }
						logf("PGD +0x%03zX:%s", r * 4, row.c_str());
					}
			}
		}
		v.have = true;
		{ std::lock_guard l(g_lock); v.name = g_view.name; }
		update_live(t);

		// Equipment and load
		if (!g_equip_found && t >= g_next_equip_search) { if (!search_equipment()) { logf("Armour ids not found in PlayerGameData yet"); } g_next_equip_search = t + 30; }
		if (g_equip_found)
		{
			float factor = 1; std::string items;
			const float sum = equipped_weight(factor, items);
			static float last_sum = -2;
			if (std::fabs(sum - last_sum) > 0.01f)
			{
				int32_t st[8] = {};
				for (int k = 0; k < 8; ++k) mem::read(g_pgd + 0x40 + k * 8, st[k]);
				logf("Equipped weight (our sum) %.2f, ring factor %.2f: %s; stats at PGD+0x40 (step 8): %d %d %d %d %d %d %d %d (END assumed 3rd: max = 40 + END)",
					sum, factor, items.c_str(), st[0], st[1], st[2], st[3], st[4], st[5], st[6], st[7]);
				if (!g_game_load_found) search_game_load(sum);
				last_sum = sum;
			}
			v.load = sum; g_last_sum = sum;
			int32_t endurance = 0;
			if (mem::read(g_pgd + 0x50, endurance) && endurance >= 1 && endurance <= 99) { v.max_load = (40.f + endurance) * factor; v.max_is_formula = true; g_last_max = v.max_load; }
			if (g_game_load_found)
			{
				float f[5] = {};
				if (mem::copy(g_game_load_base + g_game_load_off - 8, f, sizeof(f)))
				{
					for (int k : { 3, 1, 4, 0 }) if (std::isfinite(f[k]) && f[k] >= 40.f && f[k] <= 400.f) { v.max_load = f[k]; v.max_is_formula = false; break; }
					if (std::isfinite(f[2]) && f[2] >= 0) { v.load = f[2]; v.load_from_game = true; }
				}
			}
		}

		// Effects
		if (!g_se || !vt_is(g_se, g_vt_se))
		{
			g_se = find_child(player, 0x2000, g_vt_se, g_se_off);
			if (g_se) logf("SpecialEffect at PlayerIns+0x%zX", g_se_off);
		}
		if (g_se && !g_list_found && t >= g_next_list_search)
		{
			if (!search_effect_list() && !deep_search()) logf("Effect %d not found under SpecialEffect yet", kAnchorEffect);
			g_next_list_search = t + 5;
		}
		if (g_list_found)
		{
			const std::vector<int> ids = read_effects();
			// Logged when the effects the window shows change (6b: hidden effect 40 flipped every second).
			std::vector<int> shown_ids; for (int id : ids) if (g_effects.count(id) && g_effects[id].shown) shown_ids.push_back(id);
			static std::vector<int> last;
			if (shown_ids != last)
			{
				std::string s; for (int id : ids) { s += " " + std::to_string(id); const Effect &e = g_effects[id]; if (!e.name.empty()) s += " (" + e.name + ")"; }
				logf("Active effects (%zu):%s", ids.size(), s.c_str());
				last = shown_ids;
			}
			std::set<std::string> names;
			for (int id : ids) { const Effect &e = g_effects[id]; if (e.shown && !e.name.empty() && names.insert(e.name).second) v.effects.push_back({ e.name, e.what }); }
		}
		std::lock_guard l(g_lock); g_view = v;
	}

	void run()
	{
		if (!g_mod.init()) return;
		g_vt_pgd = g_mod.vtable_of("PlayerGameData@NS_FRPG");
		g_vt_se = g_mod.vtable_of("SpecialEffect@NS_FRPG");
		g_vt_egd = g_mod.vtable_of("EquipGameData@NS_FRPG");
		g_vt_gdm = g_mod.vtable_of("GameDataMan@NS_FRPG");
		g_vt_enemy = g_mod.vtable_of("EnemyIns@NS_FRPG");
		logf("Character panel vtables (RVA): PlayerGameData %llX, SpecialEffect %llX, EquipGameData %llX, GameDataMan %llX",
			g_vt_pgd ? g_vt_pgd - g_mod.base : 0, g_vt_se ? g_vt_se - g_mod.base : 0, g_vt_egd ? g_vt_egd - g_mod.base : 0, g_vt_gdm ? g_vt_gdm - g_mod.base : 0);
		while (g_running)
		{
			tick();
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
		}
	}
}

namespace character
{
	void start(const std::wstring &base)
	{
		if (g_running.exchange(true)) return;
		load_tables(base);
		g_base_w = base;
		std::thread(run).detach();
	}
	void stop() { g_running = false; }
	View view() { std::lock_guard l(g_lock); return g_view; }
	Live live_characters() { std::lock_guard l(g_live_lock); return g_live; }

	void dump_npc_spots(const std::vector<std::pair<std::string, Vec3>> &spots)
	{
		std::lock_guard l(g_dump_lock);
		if (g_dump_spots.empty()) g_dump_spots = spots;
	}

	void look_for(const std::string &name, const Vec3 &spot)
	{
		std::lock_guard l(g_look_lock);
		if (g_look_queue.size() < 8) g_look_queue.push_back({ name, spot });
	}
}
