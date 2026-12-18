// Probe for test build 1b. Finds at runtime, without fixed addresses:
//  - WorldChrManImp, CameraMan, FieldArea: static slots in .data whose object has that class's vtable (RTTI);
//  - the player's position: FieldArea+0x110 (float x, y, z; y up). Confirmed by test build 1: it tracked
//    the player and matched the Firelink Shrine bonfire in the map file within 1 m;
//  - camera candidates: rigid 4x4 matrices under CameraMan (CameraMan+0x30 turned with the camera in
//    build 1) and in heap objects of the game's camera classes;
//  - which axis of a candidate is "forward": learnt while the player runs (the camera mostly looks where
//    the player runs). Build 1 learnt it from a wrong position source; this one uses FieldArea.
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
		mem::snapshot();
		const auto blocks = object_graph(g_cameraman, "CameraMan", 0x1000, 0x1000, 2, 300);
		for (const Block &b : blocks) add_matrices(b);
		const size_t from_cameraman = g_cam.size();

		// Heap objects of the camera classes.
		size_t objects = 0;
		MEMORY_BASIC_INFORMATION mbi;
		std::vector<uintptr_t> buf(0x100000 / 8);
		for (uintptr_t p = 0x10000; p < 0x7FFF'FFFF'0000ull && VirtualQuery(reinterpret_cast<void *>(p), &mbi, sizeof(mbi)) == sizeof(mbi);)
		{
			const uintptr_t lo = reinterpret_cast<uintptr_t>(mbi.BaseAddress), hi = lo + mbi.RegionSize;
			if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && mbi.Protect == PAGE_READWRITE)
				for (uintptr_t c = lo; c < hi; c += buf.size() * 8)
				{
					const size_t n = std::min<size_t>(buf.size(), (hi - c) / 8);
					if (!mem::copy(c, buf.data(), n * 8)) continue;
					for (size_t q = 0; q < n; ++q)
						if (auto it = g_cam_vtables.find(buf[q]); it != g_cam_vtables.end() && objects < 200)
						{
							++objects;
							char lbl[96]; std::snprintf(lbl, sizeof(lbl), "heap %s@%llX", it->second.c_str(), c + q * 8);
							add_matrices({ c + q * 8, 0x800, lbl });
						}
				}
			if (hi <= p) break;
			p = hi;
		}
		log("Camera scan: %zu matrices under CameraMan, %zu camera-class objects on the heap, %zu matrices in all",
			from_cameraman, objects, g_cam.size());
		for (const CamCand &c : g_cam)
			log("  camera candidate %s", c.label.c_str());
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

	Vec3 g_prev_pos; bool g_have_prev = false;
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
				g_player = player;
				g_have_prev = false;
				uintptr_t cm = 0;
				if (g_slot_cameraman && mem::read(g_slot_cameraman, cm) && cm) { g_cameraman = cm; scan_cameras(); }
			}
		}

		Vec3 pos;
		const bool have_pos = read_position(pos);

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

		// Pick: best agreement while running; before that, the first turning matrix under CameraMan.
		int best = -1, best_v = 0; float best_score = -1;
		for (int i = 0; i < int(g_cam.size()); ++i)
		{
			const CamCand &c = g_cam[i];
			if (!c.turns) continue;
			for (int v = 0; v < 4; ++v)
			{
				const float score = c.samples ? float(c.hits[v]) / float(c.samples) * std::min(1.f, c.samples / 10.f) : 0.f;
				if (score > best_score) { best_score = score; best = i; best_v = v; }
			}
		}
		if (best >= 0 && best_score <= 0)
			for (int i = 0; i < int(g_cam.size()); ++i)
				if (g_cam[i].turns && g_cam[i].label.rfind("CameraMan", 0) == 0) { best = i; best_v = 0; break; }
		const bool confirmed = best >= 0 && g_cam[best].samples >= 10 && g_cam[best].hits[best_v] >= g_cam[best].samples * 0.7f;
		if (best != g_best_cam || best_v != g_variant || confirmed != g_confirmed)
			log("Camera: %s, forward = %s, %d/%d running samples agree%s", best >= 0 ? g_cam[best].label.c_str() : "none",
				variant_name(best_v), best >= 0 ? g_cam[best].hits[best_v] : 0, best >= 0 ? g_cam[best].samples : 0, confirmed ? ", CONFIRMED" : "");
		g_best_cam = best; g_variant = best_v; g_confirmed = confirmed;

		if (now_s() >= g_next_status_log && have_pos)
		{
			float h = 0; const bool hh = best >= 0 && probe::heading_from(g_cam[best].addr, best_v, h);
			log("Status: position %.2f %.2f %.2f, heading %s%.0f", pos.x, pos.y, pos.z, hh ? "" : "(none) ", h);
			g_next_status_log = now_s() + 10;
		}

		std::lock_guard lock(g_view_lock);
		g_view.have_position = have_pos;
		if (have_pos) g_view.position = pos;
		g_view.camera_matrix = best >= 0 ? g_cam[best].addr : 0;
		g_view.camera_variant = best_v;
		g_view.variant_confirmed = confirmed;
		g_view.have_heading = best >= 0;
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
		log("Firekeeper Compass test build 1b started");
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
		std::thread(run).detach();
	}

	void stop() { g_running = false; }

	ProbeView view() { std::lock_guard lock(g_view_lock); return g_view; }

	void request_mark() { g_mark_requested = true; }

	void note(const char *text) { log("%s", text); }

	bool live_position(Vec3 &p) { return read_position(p); }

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
		return out;
	}
}
