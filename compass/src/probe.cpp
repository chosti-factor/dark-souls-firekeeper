// Probe (test build 2b). Finds at runtime, without fixed addresses:
//  - WorldChrManImp, CameraMan, FieldArea: static slots in .data whose object has that class's vtable (RTTI);
//  - the player's position: FieldArea+0x110 (float x, y, z; y up). Confirmed in builds 1 and 1b;
//  - the camera: the matrix at CameraMan+0x30, forward = row 2. Confirmed in build 1b. Build 2a still
//    "learnt" a camera from running direction and switched to ChrCam+0x140, which follows the character's
//    facing (left stick), so the learning is gone: the heading is always CameraMan+0x30;
//  - whether a game menu is open: MenuMan+0x50 != 0 (learnt in build 2b from Start presses). Each
//    Start/Esc press still logs the rarely-changing MenuMan/GameMan/FadeMan/FrpgMenuSys fields it moved.
// Logs to FirekeeperCompass.log next to the add-on. Reads only.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <set>
#include <thread>
#include <unordered_map>
#include "input.hpp"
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
	std::atomic<bool> g_running{ false }, g_mark_requested{ false }, g_start_edge{ false };

	mem::Module g_mod;
	uintptr_t g_vt_worldchr = 0, g_vt_player = 0, g_vt_cameraman = 0, g_vt_fieldarea = 0;
	uintptr_t g_slot_worldchr = 0, g_slot_cameraman = 0, g_slot_fieldarea = 0;
	size_t g_player_offset = 0;
	uintptr_t g_player = 0, g_cameraman = 0;
	constexpr size_t kFieldAreaPos = 0x110;

	const char *const kCameraClasses[] = {
		"ChrFollowCam@NS_FRPG", "ChrExFollowCam@NS_FRPG", "ChrCam@NS_FRPG", "FrpgCam@NS_FRPG", "FrpgPersCam@NS_FRPG",
		"ChrAimCam@NS_FRPG", "ChrOverCam@NS_FRPG", "FirstCam@NS_FRPG", "BehindCam@NS_FRPG", "FrpgCameraEntity@NS_FRPG",
	};
	std::unordered_map<uintptr_t, std::string> g_cam_vtables;

	struct Block { uintptr_t addr; size_t size; std::string label; };

	std::vector<Block> object_graph(uintptr_t root, const std::string &label, size_t root_size, size_t child_size, int depth, size_t cap)
	{
		std::vector<Block> out{ { root, root_size, label } };
		std::vector<int> level{ 0 };
		std::set<uintptr_t> seen{ root };
		for (size_t i = 0; i < out.size() && out.size() < cap; ++i)
		{
			if (level[i] >= depth) continue;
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
				level.push_back(level[i] + 1);
			}
		}
		return out;
	}

	bool finite3(float x, float y, float z) { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }

	bool read_matrix(uintptr_t a, float m[16]) { return mem::copy(a, m, 64) && finite3(m[0], m[5], m[10]); }

	bool is_rigid(const float m[16])
	{
		auto len = [&](int r) { return std::sqrt(m[r * 4] * m[r * 4] + m[r * 4 + 1] * m[r * 4 + 1] + m[r * 4 + 2] * m[r * 4 + 2]); };
		auto dot = [&](int a, int b) { return m[a * 4] * m[b * 4] + m[a * 4 + 1] * m[b * 4 + 1] + m[a * 4 + 2] * m[b * 4 + 2]; };
		for (int r = 0; r < 3; ++r)
			if (std::fabs(len(r) - 1.f) > 0.02f || std::fabs(m[r * 4 + 3]) > 0.001f) return false;
		if (std::fabs(m[15] - 1.f) > 0.001f) return false;
		return std::fabs(dot(0, 1)) < 0.02f && std::fabs(dot(0, 2)) < 0.02f && std::fabs(dot(1, 2)) < 0.02f;
	}

	void forward_of(const float m[16], int variant, float f[3])
	{
		if (variant < 2) { f[0] = m[8]; f[1] = m[9]; f[2] = m[10]; }
		else { f[0] = m[2]; f[1] = m[6]; f[2] = m[10]; }
		if (variant & 1) { f[0] = -f[0]; f[1] = -f[1]; f[2] = -f[2]; }
	}

	const char *variant_name(int v) { return v == 0 ? "row 2" : v == 1 ? "-row 2" : v == 2 ? "column 2" : "-column 2"; }

	struct CamCand
	{
		uintptr_t addr; std::string label;
		float last[9] = {}; int turns = 0;
		int hits[4] = {}; int samples = 0;
	};
	std::vector<CamCand> g_cam;
	int g_best_cam = -1, g_variant = 0;
	bool g_confirmed = false;

	void add_matrices(const Block &b)
	{
		std::vector<float> f(b.size / 4);
		if (!mem::copy(b.addr, f.data(), f.size() * 4)) return;
		for (size_t i = 0; i + 16 <= f.size(); i += 4)
			if (is_rigid(&f[i]))
			{
				const uintptr_t a = b.addr + i * 4;
				if (std::any_of(g_cam.begin(), g_cam.end(), [&](const CamCand &c) { return c.addr == a; })) continue;
				char lbl[32]; std::snprintf(lbl, sizeof(lbl), "+0x%zX", i * 4);
				CamCand c{ a, b.label + lbl };
				for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) c.last[k * 3 + j] = f[i + k * 4 + j];
				g_cam.push_back(c);
			}
	}

	void scan_cameras()
	{
		g_cam.clear(); g_best_cam = -1; g_confirmed = false;
		float m[16];
		if (g_cameraman && read_matrix(g_cameraman + 0x30, m) && is_rigid(m))
		{
			CamCand c{ g_cameraman + 0x30, "CameraMan+0x30" };
			for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) c.last[k * 3 + j] = m[k * 4 + j];
			g_cam.push_back(c);
			log("Camera: CameraMan+0x30 (forward = row 2, confirmed in build 1b)");
		}
		else
		{
			static bool said = false;
			if (!said) log("Camera: CameraMan+0x30 is not a camera matrix right now; will retry");
			said = true;
		}
	}

	// ---------- menu learning ----------

	struct Watched { const char *cls; uintptr_t vt = 0, slot = 0; std::vector<uint32_t> prev, before; std::vector<int> changes; };
	Watched g_watch[] = { { "MenuMan@NS_FRPG" }, { "GameMan@NS_FRPG" }, { "FadeMan@NS_FRPG" }, { "FrpgMenuSys@NS_FRPG" } };
	constexpr size_t kWatchInts = 0x1000 / 4;
	struct Flag { int w = -1; size_t i = 0; uint32_t rest = 0; int opens = 0, returns = 0; bool away = false; };
	std::vector<Flag> g_flags;      // candidates, each a field with its in-game ("rest") value
	int g_flag = -1;               // chosen candidate, or -1
	bool g_rest_taken = false, g_rest_pending = false;
	double g_rest_at = 0, g_open_check_at = -1;
	int g_start_presses = 0;

	bool read_watch(Watched &w, std::vector<uint32_t> &out)
	{
		uintptr_t obj = 0, vt = 0;
		out.assign(kWatchInts, 0);
		return w.slot && mem::read(w.slot, obj) && mem::read(obj, vt) && vt == w.vt && mem::copy(obj, out.data(), kWatchInts * 4);
	}

	void watch_discover()
	{
		for (Watched &w : g_watch)
		{
			if (!w.vt) w.vt = g_mod.vtable_of(w.cls);
			if (w.vt && !w.slot)
			{
				const auto slots = g_mod.slots_pointing_to(w.vt);
				if (!slots.empty()) { w.slot = slots.front(); log("%s slot at exe+%llX", w.cls, w.slot - g_mod.base); }
			}
		}
	}

	// Called every 0.1 s while a character is loaded.
	void watch_sample(bool start_pressed)
	{
		const double t = now_s();
		for (int wi = 0; wi < int(std::size(g_watch)); ++wi)
		{
			Watched &w = g_watch[wi];
			std::vector<uint32_t> cur;
			if (!read_watch(w, cur)) continue;
			if (w.changes.size() != kWatchInts) w.changes.assign(kWatchInts, 0);
			if (w.prev.size() == kWatchInts)
				for (size_t i = 0; i < kWatchInts; ++i) if (cur[i] != w.prev[i]) ++w.changes[i];
			if (start_pressed) w.before = w.prev.empty() ? cur : w.prev;
			w.prev = cur;
		}
		// The in-game values: 3 s after a character is loaded (no menu is open then).
		if (g_rest_pending && t >= g_rest_at)
		{
			g_rest_pending = false;
			if (!g_rest_taken)
			{
				for (int wi = 0; wi < int(std::size(g_watch)); ++wi)
					for (size_t i = 0; i < g_watch[wi].prev.size(); ++i)
						g_flags.push_back({ wi, i, g_watch[wi].prev[i] });
				log("Menu learning: watching %zu fields (in-game values taken)", g_flags.size());
			}
			else
			{
				int moved = 0;
				for (Flag &f : g_flags)
					if (g_watch[f.w].prev.size() == kWatchInts) { moved += g_watch[f.w].prev[f.i] != f.rest; f.rest = g_watch[f.w].prev[f.i]; f.away = false; }
				log("Menu learning: in-game values re-read after a load (%d differ from before)", moved);
			}
			g_rest_taken = true;
		}
		if (start_pressed)
		{
			++g_start_presses;
			g_open_check_at = t + 0.7;
		}
		if (g_open_check_at > 0 && t >= g_open_check_at)
		{
			g_open_check_at = -1;
			int changed = 0; std::string sample;
			for (int wi = 0; wi < int(std::size(g_watch)); ++wi)
			{
				const Watched &w = g_watch[wi];
				if (w.before.size() != kWatchInts || w.prev.size() != kWatchInts) continue;
				for (size_t i = 0; i < kWatchInts; ++i)
					if (w.before[i] != w.prev[i])
					{
						++changed;
						if (w.changes[i] < 40 && sample.size() < 900)
						{
							char b[96]; std::snprintf(b, sizeof(b), " %s+0x%zX %X->%X (%d changes)", w.cls, i * 4, w.before[i], w.prev[i], w.changes[i]);
							sample += b;
						}
					}
			}
			log("Start/Esc press %d: %d fields changed within 0.7 s; rarely-changing ones:%s", g_start_presses, changed, sample.c_str());
		}
		// Score candidates: count each move away from the in-game value right after a Start press, and each move back.
		if (!g_rest_taken) return;
		for (Flag &f : g_flags)
		{
			const Watched &w = g_watch[f.w];
			if (w.prev.size() != kWatchInts) continue;
			const bool away = w.prev[f.i] != f.rest;
			if (away && !f.away && g_open_check_at > 0) ++f.opens;
			if (!away && f.away) ++f.returns;
			f.away = away;
		}
		int best = -1;
		for (int k = 0; k < int(g_flags.size()); ++k)
		{
			const Flag &f = g_flags[k];
			if (f.opens < 2 || f.returns < 2) continue;
			const int ch = g_watch[f.w].changes[f.i];
			if (ch > 4 * (f.opens + 2)) continue; // a counter or timer, not a flag
			if (best < 0 || f.opens > g_flags[best].opens ||
				(f.opens == g_flags[best].opens && ch < g_watch[g_flags[best].w].changes[g_flags[best].i])) best = k;
		}
		if (best != g_flag && best >= 0 && false) // learning kept for the log only; the flag is fixed (see read_menu_state)
		{
			const Flag &f = g_flags[best];
			log("Menu flag chosen: %s+0x%zX (in game %X; %d openings, %d closings, %d changes in all)", g_watch[f.w].cls, f.i * 4, f.rest,
				f.opens, f.returns, g_watch[f.w].changes[f.i]);
			g_flag = best;
		}
	}

	// Learnt in build 2b (log 2026-12-18): MenuMan+0x50 is 0 in game and 8 with the Start menu open
	// (5 openings, never otherwise moved by a press). Used directly now; other values are logged so we
	// can see which menus (bonfire, shops, talk) set it.
	constexpr size_t kMenuManState = 0x50;
	uint32_t g_menu_state = 0;
	bool menu_open_now() { return g_menu_state != 0; }

	// ---------- loading screens ----------
	// The game makes the player and the position ready before the loading screen ends (test 2c: the
	// compass showed over the end of it). So after a load the compass waits until the player moves
	// or turns the camera (or 60 s). Meanwhile, fields that changed when the load began and changed back
	// before that moment are logged: one of them is likely the game's own "loading" flag.
	std::atomic<bool> g_after_load{ false };
	double g_load_start_at = 0;
	struct LoadField { std::vector<uint32_t> pre; std::vector<double> back_at; std::vector<bool> moved; };
	LoadField g_load_fields[4];

	void load_fields_begin()
	{
		for (int wi = 0; wi < 4; ++wi)
		{
			LoadField &lf = g_load_fields[wi];
			lf.pre = g_watch[wi].prev;
			lf.moved.assign(lf.pre.size(), false);
			lf.back_at.assign(lf.pre.size(), -1);
		}
	}

	void load_fields_sample()
	{
		if (!g_after_load) return;
		for (int wi = 0; wi < 4; ++wi)
		{
			LoadField &lf = g_load_fields[wi];
			const std::vector<uint32_t> &cur = g_watch[wi].prev;
			if (lf.pre.size() != cur.size()) continue;
			for (size_t i = 0; i < cur.size(); ++i)
			{
				if (cur[i] != lf.pre[i]) { lf.moved[i] = true; lf.back_at[i] = -1; }
				else if (lf.moved[i] && lf.back_at[i] < 0) lf.back_at[i] = now_s();
			}
		}
	}

	void load_fields_end(double end_at)
	{
		std::string out; int n = 0;
		for (int wi = 0; wi < 4; ++wi)
		{
			const LoadField &lf = g_load_fields[wi];
			for (size_t i = 0; i < lf.back_at.size(); ++i)
				if (lf.back_at[i] > 0 && g_watch[wi].changes.size() > i && g_watch[wi].changes[i] < 60)
				{
					++n;
					if (out.size() < 1400)
					{
						char b[112]; std::snprintf(b, sizeof(b), " %s+0x%zX back %.1f s before (%d changes)", g_watch[wi].cls, i * 4, end_at - lf.back_at[i], g_watch[wi].changes[i]);
						out += b;
					}
				}
		}
		log("Loading-flag candidates (changed when the load began, back before you moved): %d;%s", n, out.c_str());
	}

	void read_menu_state()
	{
		Watched &w = g_watch[0]; // MenuMan
		uintptr_t obj = 0, vt = 0; uint32_t v = 0;
		if (!(w.slot && mem::read(w.slot, obj) && mem::read(obj, vt) && vt == w.vt && mem::read(obj + kMenuManState, v))) v = 0;
		if (v != g_menu_state) log("Menu state (MenuMan+0x50): %X -> %X (%s)", g_menu_state, v, v ? "compass hidden" : "compass shown");
		g_menu_state = v;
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
			for (const char *cls : kCameraClasses)
				if (const uintptr_t vt = g_mod.vtable_of(cls)) g_cam_vtables[vt] = cls;
			log("%zu camera classes found by RTTI", g_cam_vtables.size());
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
		if (!g_slot_worldchr || !g_slot_fieldarea || !mem::read(g_slot_worldchr, wcm)) return false;
		if (!g_player_offset)
		{
			std::vector<uintptr_t> buf(0x4000 / 8);
			if (!mem::copy(wcm, buf.data(), buf.size() * 8)) return false;
			for (size_t q = 1; q < buf.size() && !g_player_offset; ++q)
			{
				uintptr_t vt = 0;
				if (mem::plausible_ptr(buf[q]) && mem::read(buf[q], vt) && vt == g_vt_player)
				{
					log("PlayerIns pointer at WorldChrManImp+0x%zX", q * 8);
					g_player_offset = q * 8;
				}
			}
			if (!g_player_offset) return false; // title screen: no player yet
		}
		return true;
	}

	bool read_position(Vec3 &p)
	{
		uintptr_t fa = 0, vt = 0;
		return g_slot_fieldarea && mem::read(g_slot_fieldarea, fa) && mem::read(fa, vt) && vt == g_vt_fieldarea &&
			mem::read(fa + kFieldAreaPos, p) && finite3(p.x, p.y, p.z);
	}

	Vec3 g_prev_pos; bool g_have_prev = false; double g_loaded_at = -100;
	Vec3 g_load_ref; bool g_load_ref_set = false; float g_load_cam[9] = {}; double g_load_ref_at = 0;

	void begin_load(const char *why)
	{
		if (g_after_load) return;
		g_after_load = true; g_load_ref_set = false; g_load_start_at = now_s();
		load_fields_begin();
		log("Load began (%s): compass hidden until you move or turn the camera", why);
	}
	double g_next_status_log = 0;

	void sample()
	{
		uintptr_t wcm = 0, player = 0;
		if (mem::read(g_slot_worldchr, wcm) && mem::read(wcm + g_player_offset, player) && player != g_player)
		{
			uintptr_t vt = 0;
			if (mem::read(player, vt) && vt == g_vt_player)
			{
				log("Player object %s: %llX", g_player ? "changed (loading screen?)" : "found", player);
				g_loaded_at = now_s();
				g_rest_at = now_s() + 3; g_rest_pending = true; // menus are closed right after a load
				g_player = player;
				g_have_prev = false;
				begin_load("new player object");
				uintptr_t cm = 0;
				if (g_slot_cameraman && mem::read(g_slot_cameraman, cm) && cm) { g_cameraman = cm; scan_cameras(); }
			}
		}

		Vec3 pos;
		const bool have_pos = read_position(pos);
		static bool had_pos = false;
		if (have_pos != had_pos) log("Position %s", have_pos ? "readable again" : "NOT readable (loading screen or title?)");
		if (had_pos && !have_pos) begin_load("position unreadable");
		had_pos = have_pos;
		const bool origin = std::fabs(pos.x) + std::fabs(pos.y) + std::fabs(pos.z) < 0.01f; // reads 0,0,0 during loads
		if (have_pos && origin) begin_load("position 0,0,0");

		// Camera candidates: count turns; while running, score each forward-axis variant.
		bool running = false; float move_yaw = 0;
		if (have_pos && g_have_prev)
		{
			const float dx = pos.x - g_prev_pos.x, dz = pos.z - g_prev_pos.z, d = std::sqrt(dx * dx + dz * dz);
			running = d > 0.6f && d < 15.f;
			move_yaw = std::atan2(dx, dz) * 57.29578f;
		}
		if (have_pos) { g_prev_pos = pos; g_have_prev = true; }

		for (CamCand &c : g_cam)
		{
			float m[16];
			if (!read_matrix(c.addr, m)) continue;
			float r[9]; for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) r[k * 3 + j] = m[k * 4 + j];
			float change = 0; for (int k = 0; k < 9; ++k) change += std::fabs(r[k] - c.last[k]);
			if (change > 0.02f) ++c.turns;
			std::copy(r, r + 9, c.last);
			if (running && is_rigid(m))
			{
				++c.samples;
				for (int v = 0; v < 4; ++v)
				{
					float f[3]; forward_of(m, v, f);
					if (std::fabs(f[0]) + std::fabs(f[2]) < 0.05f) continue;
					float e = std::fmod(std::fabs(std::atan2(f[0], f[2]) * 57.29578f - move_yaw), 360.f); if (e > 180.f) e = 360.f - e;
					if (e < 35.f) ++c.hits[v];
				}
			}
		}

		// The camera is fixed (CameraMan+0x30, row 2); running agreement is only logged as a check.
		const int best = g_cam.empty() ? -1 : 0, best_v = 0;
		const bool confirmed = best >= 0 && g_cam[0].samples >= 10 && g_cam[0].hits[0] >= g_cam[0].samples * 0.7f;
		if (confirmed != g_confirmed)
			log("Camera check: %d/%d running samples agree with CameraMan+0x30", g_cam[0].hits[0], g_cam[0].samples);
		g_best_cam = best; g_variant = best_v; g_confirmed = confirmed;
		if (best < 0 && g_cameraman) scan_cameras();

		if (g_after_load && have_pos && !origin && now_s() - g_loaded_at > 1.0 && !g_cam.empty())
		{
			const float *cam = g_cam[0].last;
			if (!g_load_ref_set) { g_load_ref = pos; std::copy(cam, cam + 9, g_load_cam); g_load_ref_at = now_s(); g_load_ref_set = true; }
			else
			{
				const float dx = pos.x - g_load_ref.x, dz = pos.z - g_load_ref.z;
				float turn = 0; for (int k = 0; k < 9; ++k) turn += std::fabs(cam[k] - g_load_cam[k]);
				const char *why = dx * dx + dz * dz > 0.25f ? "you moved" : turn > 0.05f ? "the camera turned" : now_s() - g_load_ref_at > 60 ? "60 s passed" : nullptr;
				if (why)
				{
					g_after_load = false;
					log("Load ended: %s, %.1f s after it began; compass shown", why, now_s() - g_load_start_at);
					load_fields_end(now_s());
				}
			}
		}

		if (now_s() >= g_next_status_log && have_pos)
		{
			float h = 0; const bool hh = best >= 0 && probe::heading_from(g_cam[best].addr, best_v, h);
			log("Status: position %.2f %.2f %.2f, heading %s%.0f, menu %s", pos.x, pos.y, pos.z, hh ? "" : "(none) ", h,
				menu_open_now() ? "open" : "closed");
			g_next_status_log = now_s() + 10;
		}

		std::lock_guard lock(g_view_lock);
		g_view.have_position = have_pos;
		if (have_pos) g_view.position = pos;
		g_view.camera_matrix = best >= 0 ? g_cam[best].addr : 0;
		g_view.camera_variant = best_v;
		g_view.variant_confirmed = confirmed;
		g_view.have_heading = best >= 0;
		g_view.in_game = g_player && have_pos && !origin && !g_after_load;
		g_view.menu_open = menu_open_now();
		g_view.status = !g_player ? "waiting for a loaded character" : !have_pos ? "position not found" :
			best < 0 ? "turn the camera: finding it" : !confirmed ? "run forward in a few directions: learning which way is forward" : "ready";
	}

	void log_mark()
	{
		int n;
		{ std::lock_guard lock(g_view_lock); n = ++g_view.marks; g_view.mark_time = now_s(); }
		Vec3 p; const bool hp = read_position(p);
		log("===== MARK %d ===== position %s %.2f %.2f %.2f", n, hp ? "" : "(unreadable)", p.x, p.y, p.z);
		for (const CamCand &c : g_cam)
		{
			if (!c.turns) continue;
			float m[16]; if (!read_matrix(c.addr, m)) continue;
			log("  cam %s turns %d hits %d/%d/%d/%d of %d  row2 (%.3f %.3f %.3f) col2 (%.3f %.3f %.3f) t (%.2f %.2f %.2f)",
				c.label.c_str(), c.turns, c.hits[0], c.hits[1], c.hits[2], c.hits[3], c.samples,
				m[8], m[9], m[10], m[2], m[6], m[10], m[12], m[13], m[14]);
		}
	}

	using XInputGetState_t = DWORD(WINAPI *)(DWORD, void *);
	struct XState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };

	void run()
	{
		log("Firekeeper Compass test build 7d started (route goal on its own level; unpin within 1 m; NPC dump probe)");
		if (!g_mod.init()) { log("Could not read the game exe's sections; stopping"); return; }
		log("Game exe at %llX, image size %llX", g_mod.base, g_mod.image.hi - g_mod.image.lo);
		HMODULE xi = LoadLibraryW(L"xinput1_4.dll");
		auto xget = xi ? reinterpret_cast<XInputGetState_t>(GetProcAddress(xi, "XInputGetState")) : nullptr;

		bool ready = false, f8_was = false, pad_was = false, start_was = false;
		double next_discover = 0, next_sample = 0, next_watch = 0;
		while (g_running)
		{
			const double t = now_s();
			if (!ready && t >= next_discover)
			{
				ready = discover();
				if (ready) watch_discover();
				next_discover = t + 3;
				if (!ready) { std::lock_guard lock(g_view_lock); g_view.status = "waiting for a loaded character"; }
			}
			if (ready && t >= next_sample) { sample(); next_sample = t + 0.5; }

			const bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
			bool pad = false;
			XState xs{};
			if (xget && xget(0, &xs) == ERROR_SUCCESS)
				pad = (xs.buttons & 0x00C0) == 0x00C0; // L3 + R3
			const bool start = ((xget && (xs.buttons & 0x0010)) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) && !input::menu_open();
			if (start && !start_was) g_start_edge = true;
			start_was = start;
			if (ready && g_player && t >= next_watch) { watch_sample(g_start_edge.exchange(false)); read_menu_state(); load_fields_sample(); next_watch = t + 0.1; }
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
		std::thread(run).detach();
	}

	void stop() { g_running = false; }

	ProbeView view() { std::lock_guard lock(g_view_lock); return g_view; }

	void request_mark() { g_mark_requested = true; }

	void note(const char *text) { log("%s", text); }

	bool live_position(Vec3 &p) { return read_position(p); }

	uintptr_t player_object() { return g_player; }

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
		std::snprintf(b, sizeof(b), "Forward axis: %s%s; marks logged: %d", variant_name(v.camera_variant), v.variant_confirmed ? " (confirmed)" : "", v.marks);
		out.push_back(b);
		std::snprintf(b, sizeof(b), "Game menu: %s (MenuMan+0x50 = %X); Start/Esc presses seen: %d", v.menu_open ? "open" : "closed", g_menu_state, g_start_presses);
		out.push_back(b);
		return out;
	}
}
