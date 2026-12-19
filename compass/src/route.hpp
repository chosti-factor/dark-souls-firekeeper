// Route to the pinned objective over the game's navmeshes: FirekeeperCompass-route.bin, written by
// Firekeeper (python -m firekeeper.compass; format and the same search in firekeeper/route.py).
// The search runs a few thousand steps per frame, so a long route never stalls a frame.
#pragma once
#include "probe.hpp"
#include <string>
#include <vector>

namespace route
{
	// path = "...\FirekeeperCompass-route.bin"; returns a line for the log.
	std::string load(const std::wstring &path);
	bool loaded();

	// Starts a new search from start to goal (both world positions). Returns false (and a reason in
	// status()) when either end isn't near the navmesh.
	bool request(const Vec3 &start, const Vec3 &goal);
	// Runs part of the search; call once per frame. Returns true the frame a search finishes.
	bool update(int budget = 6000);
	bool searching();

	// The last finished route: smoothed points from start to goal (empty if none), its length in metres.
	const std::vector<Vec3> &points();
	float length();
	// What the last search did, for the log.
	const std::string &status();
	// Distance (flat) from p to the route's line, and the point a little ahead along it (look_ahead
	// metres past the nearest point), for the compass. False if there's no route.
	// remaining (optional): metres left along the route from the nearest point.
	bool follow(const Vec3 &p, float look_ahead, float &off_route, Vec3 &ahead, float *remaining = nullptr);
}
