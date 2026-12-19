// Firekeeper Compass: a compass bar for Dark Souls Remastered, as a ReShade add-on.
// Markers come from FirekeeperCompass-markers.tsv (written by Firekeeper from the game's map files:
// python -m firekeeper.compass "<game folder>"). Pins are kept in FirekeeperCompass-pins.txt.
// Controller: Back opens the pin list (the game no longer sees Back). Keyboard: F7.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include <unordered_map>
#include "character.hpp"
#include "fonts.hpp"
#include "input.hpp"
#include "minimap.hpp"
#include "probe.hpp"
#include "route.hpp"

extern "C" __declspec(dllexport) const char *NAME = "Firekeeper Compass";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Compass bar with bonfire markers and pinned objectives for Dark Souls Remastered. Back (controller) or F7 opens the Atlas (pick places to pin).";

namespace
{
	HMODULE g_self = nullptr;
	reshade::api::effect_runtime *g_rt = nullptr; // for saving settings changed from the pin list
	void save_settings(reshade::api::effect_runtime *rt);
	bool g_started = false;
	bool g_npc_seen_any = false; // see update_npc_presence
	std::wstring g_base_path; // ...\FirekeeperCompass

	// Settings (saved in ReShade.ini, section [FirekeeperCompass]).
	bool g_show_bar = true, g_show_debug = false, g_show_objectives = true, g_show_far_grey = false, g_hide_in_menus = true, g_show_character = true;
	float g_max_distance = 100.f; // user: 100 m (was 120)
	float g_boss_range = 50.f;    // user: bosses (and fog gates, same kind) within 50 m
	int g_max_markers = 6, g_max_per_kind = 2; // total on the bar, and per kind
	float g_item_range = 40.f; // items are many: shown only this close
	// Minimap (bottom right): my picks for test build 5a.
	bool g_show_minimap = true, g_minimap_north_up = false, g_show_route = true;
	int g_route_pin = -1; // the pin the current route leads to (build 7)
	float g_minimap_range = 40.f, g_minimap_alpha = 0.9f, g_minimap_size = 1.f;

	struct Kind { const char *id; const char *label; bool shown; };
	// The pin list's pages, in order. Quest Objectives (route steps from walkthroughs, in our own words)
	// is first, so the list opens on it the first time in a session; after that it reopens on the last page.
	Kind g_kinds[] = { { "quest", "Quest Objectives", true }, { "bonfire", "Bonfires", true }, { "boss", "Bosses / fog gates", true }, { "npc", "NPCs", true }, { "merchant", "Merchants and blacksmiths", true },
		{ "entrance", "Area entrances (approximate)", true }, { "item", "Items", true } };
	Kind *kind_of(const std::string &id) { for (Kind &k : g_kinds) if (id == k.id) return &k; return nullptr; }

	struct Marker { std::string kind, name, map; Vec3 pos; bool pinned = false; };
	std::vector<Marker> g_markers;
	std::vector<int> g_pin_order; // indices into g_markers, in the order pinned

	// ---------- files ----------

	std::string key_of(const Marker &m) { return m.kind + "\t" + m.map + "\t" + m.name; }

	void save_pins()
	{
		std::ofstream out(g_base_path + L"-pins.txt");
		for (int i : g_pin_order) out << key_of(g_markers[i]) << "\n";
	}

	// Area map (FirekeeperCompass-areas.tsv, from the game's collision shapes): per 4 m column, each area's
	// floor height range. The area is the one whose floor is nearest the player's height.
	struct AreaSpan { float lo, hi; int name; };
	std::unordered_map<long long, std::vector<AreaSpan>> g_areas;
	std::vector<std::string> g_area_names;
	float g_area_cell = 4.f;
	long long area_key(int ix, int iz) { return (static_cast<long long>(ix) << 32) ^ static_cast<unsigned int>(iz); }

	void load_areas()
	{
		std::ifstream in(g_base_path + L"-areas.tsv");
		std::string line; std::map<std::string, int> ids;
		while (std::getline(in, line))
		{
			if (line.rfind("# cell ", 0) == 0) { g_area_cell = std::stof(line.substr(7)); continue; }
			std::istringstream ls(line); std::string ix, iz, lo, hi, name;
			if (!(std::getline(ls, ix, '\t') && std::getline(ls, iz, '\t') && std::getline(ls, lo, '\t') && std::getline(ls, hi, '\t') && std::getline(ls, name))) continue;
			auto [it, added] = ids.try_emplace(name, int(g_area_names.size()));
			if (added) g_area_names.push_back(name);
			g_areas[area_key(std::stoi(ix), std::stoi(iz))].push_back({ std::stof(lo), std::stof(hi), it->second });
		}
		probe::note(("Area map: " + std::to_string(g_areas.size()) + " columns, " + std::to_string(g_area_names.size()) + " areas").c_str());
	}

	const char *area_at(const Vec3 &p)
	{
		const auto it = g_areas.find(area_key(int(std::floor(p.x / g_area_cell)), int(std::floor(p.z / g_area_cell))));
		if (it == g_areas.end()) return nullptr;
		float best = 1e9f; int name = -1;
		for (const AreaSpan &a : it->second)
		{
			const float d = p.y >= a.lo - 2.f && p.y <= a.hi + 2.f ? 0.f : std::min(std::fabs(p.y - a.lo), std::fabs(p.y - a.hi));
			if (d < best) { best = d; name = a.name; }
		}
		return name >= 0 && best < 15.f ? g_area_names[name].c_str() : nullptr;
	}

	void load_files()
	{
		load_areas();
		probe::note(minimap::load(g_base_path + L"-minimap.bin").c_str());
		probe::note(route::load(g_base_path + L"-route.bin").c_str());
		std::ifstream in(g_base_path + L"-markers.tsv");
		std::string line;
		while (std::getline(in, line))
		{
			std::istringstream ls(line);
			Marker m; std::string x, y, z;
			if (std::getline(ls, m.kind, '\t') && std::getline(ls, m.name, '\t') && std::getline(ls, m.map, '\t') &&
				std::getline(ls, x, '\t') && std::getline(ls, y, '\t') && std::getline(ls, z, '\t'))
			{
				m.pos = { std::stof(x), std::stof(y), std::stof(z) };
				g_markers.push_back(m);
			}
		}
		std::ifstream pins(g_base_path + L"-pins.txt");
		while (std::getline(pins, line))
			for (int i = 0; i < int(g_markers.size()); ++i)
				if (!g_markers[i].pinned && key_of(g_markers[i]) == line) { g_markers[i].pinned = true; g_pin_order.push_back(i); break; }
		char msg[160]; std::snprintf(msg, sizeof(msg), "Loaded %zu markers, %zu pinned; controller hook %s", g_markers.size(), g_pin_order.size(),
			input::installed() ? "installed (Back opens the Atlas)" : "NOT installed (use F7)");
		probe::note(msg);
	}

	void toggle_pin(int i)
	{
		Marker &m = g_markers[i];
		m.pinned = !m.pinned;
		if (m.pinned) g_pin_order.push_back(i);
		else g_pin_order.erase(std::remove(g_pin_order.begin(), g_pin_order.end(), i), g_pin_order.end());
		save_pins();
		char msg[200]; std::snprintf(msg, sizeof(msg), "%s %s", m.pinned ? "Pinned" : "Unpinned", m.name.c_str());
		probe::note(msg);
	}

	// ---------- drawing helpers ----------

	float wrap180(float a) { a = std::fmod(a + 180.f, 360.f); if (a < 0) a += 360.f; return a - 180.f; }
	ImU32 col(int r, int g, int b, float a) { return IM_COL32(r, g, b, int(std::clamp(a, 0.f, 1.f) * 255.f)); }

	// Text: EB Garamond (body) or Cinzel (headings, compass letters, area name) once fonts.cpp has made its
	// atlas; ReShade's font until then or if that fails.
	ImVec2 text_size(float fs, const char *t, fonts::Face f = fonts::Body) { return fonts::measure(f, fs, t); }
	ImVec2 head_size(float fs, const char *t) { return fonts::measure(fonts::Heading, fs, t); }

	void text(ImDrawList *dl, float fs, float x, float y, ImU32 c, const char *t, bool shadow = true, fonts::Face f = fonts::Body)
	{
		const float o = std::max(1.f, fs / 18.f);
		if (shadow) fonts::draw(dl, f, fs, { x + o, y + o }, col(0, 0, 0, ((c >> 24) & 0xFF) / 255.f * 0.8f), t);
		fonts::draw(dl, f, fs, { x, y }, c, t);
	}
	void head(ImDrawList *dl, float fs, float x, float y, ImU32 c, const char *t, bool shadow = true) { text(dl, fs, x, y, c, t, shadow, fonts::Heading); }

	// Style option B colours (from the mockup): parchment text, dull gold lines, near-black panels.
	ImU32 c_text(float a = 0.95f) { return col(233, 223, 200, a); }   // #e9dfc8
	ImU32 c_head(float a = 0.95f) { return col(216, 199, 154, a); }   // #d8c79a
	ImU32 c_dim(float a = 0.85f) { return col(190, 178, 150, a); }
	ImU32 c_line(float a = 1.f) { return col(138, 116, 68, a); }      // #8a7444
	ImU32 c_gold(float a = 1.f) { return col(201, 168, 90, a); }      // #c9a85a, pinned
	ImU32 c_route(float a = 1.f) { return col(240, 178, 40, a); }     // #f0b228, the route (7c: more saturated than the pin gold)

	// A panel: square corners, near-black (a little lighter at the bottom), a soft dark halo, thin dull-gold
	// lines on top and bottom.
	void panel(ImDrawList *dl, float x0, float y0, float x1, float y1, float s)
	{
		for (int i = 3; i >= 1; --i)
		{
			const float g = 10.f * s * i;
			dl->AddRectFilled({ x0 - g, y0 - g * 0.6f }, { x1 + g, y1 + g * 0.6f }, col(0, 0, 0, 0.07f), g);
		}
		dl->AddRectFilledMultiColor({ x0, y0 }, { x1, y1 }, col(6, 5, 4, 0.88f), col(6, 5, 4, 0.88f), col(6, 5, 4, 0.78f), col(6, 5, 4, 0.78f));
		const float t = std::max(1.f, s);
		dl->AddRectFilled({ x0, y0 }, { x1, y0 + t }, c_line());
		dl->AddRectFilled({ x0, y1 - t }, { x1, y1 }, c_line());
	}
	// The faint gold rule under a panel title.
	void title_rule(ImDrawList *dl, float x0, float x1, float y, float s)
	{
		dl->AddRectFilled({ x0, y }, { x1, y + std::max(1.f, s) }, c_line(0.5f));
	}

	void arrow(ImDrawList *dl, float x, float y, float size, bool up, ImU32 c)
	{
		if (up) dl->AddTriangleFilled({ x - size, y + size * 0.6f }, { x + size, y + size * 0.6f }, { x, y - size * 0.6f }, c);
		else dl->AddTriangleFilled({ x - size, y - size * 0.6f }, { x + size, y - size * 0.6f }, { x, y + size * 0.6f }, c);
	}

	// A flame: a teardrop with a pointed tip, centred on (x, y); size = bulb radius. The bonfire icon (user
	// after build 6: the coiled-sword icon was worse, "replace the new bonfire icon with the previous one").
	void flame(ImDrawList *dl, float x, float y, float size, ImU32 outer, ImU32 inner, ImU32 outline)
	{
		auto shape = [&](float r, float lift, ImU32 c) {
			ImVec2 pts[24];
			const float cy = y + r * 0.45f + lift;
			pts[0] = { x + r * 0.15f, cy - r * 2.3f }; // tip, leaning a little like a flicker
			for (int i = 0; i < 23; ++i)
			{
				const float a = (-35.f + 250.f * i / 22.f) * 3.14159265f / 180.f; // right side, round bottom, left side
				pts[i + 1] = { x + std::cos(a) * r, cy + std::sin(a) * r };
			}
			dl->AddConvexPolyFilled(pts, 24, c);
		};
		shape(size + 1.5f, 0.f, outline);
		shape(size, 0.f, outer);
		shape(size * 0.5f, size * 0.25f, inner);
	}

	// One icon per marker kind (style option B, shapes from the mockup's 24-unit SVGs, centred on 12,12;
	// sz ~ 8 units). Fog gates are "boss" markers whose name starts with "Fog gate". Pinned = gold,
	// far = grey. A soft dark halo keeps them readable on bright ground.
	void icon(ImDrawList *dl, const Marker &m, float x, float y, float sz, float a, bool pinned, bool grey)
	{
		const float k = sz / 8.f;
		auto P = [&](float ux, float uy) { return ImVec2{ x + (ux - 12.f) * k, y + (uy - 12.f) * k }; };
		auto pick = [&](int r, int g, int b, float al = 1.f) { return grey ? col(150, 150, 150, a * 0.5f * al) : pinned ? c_gold(a * al) : col(r, g, b, a * al); };
		const ImU32 dark = col(26, 20, 16, a);
		const float w = std::max(1.f, 1.7f * k);
		// ReShade's ImGui table has no AddPolyline (PathStroke needs it): strokes are drawn as AddLine segments.
		auto stroke = [&](const ImVec2 *pts, int n, ImU32 c, float th) { for (int i = 0; i + 1 < n; ++i) dl->AddLine(pts[i], pts[i + 1], c, th); };
		// An arch: up from (cx - r, 21), over the top round (cx, cy), down to (cx + r, 21).
		auto arch = [&](float cx, float cy, float r, ImVec2 *out) {
			out[0] = P(cx - r, 21);
			for (int i = 0; i <= 12; ++i) { const float t = 3.14159265f * (1.f + i / 12.f); out[1 + i] = P(cx + std::cos(t) * r, cy + std::sin(t) * r); }
			out[14] = P(cx + r, 21);
		};
		ImVec2 ap[15];
		dl->AddCircleFilled({ x, y }, 10.5f * k, col(0, 0, 0, a * 0.28f));
		const std::string &kind = m.kind;
		if (kind == "bonfire")
			flame(dl, x, y - 1.f, sz, pick(255, 140, 30), grey ? col(210, 210, 210, a * 0.5f) : col(255, 240, 180, a), col(0, 0, 0, a * 0.6f));
		else if (kind == "boss" && m.name.rfind("Fog gate", 0) == 0)
		{
			// an arch with white haze inside
			arch(12, 11, 5, ap); dl->AddConvexPolyFilled(ap, 15, col(255, 255, 255, a * (grey ? 0.2f : 0.45f)));
			arch(12, 10, 7, ap); stroke(ap, 15, pick(200, 195, 184), w);
		}
		else if (kind == "boss")
		{
			// a plain skull: cranium, jaw, dark eyes, teeth
			const ImU32 bone = pick(217, 210, 192);
			dl->AddCircleFilled(P(12, 10), 7.f * k, bone);
			dl->AddRectFilled(P(7.5f, 13.f), P(16.5f, 19.f), bone);
			dl->AddCircleFilled(P(9.3f, 11.f), 1.8f * k, dark);
			dl->AddCircleFilled(P(14.7f, 11.f), 1.8f * k, dark);
			for (float tx : { 10.f, 12.f, 14.f }) dl->AddLine(P(tx, 17.f), P(tx, 19.f), dark, std::max(1.f, k));
		}
		else if (kind == "npc")
		{
			// a hooded head and shoulders, the face in shadow
			const ImU32 cloth = pick(185, 179, 163);
			dl->AddCircleFilled(P(12, 8.8f), 5.6f * k, cloth);
			const ImVec2 body[] = { P(7.9f, 13.4f), P(16.1f, 13.4f), P(20, 21), P(4, 21) };
			dl->AddConvexPolyFilled(body, 4, cloth);
			dl->AddCircleFilled(P(12, 9.6f), 2.9f * k, dark);
		}
		else if (kind == "merchant")
		{
			// a coin pouch: tied neck, round body
			const ImU32 leather = pick(168, 132, 74);
			const ImVec2 neck[] = { P(9, 4), P(15, 4), P(14, 8), P(10, 8) };
			dl->AddConvexPolyFilled(neck, 4, leather);
			dl->AddCircleFilled(P(12, 14.5f), 6.5f * k, leather);
			dl->AddLine(P(9.5f, 7.4f), P(14.5f, 7.4f), grey ? col(90, 90, 90, a * 0.5f) : col(90, 67, 32, a), w * 0.8f);
		}
		else if (kind == "item")
		{
			// a glowing dot, like the game's item sparkle
			dl->AddCircleFilled({ x, y }, 7.f * k, pick(255, 246, 216, 0.25f));
			dl->AddCircleFilled({ x, y }, 3.2f * k, pick(255, 246, 216));
		}
		else if (kind == "entrance")
		{
			// an archway outline on the ground
			arch(12, 11, 6, ap); stroke(ap, 15, pick(200, 185, 143), w * 1.1f);
			dl->AddLine(P(3, 21), P(21, 21), pick(200, 185, 143), w * 0.85f);
		}
		else // quest objectives and anything new: a gold ring
			dl->AddCircle({ x, y }, 5.f * k, c_gold(a), 0, w * 1.2f);
	}

	// ---------- compass ----------

	// The name on the compass without a closing "(...)": "Blacksmith (Undead Burg / Parish)" -> "Blacksmith"
	// (user after 6c; the Atlas and Objectives keep the full name).
	std::string compass_name(const std::string &n)
	{
		if (n.empty() || n.back() != ')') return n;
		const size_t open = n.rfind(" (");
		return open == std::string::npos || open == 0 ? n : n.substr(0, open);
	}

	struct Shown { int i; float r, dist, dy; bool in_view; };

	bool npc_there(const character::Live &live, const Vec3 &spot, float &nearest2, int &state);

	void draw_compass(const ProbeView &v)
	{
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		const float s = io.DisplaySize.y / 1080.f;
		const float w = io.DisplaySize.x * 0.38f, h = 36.f * s;
		const float cx = io.DisplaySize.x * 0.5f, top = 44.f * s, mid = top + h * 0.5f;
		const float left = cx - w * 0.5f, right = cx + w * 0.5f, half = w * 0.5f;
		const float span = 180.f;
		const float big = 20.f * s, small = 15.f * s;

		const float fade = w * 0.18f;
		// Near-black, fading out at both ends; a thin dull-gold line under it that fades the same way.
		const ImU32 bg = col(8, 7, 6, 0.62f), clear = col(8, 7, 6, 0);
		dl->AddRectFilledMultiColor({ left, top }, { left + fade, top + h }, clear, bg, bg, clear);
		dl->AddRectFilled({ left + fade, top }, { right - fade, top + h }, bg);
		dl->AddRectFilledMultiColor({ right - fade, top }, { right, top + h }, bg, clear, clear, bg);
		{
			const float ly = top + h - 2.f * s, t = std::max(1.f, s);
			const float lf = w * 0.2f;
			dl->AddRectFilledMultiColor({ left, ly }, { left + lf, ly + t }, c_line(0), c_line(), c_line(), c_line(0));
			dl->AddRectFilled({ left + lf, ly }, { right - lf, ly + t }, c_line());
			dl->AddRectFilledMultiColor({ right - lf, ly }, { right, ly + t }, c_line(), c_line(0), c_line(0), c_line());
		}

		float heading = 0;
		if (!(v.have_heading && probe::heading_from(v.camera_matrix, v.camera_variant, heading)))
		{
			const char *msg = "Compass: searching...";
			const ImVec2 ts = text_size(small, msg);
			text(dl, small, cx - ts.x * 0.5f, mid - ts.y * 0.5f, c_dim(0.8f), msg);
			return;
		}

		for (int deg = 0; deg < 360; deg += 15)
		{
			const float r = wrap180(float(deg) - heading);
			if (std::fabs(r) > span * 0.5f) continue;
			const float x = cx + r / (span * 0.5f) * half;
			const float a = std::min(1.f, (1.f - std::fabs(r) / (span * 0.5f)) * 2.5f);
			const char *label = deg == 0 ? "N" : deg == 90 ? "E" : deg == 180 ? "S" : deg == 270 ? "W" :
				deg == 45 ? "NE" : deg == 135 ? "SE" : deg == 225 ? "SW" : deg == 315 ? "NW" : nullptr;
			if (label)
			{
				const bool cardinal = deg % 90 == 0;
				const float fs = cardinal ? big : small;
				const ImVec2 ts = head_size(fs, label);
				head(dl, fs, x - ts.x * 0.5f, mid - ts.y * 0.5f, cardinal ? c_head(a) : c_dim(a * 0.85f), label, false);
			}
			else
				dl->AddLine({ x, mid - 4.f * s }, { x, mid + 4.f * s }, c_line(a * 0.9f), 1.5f * s);
		}

		Vec3 p;
		if (probe::live_position(p))
		{
			// The route's way (10 m ahead along it): a gold chevron on the bar's lower edge.
			float off; Vec3 ahead;
			if (g_show_route && g_route_pin >= 0 && !g_pin_order.empty() && g_route_pin == g_pin_order.front() && route::follow(p, 10.f, off, ahead))
			{
				const float dx = ahead.x - p.x, dz = ahead.z - p.z;
				if (dx * dx + dz * dz > 1.f)
				{
					const float r = wrap180(std::atan2(dx, dz) * 57.29578f - heading);
					const float x = cx + std::clamp(r, -span * 0.5f, span * 0.5f) / (span * 0.5f) * half, y = top + h + 3.f * s;
					const float hw = 7.f * s;
					dl->AddTriangleFilled({ x - hw, y + hw }, { x + hw, y + hw }, { x, y }, c_route(0.95f));
					dl->AddTriangle({ x - hw, y + hw }, { x + hw, y + hw }, { x, y }, col(40, 25, 5, 0.9f), 1.f * s);
				}
			}
			std::vector<Shown> shown;
			const character::Live live = character::live_characters();
			for (int i = 0; i < int(g_markers.size()); ++i)
			{
				const Marker &m = g_markers[i];
				const Kind *k = kind_of(m.kind);
				if (k && !k->shown && !m.pinned) continue;
				const float dx = m.pos.x - p.x, dz = m.pos.z - p.z, dy = m.pos.y - p.y;
				const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
				if (dist < 1.5f) continue;
				const float r = wrap180(std::atan2(dx, dz) * 57.29578f - heading);
				const bool in_view = std::fabs(r) <= span * 0.5f;
				if (!m.pinned && (!in_view || (dist > g_max_distance && !g_show_far_grey))) continue;
				if (!m.pinned && m.kind == "item" && dist > g_item_range) continue;
				if (!m.pinned && m.kind == "boss" && dist > g_boss_range) continue;
				// NPC markers stand where an NPC can appear; many are for later in the story or for someone
				// who has left. Shown only where a loaded character stands within 5 m (pins always show).
				if (!m.pinned && g_npc_seen_any && (m.kind == "npc" || m.kind == "merchant"))
				{
					float near2; int state;
					if (!npc_there(live, m.pos, near2, state)) continue;
				}
				shown.push_back({ i, r, dist, dy, in_view });
			}
			std::sort(shown.begin(), shown.end(), [](const Shown &a, const Shown &b) { return a.dist < b.dist; });
			// At most g_max_markers unpinned markers in all, and g_max_per_kind of each kind, nearest first.
			std::vector<Shown> kept; std::map<std::string, int> in_range; int total = 0;
			for (const Shown &m : shown)
			{
				const bool far_grey = m.dist > g_max_distance;
				if (g_markers[m.i].pinned || far_grey) { kept.push_back(m); continue; }
				if (total < g_max_markers && in_range[g_markers[m.i].kind] < g_max_per_kind) { kept.push_back(m); ++total; ++in_range[g_markers[m.i].kind]; }
			}
			shown.swap(kept);

			int focus = -1; float focus_r = 6.f;
			for (int k = 0; k < int(shown.size()); ++k)
				if (shown[k].in_view && (shown[k].dist <= g_max_distance || g_markers[shown[k].i].pinned) && std::fabs(shown[k].r) < focus_r)
				{ focus_r = std::fabs(shown[k].r); focus = k; }

			for (int k = int(shown.size()) - 1; k >= 0; --k)
			{
				const Shown &m = shown[k];
				const bool pinned = g_markers[m.i].pinned;
				const bool grey = !pinned && m.dist > g_max_distance;
				const float r = std::clamp(m.r, -span * 0.5f, span * 0.5f);
				const float x = cx + r / (span * 0.5f) * (half - 14.f * s);
				const float range = std::max(g_max_distance, 1.f);
				// closeness = 1 within 10 m, 0 at the range's edge (3D distance). Far markers are drawn smaller
				// and dimmer so the near one stands out when two share a bearing; pinned ones stay bright.
				const float closeness = std::clamp((range - m.dist) / std::max(1.f, range - 10.f), 0.f, 1.f);
				const float fade = pinned || grey ? 1.f : 0.35f + 0.65f * closeness;
				const float a = (m.in_view ? std::min(1.f, (1.f - std::fabs(m.r) / (span * 0.5f)) * 2.5f + (pinned ? 0.5f : 0.f)) : 0.9f) * fade;
				const float grow = grey ? 0.6f : pinned ? 1.f + closeness : 0.7f + 1.3f * closeness;
				const float sz = 7.f * grow * (k == focus ? 1.15f : 1.f) * (pinned ? 1.1f : 1.f) * s;
				icon(dl, g_markers[m.i], x, mid, sz, a, pinned, grey);
				if (pinned) dl->AddCircle({ x, mid }, sz * 1.7f, c_gold(a * 0.9f), 0, 1.5f * s);
				if (!m.in_view) // behind you: a pointer at the bar's end, the way to turn
				{
					const float d = m.r > 0 ? 1.f : -1.f;
					dl->AddTriangleFilled({ x + d * sz * 2.0f, mid - sz * 0.7f }, { x + d * sz * 2.0f, mid + sz * 0.7f }, { x + d * sz * 3.0f, mid }, c_gold(a));
				}
				if (!grey && m.dy > 3.f) arrow(dl, x + sz * 1.5f, mid - sz * 1.0f, 0.6f * sz, true, col(245, 235, 210, a));
				else if (!grey && m.dy < -3.f) arrow(dl, x + sz * 1.5f, mid + sz * 0.9f, 0.6f * sz, false, col(245, 235, 210, a));
			}
			if (focus >= 0)
			{
				const Shown &m = shown[focus];
				char line[200];
				if (std::fabs(m.dy) > 3.f)
					std::snprintf(line, sizeof(line), "%s   %.0f m   %.0f m %s", compass_name(g_markers[m.i].name).c_str(), m.dist, std::fabs(m.dy), m.dy > 0 ? "above" : "below");
				else
					std::snprintf(line, sizeof(line), "%s   %.0f m", compass_name(g_markers[m.i].name).c_str(), m.dist);
				const float fs = small * 1.1f;
				const ImVec2 ts = text_size(fs, line);
				const float ty = top - ts.y - 6.f * s;
				text(dl, fs, cx - ts.x * 0.5f, ty, c_text(), line);
				if (std::fabs(m.dy) > 3.f) arrow(dl, cx + ts.x * 0.5f + 10.f * s, ty + ts.y * 0.5f, 4.5f * s, m.dy > 0, col(245, 235, 210, 0.95f));
			}
		}

		dl->AddTriangleFilled({ cx - 5.f * s, top + h + 6.f * s }, { cx + 5.f * s, top + h + 6.f * s }, { cx, top + h }, c_head(0.9f));

		if (g_show_debug)
		{
			char line[256];
			std::snprintf(line, sizeof(line), "%s   heading %.0f   menu %s", v.status.c_str(), heading, v.menu_open ? "open" : "closed / not learnt");
			text(dl, small, left + fade, top + h + 10.f * s, col(220, 220, 220, 0.75f), line);
		}
	}

	// ---------- objectives list (top right) ----------

	float draw_objectives()
	{
		ImGuiIO &io0 = ImGui::GetIO();
		if (!g_show_objectives || g_pin_order.empty()) return 120.f * io0.DisplaySize.y / 1080.f;
		Vec3 p; const bool hp = probe::live_position(p);
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		// Text as big as the Atlas rows (user after build 6); as wide as its longest line.
		const float s = io.DisplaySize.y / 1080.f, fs = 19.f * s, row = fs * 1.45f;
		float widest = 0;
		for (int i : g_pin_order) widest = std::max(widest, text_size(fs, g_markers[i].name.c_str()).x);
		const float width = std::clamp(20.f * s + widest + 80.f * s, 380.f * s, 640.f * s), x1 = io.DisplaySize.x - 40.f * s, x0 = x1 - width;
		// The panel's top is level with the compass bar's top (44 px at 1080p; user after 6c: it looked like it
		// was "just floating").
		float y = 44.f * s + 10.f * s;
		const float bottom = y + row * (1.5f + float(g_pin_order.size()));
		panel(dl, x0 - 18.f * s, y - 10.f * s, x1 + 4.f * s, bottom, s);
		head(dl, fs * 1.15f, x0, y, c_head(), "Objectives");
		title_rule(dl, x0, x1 - 14.f * s, y + row * 1.15f, s);
		y += row * 1.5f;
		for (int i : g_pin_order)
		{
			const Marker &m = g_markers[i];
			icon(dl, m, x0 + 7.f * s, y + fs * 0.55f, 5.f * s, 1.f, false, false);
			text(dl, fs, x0 + 20.f * s, y, c_text(), m.name.c_str());
			if (hp)
			{
				const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
				char d[32]; std::snprintf(d, sizeof(d), "%.0f m", std::sqrt(dx * dx + dy * dy + dz * dz));
				const ImVec2 ts = text_size(fs, d);
				text(dl, fs, x1 - ts.x - 16.f * s, y, c_dim(0.9f), d);
				if (std::fabs(dy) > 3.f) arrow(dl, x1 - 6.f * s, y + fs * 0.55f, 4.5f * s, dy > 0, c_dim(0.9f));
			}
			y += row;
		}
		return y + row * 0.6f;
	}

	// ---------- NPC presence ----------
	// The map files place an NPC at every spot they can stand in the story; the game loads only the
	// characters that are there now. Within NPC_JUDGE_RANGE of you (where the game has loaded everyone, an
	// assumption) a spot with no loaded character within 5 m is empty: dimmed "(not here)" in the pin list,
	// and logged once per state change, so the empty spots come from normal play (no names to note by hand).
	constexpr float NPC_JUDGE_RANGE = 100.f;
	std::vector<int8_t> g_npc_here; // per marker: -1 not judged, 0 empty, 1 someone there
	// Spots are only called empty once the compass has seen someone at an NPC spot this session (6b: the
	// character list missed Andre, so every spot read empty). Until then NPC markers all show, none dimmed.
	std::set<std::string> g_npc_looked; // deep searches asked for (once per NPC a session)

	// An NPC is there when a loaded character stands within 5 m of the spot AND its EnemyIns +0x26C is -1
	// (7d dumps: 1 for the absent ones the game keeps loaded at their spots). nearest2: squared distance
	// to the nearest character; state: its +0x26C.
	bool npc_there(const character::Live &live, const Vec3 &spot, float &nearest2, int &state)
	{
		nearest2 = 1e9f; state = 0;
		bool there = false;
		for (size_t q = 0, i = 0; q + 2 < live.xyz.size(); q += 3, ++i)
		{
			const float ex = live.xyz[q] - spot.x, ey = live.xyz[q + 1] - spot.y, ez = live.xyz[q + 2] - spot.z, d = ex * ex + ey * ey + ez * ez;
			const int st = i < live.state.size() ? live.state[i] : 0;
			if (d < 25.f && st == -1) there = true;
			if (d < nearest2) { nearest2 = d; if (!there) state = st; }
		}
		if (there) state = -1;
		return there;
	}

	void update_npc_presence()
	{
		if (g_npc_here.size() != g_markers.size()) g_npc_here.assign(g_markers.size(), -1);
		Vec3 p; if (!probe::live_position(p)) return;
		const character::Live live = character::live_characters();
		if (!live.ready) return;
		for (int i = 0; i < int(g_markers.size()); ++i)
		{
			const Marker &m = g_markers[i];
			if (m.kind != "npc" && m.kind != "merchant") continue;
			const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
			if (dx * dx + dy * dy + dz * dz > NPC_JUDGE_RANGE * NPC_JUDGE_RANGE) continue;
			float nearest; int state;
			const int8_t here = npc_there(live, m.pos, nearest, state) ? 1 : 0;
			if (here) g_npc_seen_any = true;
			// Standing within 8 m of a spot where nobody was found: ask for a deep search (logged).
			if (nearest >= 25.f && dx * dx + dy * dy + dz * dz < 64.f && g_npc_looked.insert(m.name).second)
				character::look_for(m.name, m.pos);
			if (here != g_npc_here[i])
			{
				char msg[300];
				std::snprintf(msg, sizeof(msg), "NPC %s: %s (%s, %s at %.1f %.1f %.1f), nearest loaded character %.1f m with +0x26C = %d, %zu loaded, you %.0f m away",
					here ? "here" : "not here", m.name.c_str(), m.kind.c_str(), m.map.c_str(), m.pos.x, m.pos.y, m.pos.z, std::sqrt(nearest), state, live.xyz.size() / 3,
					std::sqrt(dx * dx + dy * dy + dz * dz));
				probe::note(msg);
				g_npc_here[i] = here;
			}
		}
	}

	// ---------- minimap (bottom right, above the souls counter) ----------
	// Drawn from the collision floors (FirekeeperCompass-minimap.bin). Each 1 m cell shows the highest floor
	// at most 2 m above your feet: Dark Souls stacks floors, so what's over your head is cut away. Floors
	// near your height are bright and fade darker the further down they are (gone past 30 m). A cell with
	// nothing below but a floor up to 10 m above shows it faint (the top of a staircase). Dark lines mark
	// the edge of the ground, steps (2-4 m) and drops (over 4 m). Only floors of the map you stand on and
	// the maps the game loads with it (overlapping maps such as the Kiln and the Tomb don't mix).

	int g_mm_map = -1;          // the map you stand on (last known)
	bool g_mm_first = true;     // log the first position once
	double g_mm_next_log = 0;

	bool linked_map(int map, int mi) { return map < 0 || minimap::linked(map, mi); }

	int floor_map_at(const Vec3 &p)
	{
		const float c = minimap::cell();
		const int px = int(std::floor(p.x / c)), pz = int(std::floor(p.z / c));
		float best = 1e9f; int map = -1;
		for (int dz = -1; dz <= 1; ++dz)
			for (int dx = -1; dx <= 1; ++dx)
			{
				int n = 0; const minimap::Floor *f = minimap::floors(px + dx, pz + dz, n);
				for (int k = 0; k < n; ++k)
				{
					const float d = p.y - minimap::height(f[k]);
					const float score = (d < -1.f ? 100.f - d : d) + (dx || dz ? 0.5f : 0.f); // under the feet first
					if (score < best) { best = score; map = f[k].map; }
				}
			}
		return best < 20.f ? map : -1;
	}

	// ---------- route to the first pin (build 7) ----------
	// A new search when the first pin changes, when you stray 4 m from the line, and every 5 s anyway
	// (lifts and falls move you without walking). The search runs a little every frame (route.cpp).
	double g_route_next = 0, g_route_next_log = 0;
	std::string g_route_logged;

	// Pins you reach unpin themselves: within 1 m in x, y and z alike (user, 2026-12-19: 2 m in 7b, 1 m from 7d).
	void unpin_reached()
	{
		Vec3 p;
		if (g_pin_order.empty() || !probe::live_position(p)) return;
		for (int i : std::vector<int>(g_pin_order))
		{
			const Vec3 &m = g_markers[i].pos;
			if (std::fabs(m.x - p.x) <= 1.f && std::fabs(m.y - p.y) <= 1.f && std::fabs(m.z - p.z) <= 1.f)
			{
				char msg[240];
				std::snprintf(msg, sizeof(msg), "Reached %s (dx %.1f, dy %.1f, dz %.1f): unpinning", g_markers[i].name.c_str(), m.x - p.x, m.y - p.y, m.z - p.z);
				probe::note(msg);
				toggle_pin(i);
			}
		}
	}

	// "Stuck" note (7e): the distance left along the route hasn't dropped 5 m below its best for 60 s while
	// you walked 30 m or more: likely a passage the game keeps shut (7d: the Firelink Altar). Logged once.
	float g_stuck_best = 1e9f, g_stuck_walked = 0;
	double g_stuck_since = 0;
	bool g_stuck_logged = false;
	Vec3 g_stuck_last{};

	void watch_stuck(const Vec3 &p, double now, bool reset)
	{
		float off, left; Vec3 ahead;
		if (reset || !route::follow(p, 10.f, off, ahead, &left)) { g_stuck_best = 1e9f; g_stuck_walked = 0; g_stuck_since = now; g_stuck_logged = false; g_stuck_last = p; return; }
		const float sx = p.x - g_stuck_last.x, sz = p.z - g_stuck_last.z, step = std::sqrt(sx * sx + sz * sz);
		if (step < 20.f) g_stuck_walked += step; // not a warp
		g_stuck_last = p;
		if (left < g_stuck_best - 5.f) { g_stuck_best = left; g_stuck_walked = 0; g_stuck_since = now; g_stuck_logged = false; return; }
		if (!g_stuck_logged && now - g_stuck_since >= 60.0 && g_stuck_walked >= 30.f)
		{
			const std::vector<Vec3> &pts = route::points();
			std::string next;
			for (size_t i = 1, n = 0; i < pts.size() && n < 4; ++i)
			{
				const float dx = pts[i].x - p.x, dz = pts[i].z - p.z;
				if (dx * dx + dz * dz < 4.f) continue;
				char b[48]; std::snprintf(b, sizeof(b), " (%.1f, %.1f, %.1f)", pts[i].x, pts[i].y, pts[i].z); next += b; ++n;
			}
			char msg[400];
			std::snprintf(msg, sizeof(msg), "Route: stuck? %.0f m left (best %.0f m) for %.0f s while you walked %.0f m; you at (%.1f, %.1f, %.1f), %.1f m off the line; next bends:%s",
				left, g_stuck_best, now - g_stuck_since, g_stuck_walked, p.x, p.y, p.z, off, next.c_str());
			probe::note(msg);
			g_stuck_logged = true;
		}
	}

	void update_route()
	{
		unpin_reached();
		if (!route::loaded()) return;
		const double now = ImGui::GetTime();
		if (route::update())
		{
			const std::string &st = route::status();
			probe::note(st.c_str());
			g_route_logged = st;
		}
		Vec3 p;
		const int pin = g_pin_order.empty() || !g_show_route ? -1 : g_pin_order.front();
		if (pin < 0 || !probe::live_position(p)) { g_route_pin = -1; return; }
		float off = 1e9f; Vec3 ahead;
		const bool have = route::follow(p, 10.f, off, ahead);
		const bool changed = pin != g_route_pin;
		{
			static double next_watch = 0;
			if (changed || now >= next_watch) { watch_stuck(p, now, changed); next_watch = now + 1.0; }
		}
		if (route::searching() && !changed) return;
		if (changed || now >= g_route_next || (have && off > 4.f && now >= g_route_next - 4.0))
		{
			const bool ok = route::request(p, g_markers[pin].pos);
			g_route_pin = pin;
			g_route_next = now + (ok ? 5.0 : 3.0);
			if (changed) probe::note(("Route: searching to '" + g_markers[pin].name + "'").c_str());
			if (!ok && (route::status() != g_route_logged || now >= g_route_next_log))
			{
				probe::note(route::status().c_str());
				g_route_logged = route::status();
				g_route_next_log = now + 30.0;
			}
		}
	}

	// The route on the minimap: a gold line, clipped to the disc; parts far above or below are dimmer.
	int draw_route_on_map(ImDrawList *dl, const Vec3 &p, float range, float op, float s, const std::function<ImVec2(float, float)> &to_screen)
	{
		if (g_route_pin < 0 || g_pin_order.empty() || g_route_pin != g_pin_order.front()) return 0;
		const std::vector<Vec3> &pts = route::points();
		int drawn = 0;
		for (size_t i = 0; i + 1 < pts.size(); ++i)
		{
			float ax = pts[i].x - p.x, az = pts[i].z - p.z, bx = pts[i + 1].x - p.x, bz = pts[i + 1].z - p.z;
			// Clip the segment to the circle of radius r (parametric).
			const float r = range * 0.97f, vx = bx - ax, vz = bz - az;
			const float A = vx * vx + vz * vz, B = 2 * (ax * vx + az * vz), C = ax * ax + az * az - r * r;
			float t0 = 0, t1 = 1;
			if (A < 1e-6f) continue;
			const float disc = B * B - 4 * A * C;
			if (disc <= 0) continue;
			const float sq = std::sqrt(disc), u0 = (-B - sq) / (2 * A), u1 = (-B + sq) / (2 * A);
			t0 = std::max(t0, u0); t1 = std::min(t1, u1);
			if (t0 >= t1) continue;
			const float dy = std::max(std::fabs(pts[i].y - p.y), std::fabs(pts[i + 1].y - p.y));
			const float a = (dy > 10.f ? 0.45f : 1.f) * std::max(op, 0.6f);
			const ImVec2 s0 = to_screen(ax + vx * t0, az + vz * t0), s1 = to_screen(ax + vx * t1, az + vz * t1);
			dl->AddLine(s0, s1, col(30, 20, 5, 0.8f * a), 5.f * s);
			dl->AddLine(s0, s1, c_route(a), 2.5f * s);
			++drawn;
		}
		return drawn;
	}

	void draw_minimap(const ProbeView &v)
	{
		if (!g_show_minimap || !minimap::loaded()) return;
		Vec3 p; if (!probe::live_position(p)) return;
		const auto t0 = std::chrono::steady_clock::now();
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		const float s = io.DisplaySize.y / 1080.f, op = std::clamp(g_minimap_alpha, 0.1f, 1.f);
		const float R = 135.f * s * std::clamp(g_minimap_size, 0.5f, 2.f);
		const float cx = io.DisplaySize.x - 60.f * s - R, cy = io.DisplaySize.y - 175.f * s - R; // 5a: 140 put the area name on the souls box
		const float range = std::clamp(g_minimap_range, 10.f, 200.f), ppm = R / range;

		float heading = 0;
		const bool have_heading = v.have_heading && probe::heading_from(v.camera_matrix, v.camera_variant, heading);
		const float rot = g_minimap_north_up || !have_heading ? 0.f : heading * 0.01745329f;
		const float cr = std::cos(rot), sr = std::sin(rot);
		// World offset (x east, z north) to the screen: up = where the camera looks (or north).
		auto to_screen = [&](float dx, float dz) -> ImVec2 { return { cx + (dx * cr - dz * sr) * ppm, cy - (dx * sr + dz * cr) * ppm }; };

		const int map_now = floor_map_at(p);
		if (map_now >= 0 && map_now != g_mm_map)
		{
			char msg[160]; std::snprintf(msg, sizeof(msg), "Minimap: now on %s at (%.1f, %.1f, %.1f)", minimap::map_name(map_now), p.x, p.y, p.z);
			probe::note(msg);
			g_mm_map = map_now;
		}
		if (g_mm_first)
		{
			char msg[200]; std::snprintf(msg, sizeof(msg), "Minimap: first position (%.1f, %.1f, %.1f), map %s, disc %.0f px at (%.0f, %.0f), range %.0f m, %s",
				p.x, p.y, p.z, minimap::map_name(g_mm_map), 2 * R, cx, cy, range, g_minimap_north_up ? "north up" : "turns with the camera");
			probe::note(msg);
			g_mm_first = false;
		}

		// The disc: a darker "side" a little lower for depth, then the face.
		dl->AddCircleFilled({ cx, cy + 4.f * s }, R + 2.f * s, col(12, 10, 8, 0.6f * op), 64);
		dl->AddCircleFilled({ cx, cy }, R, col(0, 0, 0, 0.5f * op), 64);

		// Local grid: kind 0 = no floor, 1 = floor at or below you (h = its height), 2 = only a floor above, 3 = outside the disc.
		const float c = minimap::cell();
		const int n = int(std::ceil(range / c)) + 1, w = 2 * n + 1;
		const int pix = int(std::floor(p.x / c)), piz = int(std::floor(p.z / c));
		static std::vector<uint8_t> kind; static std::vector<float> hgt;
		kind.assign(size_t(w) * w, 0); hgt.assign(size_t(w) * w, 0.f);
		int drawn = 0, above = 0;
		float under = 1e9f;
		for (int j = 0; j < w; ++j)
			for (int i = 0; i < w; ++i)
			{
				const int ix = pix - n + i, iz = piz - n + j;
				const float dx = (ix + 0.5f) * c - p.x, dz = (iz + 0.5f) * c - p.z;
				const size_t k = size_t(j) * w + i;
				if (dx * dx + dz * dz > range * range) { kind[k] = 3; continue; }
				int cnt = 0; const minimap::Floor *f = minimap::floors(ix, iz, cnt);
				float best = -1e9f, up = 1e9f;
				for (int q = 0; q < cnt; ++q)
				{
					if (!linked_map(g_mm_map, f[q].map)) continue;
					const float h = minimap::height(f[q]);
					if (h <= p.y + 2.f) { if (h > best) best = h; }
					else if (h <= p.y + 10.f && h < up) up = h;
				}
				if (best > -1e9f && p.y - best <= 30.f) { kind[k] = 1; hgt[k] = best; ++drawn; if (ix == pix && iz == piz) under = p.y - best; }
				else if (up < 1e9f) { kind[k] = 2; hgt[k] = up; ++above; }
			}

		// Cells: runs along each row with the same shade become one quad. Without anti-aliasing: its soft
		// edges left faint lines between the rows (5a clip).
		const ImDrawListFlags saved_flags = dl->Flags;
		dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
		auto shade = [&](size_t k) -> int
		{
			if (kind[k] == 2) return 100;
			const float d = p.y - hgt[k]; // metres below you
			return int(std::round(std::clamp((d - 1.5f) / 22.f, 0.f, 1.f) * 12.f));
		};
		auto shade_col = [&](int b) -> ImU32
		{
			if (b == 100) return col(120, 135, 150, 0.25f * op);
			const float t = b / 12.f;
			return col(int(205 - 135 * t), int(192 - 130 * t), int(160 - 110 * t), (0.85f - 0.35f * t) * op);
		};
		for (int j = 0; j < w; ++j)
			for (int i = 0; i < w;)
			{
				const size_t k = size_t(j) * w + i;
				if (kind[k] != 1 && kind[k] != 2) { ++i; continue; }
				const int b = shade(k);
				int e = i + 1;
				while (e < w && (kind[size_t(j) * w + e] == 1 || kind[size_t(j) * w + e] == 2) && shade(size_t(j) * w + e) == b) ++e;
				const float x0 = (pix - n + i) * c - p.x, x1 = (pix - n + e) * c - p.x;
				const float z0 = (piz - n + j) * c - p.z, z1 = z0 + c;
				dl->AddQuadFilled(to_screen(x0, z0), to_screen(x1, z0), to_screen(x1, z1), to_screen(x0, z1), shade_col(b));
				i = e;
			}
		dl->Flags = saved_flags;

		// Edges between neighbouring cells: the edge of the ground, steps and drops.
		const ImU32 edge = col(25, 20, 15, 0.8f * op), step = col(40, 32, 24, 0.45f * op), drop = col(15, 10, 6, 0.95f * op);
		auto seg = [&](float ax, float az, float bx, float bz, ImU32 cc, float th) { dl->AddLine(to_screen(ax, az), to_screen(bx, bz), cc, th); };
		for (int j = 0; j < w; ++j)
			for (int i = 0; i < w; ++i)
			{
				const size_t k = size_t(j) * w + i;
				const float x0 = (pix - n + i) * c - p.x, z0 = (piz - n + j) * c - p.z;
				for (int dir = 0; dir < 2; ++dir) // 0: the cell to the east, 1: the cell to the north
				{
					const int i2 = i + (dir == 0), j2 = j + (dir == 1);
					if (i2 >= w || j2 >= w) continue;
					const size_t k2 = size_t(j2) * w + i2;
					const uint8_t a = kind[k], b = kind[k2];
					if (a == 3 || b == 3 || (a != 1 && b != 1)) continue;
					float th = 1.2f * s; ImU32 cc = edge;
					if (a == 1 && b == 1)
					{
						const float dh = std::fabs(hgt[k] - hgt[k2]);
						if (dh <= 2.f) continue; // steep ramps climb up to ~1.7 m per cell: no lines there
						if (dh > 4.f) { cc = drop; th = 2.f * s; } else { cc = step; th = 1.f * s; }
					}
					if (dir == 0) seg(x0 + c, z0, x0 + c, z0 + c, cc, th);
					else seg(x0, z0 + c, x0 + c, z0 + c, cc, th);
				}
			}

		const int route_segments = draw_route_on_map(dl, p, range, op, s, to_screen);

		// Markers on the disc (same kinds and rules as the bar), then the pinned objectives.
		const character::Live live = character::live_characters();
		int markers = 0;
		for (int i = 0; i < int(g_markers.size()); ++i)
		{
			const Marker &m = g_markers[i];
			if (m.pinned) continue;
			const Kind *kd = kind_of(m.kind);
			if (kd && !kd->shown) continue;
			const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
			if (dx * dx + dz * dz > range * range * 0.85f || std::fabs(dy) > 30.f) continue;
			if (m.kind == "item" && dx * dx + dy * dy + dz * dz > g_item_range * g_item_range) continue;
			if (m.kind == "npc" || m.kind == "merchant")
			{
				float near2; int state;
				if (!npc_there(live, m.pos, near2, state)) continue;
			}
			const ImVec2 at = to_screen(dx, dz);
			const float a = (std::fabs(dy) > 8.f ? 0.5f : 1.f) * op;
			icon(dl, m, at.x, at.y, 5.f * s, a, false, false);
			if (std::fabs(dy) > 4.f) arrow(dl, at.x + 9.f * s, at.y, 3.f * s, dy > 0, col(230, 222, 205, a));
			++markers;
		}
		std::string pin_note = "no pin";
		for (size_t q = 0; q < g_pin_order.size(); ++q)
		{
			const Marker &m = g_markers[g_pin_order[q]];
			const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
			const float flat = std::sqrt(dx * dx + dz * dz), dist = std::sqrt(flat * flat + dy * dy);
			const float a = (q == 0 ? 1.f : 0.7f) * std::max(op, 0.6f);
			const ImU32 gold = c_gold(a);
			const bool inside = flat < range * 0.9f;
			if (inside)
			{
				const ImVec2 at = to_screen(dx, dz);
				icon(dl, m, at.x, at.y, 6.f * s, a, true, false);
				dl->AddCircle(at, 11.f * s, gold, 0, 1.5f * s);
				if (std::fabs(dy) > 3.f) arrow(dl, at.x + 14.f * s, at.y, 3.5f * s, dy > 0, gold);
			}
			else
			{
				// Edge arrow on the rim, pointing the objective's way.
				const ImVec2 far_pt = to_screen(dx / flat * range, dz / flat * range);
				const float ux = (far_pt.x - cx) / R, uy = (far_pt.y - cy) / R; // unit, outward
				const float tip = R + 9.f * s, base = R - 5.f * s, half = 7.f * s * (q == 0 ? 1.f : 0.75f);
				const ImVec2 t{ cx + ux * tip, cy + uy * tip };
				const ImVec2 b1{ cx + ux * base - uy * half, cy + uy * base + ux * half }, b2{ cx + ux * base + uy * half, cy + uy * base - ux * half };
				dl->AddTriangleFilled(t, b1, b2, gold);
				dl->AddTriangle(t, b1, b2, col(40, 25, 5, a), 1.f * s);
				if (q == 0)
				{
					char d[32]; std::snprintf(d, sizeof(d), "%.0f m", dist);
					const ImVec2 ts = text_size(14.f * s, d);
					const float lx = cx + ux * (R - 24.f * s) - ts.x * 0.5f, ly = cy + uy * (R - 24.f * s) - ts.y * 0.5f;
					text(dl, 14.f * s, lx, ly, gold, d);
					if (std::fabs(dy) > 3.f) arrow(dl, lx + ts.x + 6.f * s, ly + ts.y * 0.5f, 3.5f * s, dy > 0, gold);
				}
			}
			if (q == 0)
			{
				char msg[160]; std::snprintf(msg, sizeof(msg), "pin '%s' %.0f m (%.0f m flat, %+.0f m up) %s", m.name.c_str(), dist, flat, dy, inside ? "on the map" : "off the map");
				pin_note = msg;
			}
		}

		// Rim, north mark, the player arrow (the camera's direction), the area name.
		// Rim: a double dull-gold line (2 px, a dark gap, 1 px), as in the mockup.
		dl->AddCircle({ cx, cy }, R + 1.f * s, c_line(op), 96, 2.f * s);
		dl->AddCircle({ cx, cy }, R + 3.5f * s, col(8, 7, 6, 0.7f * op), 96, 3.f * s);
		dl->AddCircle({ cx, cy }, R + 5.5f * s, c_line(op), 96, std::max(1.f, s));
		{
			const ImVec2 north = to_screen(0.f, range);
			const float ux = (north.x - cx) / R, uy = (north.y - cy) / R;
			const ImVec2 ts = head_size(15.f * s, "N");
			head(dl, 15.f * s, cx + ux * (R - 12.f * s) - ts.x * 0.5f, cy + uy * (R - 12.f * s) - ts.y * 0.5f, c_head(op), "N");
		}
		{
			const float look = g_minimap_north_up && have_heading ? heading * 0.01745329f : 0.f; // north up: the arrow turns instead
			const float fx = std::sin(look), fy = -std::cos(look), a = 9.f * s;
			const ImVec2 tip{ cx + fx * a, cy + fy * a }, l{ cx - fx * a * 0.6f + fy * a * 0.7f, cy - fy * a * 0.6f - fx * a * 0.7f },
				r{ cx - fx * a * 0.6f - fy * a * 0.7f, cy - fy * a * 0.6f + fx * a * 0.7f }, back{ cx - fx * a * 0.25f, cy - fy * a * 0.25f };
			dl->AddTriangleFilled(tip, l, back, col(255, 255, 255, 0.95f));
			dl->AddTriangleFilled(tip, back, r, col(255, 255, 255, 0.95f));
			dl->AddTriangle(tip, l, back, col(0, 0, 0, 0.8f), 1.f * s);
			dl->AddTriangle(tip, back, r, col(0, 0, 0, 0.8f), 1.f * s);
		}
		const char *area = area_at(p);
		if (area)
		{
			const ImVec2 ts = head_size(16.f * s, area);
			head(dl, 16.f * s, cx - ts.x * 0.5f, cy + R + 11.f * s, c_head(0.9f * std::max(op, 0.6f)), area);
		}

		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		const double now = ImGui::GetTime();
		if (now >= g_mm_next_log)
		{
			char floor_note[48];
			if (under > 1e8f) std::snprintf(floor_note, sizeof(floor_note), "no floor under you");
			else std::snprintf(floor_note, sizeof(floor_note), "floor %.1f m under you", under);
			char msg[400];
			float off = -1, left = 0; Vec3 ahead;
			char route_note[120] = "no route";
			if (g_route_pin >= 0 && route::follow(p, 10.f, off, ahead, &left))
				std::snprintf(route_note, sizeof(route_note), "route %d segments on the map (%.0f m left by path, %.1f m off the line)", route_segments, left, off);
			std::snprintf(msg, sizeof(msg), "Minimap: map %s, %d cells drawn + %d above, %s, %d markers, %s, %s, %.2f ms",
				minimap::map_name(g_mm_map), drawn, above, floor_note, markers, pin_note.c_str(), route_note, ms);
			probe::note(msg);
			g_mm_next_log = now + 10.0;
		}
	}

	// ---------- character panel (top right, under the objectives) ----------

	// Splits text into lines no wider than max_w (at word breaks; a long word stays whole).
	std::vector<std::string> wrap(const std::string &t, float fs, float max_w)
	{
		std::vector<std::string> out; std::string cur; size_t i = 0;
		while (i < t.size())
		{
			size_t j = t.find(' ', i); if (j == std::string::npos) j = t.size();
			const std::string word = t.substr(i, j - i), next = cur.empty() ? word : cur + " " + word;
			if (!cur.empty() && text_size(fs, next.c_str()).x > max_w) { out.push_back(cur); cur = word; }
			else cur = next;
			i = j + 1;
		}
		if (!cur.empty()) out.push_back(cur);
		return out;
	}

	void draw_character(float y)
	{
		if (!g_show_character) return;
		const character::View c = character::view();
		Vec3 p; const bool hp = probe::live_position(p);
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		// Text as big as the Atlas rows (user after build 6).
		const float s = io.DisplaySize.y / 1080.f, fs = 19.f * s, row = fs * 1.4f;
		// Left of the pin list (620 px wide, centred), tops level (user, 2026-12-19). It's as wide as its
		// longest line, at most the room left of the pin list; effects are bullets saying what each does,
		// and the panel grows down to fit them all.
		const float x1 = io.DisplaySize.x * 0.5f - 310.f * s - 24.f * s, label_w = 150.f * s, pad = 18.f * s;
		const float max_w = std::min(x1 - 26.f * s - 2.f * pad, 640.f * s);
		std::vector<std::pair<std::string, std::string>> lines;
		const char *area = hp ? area_at(p) : nullptr;
		lines.push_back({ "Area", area ? area : "unknown" });
		if (c.load >= 0)
		{
			char b[96];
			if (c.max_load > 0)
			{
				const float pct = 100.f * c.load / c.max_load;
				std::snprintf(b, sizeof(b), "%.1f / %.1f%s  (%.0f%%, %s)", c.load, c.max_load, c.max_is_formula ? "*" : "", pct, pct < 25 ? "light" : pct <= 50 ? "medium" : pct <= 100 ? "heavy" : "overloaded");
			}
			else std::snprintf(b, sizeof(b), "%.1f  (maximum not found yet)", c.load);
			lines.push_back({ "Equip load", b });
		}
		else if (c.have) lines.push_back({ "Equip load", "searching..." });

		// Effects: "• Name" then what it does, on the same line when it fits, else wrapped below it.
		struct Bullet { std::string name; std::vector<std::string> what; bool same_line; std::string what_one; };
		std::vector<Bullet> bullets;
		const float bullet_x = 16.f * s, what_fs = fs * 0.95f;
		for (const character::View::Effect &e : c.effects)
		{
			Bullet bl{ e.name, {}, false, e.what };
			if (!e.what.empty())
			{
				const std::string one = e.name + "  \xE2\x80\x93  " + e.what; // en dash
				if (text_size(fs, one.c_str()).x <= max_w - bullet_x) bl.same_line = true;
				else bl.what = wrap(e.what, what_fs, max_w - bullet_x - 10.f * s);
			}
			bullets.push_back(std::move(bl));
		}
		const std::string title = c.name.empty() ? "Character" : c.name;
		float widest = head_size(fs * 1.15f, title.c_str()).x;
		for (auto &[label, value] : lines) widest = std::max(widest, label_w + text_size(fs, value.c_str()).x);
		for (const character::View::Effect &e : c.effects)
		{
			const std::string one = e.what.empty() ? e.name : e.name + "  \xE2\x80\x93  " + e.what;
			widest = std::max(widest, bullet_x + std::min(text_size(fs, one.c_str()).x, max_w - bullet_x));
		}
		const float width = std::clamp(widest, 360.f * s, max_w), x0 = x1 - pad - width;
		int effect_rows = c.have ? 1 : 0; // the "Effects" label
		for (const Bullet &bl : bullets) effect_rows += 1 + int(bl.what.size());
		if (c.have && bullets.empty()) effect_rows = 1; // "Effects   none"
		const float top = y;
		y += 12.f * s;
		const float bottom = y + row * (1.6f + float(lines.size()) + float(effect_rows)) + 4.f * s;
		panel(dl, x0 - pad, top, x1, bottom, s);
		head(dl, fs * 1.15f, x0, y, c_head(), title.c_str());
		title_rule(dl, x0, x1 - pad, y + row * 1.15f, s);
		y += row * 1.5f;
		for (auto &[label, value] : lines)
		{
			text(dl, fs, x0, y, c_dim(), label.c_str());
			text(dl, fs, x0 + label_w, y, c_text(), value.c_str());
			y += row;
		}
		if (c.have)
		{
			text(dl, fs, x0, y, c_dim(), "Effects");
			if (bullets.empty()) text(dl, fs, x0 + label_w, y, c_text(0.7f), "none");
			y += row;
			for (const Bullet &bl : bullets)
			{
				dl->AddCircleFilled({ x0 + 5.f * s, y + fs * 0.62f }, 2.4f * s, c_line());
				text(dl, fs, x0 + bullet_x, y, c_head(), bl.name.c_str());
				if (bl.same_line)
				{
					const float nx = x0 + bullet_x + text_size(fs, bl.name.c_str()).x;
					const std::string rest = "  \xE2\x80\x93  " + bl.what_one;
					text(dl, fs, nx, y, c_text(), rest.c_str());
				}
				y += row;
				for (const std::string &l : bl.what) { text(dl, what_fs, x0 + bullet_x + 10.f * s, y, c_text(), l.c_str()); y += row; }
			}
		}
	}

	// ---------- pin list ----------

	bool g_menu = false;
	int g_menu_kind = 0, g_menu_sel = 0, g_menu_top = 0;
	bool g_key_was[256] = {};

	// Holding up/down scrolls: first repeat after 0.35 s, then every 0.07 s.
	double g_hold_since = -1, g_next_repeat = 0; int g_hold_dir = 0;
	int held_scroll(bool up_held, bool down_held)
	{
		const int dir = up_held && !down_held ? -1 : down_held && !up_held ? 1 : 0;
		const double t = ImGui::GetTime();
		if (dir != g_hold_dir) { g_hold_dir = dir; g_hold_since = t; g_next_repeat = t + 0.35; return 0; }
		if (dir && t >= g_next_repeat) { g_next_repeat = t + 0.07; return dir; }
		return 0;
	}

	bool key_pressed(int vk)
	{
		const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
		const bool pressed = down && !g_key_was[vk];
		g_key_was[vk] = down;
		return pressed;
	}

	std::vector<int> menu_items(const Vec3 &p, bool hp)
	{
		std::vector<int> items;
		for (int i = 0; i < int(g_markers.size()); ++i)
			if (g_markers[i].kind == g_kinds[g_menu_kind].id) items.push_back(i);
		if (hp)
			std::sort(items.begin(), items.end(), [&](int a, int b) {
				auto d = [&](const Marker &m) { return (m.pos.x - p.x) * (m.pos.x - p.x) + (m.pos.y - p.y) * (m.pos.y - p.y) + (m.pos.z - p.z) * (m.pos.z - p.z); };
				return d(g_markers[a]) < d(g_markers[b]);
			});
		return items;
	}

	void set_menu(bool open)
	{
		g_menu = open;
		input::set_menu_open(open);
		if (open) { g_menu_sel = 0; g_menu_top = 0; }
	}

	void draw_menu()
	{
		Vec3 p; const bool hp = probe::live_position(p);
		const std::vector<int> items = menu_items(p, hp);
		const int count = int(items.size());

		// Input: the controller via the game's own polling (input.cpp), the keyboard here.
		const uint16_t pad = input::take_pressed();
		const bool toggle = (pad & input::kBack) || key_pressed(VK_F7);
		const bool up = (pad & input::kUp) || key_pressed(VK_UP), down = (pad & input::kDown) || key_pressed(VK_DOWN);
		const bool pick = (pad & input::kA) || key_pressed(VK_RETURN);
		const bool close = (pad & input::kB) || key_pressed(VK_BACK);
		const bool kind_switch = (pad & input::kY) || key_pressed('H'); // show / hide this kind on the compass
		const bool prev_kind = (pad & input::kLeft) || key_pressed(VK_LEFT);
		const bool next_kind = (pad & input::kRight) || key_pressed(VK_RIGHT);
		if (!g_menu) { if (toggle) set_menu(true); return; }
		if (toggle || close) { set_menu(false); return; }
		const int kinds = int(std::size(g_kinds));
		if (kind_switch)
		{
			g_kinds[g_menu_kind].shown = !g_kinds[g_menu_kind].shown;
			probe::note((std::string(g_kinds[g_menu_kind].label) + (g_kinds[g_menu_kind].shown ? ": shown on the compass" : ": hidden from the compass")).c_str());
			if (g_rt) save_settings(g_rt);
		}
		if (prev_kind) { g_menu_kind = (g_menu_kind + kinds - 1) % kinds; g_menu_sel = g_menu_top = 0; return; }
		if (next_kind) { g_menu_kind = (g_menu_kind + 1) % kinds; g_menu_sel = g_menu_top = 0; return; }
		const uint16_t held = input::held();
		const int repeat = held_scroll((held & input::kUp) || (GetAsyncKeyState(VK_UP) & 0x8000),
			(held & input::kDown) || (GetAsyncKeyState(VK_DOWN) & 0x8000));
		if (count > 0)
		{
			if (up) g_menu_sel = (g_menu_sel + count - 1) % count;
			if (down) g_menu_sel = (g_menu_sel + 1) % count;
			if (repeat) g_menu_sel = std::clamp(g_menu_sel + repeat, 0, count - 1); // repeats stop at the ends
			g_menu_sel = std::clamp(g_menu_sel, 0, count - 1);
			if (pick) toggle_pin(items[g_menu_sel]);
		}

		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		const float s = io.DisplaySize.y / 1080.f, fs = 19.f * s, row = fs * 1.5f;
		const int rows = 14;
		const float width = 620.f * s, x0 = (io.DisplaySize.x - width) * 0.5f, y0 = 170.f * s;
		const char *hint = input::installed() ? "A: pin / unpin    Y: show / hide this kind    Left / Right: page    B: close"
			: "Enter: pin / unpin    H: show / hide this kind    Left / Right: page    F7: close";
		const char *hint1 = input::installed() ? "A: pin / unpin    Y: show / hide this kind" : "Enter: pin / unpin    H: show / hide this kind";
		const char *hint2 = input::installed() ? "Left / Right: page    B: close" : "Left / Right: page    F7: close";
		const bool two_hint_lines = text_size(fs * 0.85f, hint).x > width - 36.f * s; // 5a clip: "B: close" ran past the box
		const float height = row * (rows + 3.6f + (two_hint_lines ? 0.8f : 0.f));
		panel(dl, x0, y0, x0 + width, y0 + height, s);

		char title[96]; std::snprintf(title, sizeof(title), "Atlas:  <  %s  >", g_kinds[g_menu_kind].label);
		head(dl, fs * 1.1f, x0 + 18.f * s, y0 + 12.f * s, c_head(1), title);
		title_rule(dl, x0 + 18.f * s, x0 + width - 18.f * s, y0 + 12.f * s + row * 1.1f, s);
		{
			const bool on = g_kinds[g_menu_kind].shown;
			const char *state = on ? "on compass" : "hidden";
			const ImVec2 ts = text_size(fs * 0.9f, state);
			text(dl, fs * 0.9f, x0 + width - ts.x - 22.f * s, y0 + 14.f * s, on ? col(170, 190, 130, 0.95f) : col(190, 110, 90, 0.95f), state);
		}
		float y = y0 + 12.f * s + row * 1.4f;
		if (items.empty())
		{
			text(dl, fs, x0 + 18.f * s, y, c_dim(0.9f), "None yet (coming in a later build)");
			if (std::strcmp(g_kinds[g_menu_kind].id, "quest") == 0)
				text(dl, fs * 0.9f, x0 + 18.f * s, y + row, col(160, 150, 130, 0.9f), "D-pad left / right: other pages (Bonfires, ...)");
		}
		if (g_menu_sel < g_menu_top) g_menu_top = g_menu_sel;
		if (g_menu_sel >= g_menu_top + rows) g_menu_top = g_menu_sel - rows + 1;
		for (int k = g_menu_top; k < count && k < g_menu_top + rows; ++k)
		{
			const Marker &m = g_markers[items[k]];
			if (k == g_menu_sel)
			{
				dl->AddRectFilled({ x0 + 8.f * s, y - 3.f * s }, { x0 + width - 8.f * s, y + row - 5.f * s }, col(200, 170, 100, 0.16f));
				dl->AddRectFilled({ x0 + 8.f * s, y - 3.f * s }, { x0 + 8.f * s + std::max(2.f, 2.f * s), y + row - 5.f * s }, c_line());
			}
			icon(dl, m, x0 + 24.f * s, y + fs * 0.55f, 5.f * s, m.pinned ? 1.f : 0.55f, m.pinned, false);
			const bool absent = g_npc_seen_any && items[k] < int(g_npc_here.size()) && g_npc_here[items[k]] == 0;
			text(dl, fs, x0 + 40.f * s, y, m.pinned ? c_gold(1) : absent ? col(150, 145, 135, 0.7f) : c_text(), m.name.c_str());
			{
				const ImVec2 ts = text_size(fs, m.name.c_str());
				float tx = x0 + 46.f * s + ts.x;
				if (m.pinned) { text(dl, fs * 0.8f, tx, y + fs * 0.1f, c_gold(0.9f), "pinned"); tx += text_size(fs * 0.8f, "pinned").x + 6.f * s; }
				if (absent) text(dl, fs * 0.8f, tx, y + fs * 0.1f, col(150, 145, 135, 0.8f), "(not here)");
			}
			if (hp)
			{
				const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
				char d[32]; std::snprintf(d, sizeof(d), "%.0f m", std::sqrt(dx * dx + dy * dy + dz * dz));
				const ImVec2 ts = text_size(fs, d);
				text(dl, fs, x0 + width - ts.x - 22.f * s, y, c_dim(0.9f), d);
			}
			y += row;
		}
		if (two_hint_lines)
		{
			text(dl, fs * 0.85f, x0 + 18.f * s, y0 + height - row * 1.9f, c_dim(0.8f), hint1);
			text(dl, fs * 0.85f, x0 + 18.f * s, y0 + height - row * 1.1f, c_dim(0.8f), hint2);
		}
		else text(dl, fs * 0.85f, x0 + 18.f * s, y0 + height - row * 1.1f, c_dim(0.8f), hint);
	}

	// ---------- ReShade callbacks ----------

	void load_settings(reshade::api::effect_runtime *rt)
	{
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowBar", g_show_bar);
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowTestInfo", g_show_debug);
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowObjectives", g_show_objectives);
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowCharacter", g_show_character);
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowFarGrey", g_show_far_grey);
		reshade::get_config_value(rt, "FirekeeperCompass", "HideInMenus", g_hide_in_menus);
		reshade::get_config_value(rt, "FirekeeperCompass", "MarkerRange", g_max_distance);
		reshade::get_config_value(rt, "FirekeeperCompass", "BossRange", g_boss_range);
		reshade::get_config_value(rt, "FirekeeperCompass", "MaxMarkersTotal", g_max_markers);
		reshade::get_config_value(rt, "FirekeeperCompass", "MaxPerKind", g_max_per_kind);
		reshade::get_config_value(rt, "FirekeeperCompass", "ItemRange", g_item_range);
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowMinimap", g_show_minimap);
		reshade::get_config_value(rt, "FirekeeperCompass", "ShowRoute", g_show_route);
		reshade::get_config_value(rt, "FirekeeperCompass", "MinimapNorthUp", g_minimap_north_up);
		reshade::get_config_value(rt, "FirekeeperCompass", "MinimapRange", g_minimap_range);
		reshade::get_config_value(rt, "FirekeeperCompass", "MinimapOpacity", g_minimap_alpha);
		reshade::get_config_value(rt, "FirekeeperCompass", "MinimapSize", g_minimap_size);
		for (Kind &k : g_kinds) reshade::get_config_value(rt, "FirekeeperCompass", (std::string("Show_") + k.id).c_str(), k.shown);
	}

	void save_settings(reshade::api::effect_runtime *rt)
	{
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowBar", g_show_bar);
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowTestInfo", g_show_debug);
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowObjectives", g_show_objectives);
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowCharacter", g_show_character);
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowFarGrey", g_show_far_grey);
		reshade::set_config_value(rt, "FirekeeperCompass", "HideInMenus", g_hide_in_menus);
		reshade::set_config_value(rt, "FirekeeperCompass", "MarkerRange", g_max_distance);
		reshade::set_config_value(rt, "FirekeeperCompass", "BossRange", g_boss_range);
		reshade::set_config_value(rt, "FirekeeperCompass", "MaxMarkersTotal", g_max_markers);
		reshade::set_config_value(rt, "FirekeeperCompass", "MaxPerKind", g_max_per_kind);
		reshade::set_config_value(rt, "FirekeeperCompass", "ItemRange", g_item_range);
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowMinimap", g_show_minimap);
		reshade::set_config_value(rt, "FirekeeperCompass", "ShowRoute", g_show_route);
		reshade::set_config_value(rt, "FirekeeperCompass", "MinimapNorthUp", g_minimap_north_up);
		reshade::set_config_value(rt, "FirekeeperCompass", "MinimapRange", g_minimap_range);
		reshade::set_config_value(rt, "FirekeeperCompass", "MinimapOpacity", g_minimap_alpha);
		reshade::set_config_value(rt, "FirekeeperCompass", "MinimapSize", g_minimap_size);
		for (Kind &k : g_kinds) reshade::set_config_value(rt, "FirekeeperCompass", (std::string("Show_") + k.id).c_str(), k.shown);
	}

	void on_overlay(reshade::api::effect_runtime *rt)
	{
		g_rt = rt;
		fonts::update(rt, g_self, ImGui::GetIO().DisplaySize.y);
		if (!g_started)
		{
			wchar_t path[MAX_PATH];
			GetModuleFileNameW(g_self, path, MAX_PATH);
			std::wstring p(path);
			g_base_path = p.substr(0, p.find_last_of(L"\\/") + 1) + L"FirekeeperCompass";
			probe::start(g_base_path + L".log");
			input::install();
			load_settings(rt);
			load_files();
			character::start(g_base_path);
			g_started = true;
		}
		// Only in game (a character loaded, not at the title or a loading screen), and not while a game menu
		// is open. The pin list itself stays usable whenever a character is loaded.
		const ProbeView v = probe::view();
		const bool hidden = !v.in_game || (g_hide_in_menus && v.menu_open && !g_menu);
		if (!v.in_game) g_npc_here.assign(g_markers.size(), -1); // a load: who stands where may change
		else
		{
			static double next_npc_check = 0;
			if (ImGui::GetTime() >= next_npc_check) { update_npc_presence(); next_npc_check = ImGui::GetTime() + 1.0; }
		}
		if (!hidden)
		{
			update_route();
			if (g_show_bar) draw_compass(v);
			draw_minimap(v);
			draw_objectives();
		}
		if (v.in_game || g_menu) draw_menu();
		if (g_menu && v.in_game) draw_character(170.f * ImGui::GetIO().DisplaySize.y / 1080.f); // = the pin list's top
		else input::take_pressed(); // drop presses made while not in game
	}

	void on_settings(reshade::api::effect_runtime *rt)
	{
		bool changed = false;
		changed |= ImGui::Checkbox("Show compass bar", &g_show_bar);
		changed |= ImGui::Checkbox("Show objectives list (top right)", &g_show_objectives);
		changed |= ImGui::Checkbox("Show the character window next to the Atlas (name, area, equip load, effects)", &g_show_character);
		ImGui::TextUnformatted("Marker kinds on the compass (pinned ones always show):");
		for (Kind &k : g_kinds) changed |= ImGui::Checkbox(k.label, &k.shown);
		changed |= ImGui::SliderFloat("Marker range (m)", &g_max_distance, 30.f, 1000.f, "%.0f", 0);
		changed |= ImGui::SliderInt("Most markers shown (in all)", &g_max_markers, 1, 20, "%d", 0);
		changed |= ImGui::SliderInt("Most markers of one kind", &g_max_per_kind, 1, 10, "%d", 0);
		changed |= ImGui::SliderFloat("Item range (m)", &g_item_range, 10.f, 200.f, "%.0f", 0);
		changed |= ImGui::SliderFloat("Boss and fog gate range (m)", &g_boss_range, 10.f, 300.f, "%.0f", 0);
		changed |= ImGui::Checkbox("Show farther markers as small grey icons", &g_show_far_grey);
		changed |= ImGui::Checkbox("Show minimap (bottom right)", &g_show_minimap);
		changed |= ImGui::Checkbox("Minimap: north up (off = turns with the camera)", &g_minimap_north_up);
		changed |= ImGui::Checkbox("Show the route to the first pinned objective (minimap line, compass chevron)", &g_show_route);
		changed |= ImGui::SliderFloat("Minimap range (m)", &g_minimap_range, 20.f, 100.f, "%.0f", 0);
		changed |= ImGui::SliderFloat("Minimap size", &g_minimap_size, 0.5f, 2.f, "%.2f", 0);
		changed |= ImGui::SliderFloat("Minimap opacity", &g_minimap_alpha, 0.2f, 1.f, "%.2f", 0);
		changed |= ImGui::Checkbox("Hide while a game menu is open", &g_hide_in_menus);
		changed |= ImGui::Checkbox("Show test info under the bar", &g_show_debug);
		if (changed) save_settings(rt);
		if (ImGui::Button("Open the Atlas (same as Back or F7)", ImVec2(0, 0))) set_menu(true);
		if (ImGui::Button("Mark position in the log (same as F8)", ImVec2(0, 0))) probe::request_mark();
		ImGui::Separator();
		for (const std::string &l : probe::debug_lines()) ImGui::TextUnformatted(l.c_str());
		ImGui::Text("Controller hook: %s", input::installed() ? "installed (Back opens the Atlas)" : "not installed (use F7)");
	}
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	switch (reason)
	{
	case DLL_PROCESS_ATTACH:
		g_self = module;
		if (!reshade::register_addon(module))
			return FALSE;
		reshade::register_event<reshade::addon_event::reshade_overlay>(on_overlay);
		reshade::register_event<reshade::addon_event::destroy_effect_runtime>(fonts::release);
		reshade::register_overlay(nullptr, on_settings);
		break;
	case DLL_PROCESS_DETACH:
		probe::stop();
		character::stop();
		reshade::unregister_addon(module);
		break;
	}
	return TRUE;
}
