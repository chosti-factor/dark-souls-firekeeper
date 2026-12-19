// The compass's own fonts: see fonts.hpp.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "fonts.hpp"
#include "probe.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fonts
{
	namespace
	{
		// Baked sizes at 1080p (scaled by screen height / 1080). A request draws from the smallest baked size
		// at least as big (a slight scale down), so every size the compass asks for stays sharp.
		const float kBodySizes[] = { 12.f, 14.5f, 17.f, 20.f, 24.f };
		const float kHeadingSizes[] = { 13.f, 16.f, 19.5f, 24.f };
		// EB Garamond's letters are small for their em size next to ReShade's font: drawn 12 % bigger, as in
		// the mockup (21 px Garamond where the old look had 19 px).
		const float kFaceScale[2] = { 1.12f, 1.0f };
		const wchar_t *kFamily[2] = { L"EB Garamond", L"Cinzel" };
		const int kResource[2] = { 101, 102 }; // fonts.rc
		constexpr int kAtlasW = 2048, kAtlasMaxH = 4096, kPad = 2;

		struct Glyph { float x0, y0, x1, y1; int px, py; float adv; }; // quad offsets from the pen; atlas pixel pos
		struct Baked
		{
			float px = 0, ascent = 0, height = 0;
			std::unordered_map<uint32_t, Glyph> glyphs;
			std::unordered_map<uint32_t, float> kern; // (first << 16 | second) -> pixels
		};
		struct FaceData { bool ok = false; std::vector<Baked> sizes; };

		struct Build
		{
			float screen_h = 0;
			FaceData face[2];
			std::vector<uint32_t> pixels; // RGBA, white with coverage in alpha
			int w = kAtlasW, h = 0;
			std::string log;
		};

		std::atomic<int> g_state{ 0 }; // 0 nothing, 1 building, 2 built (texture to make), 3 ready, -1 failed
		std::thread g_worker;
		Build g_build;
		float g_built_for = 0;
		reshade::api::resource g_tex = { 0 };
		reshade::api::resource_view g_srv = { 0 };
		bool g_logged_fallback = false;

		std::vector<uint32_t> codepoints()
		{
			std::vector<uint32_t> v;
			for (uint32_t c = 32; c < 127; ++c) v.push_back(c);
			for (uint32_t c = 160; c < 256; ++c) v.push_back(c);
			for (uint32_t c : { 0x2013u, 0x2014u, 0x2018u, 0x2019u, 0x201Cu, 0x201Du, 0x2022u, 0x2026u }) v.push_back(c);
			return v;
		}

		// Shelf packer over a growing RGBA buffer.
		struct Packer
		{
			Build &b; int x = kPad, y = kPad, shelf = 0; bool full = false;
			bool place(int gw, int gh, int &ox, int &oy)
			{
				if (x + gw + kPad > b.w) { x = kPad; y += shelf + kPad; shelf = 0; }
				if (y + gh + kPad > kAtlasMaxH) { full = true; return false; }
				ox = x; oy = y; x += gw + kPad; shelf = std::max(shelf, gh);
				const int need = y + shelf + kPad;
				if (need > b.h) { b.h = need; b.pixels.resize(size_t(b.w) * b.h, 0x00FFFFFFu); }
				return true;
			}
		};

		bool bake_face(Build &b, Packer &pk, int which, HMODULE module)
		{
			char line[256];
			HRSRC res = FindResourceW(module, MAKEINTRESOURCEW(kResource[which]), MAKEINTRESOURCEW(10)); // RT_RCDATA
			HGLOBAL mem = res ? LoadResource(module, res) : nullptr;
			void *data = mem ? LockResource(mem) : nullptr;
			const DWORD size = res ? SizeofResource(module, res) : 0;
			DWORD count = 0;
			HANDLE handle = data ? AddFontMemResourceEx(data, size, nullptr, &count) : nullptr;
			if (!handle)
			{
				std::snprintf(line, sizeof(line), "Fonts: %ls not loaded (resource %s, %lu bytes)\n", kFamily[which], data ? "found" : "missing", size);
				b.log += line; return false;
			}
			HDC dc = CreateCompatibleDC(nullptr);
			const std::vector<uint32_t> cps = codepoints();
			const float s = b.screen_h / 1080.f;
			const float *sizes = which == Body ? kBodySizes : kHeadingSizes;
			const int nsizes = which == Body ? int(std::size(kBodySizes)) : int(std::size(kHeadingSizes));
			bool ok = true;
			std::vector<uint8_t> buf;
			const MAT2 m = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
			for (int si = 0; si < nsizes && ok; ++si)
			{
				const int px = std::max(6, int(std::lround(sizes[si] * kFaceScale[which] * s)));
				HFONT font = CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
					CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, kFamily[which]);
				HGDIOBJ old = SelectObject(dc, font);
				wchar_t got[64] = {};
				GetTextFaceW(dc, 64, got);
				if (wcscmp(got, kFamily[which]) != 0)
				{
					std::snprintf(line, sizeof(line), "Fonts: asked for %ls, Windows gave %ls\n", kFamily[which], got);
					b.log += line; ok = false;
				}
				TEXTMETRICW tm = {};
				GetTextMetricsW(dc, &tm);
				Baked bk; bk.px = float(px); bk.ascent = float(tm.tmAscent); bk.height = float(tm.tmHeight);
				for (uint32_t cp : cps)
				{
					if (!ok) break;
					WCHAR wc = WCHAR(cp); WORD gi = 0;
					if (GetGlyphIndicesW(dc, &wc, 1, &gi, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || gi == 0xFFFF) continue;
					GLYPHMETRICS gm = {};
					const DWORD need = GetGlyphOutlineW(dc, cp, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &m);
					if (need == GDI_ERROR) continue;
					Glyph g = {}; g.adv = float(gm.gmCellIncX);
					if (need > 0 && cp != 32)
					{
						buf.assign(need, 0);
						GetGlyphOutlineW(dc, cp, GGO_GRAY8_BITMAP, &gm, need, buf.data(), &m);
						const int gw = int(gm.gmBlackBoxX), gh = int(gm.gmBlackBoxY), pitch = (gw + 3) & ~3;
						int ox, oy;
						if (!pk.place(gw, gh, ox, oy)) { ok = false; break; }
						for (int yy = 0; yy < gh; ++yy)
							for (int xx = 0; xx < gw; ++xx)
							{
								const uint32_t a = std::min(255u, uint32_t(buf[size_t(yy) * pitch + xx]) * 255u / 64u);
								b.pixels[size_t(oy + yy) * b.w + ox + xx] = (a << 24) | 0x00FFFFFFu;
							}
						g.x0 = float(gm.gmptGlyphOrigin.x); g.y0 = bk.ascent - float(gm.gmptGlyphOrigin.y);
						g.x1 = g.x0 + gw; g.y1 = g.y0 + gh; g.px = ox; g.py = oy;
					}
					else g.px = -1; // nothing to draw (space)
					bk.glyphs[cp] = g;
				}
				const DWORD npairs = GetKerningPairsW(dc, 0, nullptr);
				if (npairs > 0 && npairs < 200000)
				{
					std::vector<KERNINGPAIR> kp(npairs);
					GetKerningPairsW(dc, npairs, kp.data());
					for (const KERNINGPAIR &p : kp)
						if (p.iKernAmount) bk.kern[(uint32_t(p.wFirst) << 16) | p.wSecond] = float(p.iKernAmount);
				}
				SelectObject(dc, old); DeleteObject(font);
				if (ok)
				{
					std::snprintf(line, sizeof(line), "Fonts: %ls %d px: %zu glyphs, %zu kerning pairs\n", kFamily[which], px, bk.glyphs.size(), bk.kern.size());
					b.log += line;
					b.face[which].sizes.push_back(std::move(bk));
				}
			}
			DeleteDC(dc);
			RemoveFontMemResourceEx(handle);
			if (pk.full) b.log += "Fonts: atlas full (4096 px high)\n";
			b.face[which].ok = ok && !b.face[which].sizes.empty();
			return b.face[which].ok;
		}

		void build(HMODULE module, float screen_h)
		{
			g_build = Build{}; g_build.screen_h = screen_h;
			Packer pk{ g_build };
			bake_face(g_build, pk, Body, module);
			bake_face(g_build, pk, Heading, module);
			g_build.h = (g_build.h + 3) & ~3;
			g_build.pixels.resize(size_t(g_build.w) * g_build.h, 0x00FFFFFFu);
			g_state = g_build.face[Body].ok || g_build.face[Heading].ok ? 2 : -1;
		}

		const Baked *pick(Face face, float px)
		{
			if (g_state != 3 || !g_build.face[face].ok) return nullptr;
			const std::vector<Baked> &v = g_build.face[face].sizes;
			for (const Baked &b : v) if (b.px >= px * 0.97f) return &b;
			return &v.back();
		}

		uint32_t next_cp(const char *&p)
		{
			const unsigned char c = (unsigned char)*p++;
			if (c < 0x80) return c;
			int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
			uint32_t cp = c & (0x3F >> n);
			while (n-- > 0 && (*p & 0xC0) == 0x80) cp = (cp << 6) | (*p++ & 0x3F);
			return cp;
		}

		// Walks the text with the chosen size; cb(glyph, x) for every glyph, returns the width.
		template <class F> float walk(const Baked &b, float scale, const char *t, F cb)
		{
			float x = 0; uint32_t prev = 0;
			for (const char *p = t; *p;)
			{
				uint32_t cp = next_cp(p);
				auto it = b.glyphs.find(cp);
				if (it == b.glyphs.end()) { cp = '?'; it = b.glyphs.find(cp); if (it == b.glyphs.end()) continue; }
				if (prev) { auto k = b.kern.find((prev << 16) | cp); if (k != b.kern.end()) x += k->second * scale; }
				cb(it->second, x);
				x += it->second.adv * scale;
				prev = cp;
			}
			return x;
		}
	}

	void update(reshade::api::effect_runtime *rt, void *module, float screen_height)
	{
		if (screen_height < 100.f) return;
		int st = g_state;
		if ((st == 3 || st == -1) && std::fabs(g_built_for - screen_height) > 0.5f) { release(rt); st = g_state; } // resolution changed
		if (st == 0)
		{
			g_built_for = screen_height;
			g_state = 1;
			g_worker = std::thread(build, HMODULE(module), screen_height);
			return;
		}
		if (st == 2)
		{
			if (g_worker.joinable()) g_worker.join();
			if (!g_build.log.empty()) probe::note(g_build.log.substr(0, g_build.log.size() - 1).c_str());
			using namespace reshade::api;
			device *dev = rt->get_device();
			const subresource_data init = { g_build.pixels.data(), uint32_t(g_build.w * 4), uint32_t(g_build.w * 4 * g_build.h) };
			const bool ok = dev->create_resource(resource_desc(uint32_t(g_build.w), uint32_t(g_build.h), 1, 1, format::r8g8b8a8_unorm, 1, memory_heap::gpu_only, resource_usage::shader_resource),
					&init, resource_usage::shader_resource, &g_tex)
				&& dev->create_resource_view(g_tex, resource_usage::shader_resource, resource_view_desc(format::r8g8b8a8_unorm, 0, 1, 0, 1), &g_srv);
			char line[200];
			std::snprintf(line, sizeof(line), "Fonts: atlas %dx%d %s; body %s, headings %s", g_build.w, g_build.h, ok ? "made" : "NOT made (ReShade's font stays)",
				g_build.face[Body].ok ? "EB Garamond" : "ReShade's font", g_build.face[Heading].ok ? "Cinzel" : "ReShade's font");
			probe::note(line);
			std::vector<uint32_t>().swap(g_build.pixels); // the GPU has them now
			if (!ok) { if (g_tex.handle) dev->destroy_resource(g_tex); g_tex = { 0 }; g_srv = { 0 }; g_state = -1; return; }
			g_state = 3;
		}
		if (st == -1 && !g_logged_fallback)
		{
			if (g_worker.joinable()) g_worker.join();
			if (!g_build.log.empty()) probe::note(g_build.log.substr(0, g_build.log.size() - 1).c_str());
			probe::note("Fonts: none loaded, using ReShade's font");
			g_logged_fallback = true;
		}
	}

	bool ready() { return g_state == 3; }

	void release(reshade::api::effect_runtime *rt)
	{
		if (g_worker.joinable()) g_worker.join();
		if (rt && g_state == 3)
		{
			reshade::api::device *dev = rt->get_device();
			if (g_srv.handle) dev->destroy_resource_view(g_srv);
			if (g_tex.handle) dev->destroy_resource(g_tex);
		}
		g_srv = { 0 }; g_tex = { 0 };
		g_state = 0; g_logged_fallback = false;
	}

	ImVec2 measure(Face face, float px, const char *t)
	{
		px *= kFaceScale[face];
		const Baked *b = pick(face, px);
		if (!b)
		{
			const ImVec2 v = ImGui::CalcTextSize(t, nullptr, false, -1.f);
			const float k = px / kFaceScale[face] / ImGui::GetFontSize();
			return { v.x * k, v.y * k };
		}
		const float scale = px / b->px;
		return { walk(*b, scale, t, [](const Glyph &, float) {}), b->height * scale };
	}

	void draw(ImDrawList *dl, Face face, float px, ImVec2 pos, ImU32 col, const char *t)
	{
		px *= kFaceScale[face];
		const Baked *b = pick(face, px);
		if (!b) { dl->AddText(ImGui::GetFont(), px / kFaceScale[face], pos, col, t); return; }
		const float scale = px / b->px;
		const float iw = 1.f / float(g_build.w), ih = 1.f / float(g_build.h);
		const ImTextureRef tex(ImTextureID(g_srv.handle));
		const float ox = std::floor(pos.x + 0.5f), oy = std::floor(pos.y + 0.5f);
		walk(*b, scale, t, [&](const Glyph &g, float x) {
			if (g.px < 0) return;
			const float gw = g.x1 - g.x0, gh = g.y1 - g.y0;
			dl->AddImage(tex, { ox + x + g.x0 * scale, oy + g.y0 * scale }, { ox + x + g.x1 * scale, oy + g.y1 * scale },
				{ g.px * iw, g.py * ih }, { (g.px + gw) * iw, (g.py + gh) * ih }, col);
		});
	}
}
