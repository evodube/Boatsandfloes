// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include <array>
#include <vector>

// The convex hull of a few hundred points (one ice slab's vertices): its corners and its face planes. Plain C++ with no
// game code, tested in tests/nif_test.cpp.
namespace nif
{
	using Vec3 = std::array<double, 3>;

	struct Plane
	{
		Vec3   normal;    // outward, unit length
		double offset;    // normal . p + offset is 0 on the plane, below 0 inside (as Havok wants it: -distance)
	};

	struct Hull
	{
		std::vector<Vec3>  corners;
		std::vector<Plane> planes;  // one per flat face (coplanar triangles merged)
	};

	// False when the points are too flat or too few to enclose anything (a sheet, a line).
	bool ConvexHull(const std::vector<Vec3>& a_points, Hull& a_out);
}
