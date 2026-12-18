// Test build 1 probe. Finds, at runtime and without fixed addresses:
//  - WorldChrManImp, CameraMan, FieldArea: static slots in .data whose object has that class's vtable (RTTI);
//  - the player (PlayerIns) inside WorldChrManImp;
//  - position candidates: 16-byte-aligned float triples in the player and objects it points to,
//    ranked by how much they move while the player walks;
//  - camera candidates: orthonormal 4x4 matrices under CameraMan; which axis is "forward" is
//    learnt by comparing it with the direction the player runs;
//  - area: ints in FieldArea that change on area changes.
// Logs everything to FirekeeperCompass.log next to the add-on. Reads only.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <set>
#include <thread>
#include "memory.hpp"
#include "probe.hpp"

namespace
{
	using clock_type = std::chrono::steady_clock;
	const clock_type::time_point g_t0 = clock_type::now();
	double now_s() { return std::chrono::duration<double>(clock_type::now() - g_t0).count(); }

	FILE *g_log = nullptr;
	std::mutex g_log_lock;
	void log(const char *fmt, ...)
	{
		std::lock_guard lock(g_log_lock);
		if (!g_log) return;
		std::fprintf(g_log, "[%9.2f] ", now_s());
		va_list ap; va_start(ap, fmt); std::vfprintf(g_log, fmt, ap); va_end(ap);
		std::fputc('\n', g_log);
		std::fflush(g_log);
	}

	std::mutex g_view_lock;
	ProbeView g_view;
	std::atomic<bool> g_running{ false }, g_mark_requested{ false };
	std::thread g_thread;

	mem::Module g_mod;
	uintptr_t g_vt_worldchr = 0, g_vt_player = 0, g_vt_cameraman = 0, g_vt_fieldarea = 0;
	uintptr_t g_slot_worldchr = 0, g_slot_cameraman = 0, g_slot_fieldarea = 0;
	size_t g_player_offset = 0;
	uintptr_t g_player = 0, g_cameraman = 0;

	struct Block { uintptr_t addr; size_t size; std::string label; };

	std::vector<Block> object_graph(uintptr_t root, const std::string &label, size_t root_size, size_t child_size, int depth, size_t cap)
	{
		std::vector<Block> out{ { root, root_size, label } };
		std::set<uintptr_t> seen{ root };
		for (size_t i = 0; i < out.size() && out.size() < cap; ++i)
		{
			const int level = int(std::count(out[i].label.begin(), out[i].label.end(), '>'));
			if (level >= depth) continue;
			std::vector<uintptr_t> buf(out[i].size / 8);
			if (!mem::copy(out[i].addr, buf.data(), buf.size() * 8)) continue;
			for (size_t q = 1; q < buf.size() && out.size() < cap; ++q)
			{
				const uintptr_t p = buf[q];
				if (!mem::plausible_ptr(p) || g_mod.image.contains(p) || seen.count(p) || !mem::readable(p, child_size)) continue;
				const std::string cls = g_mod.class_of(p);
				if (cls.empty()) continue;
				seen.insert(p);
				char lbl[64]; std::snprintf(lbl, sizeof(lbl), "+0x%zX->", q * 8);
				out.push_back({ p, child_size, out[i].label + lbl + cls });
			}
		}
		return out;
	}

	bool finite3(float x, float y, float z) { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }

	struct PosCand { uintptr_t addr; std::string label; Vec3 last; double path = 0; int moves = 0; };
	std::vector<PosCand> g_pos;

	struct CamCand { uintptr_t addr; std::string label; float last_fwd[3] = {}; int turns = 0; Vec3 t; };
	std::vector<CamCand> g_cam;

	// Variants: 0 row2, 1 -row2, 2 col2, 3 -col2 (forward axis of the 3x3).
	int g_variant_hits[4] = {}, g_variant_samples = 0;
	int g_best_pos = -1, g_best_cam = -1, g_variant = 0;
	bool g_variant_confirmed = false;

	std::vector<uint32_t> g_area_ints;
	uintptr_t g_fieldarea = 0;

	void scan_positions()
	{
		g_pos.clear(); g_best_pos = -1;
		const auto blocks = object_graph(g_player, "PlayerIns", 0x1000, 0x400, 2, 160);
		for (const Block &b : blocks)
		{
			std::vector<float> f(b.size / 4);
			if (!mem::copy(b.addr, f.data(), f.size() * 4)) continue;
			for (size_t i = 0; i + 3 <= f.size(); i += 4)
			{
				const float x = f[i], y = f[i + 1], z = f[i + 2];
				const float m = std::max({ std::fabs(x), std::fabs(y), std::fabs(z) });
				if (!finite3(x, y, z) || m > 20000.f || m < 0.5f) continue;
				char lbl[32]; std::snprintf(lbl, sizeof(lbl), "+0x%zX", i * 4);
				g_pos.push_back({ b.addr + i * 4, b.label + lbl, { x, y, z } });
			}
		}
		log("Position scan: %zu objects under the player, %zu float-triple candidates", blocks.size(), g_pos.size());
	}

	bool read_matrix(uintptr_t a, float m[16]) { return mem::copy(a, m, 64) && finite3(m[0], m[5], m[10]); }

	bool is_rigid(const float m[16])
	{
		auto len = [&](int r) { return std::sqrt(m[r * 4] * m[r * 4] + m[r * 4 + 1] * m[r * 4 + 1] + m[r * 4 + 2] * m[r * 4 + 2]); };
		auto dot = [&](int a, int b) { return m[a * 4] * m[b * 4] + m[a * 4 + 1] * m[b * 4 + 1] + m[a * 4 + 2] * m[b * 4 + 2]; };
		for (int r = 0; r < 3; ++r)
			if (std::fabs(len(r) - 1.f) > 0.02f || std::fabs(m[r * 4 + 3]) > 0.001f) return false;
		if (std::fabs(m[15] - 1.f) > 0.001f) return false;
		if (std::fabs(dot(0, 1)) > 0.02f || std::fabs(dot(0, 2)) > 0.02f || std::fabs(dot(1, 2)) > 0.02f) return false;
		// Skip identity-like matrices (static, uninformative).
		return !(std::fabs(m[0] - 1.f) < 1e-4f && std::fabs(m[5] - 1.f) < 1e-4f && std::fabs(m[10] - 1.f) < 1e-4f);
	}

	void forward_of(const float m[16], int variant, float f[3])
	{
		if (variant < 2) { f[0] = m[8]; f[1] = m[9]; f[2] = m[10]; }
		else { f[0] = m[2]; f[1] = m[6]; f[2] = m[10]; }
		if (variant & 1) { f[0] = -f[0]; f[1] = -f[1]; f[2] = -f[2]; }
	}

	void scan_cameras()
	{
		g_cam.clear(); g_best_cam = -1;
		const auto blocks = object_graph(g_cameraman, "CameraMan", 0x1000, 0x1000, 2, 300);
		for (const Block &b : blocks)
		{
			std::vector<float> f(b.size / 4);
			if (!mem::copy(b.addr, f.data(), f.size() * 4)) continue;
			for (size_t i = 0; i + 16 <= f.size(); i += 4)
				if (is_rigid(&f[i]))
				{
					char lbl[32]; std::snprintf(lbl, sizeof(lbl), "+0x%zX", i * 4);
					CamCand c{ b.addr + i * 4, b.label + lbl };
					forward_of(&f[i], 0, c.last_fwd);
					c.t = { f[i + 12], f[i + 13], f[i + 14] };
					g_cam.push_back(c);
				}
		}
		log("Camera scan: %zu objects under CameraMan, %zu rigid 4x4 matrices", blocks.size(), g_cam.size());
		for (const CamCand &c : g_cam)
			log("  camera candidate %s  t=(%.2f %.2f %.2f)", c.label.c_str(), c.t.x, c.t.y, c.t.z);
	}

	bool discover()
	{
		mem::snapshot();
		if (!g_vt_worldchr)
		{
			g_vt_worldchr = g_mod.vtable_of("WorldChrManImp@NS_FRPG");
			g_vt_player = g_mod.vtable_of("PlayerIns@NS_FRPG");
			g_vt_cameraman = g_mod.vtable_of("CameraMan@NS_FRPG");
			g_vt_fieldarea = g_mod.vtable_of("FieldArea@NS_FRPG");
			log("vtables (RVA): WorldChrManImp %llX, PlayerIns %llX, CameraMan %llX, FieldArea %llX",
				g_vt_worldchr - g_mod.base, g_vt_player - g_mod.base, g_vt_cameraman - g_mod.base, g_vt_fieldarea - g_mod.base);
		}
		auto find_slot = [](uintptr_t vt, const char *name, uintptr_t &slot) {
			if (slot || !vt) return;
			const auto slots = g_mod.slots_pointing_to(vt);
			for (uintptr_t s : slots) log("%s slot at exe+%llX", name, s - g_mod.base);
			if (!slots.empty()) slot = slots.front();
		};
		find_slot(g_vt_worldchr, "WorldChrManImp", g_slot_worldchr);
		find_slot(g_vt_cameraman, "CameraMan", g_slot_cameraman);
		find_slot(g_vt_fieldarea, "FieldArea", g_slot_fieldarea);

		uintptr_t wcm = 0;
		if (!g_slot_worldchr || !mem::read(g_slot_worldchr, wcm)) return false;
		if (!g_player_offset)
		{
			std::vector<uintptr_t> buf(0x4000 / 8);
			if (!mem::copy(wcm, buf.data(), buf.size() * 8)) return false;
			for (size_t q = 1; q < buf.size(); ++q)
			{
				uintptr_t vt = 0;
				if (mem::plausible_ptr(buf[q]) && mem::read(buf[q], vt) && vt == g_vt_player)
				{
					log("PlayerIns pointer at WorldChrManImp+0x%zX", q * 8);
					if (!g_player_offset) g_player_offset = q * 8;
				}
			}
			if (!g_player_offset) return false; // title screen: no player yet
		}
		return true;
	}

	void sample()
	{
		// Player object (changes on loading screens).
		uintptr_t wcm = 0, player = 0;
		if (mem::read(g_slot_worldchr, wcm) && mem::read(wcm + g_player_offset, player) && player != g_player)
		{
			uintptr_t vt = 0;
			if (mem::read(player, vt) && vt == g_vt_player)
			{
				log("Player object %s: %llX", g_player ? "changed (loading screen?)" : "found", player);
				g_player = player;
				mem::snapshot();
				scan_positions();
			}
		}
		uintptr_t cm = 0;
		if (g_slot_cameraman && mem::read(g_slot_cameraman, cm) && cm != g_cameraman && cm)
		{
			g_cameraman = cm;
			mem::snapshot();
			scan_cameras();
		}

		// Position candidates.
		for (PosCand &c : g_pos)
		{
			Vec3 v;
			if (!mem::read(c.addr, v) || !finite3(v.x, v.y, v.z)) continue;
			const float d = std::sqrt((v.x - c.last.x) * (v.x - c.last.x) + (v.y - c.last.y) * (v.y - c.last.y) + (v.z - c.last.z) * (v.z - c.last.z));
			if (d > 0.001f && d < 30.f) { c.path += d; ++c.moves; }
			c.last = v;
		}
		int best = -1;
		for (int i = 0; i < int(g_pos.size()); ++i)
			if (g_pos[i].moves >= 3 && (best < 0 || g_pos[i].path > g_pos[best].path)) best = i;
		static Vec3 prev_pos; static bool have_prev = false;
		if (best != g_best_pos && best >= 0)
			log("Best position candidate now %s (moved %.1f in %d steps)", g_pos[best].label.c_str(), g_pos[best].path, g_pos[best].moves);
		g_best_pos = best;

		// Camera candidates: count turns, pick the turning one closest to the player.
		for (CamCand &c : g_cam)
		{
			float m[16];
			if (!read_matrix(c.addr, m) || !is_rigid(m)) continue;
			float f[3]; forward_of(m, 0, f);
			if (std::fabs(f[0] - c.last_fwd[0]) + std::fabs(f[2] - c.last_fwd[2]) > 0.01f) ++c.turns;
			std::copy(f, f + 3, c.last_fwd);
			c.t = { m[12], m[13], m[14] };
		}
		int cam = -1; float cam_score = -1;
		for (int i = 0; i < int(g_cam.size()); ++i)
		{
			if (!g_cam[i].turns) continue;
			float score = float(g_cam[i].turns);
			if (best >= 0)
			{
				const Vec3 &p = g_pos[best].last, &t = g_cam[i].t;
				const float d = std::sqrt((p.x - t.x) * (p.x - t.x) + (p.y - t.y) * (p.y - t.y) + (p.z - t.z) * (p.z - t.z));
				if (d < 25.f) score += 1000.f; // world-space camera near the player
			}
			if (score > cam_score) { cam = i; cam_score = score; }
		}
		if (cam != g_best_cam && cam >= 0)
			log("Camera candidate now %s (turned %d times)", g_cam[cam].label.c_str(), g_cam[cam].turns);
		g_best_cam = cam;

		// Learn which axis is forward: while the player runs, the camera mostly looks where they run.
		if (best >= 0 && cam >= 0)
		{
			const Vec3 p = g_pos[best].last;
			if (have_prev)
			{
				const float dx = p.x - prev_pos.x, dz = p.z - prev_pos.z;
				if (std::sqrt(dx * dx + dz * dz) > 0.6f && std::sqrt(dx * dx + dz * dz) < 15.f) // running, not a warp
				{
					const float move_yaw = std::atan2(dx, dz) * 57.29578f;
					++g_variant_samples;
					for (int v = 0; v < 4; ++v)
					{
						float yaw;
						if (probe::heading_from(g_cam[cam].addr, v, yaw))
						{
							float e = std::fmod(std::fabs(yaw - move_yaw), 360.f); if (e > 180.f) e = 360.f - e;
							if (e < 35.f) ++g_variant_hits[v];
						}
					}
					int bv = 0;
					for (int v = 1; v < 4; ++v) if (g_variant_hits[v] > g_variant_hits[bv]) bv = v;
					const bool confirmed = g_variant_samples >= 10 && g_variant_hits[bv] >= g_variant_samples * 0.5;
					if (bv != g_variant || confirmed != g_variant_confirmed)
						log("Forward axis: variant %d (%s), hits %d/%d/%d/%d of %d running samples%s", bv,
							bv == 0 ? "row 2" : bv == 1 ? "-row 2" : bv == 2 ? "column 2" : "-column 2",
							g_variant_hits[0], g_variant_hits[1], g_variant_hits[2], g_variant_hits[3], g_variant_samples, confirmed ? ", CONFIRMED" : "");
					g_variant = bv; g_variant_confirmed = confirmed;
				}
			}
			prev_pos = p; have_prev = true;
		}

		// Area: ints in FieldArea that change.
		uintptr_t fa = 0;
		if (g_slot_fieldarea && mem::read(g_slot_fieldarea, fa) && fa)
		{
			std::vector<uint32_t> ints(0x200 / 4);
			if (mem::copy(fa, ints.data(), ints.size() * 4))
			{
				if (fa == g_fieldarea && g_area_ints.size() == ints.size())
				{
					std::string diff; int n = 0;
					for (size_t i = 0; i < ints.size(); ++i)
						if (ints[i] != g_area_ints[i] && ++n <= 16)
						{
							char b[64]; std::snprintf(b, sizeof(b), " +0x%zX:%08X->%08X", i * 4, g_area_ints[i], ints[i]); diff += b;
						}
					if (n && n <= 16) log("FieldArea ints changed:%s", diff.c_str());
				}
				g_fieldarea = fa; g_area_ints = ints;
			}
		}

		std::lock_guard lock(g_view_lock);
		g_view.have_position = best >= 0;
		if (best >= 0) g_view.position = g_pos[best].last;
		g_view.camera_matrix = cam >= 0 ? g_cam[cam].addr : 0;
		g_view.camera_variant = g_variant;
		g_view.variant_confirmed = g_variant_confirmed;
		g_view.have_heading = cam >= 0;
		g_view.status = !g_player ? "waiting for a loaded character" : best < 0 ? "walk around a little: finding your position" :
			cam < 0 ? "turn the camera: finding it" : !g_variant_confirmed ? "run forward a bit: learning which way is forward" : "ready";
	}

	void log_mark()
	{
		int n;
		{ std::lock_guard lock(g_view_lock); n = ++g_view.marks; g_view.mark_time = now_s(); }
		log("===== MARK %d =====", n);
		std::vector<int> order(g_pos.size());
		for (int i = 0; i < int(order.size()); ++i) order[i] = i;
		std::sort(order.begin(), order.end(), [](int a, int b) { return g_pos[a].path > g_pos[b].path; });
		for (int k = 0; k < std::min<int>(15, int(order.size())); ++k)
		{
			const PosCand &c = g_pos[order[k]];
			if (!c.moves) break;
			log("  pos %-60s (%9.3f %9.3f %9.3f) moved %.1f/%d", c.label.c_str(), c.last.x, c.last.y, c.last.z, c.path, c.moves);
		}
		for (const CamCand &c : g_cam)
			if (c.turns)
			{
				float m[16]; if (!read_matrix(c.addr, m)) continue;
				log("  cam %-60s turns %d  row2 (%.3f %.3f %.3f) col2 (%.3f %.3f %.3f) t (%.2f %.2f %.2f)", c.label.c_str(), c.turns,
					m[8], m[9], m[10], m[2], m[6], m[10], m[12], m[13], m[14]);
			}
		std::string ints;
		for (size_t i = 0; i < g_area_ints.size(); ++i)
			if (g_area_ints[i]) { char b[32]; std::snprintf(b, sizeof(b), " +0x%zX:%08X", i * 4, g_area_ints[i]); ints += b; }
		log("  FieldArea non-zero ints:%s", ints.c_str());
	}

	using XInputGetState_t = DWORD(WINAPI *)(DWORD, void *);
	struct XState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };

	void run()
	{
		log("Firekeeper Compass test build 1 started");
		if (!g_mod.init()) { log("Could not read the game exe's sections; stopping"); return; }
		log("Game exe at %llX, image size %llX", g_mod.base, g_mod.image.hi - g_mod.image.lo);
		HMODULE xi = LoadLibraryW(L"xinput1_4.dll");
		auto xget = xi ? reinterpret_cast<XInputGetState_t>(GetProcAddress(xi, "XInputGetState")) : nullptr;

		bool ready = false, f8_was = false, pad_was = false;
		double next_discover = 0, next_sample = 0;
		while (g_running)
		{
			const double t = now_s();
			if (!ready && t >= next_discover)
			{
				ready = discover();
				next_discover = t + 3;
				if (!ready) { std::lock_guard lock(g_view_lock); g_view.status = "waiting for a loaded character"; }
			}
			if (ready && t >= next_sample) { sample(); next_sample = t + 0.5; }

			const bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
			bool pad = false;
			XState xs{};
			if (xget && xget(0, &xs) == ERROR_SUCCESS)
				pad = (xs.buttons & 0x00C0) == 0x00C0; // L3 + R3
			if ((f8 && !f8_was) || (pad && !pad_was) || g_mark_requested.exchange(false))
				if (ready) log_mark();
			f8_was = f8; pad_was = pad;
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		log("Stopped");
	}
}

namespace probe
{
	void start(const std::wstring &log_path)
	{
		if (g_running.exchange(true)) return;
		const std::wstring prev = log_path.substr(0, log_path.size() - 4) + L".prev.log";
		MoveFileExW(log_path.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
		g_log = _wfsopen(log_path.c_str(), L"w", _SH_DENYWR);
		g_thread = std::thread(run);
		g_thread.detach();
	}

	void stop() { g_running = false; }

	ProbeView view() { std::lock_guard lock(g_view_lock); return g_view; }

	void request_mark() { g_mark_requested = true; }

	bool heading_from(uintptr_t matrix, int variant, float &deg)
	{
		float m[16];
		if (!matrix || !read_matrix(matrix, m)) return false;
		float f[3]; forward_of(m, variant, f);
		if (std::fabs(f[0]) + std::fabs(f[2]) < 1e-3f) return false;
		deg = std::atan2(f[0], f[2]) * 57.29578f;
		return true;
	}

	std::vector<std::string> debug_lines()
	{
		std::vector<std::string> out;
		const ProbeView v = view();
		out.push_back("Status: " + v.status);
		char b[256];
		if (v.have_position) { std::snprintf(b, sizeof(b), "Position: %.2f %.2f %.2f", v.position.x, v.position.y, v.position.z); out.push_back(b); }
		std::snprintf(b, sizeof(b), "Forward axis variant %d%s; marks logged: %d", v.camera_variant, v.variant_confirmed ? " (confirmed)" : "", v.marks);
		out.push_back(b);
		return out;
	}
}
