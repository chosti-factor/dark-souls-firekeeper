#include "route.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <queue>
#include <unordered_map>
#include <utility>

namespace route
{
	namespace
	{
		struct Tri { uint32_t a, b, c; uint16_t map, pad; uint32_t first; };
		struct Link { uint32_t other, va, vb; };

		std::vector<Vec3> g_verts, g_cent;
		std::vector<Tri> g_tris;
		std::vector<uint32_t> g_first; // ntris + 1
		std::vector<Link> g_links;
		std::unordered_map<long long, std::vector<uint32_t>> g_grid; // 4 m cells (xz) -> triangles touching them
		constexpr float GRID = 4.f;
		bool g_loaded = false;

		// Search state (incremental A*).
		struct Open { float f; uint32_t t; bool operator<(const Open &o) const { return f > o.f; } };
		std::priority_queue<Open> g_open;
		std::vector<float> g_cost;
		std::vector<uint32_t> g_stamp, g_came_link; // came: link index into g_links that reached t (its owner is the previous triangle)
		std::vector<uint32_t> g_came_tri;
		std::vector<Vec3> g_pos;
		uint32_t g_gen = 0;
		int g_start = -1, g_goal = -1;
		Vec3 g_start_p, g_goal_p;
		bool g_searching = false;
		int g_expanded = 0;
		std::chrono::steady_clock::time_point g_t0;
		double g_ms = 0;

		std::vector<Vec3> g_points;
		float g_length = 0;
		std::string g_status = "Route: none yet";

		long long key(int x, int z) { return (static_cast<long long>(x) << 32) ^ static_cast<unsigned int>(z); }
		float dist(const Vec3 &a, const Vec3 &b) { const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z; return std::sqrt(x * x + y * y + z * z); }
		Vec3 mid(const Vec3 &a, const Vec3 &b) { return { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f }; }

		template <typename T> bool get(const std::vector<char> &raw, size_t &pos, T &out)
		{
			if (pos + sizeof(T) > raw.size()) return false;
			std::memcpy(&out, raw.data() + pos, sizeof(T));
			pos += sizeof(T);
			return true;
		}

		// Floor height of triangle t at p's xz, or false if p's xz is outside it.
		bool height_in(uint32_t t, const Vec3 &p, float &h)
		{
			const Vec3 &A = g_verts[g_tris[t].a], &B = g_verts[g_tris[t].b], &C = g_verts[g_tris[t].c];
			const float d = (B.z - C.z) * (A.x - C.x) + (C.x - B.x) * (A.z - C.z);
			if (std::fabs(d) < 1e-9f) return false;
			const float l1 = ((B.z - C.z) * (p.x - C.x) + (C.x - B.x) * (p.z - C.z)) / d;
			const float l2 = ((C.z - A.z) * (p.x - C.x) + (A.x - C.x) * (p.z - C.z)) / d;
			const float l3 = 1.f - l1 - l2;
			if (l1 < -1e-4f || l2 < -1e-4f || l3 < -1e-4f) return false;
			h = l1 * A.y + l2 * B.y + l3 * C.y;
			return true;
		}

		// The goal's triangle: only floors at the goal's own level (centroid within 4 m up or down), the one
		// under it or else the nearest across within 10 m. 7c: the nearest within 30 m in 3D was the
		// player's floor 20 m above an entrance with no navmesh at its height, and the line led nowhere.
		int locate_level(const Vec3 &p)
		{
			int best = -1; float best_d = 1e9f;
			const int r = int(std::ceil(10.f / GRID));
			const int gx = int(std::floor(p.x / GRID)), gz = int(std::floor(p.z / GRID));
			for (int dz = -r; dz <= r; ++dz)
				for (int dx = -r; dx <= r; ++dx)
				{
					const auto it = g_grid.find(key(gx + dx, gz + dz));
					if (it == g_grid.end()) continue;
					for (uint32_t t : it->second)
					{
						float h, d;
						if (height_in(t, p, h) && std::fabs(h - p.y) <= 4.f) d = std::fabs(h - p.y) * 0.1f;
						else
						{
							if (std::fabs(g_cent[t].y - p.y) > 4.f) continue;
							const float x = g_cent[t].x - p.x, z = g_cent[t].z - p.z;
							d = 1.f + std::sqrt(x * x + z * z);
							if (d > 11.f) continue;
						}
						if (d < best_d) { best_d = d; best = int(t); }
					}
				}
			return best;
		}

		// The triangle under p (floor from p.y - below to p.y + above), else the nearest centroid within reach.
		int locate(const Vec3 &p, float below, float above, float reach)
		{
			int best = -1; float best_d = 1e9f;
			const int r = int(std::ceil(reach / GRID));
			const int gx = int(std::floor(p.x / GRID)), gz = int(std::floor(p.z / GRID));
			for (int dz = -r; dz <= r; ++dz)
				for (int dx = -r; dx <= r; ++dx)
				{
					const auto it = g_grid.find(key(gx + dx, gz + dz));
					if (it == g_grid.end()) continue;
					for (uint32_t t : it->second)
					{
						float h, d;
						if (height_in(t, p, h) && h >= p.y - below && h <= p.y + above) d = std::fabs(h - p.y);
						else { d = 1.f + dist(p, g_cent[t]); if (d > reach + 1.f) continue; }
						if (d < best_d) { best_d = d; best = int(t); }
					}
				}
			return best;
		}

		float area(const Vec3 &a, const Vec3 &b, const Vec3 &c) { return (c.x - a.x) * (b.z - a.z) - (b.x - a.x) * (c.z - a.z); }
		bool same(const Vec3 &a, const Vec3 &b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

		// The simple stupid funnel (as Mikko Mononen describes it) in xz; portals put in (left, right)
		// order as seen walking from the previous portal's middle. Appends all points but the first.
		void funnel(const std::vector<std::pair<Vec3, Vec3>> &in, std::vector<Vec3> &out)
		{
			std::vector<std::pair<Vec3, Vec3>> P; P.reserve(in.size());
			P.push_back(in[0]);
			Vec3 prev = in[0].first;
			for (size_t i = 1; i < in.size(); ++i)
			{
				const Vec3 m = mid(in[i].first, in[i].second);
				P.push_back(area(prev, m, in[i].first) < 0 ? in[i] : std::make_pair(in[i].second, in[i].first));
				prev = m;
			}
			const Vec3 start = P.front().first, end = P.back().first;
			Vec3 apex = start, left = start, right = start;
			size_t ai = 0, li = 0, ri = 0, i = 1;
			const size_t first_out = out.size();
			while (i < P.size())
			{
				const Vec3 pl = P[i].first, pr = P[i].second;
				if (area(apex, right, pr) <= 0)
				{
					if (same(apex, right) || area(apex, left, pr) > 0) { right = pr; ri = i; }
					else { out.push_back(left); apex = left; ai = li; left = right = apex; li = ri = ai; i = ai + 1; continue; }
				}
				if (area(apex, left, pl) >= 0)
				{
					if (same(apex, left) || area(apex, right, pl) < 0) { left = pl; li = i; }
					else { out.push_back(right); apex = right; ai = ri; left = right = apex; li = ri = ai; i = ai + 1; continue; }
				}
				++i;
			}
			if (out.size() == first_out || !same(out.back(), end)) out.push_back(end);
		}

		// Stacked floors overlap in xz: the path is cut wherever it has climbed or dropped 5 m since the
		// piece began, and at gate points; each piece is smoothed on its own (firekeeper/route.py, smooth).
		void finish(uint32_t goal)
		{
			std::vector<uint32_t> links; // links walked, last to first
			for (uint32_t t = goal; t != uint32_t(g_start); t = g_came_tri[t]) links.push_back(g_came_link[t]);
			std::reverse(links.begin(), links.end());
			g_points.clear();
			g_points.push_back(g_start_p);
			std::vector<std::pair<Vec3, Vec3>> piece{ { g_start_p, g_start_p } };
			float base = g_start_p.y;
			for (uint32_t li : links)
			{
				const Link &L = g_links[li];
				const Vec3 &A = g_verts[L.va], &B = g_verts[L.vb], m = mid(A, B);
				if (L.va == L.vb || std::fabs(m.y - base) > 5.f)
				{
					piece.push_back({ m, m });
					funnel(piece, g_points);
					piece.assign(1, { m, m });
					base = m.y;
				}
				else piece.push_back({ A, B });
			}
			piece.push_back({ g_goal_p, g_goal_p });
			funnel(piece, g_points);
			g_length = 0;
			for (size_t i = 1; i < g_points.size(); ++i) g_length += dist(g_points[i - 1], g_points[i]);
			g_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_t0).count();
			char msg[300];
			std::snprintf(msg, sizeof(msg), "Route: %zu points, %.0f m by path (%.0f m straight), %zu links, %d triangles searched, %.1f ms over frames",
				g_points.size(), g_length, dist(g_start_p, g_goal_p), links.size(), g_expanded, g_ms);
			g_status = msg;
		}
	}

	std::string load(const std::wstring &path)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in) return "Route: no FirekeeperCompass-route.bin (run Firekeeper's compass export)";
		const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		size_t pos = 0;
		char magic[4]; uint32_t version, nmaps, nv, nt, nl;
		if (!get(raw, pos, magic) || std::memcmp(magic, "FKRT", 4) || !get(raw, pos, version) || version != 1 ||
			!get(raw, pos, nmaps) || !get(raw, pos, nv) || !get(raw, pos, nt) || !get(raw, pos, nl))
			return "Route: FirekeeperCompass-route.bin is not a route file (version 1)";
		pos += size_t(nmaps) * 8;
		const size_t need = pos + size_t(nv) * 12 + size_t(nt) * sizeof(Tri) + 4 + size_t(nl) * sizeof(Link);
		if (raw.size() < need) return "Route: FirekeeperCompass-route.bin is cut short";
		g_verts.resize(nv); std::memcpy(g_verts.data(), raw.data() + pos, size_t(nv) * 12); pos += size_t(nv) * 12;
		g_tris.resize(nt); std::memcpy(g_tris.data(), raw.data() + pos, size_t(nt) * sizeof(Tri)); pos += size_t(nt) * sizeof(Tri);
		uint32_t total; get(raw, pos, total);
		g_links.resize(nl); std::memcpy(g_links.data(), raw.data() + pos, size_t(nl) * sizeof(Link));
		g_first.resize(size_t(nt) + 1);
		g_cent.resize(nt);
		for (uint32_t t = 0; t < nt; ++t)
		{
			const Tri &T = g_tris[t];
			if (T.a >= nv || T.b >= nv || T.c >= nv) return "Route: bad triangle in FirekeeperCompass-route.bin";
			g_first[t] = T.first;
			const Vec3 &A = g_verts[T.a], &B = g_verts[T.b], &C = g_verts[T.c];
			g_cent[t] = { (A.x + B.x + C.x) / 3, (A.y + B.y + C.y) / 3, (A.z + B.z + C.z) / 3 };
			const int x0 = int(std::floor(std::min({ A.x, B.x, C.x }) / GRID)), x1 = int(std::floor(std::max({ A.x, B.x, C.x }) / GRID));
			const int z0 = int(std::floor(std::min({ A.z, B.z, C.z }) / GRID)), z1 = int(std::floor(std::max({ A.z, B.z, C.z }) / GRID));
			for (int z = z0; z <= z1; ++z)
				for (int x = x0; x <= x1; ++x) g_grid[key(x, z)].push_back(t);
		}
		g_first[nt] = total;
		for (const Link &L : g_links)
			if (L.other >= nt || L.va >= nv || L.vb >= nv) return "Route: bad link in FirekeeperCompass-route.bin";
		g_cost.assign(nt, 0.f); g_stamp.assign(nt, 0); g_came_link.assign(nt, 0); g_came_tri.assign(nt, 0); g_pos.assign(nt, {});
		g_loaded = true;
		char msg[200];
		std::snprintf(msg, sizeof(msg), "Route: loaded %u triangles, %u links, %u maps, %zu grid cells", nt, nl, nmaps, g_grid.size());
		return msg;
	}

	bool loaded() { return g_loaded; }
	bool searching() { return g_searching; }
	const std::vector<Vec3> &points() { return g_points; }
	float length() { return g_length; }
	const std::string &status() { return g_status; }

	bool request(const Vec3 &start, const Vec3 &goal)
	{
		g_searching = false;
		if (!g_loaded) return false;
		const int s = locate(start, 3.f, 2.f, 6.f);
		const int e = locate_level(goal);
		char msg[240];
		if (s < 0 || e < 0)
		{
			if (s < 0)
				std::snprintf(msg, sizeof(msg), "Route: you are not near the navmesh (%.1f %.1f %.1f)", start.x, start.y, start.z);
			else
				std::snprintf(msg, sizeof(msg), "Route: no walkable floor within 10 m of the objective at its height (%.1f %.1f %.1f): no line", goal.x, goal.y, goal.z);
			g_status = msg;
			if (e < 0) { g_points.clear(); g_length = 0; } // never keep a line that leads elsewhere
			return false;
		}
		g_start = s; g_goal = e; g_start_p = start; g_goal_p = goal;
		if (++g_gen == 0) { std::fill(g_stamp.begin(), g_stamp.end(), 0); g_gen = 1; }
		g_open = {};
		g_stamp[s] = g_gen; g_cost[s] = 0; g_pos[s] = start;
		g_open.push({ dist(start, g_cent[e]), uint32_t(s) });
		g_expanded = 0;
		g_searching = true;
		g_t0 = std::chrono::steady_clock::now();
		return true;
	}

	bool update(int budget)
	{
		if (!g_searching) return false;
		const Vec3 goal_c = g_cent[g_goal];
		while (budget-- > 0)
		{
			if (g_open.empty())
			{
				g_searching = false;
				g_points.clear(); g_length = 0;
				char msg[160]; std::snprintf(msg, sizeof(msg), "Route: no way found (%d triangles searched)", g_expanded);
				g_status = msg;
				return true;
			}
			const Open o = g_open.top(); g_open.pop();
			const uint32_t t = o.t;
			if (o.f > g_cost[t] + dist(g_pos[t], goal_c) + 1e-3f) continue; // stale entry
			if (t == uint32_t(g_goal)) { g_searching = false; finish(t); return true; }
			++g_expanded;
			for (uint32_t li = g_first[t]; li < g_first[t + 1]; ++li)
			{
				const Link &L = g_links[li];
				const Vec3 m = mid(g_verts[L.va], g_verts[L.vb]);
				const float c = g_cost[t] + dist(g_pos[t], m);
				if (g_stamp[L.other] != g_gen || c < g_cost[L.other])
				{
					g_stamp[L.other] = g_gen;
					g_cost[L.other] = c; g_pos[L.other] = m;
					g_came_link[L.other] = li; g_came_tri[L.other] = t;
					g_open.push({ c + dist(m, goal_c), L.other });
				}
			}
		}
		return false;
	}

	bool follow(const Vec3 &p, float look_ahead, float &off_route, Vec3 &ahead, float *remaining)
	{
		if (g_points.size() < 2) return false;
		// Nearest point on the line (flat distance; height must be within 6 m so stacked floors don't match).
		float best = 1e9f; size_t seg = 0; float along = 0;
		for (size_t i = 0; i + 1 < g_points.size(); ++i)
		{
			const Vec3 &a = g_points[i], &b = g_points[i + 1];
			const float vx = b.x - a.x, vz = b.z - a.z, len2 = vx * vx + vz * vz;
			float u = len2 > 1e-6f ? ((p.x - a.x) * vx + (p.z - a.z) * vz) / len2 : 0.f;
			u = std::clamp(u, 0.f, 1.f);
			const float qx = a.x + vx * u - p.x, qz = a.z + vz * u - p.z, qy = a.y + (b.y - a.y) * u - p.y;
			const float d = std::sqrt(qx * qx + qz * qz) + (std::fabs(qy) > 6.f ? 100.f : 0.f);
			if (d < best) { best = d; seg = i; along = u; }
		}
		off_route = best;
		if (remaining)
		{
			float r = dist(g_points[seg], g_points[seg + 1]) * (1.f - along);
			for (size_t i = seg + 1; i + 1 < g_points.size(); ++i) r += dist(g_points[i], g_points[i + 1]);
			*remaining = r;
		}
		// Walk look_ahead metres along the route from there.
		float left = look_ahead;
		Vec3 cur{ g_points[seg].x + (g_points[seg + 1].x - g_points[seg].x) * along, g_points[seg].y + (g_points[seg + 1].y - g_points[seg].y) * along,
			g_points[seg].z + (g_points[seg + 1].z - g_points[seg].z) * along };
		for (size_t i = seg + 1; i < g_points.size(); ++i)
		{
			const float d = dist(cur, g_points[i]);
			if (d >= left) { const float u = left / d; ahead = { cur.x + (g_points[i].x - cur.x) * u, cur.y + (g_points[i].y - cur.y) * u, cur.z + (g_points[i].z - cur.z) * u }; return true; }
			left -= d; cur = g_points[i];
		}
		ahead = g_points.back();
		return true;
	}
}
