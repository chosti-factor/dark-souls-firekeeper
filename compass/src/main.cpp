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
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include <unordered_map>
#include "character.hpp"
#include "input.hpp"
#include "probe.hpp"

extern "C" __declspec(dllexport) const char *NAME = "Firekeeper Compass";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Compass bar with bonfire markers and pinned objectives for Dark Souls Remastered. Back (controller) or F7 opens the pin list.";

namespace
{
	HMODULE g_self = nullptr;
	reshade::api::effect_runtime *g_rt = nullptr; // for saving settings changed from the pin list
	void save_settings(reshade::api::effect_runtime *rt);
	bool g_started = false;
	std::wstring g_base_path; // ...\FirekeeperCompass

	// Settings (saved in ReShade.ini, section [FirekeeperCompass]).
	bool g_show_bar = true, g_show_debug = false, g_show_objectives = true, g_show_far_grey = false, g_hide_in_menus = true, g_show_character = true;
	float g_max_distance = 100.f; // user: 100 m (was 120)
	float g_boss_range = 50.f;    // user: bosses (and fog gates, same kind) within 50 m
	int g_max_markers = 6, g_max_per_kind = 2; // total on the bar, and per kind
	float g_item_range = 40.f; // items are many: shown only this close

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
			input::installed() ? "installed (Back opens the pin list)" : "NOT installed (use F7)");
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

	ImVec2 text_size(float fs, const char *t)
	{
		const ImVec2 v = ImGui::CalcTextSize(t, nullptr, false, -1.f);
		const float k = fs / ImGui::GetFontSize();
		return { v.x * k, v.y * k };
	}

	void text(ImDrawList *dl, float fs, float x, float y, ImU32 c, const char *t, bool shadow = true)
	{
		if (shadow) dl->AddText(ImGui::GetFont(), fs, { x + 1, y + 1 }, col(0, 0, 0, ((c >> 24) & 0xFF) / 255.f * 0.8f), t);
		dl->AddText(ImGui::GetFont(), fs, { x, y }, c, t);
	}

	void arrow(ImDrawList *dl, float x, float y, float size, bool up, ImU32 c)
	{
		if (up) dl->AddTriangleFilled({ x - size, y + size * 0.6f }, { x + size, y + size * 0.6f }, { x, y - size * 0.6f }, c);
		else dl->AddTriangleFilled({ x - size, y - size * 0.6f }, { x + size, y - size * 0.6f }, { x, y + size * 0.6f }, c);
	}

	// A flame: a teardrop with a pointed tip, centred on (x, y); size = bulb radius.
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
			dl->AddConvexPolyFilled(pts, 24, c, 0);
		};
		shape(size + 1.5f, 0.f, outline);
		shape(size, 0.f, outer);
		shape(size * 0.5f, size * 0.25f, inner);
	}

	// One icon per marker kind. Fog gates are "boss" markers whose name starts with "Fog gate".
	// main = the kind's colour (gold when pinned), grey for far markers.
	void icon(ImDrawList *dl, const Marker &m, float x, float y, float sz, float a, bool pinned, bool grey)
	{
		const ImU32 outline = col(0, 0, 0, a * 0.6f);
		auto pick = [&](int r, int g, int b) { return grey ? col(150, 150, 150, a * 0.5f) : pinned ? col(255, 210, 80, a) : col(r, g, b, a); };
		const std::string &k = m.kind;
		if (k == "bonfire")
			flame(dl, x, y - 1.f, sz, pick(255, 140, 30), grey ? col(210, 210, 210, a * 0.5f) : col(255, 240, 180, a), outline);
		else if (k == "boss" && m.name.rfind("Fog gate", 0) == 0)
		{
			// a doorway filled with white mist
			const ImU32 c = pick(225, 230, 240);
			dl->AddRectFilled({ x - sz * 0.95f, y - sz * 0.6f }, { x + sz * 0.95f, y + sz * 1.1f }, outline, sz * 0.9f, ImDrawFlags_RoundCornersTop);
			dl->AddRectFilled({ x - sz * 0.8f, y - sz * 0.45f }, { x + sz * 0.8f, y + sz * 1.0f }, c, sz * 0.8f, ImDrawFlags_RoundCornersTop);
			dl->AddRectFilled({ x - sz * 0.45f, y - sz * 0.1f }, { x + sz * 0.45f, y + sz * 1.0f }, col(255, 255, 255, a * 0.85f), sz * 0.45f, ImDrawFlags_RoundCornersTop);
		}
		else if (k == "boss")
		{
			// a horned skull: round head, two horns, dark eyes
			const ImU32 c = pick(220, 60, 50);
			dl->AddTriangleFilled({ x - sz * 0.9f, y - sz * 0.2f }, { x - sz * 0.4f, y - sz * 0.6f }, { x - sz * 1.2f, y - sz * 1.4f }, c);
			dl->AddTriangleFilled({ x + sz * 0.9f, y - sz * 0.2f }, { x + sz * 0.4f, y - sz * 0.6f }, { x + sz * 1.2f, y - sz * 1.4f }, c);
			dl->AddCircleFilled({ x, y }, sz * 0.95f + 1.5f, outline);
			dl->AddCircleFilled({ x, y }, sz * 0.95f, c);
			dl->AddCircleFilled({ x - sz * 0.35f, y - sz * 0.05f }, sz * 0.22f, col(20, 10, 10, a));
			dl->AddCircleFilled({ x + sz * 0.35f, y - sz * 0.05f }, sz * 0.22f, col(20, 10, 10, a));
		}
		else if (k == "npc")
		{
			// a person: head and shoulders
			const ImU32 c = pick(110, 170, 255);
			dl->AddCircleFilled({ x, y - sz * 0.45f }, sz * 0.5f + 1.5f, outline);
			dl->AddCircleFilled({ x, y - sz * 0.45f }, sz * 0.5f, c);
			dl->AddRectFilled({ x - sz * 0.95f, y + sz * 0.15f }, { x + sz * 0.95f, y + sz * 1.0f }, outline, sz * 0.6f, ImDrawFlags_RoundCornersTop);
			dl->AddRectFilled({ x - sz * 0.8f, y + sz * 0.25f }, { x + sz * 0.8f, y + sz * 0.95f }, c, sz * 0.5f, ImDrawFlags_RoundCornersTop);
		}
		else if (k == "merchant")
		{
			// a coin: copper disc with a darker ring
			const ImU32 c = pick(225, 150, 70);
			dl->AddCircleFilled({ x, y }, sz * 0.85f + 1.5f, outline);
			dl->AddCircleFilled({ x, y }, sz * 0.85f, c);
			dl->AddCircle({ x, y }, sz * 0.55f, grey ? col(110, 110, 110, a * 0.5f) : col(120, 70, 25, a), 0, 1.6f);
		}
		else if (k == "item")
		{
			// a glowing pickup, like the game's item sparkle
			const ImU32 c = pick(255, 245, 200);
			dl->AddCircleFilled({ x, y }, sz * 0.95f, grey ? col(150, 150, 150, a * 0.2f) : col(255, 240, 170, a * 0.25f));
			dl->AddCircleFilled({ x, y }, sz * 0.5f + 1.5f, outline);
			dl->AddCircleFilled({ x, y }, sz * 0.5f, c);
		}
		else if (k == "entrance")
		{
			// an arrow into a doorway
			const ImU32 c = pick(120, 210, 120);
			dl->AddRect({ x - sz * 0.8f, y - sz * 0.9f }, { x + sz * 0.8f, y + sz * 0.9f }, outline, 0, 0, 4.f);
			dl->AddRect({ x - sz * 0.8f, y - sz * 0.9f }, { x + sz * 0.8f, y + sz * 0.9f }, c, 0, 0, 2.f);
			dl->AddTriangleFilled({ x - sz * 0.35f, y - sz * 0.5f }, { x - sz * 0.35f, y + sz * 0.5f }, { x + sz * 0.45f, y }, c);
		}
		else // quest objectives and anything new
			dl->AddCircleFilled({ x, y }, sz * 0.7f, pick(255, 210, 80));
	}

	// ---------- compass ----------

	struct Shown { int i; float r, dist, dy; bool in_view; };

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
		dl->AddRectFilledMultiColor({ left, top }, { left + fade, top + h }, col(0, 0, 0, 0), col(0, 0, 0, 0.45f), col(0, 0, 0, 0.45f), col(0, 0, 0, 0));
		dl->AddRectFilled({ left + fade, top }, { right - fade, top + h }, col(0, 0, 0, 0.45f));
		dl->AddRectFilledMultiColor({ right - fade, top }, { right, top + h }, col(0, 0, 0, 0.45f), col(0, 0, 0, 0), col(0, 0, 0, 0), col(0, 0, 0, 0.45f));

		float heading = 0;
		if (!(v.have_heading && probe::heading_from(v.camera_matrix, v.camera_variant, heading)))
		{
			const char *msg = "Compass: searching...";
			const ImVec2 ts = text_size(small, msg);
			text(dl, small, cx - ts.x * 0.5f, mid - ts.y * 0.5f, col(200, 190, 170, 0.8f), msg);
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
				const ImVec2 ts = text_size(fs, label);
				text(dl, fs, x - ts.x * 0.5f, mid - ts.y * 0.5f, cardinal ? col(235, 225, 200, a) : col(200, 190, 170, a * 0.85f), label, false);
			}
			else
				dl->AddLine({ x, mid - 4.f * s }, { x, mid + 4.f * s }, col(200, 190, 170, a * 0.7f), 1.5f * s);
		}

		Vec3 p;
		if (probe::live_position(p))
		{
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
				if (!m.pinned && (m.kind == "npc" || m.kind == "merchant"))
				{
					bool there = false;
					for (size_t k = 0; k + 2 < live.xyz.size() && !there; k += 3)
					{
						const float ex = live.xyz[k] - m.pos.x, ey = live.xyz[k + 1] - m.pos.y, ez = live.xyz[k + 2] - m.pos.z;
						there = ex * ex + ey * ey + ez * ez < 25.f;
					}
					if (!there) continue;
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
				if (pinned) dl->AddCircle({ x, mid }, sz * 2.f, col(255, 210, 80, a * 0.8f), 0, 1.5f * s);
				if (!m.in_view) // behind you: a pointer at the bar's end, the way to turn
				{
					const float d = m.r > 0 ? 1.f : -1.f;
					dl->AddTriangleFilled({ x + d * sz * 2.0f, mid - sz * 0.7f }, { x + d * sz * 2.0f, mid + sz * 0.7f }, { x + d * sz * 3.0f, mid }, col(255, 210, 80, a));
				}
				if (!grey && m.dy > 3.f) arrow(dl, x + sz * 1.5f, mid - sz * 1.0f, 0.6f * sz, true, col(245, 235, 210, a));
				else if (!grey && m.dy < -3.f) arrow(dl, x + sz * 1.5f, mid + sz * 0.9f, 0.6f * sz, false, col(245, 235, 210, a));
			}
			if (focus >= 0)
			{
				const Shown &m = shown[focus];
				char line[200];
				if (std::fabs(m.dy) > 3.f)
					std::snprintf(line, sizeof(line), "%s   %.0f m   %.0f m %s", g_markers[m.i].name.c_str(), m.dist, std::fabs(m.dy), m.dy > 0 ? "above" : "below");
				else
					std::snprintf(line, sizeof(line), "%s   %.0f m", g_markers[m.i].name.c_str(), m.dist);
				const float fs = small * 1.1f;
				const ImVec2 ts = text_size(fs, line);
				const float ty = top - ts.y - 6.f * s;
				text(dl, fs, cx - ts.x * 0.5f, ty, col(245, 235, 210, 0.95f), line);
				if (std::fabs(m.dy) > 3.f) arrow(dl, cx + ts.x * 0.5f + 10.f * s, ty + ts.y * 0.5f, 4.5f * s, m.dy > 0, col(245, 235, 210, 0.95f));
			}
		}

		dl->AddTriangleFilled({ cx - 5.f * s, top + h + 6.f * s }, { cx + 5.f * s, top + h + 6.f * s }, { cx, top + h }, col(235, 225, 200, 0.9f));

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
		const float s = io.DisplaySize.y / 1080.f, fs = 17.f * s, row = fs * 1.45f;
		const float width = 380.f * s, x1 = io.DisplaySize.x - 40.f * s, x0 = x1 - width;
		float y = 120.f * s;
		const float bottom = y + row * (1.3f + float(g_pin_order.size()));
		dl->AddRectFilledMultiColor({ x0 - 20.f * s, y - 8.f * s }, { x1 + 10.f * s, bottom }, col(0, 0, 0, 0), col(0, 0, 0, 0.45f), col(0, 0, 0, 0.45f), col(0, 0, 0, 0));
		text(dl, fs * 1.1f, x0, y, col(235, 225, 200, 0.95f), "Objectives");
		y += row * 1.3f;
		for (int i : g_pin_order)
		{
			const Marker &m = g_markers[i];
			icon(dl, m, x0 + 7.f * s, y + fs * 0.55f, 5.f * s, 1.f, false, false);
			text(dl, fs, x0 + 20.f * s, y, col(240, 232, 215, 0.95f), m.name.c_str());
			if (hp)
			{
				const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
				char d[32]; std::snprintf(d, sizeof(d), "%.0f m", std::sqrt(dx * dx + dy * dy + dz * dz));
				const ImVec2 ts = text_size(fs, d);
				text(dl, fs, x1 - ts.x - 16.f * s, y, col(210, 200, 180, 0.9f), d);
				if (std::fabs(dy) > 3.f) arrow(dl, x1 - 6.f * s, y + fs * 0.55f, 4.5f * s, dy > 0, col(210, 200, 180, 0.9f));
			}
			y += row;
		}
		return y + row * 0.6f;
	}

	// ---------- character panel (top right, under the objectives) ----------

	void draw_character(float y)
	{
		if (!g_show_character) return;
		const character::View c = character::view();
		Vec3 p; const bool hp = probe::live_position(p);
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		const float s = io.DisplaySize.y / 1080.f, fs = 16.f * s, row = fs * 1.4f;
		// Left of the pin list (which is 620 px wide, centred), same style.
		const float width = 380.f * s, x1 = io.DisplaySize.x * 0.5f - 310.f * s - 24.f * s, x0 = x1 - width;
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
		std::string fx;
		for (const std::string &e : c.effects) fx += (fx.empty() ? "" : ", ") + e;
		if (c.have) lines.push_back({ "Effects", fx.empty() ? "none" : fx });
		const std::string title = c.name.empty() ? "Character" : c.name;
		const float bottom = y + row * (1.6f + float(lines.size()));
		dl->AddRectFilled({ x0 - 14.f * s, y - 12.f * s }, { x1, bottom }, col(10, 8, 6, 0.86f), 6.f * s, 0);
		dl->AddRect({ x0 - 14.f * s, y - 12.f * s }, { x1, bottom }, col(200, 170, 110, 0.6f), 6.f * s, 0, 1.5f * s);
		text(dl, fs * 1.1f, x0, y, col(235, 225, 200, 0.95f), title.c_str());
		y += row * 1.3f;
		for (auto &[label, value] : lines)
		{
			text(dl, fs, x0, y, col(200, 190, 170, 0.85f), label.c_str());
			text(dl, fs, x0 + 130.f * s, y, col(240, 232, 215, 0.95f), value.c_str());
			y += row;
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
		const float height = row * (rows + 3.6f);
		dl->AddRectFilled({ x0, y0 }, { x0 + width, y0 + height }, col(10, 8, 6, 0.86f), 6.f * s, 0);
		dl->AddRect({ x0, y0 }, { x0 + width, y0 + height }, col(200, 170, 110, 0.6f), 6.f * s, 0, 1.5f * s);

		char head[96]; std::snprintf(head, sizeof(head), "Pin objectives:  <  %s  >", g_kinds[g_menu_kind].label);
		text(dl, fs * 1.1f, x0 + 18.f * s, y0 + 12.f * s, col(240, 225, 190, 1), head);
		{
			const bool on = g_kinds[g_menu_kind].shown;
			const char *state = on ? "on compass" : "hidden";
			const ImVec2 ts = text_size(fs * 0.9f, state);
			text(dl, fs * 0.9f, x0 + width - ts.x - 22.f * s, y0 + 14.f * s, on ? col(150, 210, 140, 0.95f) : col(200, 120, 100, 0.95f), state);
		}
		float y = y0 + 12.f * s + row * 1.4f;
		if (items.empty())
		{
			text(dl, fs, x0 + 18.f * s, y, col(180, 170, 150, 0.9f), "None yet (coming in a later build)");
			if (std::strcmp(g_kinds[g_menu_kind].id, "quest") == 0)
				text(dl, fs * 0.9f, x0 + 18.f * s, y + row, col(160, 150, 130, 0.9f), "D-pad left / right: other pages (Bonfires, ...)");
		}
		if (g_menu_sel < g_menu_top) g_menu_top = g_menu_sel;
		if (g_menu_sel >= g_menu_top + rows) g_menu_top = g_menu_sel - rows + 1;
		for (int k = g_menu_top; k < count && k < g_menu_top + rows; ++k)
		{
			const Marker &m = g_markers[items[k]];
			if (k == g_menu_sel) dl->AddRectFilled({ x0 + 8.f * s, y - 3.f * s }, { x0 + width - 8.f * s, y + row - 5.f * s }, col(200, 160, 90, 0.28f), 3.f * s, 0);
			icon(dl, m, x0 + 24.f * s, y + fs * 0.55f, 5.f * s, m.pinned ? 1.f : 0.55f, m.pinned, false);
			text(dl, fs, x0 + 40.f * s, y, m.pinned ? col(255, 225, 140, 1) : col(230, 222, 205, 0.95f), m.name.c_str());
			if (m.pinned) { const ImVec2 ts = text_size(fs, m.name.c_str()); text(dl, fs * 0.8f, x0 + 46.f * s + ts.x, y + fs * 0.1f, col(255, 210, 80, 0.9f), "pinned"); }
			if (hp)
			{
				const float dx = m.pos.x - p.x, dy = m.pos.y - p.y, dz = m.pos.z - p.z;
				char d[32]; std::snprintf(d, sizeof(d), "%.0f m", std::sqrt(dx * dx + dy * dy + dz * dz));
				const ImVec2 ts = text_size(fs, d);
				text(dl, fs, x0 + width - ts.x - 22.f * s, y, col(200, 190, 170, 0.9f), d);
			}
			y += row;
		}
		const char *hint = input::installed() ? "A: pin / unpin    Y: show / hide this kind    Left / Right: page    B: close"
			: "Enter: pin / unpin    H: show / hide this kind    Left / Right: page    F7: close";
		text(dl, fs * 0.85f, x0 + 18.f * s, y0 + height - row * 1.1f, col(190, 180, 160, 0.85f), hint);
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
		for (Kind &k : g_kinds) reshade::set_config_value(rt, "FirekeeperCompass", (std::string("Show_") + k.id).c_str(), k.shown);
	}

	void on_overlay(reshade::api::effect_runtime *rt)
	{
		g_rt = rt;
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
		if (!hidden)
		{
			if (g_show_bar) draw_compass(v);
			draw_objectives();
		}
		if (v.in_game || g_menu) draw_menu();
		if (g_menu && v.in_game) draw_character(170.f * ImGui::GetIO().DisplaySize.y / 1080.f);
		else input::take_pressed(); // drop presses made while not in game
	}

	void on_settings(reshade::api::effect_runtime *rt)
	{
		bool changed = false;
		changed |= ImGui::Checkbox("Show compass bar", &g_show_bar);
		changed |= ImGui::Checkbox("Show objectives list (top right)", &g_show_objectives);
		changed |= ImGui::Checkbox("Show character panel next to the pin list (name, area, equip load, effects)", &g_show_character);
		ImGui::TextUnformatted("Marker kinds on the compass (pinned ones always show):");
		for (Kind &k : g_kinds) changed |= ImGui::Checkbox(k.label, &k.shown);
		changed |= ImGui::SliderFloat("Marker range (m)", &g_max_distance, 30.f, 1000.f, "%.0f", 0);
		changed |= ImGui::SliderInt("Most markers shown (in all)", &g_max_markers, 1, 20, "%d", 0);
		changed |= ImGui::SliderInt("Most markers of one kind", &g_max_per_kind, 1, 10, "%d", 0);
		changed |= ImGui::SliderFloat("Item range (m)", &g_item_range, 10.f, 200.f, "%.0f", 0);
		changed |= ImGui::SliderFloat("Boss and fog gate range (m)", &g_boss_range, 10.f, 300.f, "%.0f", 0);
		changed |= ImGui::Checkbox("Show farther markers as small grey icons", &g_show_far_grey);
		changed |= ImGui::Checkbox("Hide while a game menu is open", &g_hide_in_menus);
		changed |= ImGui::Checkbox("Show test info under the bar", &g_show_debug);
		if (changed) save_settings(rt);
		if (ImGui::Button("Open pin list (same as Back or F7)", ImVec2(0, 0))) set_menu(true);
		if (ImGui::Button("Mark position in the log (same as F8)", ImVec2(0, 0))) probe::request_mark();
		ImGui::Separator();
		for (const std::string &l : probe::debug_lines()) ImGui::TextUnformatted(l.c_str());
		ImGui::Text("Controller hook: %s", input::installed() ? "installed (Back opens the pin list)" : "not installed (use F7)");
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
