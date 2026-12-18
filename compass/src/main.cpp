// Firekeeper Compass: a compass bar for Dark Souls Remastered, as a ReShade add-on.
// Test build 1: the bar turns with the camera; markers come in test build 2.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>
#include <cmath>
#include <cstdio>
#include <string>
#include "probe.hpp"

extern "C" __declspec(dllexport) const char *NAME = "Firekeeper Compass";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Compass bar for Dark Souls Remastered (test build 1: finds position, camera and area; logs to FirekeeperCompass.log).";

namespace
{
	HMODULE g_self = nullptr;
	bool g_started = false;
	bool g_show_bar = true, g_show_debug = true;

	float wrap180(float a) { a = std::fmod(a + 180.f, 360.f); if (a < 0) a += 360.f; return a - 180.f; }

	ImU32 col(int r, int g, int b, float a) { return IM_COL32(r, g, b, int(a * 255.f)); }

	// Text size at font size fs (ReShade exposes CalcTextSize at the current size only).
	ImVec2 text_size(float fs, const char *t)
	{
		const ImVec2 v = ImGui::CalcTextSize(t, nullptr, false, -1.f);
		const float k = fs / ImGui::GetFontSize();
		return { v.x * k, v.y * k };
	}

	void draw_compass(const ProbeView &v)
	{
		ImGuiIO &io = ImGui::GetIO();
		ImDrawList *dl = ImGui::GetForegroundDrawList(nullptr);
		const float s = io.DisplaySize.y / 1080.f;
		const float w = io.DisplaySize.x * 0.38f, h = 30.f * s;
		const float cx = io.DisplaySize.x * 0.5f, top = 28.f * s, mid = top + h * 0.5f;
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
			g_started = true;
		}
		if (g_show_bar)
			draw_compass(probe::view());
	}

	void on_settings(reshade::api::effect_runtime *)
	{
		ImGui::Checkbox("Show compass bar", &g_show_bar);
		ImGui::Checkbox("Show test info under the bar", &g_show_debug);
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
