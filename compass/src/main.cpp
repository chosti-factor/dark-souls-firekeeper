// Firekeeper Compass: a compass bar for Dark Souls Remastered, as a ReShade add-on.
// Test build 1b: the bar turns with the camera and shows bonfires from FirekeeperCompass-markers.tsv
// (written by Firekeeper from the game's map files: python -m firekeeper.compass "<game folder>").
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "probe.hpp"

extern "C" __declspec(dllexport) const char *NAME = "Firekeeper Compass";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Compass bar for Dark Souls Remastered (test build 1b: bonfire markers; logs to FirekeeperCompass.log).";

namespace
{
	HMODULE g_self = nullptr;
	bool g_started = false;
	bool g_show_bar = true, g_show_debug = true, g_show_markers = true;
	float g_max_distance = 120.f; // metres (game units); farther bonfires are hidden
	int g_max_markers = 5;        // at most this many, nearest first
	bool g_show_far_grey = false; // show farther ones as small grey icons

	struct Marker { std::string kind, name, map; Vec3 pos; };
	std::vector<Marker> g_markers;

	void load_markers(const std::wstring &path)
	{
		std::ifstream in(path);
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
		char msg[128]; std::snprintf(msg, sizeof(msg), "Loaded %zu markers", g_markers.size());
		probe::note(msg);
	}

	float wrap180(float a) { a = std::fmod(a + 180.f, 360.f); if (a < 0) a += 360.f; return a - 180.f; }

	ImU32 col(int r, int g, int b, float a) { return IM_COL32(r, g, b, int(a * 255.f)); }

	// Text size at font size fs (ReShade exposes CalcTextSize at the current size only).
	ImVec2 text_size(float fs, const char *t)
	{
		const ImVec2 v = ImGui::CalcTextSize(t, nullptr, false, -1.f);
		const float k = fs / ImGui::GetFontSize();
		return { v.x * k, v.y * k };
	}

	// Up/down arrow: a small filled triangle.
	void arrow(ImDrawList *dl, float x, float y, float size, bool up, ImU32 c)
	{
		if (up) dl->AddTriangleFilled({ x - size, y + size * 0.6f }, { x + size, y + size * 0.6f }, { x, y - size * 0.6f }, c);
		else dl->AddTriangleFilled({ x - size, y - size * 0.6f }, { x + size, y - size * 0.6f }, { x, y + size * 0.6f }, c);
	}

	void draw_markers(ImDrawList *dl, float cx, float w, float span, float top, float h, float s, float heading, ImFont *font, float fs)
	{
		Vec3 p;
		if (!g_show_markers || !probe::live_position(p)) return;
		const float mid = top + h * 0.5f;
		int focus = -1; float focus_r = 6.f;
		struct Shown { int i; float r, dist, dy; };
		std::vector<Shown> shown;
		for (int i = 0; i < int(g_markers.size()); ++i)
		{
			const Marker &m = g_markers[i];
			const float dx = m.pos.x - p.x, dz = m.pos.z - p.z, dy = m.pos.y - p.y;
			const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
			const bool is_far = dist > g_max_distance;
			if ((is_far && !g_show_far_grey) || dist < 1.5f) continue;
			const float r = wrap180(std::atan2(dx, dz) * 57.29578f - heading);
			if (std::fabs(r) > span * 0.5f) continue;
			shown.push_back({ i, r, dist, dy });
			if (std::fabs(r) < focus_r) { focus_r = std::fabs(r); focus = int(shown.size()) - 1; }
		}
		// Nearest first, at most g_max_markers in range; the focus is picked among those.
		std::sort(shown.begin(), shown.end(), [](const Shown &a, const Shown &b) { return a.dist < b.dist; });
		int in_range = 0;
		std::vector<Shown> kept;
		for (const Shown &m : shown)
			if (m.dist > g_max_distance || in_range++ < g_max_markers) kept.push_back(m);
		shown.swap(kept);
		focus = -1; focus_r = 6.f;
		for (int k = 0; k < int(shown.size()); ++k)
			if (shown[k].dist <= g_max_distance && std::fabs(shown[k].r) < focus_r) { focus_r = std::fabs(shown[k].r); focus = k; }
		for (int k = int(shown.size()) - 1; k >= 0; --k) // farthest first, so near ones draw on top
		{
			const Shown &m = shown[k];
			const float x = cx + m.r / (span * 0.5f) * (w * 0.5f);
			const float a = std::min(1.f, (1.f - std::fabs(m.r) / (span * 0.5f)) * 2.5f) * (k == focus ? 1.f : 0.85f);
			const bool is_far = m.dist > g_max_distance;
			// Size grows as you get closer: 1x at the edge of the range, 2x within 10 m.
			const float near_k = is_far ? 0.6f : 1.f + std::clamp((g_max_distance - m.dist) / std::max(1.f, g_max_distance - 10.f), 0.f, 1.f);
			const float sz = 9.f * near_k * (k == focus ? 1.15f : 1.f) * s;
			const ImU32 outer = is_far ? col(150, 150, 150, a * 0.5f) : col(255, 150, 40, a);
			const ImU32 inner = is_far ? col(200, 200, 200, a * 0.5f) : col(255, 230, 150, a);
			dl->AddQuadFilled({ x, mid - sz * 1.4f - 1.5f * s }, { x + sz * 0.8f + 1.5f * s, mid }, { x, mid + sz + 1.5f * s }, { x - sz * 0.8f - 1.5f * s, mid }, col(0, 0, 0, a * 0.6f));
			// Bonfire icon: an orange flame-like diamond.
			dl->AddQuadFilled({ x, mid - sz * 1.4f }, { x + sz * 0.8f, mid }, { x, mid + sz }, { x - sz * 0.8f, mid }, outer);
			dl->AddQuadFilled({ x, mid - sz * 0.6f }, { x + sz * 0.35f, mid + sz * 0.1f }, { x, mid + sz * 0.6f }, { x - sz * 0.35f, mid + sz * 0.1f }, inner);
			if (!is_far && m.dy > 3.f) arrow(dl, x + sz * 1.5f, mid - sz * 0.7f, 0.55f * sz, true, col(245, 235, 210, a));
			else if (!is_far && m.dy < -3.f) arrow(dl, x + sz * 1.5f, mid + sz * 0.7f, 0.55f * sz, false, col(245, 235, 210, a));
		}
		if (focus >= 0)
		{
			const Shown &m = shown[focus];
			char line[200];
			if (std::fabs(m.dy) > 3.f)
				std::snprintf(line, sizeof(line), "%s   %.0f m   %.0f m %s", g_markers[m.i].name.c_str(), m.dist, std::fabs(m.dy), m.dy > 0 ? "above" : "below");
			else
				std::snprintf(line, sizeof(line), "%s   %.0f m", g_markers[m.i].name.c_str(), m.dist);
			const ImVec2 ts = text_size(fs, line);
			const float ty = top - ts.y - 4.f * s;
			dl->AddText(font, fs, { cx - ts.x * 0.5f, ty }, col(245, 235, 210, 0.95f), line);
			if (std::fabs(m.dy) > 3.f) arrow(dl, cx + ts.x * 0.5f + 9.f * s, ty + ts.y * 0.5f, 4.f * s, m.dy > 0, col(245, 235, 210, 0.95f));
		}
	}

	void draw_compass(const ProbeView &v)
	{
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		const float s = io.DisplaySize.y / 1080.f;
		const float w = io.DisplaySize.x * 0.38f, h = 36.f * s;
		const float cx = io.DisplaySize.x * 0.5f, top = 44.f * s, mid = top + h * 0.5f;
		const float left = cx - w * 0.5f, right = cx + w * 0.5f;
		const float span = 180.f; // degrees visible across the bar

		// Band: dark, fading out at both ends.
		const float fade = w * 0.18f;
		dl->AddRectFilledMultiColor({ left, top }, { left + fade, top + h }, col(0, 0, 0, 0), col(0, 0, 0, 0.45f), col(0, 0, 0, 0.45f), col(0, 0, 0, 0));
		dl->AddRectFilled({ left + fade, top }, { right - fade, top + h }, col(0, 0, 0, 0.45f));
		dl->AddRectFilledMultiColor({ right - fade, top }, { right, top + h }, col(0, 0, 0, 0.45f), col(0, 0, 0, 0), col(0, 0, 0, 0), col(0, 0, 0, 0.45f));

		float heading = 0;
		const bool have = v.have_heading && probe::heading_from(v.camera_matrix, v.camera_variant, heading);
		ImFont *font = ImGui::GetFont();
		const float big = 20.f * s, small = 14.f * s;

		if (have)
		{
			for (int deg = 0; deg < 360; deg += 15)
			{
				const float r = wrap180(float(deg) - heading);
				if (std::fabs(r) > span * 0.5f) continue;
				const float x = cx + r / (span * 0.5f) * (w * 0.5f);
				const float edge = 1.f - std::fabs(r) / (span * 0.5f); // fade towards the ends
				const float a = std::min(1.f, edge * 2.5f);
				const char *label = deg == 0 ? "N" : deg == 90 ? "E" : deg == 180 ? "S" : deg == 270 ? "W" :
					deg == 45 ? "NE" : deg == 135 ? "SE" : deg == 225 ? "SW" : deg == 315 ? "NW" : nullptr;
				if (label)
				{
					const bool cardinal = deg % 90 == 0;
					const float fs = cardinal ? big : small;
					const ImVec2 ts = text_size(fs, label);
					dl->AddText(font, fs, { x - ts.x * 0.5f, mid - ts.y * 0.5f }, cardinal ? col(235, 225, 200, a) : col(200, 190, 170, a * 0.85f), label);
				}
				else
					dl->AddLine({ x, mid - 4.f * s }, { x, mid + 4.f * s }, col(200, 190, 170, a * 0.7f), 1.5f * s);
			}
			draw_markers(dl, cx, w, span, top, h, s, heading, font, small * 1.15f);
			// Centre notch.
			dl->AddTriangleFilled({ cx - 5.f * s, top + h + 6.f * s }, { cx + 5.f * s, top + h + 6.f * s }, { cx, top + h }, col(235, 225, 200, 0.9f));
		}
		else
		{
			const char *msg = "Compass: searching...";
			const ImVec2 ts = text_size(small, msg);
			dl->AddText(font, small, { cx - ts.x * 0.5f, mid - ts.y * 0.5f }, col(200, 190, 170, 0.8f), msg);
		}

		if (g_show_debug)
		{
			char line[256];
			std::snprintf(line, sizeof(line), "%s   heading %.0f%s", v.status.c_str(), have ? heading : 0.f, v.variant_confirmed ? "" : " (unconfirmed)");
			dl->AddText(font, small, { left + fade, top + h + 10.f * s }, col(220, 220, 220, 0.75f), line);
			if (v.have_position)
			{
				std::snprintf(line, sizeof(line), "x %.1f  y %.1f  z %.1f", v.position.x, v.position.y, v.position.z);
				dl->AddText(font, small, { left + fade, top + h + 10.f * s + small * 1.2f }, col(220, 220, 220, 0.75f), line);
			}
		}
		if (v.marks && ImGui::GetTime() >= 0)
		{
			static int shown = 0; static double until = 0;
			if (v.marks != shown) { shown = v.marks; until = ImGui::GetTime() + 2.0; }
			if (ImGui::GetTime() < until)
			{
				char line[64]; std::snprintf(line, sizeof(line), "Marked %d", v.marks);
				const ImVec2 ts = text_size(big, line);
				dl->AddText(font, big, { cx - ts.x * 0.5f, top + h + 40.f * s }, col(255, 220, 120, 1.f), line);
			}
		}
	}

	void on_overlay(reshade::api::effect_runtime *)
	{
		if (!g_started)
		{
			wchar_t path[MAX_PATH];
			GetModuleFileNameW(g_self, path, MAX_PATH);
			std::wstring p(path);
			p = p.substr(0, p.find_last_of(L"\\/") + 1) + L"FirekeeperCompass.log";
			probe::start(p);
			load_markers(p.substr(0, p.size() - 4) + L"-markers.tsv");
			g_started = true;
		}
		if (g_show_bar)
			draw_compass(probe::view());
	}

	void on_settings(reshade::api::effect_runtime *)
	{
		ImGui::Checkbox("Show compass bar", &g_show_bar);
		ImGui::Checkbox("Show test info under the bar", &g_show_debug);
		ImGui::Checkbox("Show bonfire markers", &g_show_markers);
		ImGui::SliderFloat("Marker range (m)", &g_max_distance, 30.f, 1000.f, "%.0f", 0);
		ImGui::SliderInt("Most markers shown", &g_max_markers, 1, 15, "%d", 0);
		ImGui::Checkbox("Show farther bonfires as small grey icons", &g_show_far_grey);
		if (ImGui::Button("Mark now (same as F8 or L3+R3)"))
			probe::request_mark();
		ImGui::Separator();
		for (const std::string &l : probe::debug_lines())
			ImGui::TextUnformatted(l.c_str());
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
		reshade::unregister_addon(module);
		break;
	}
	return TRUE;
}
