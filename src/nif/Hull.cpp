// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Hull.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace nif
{
	namespace
	{
		Vec3   Sub(const Vec3& a, const Vec3& b) { return { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; }
		Vec3   Cross(const Vec3& a, const Vec3& b) { return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }; }
		double Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
		double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

		struct Face
		{
			int  a, b, c;
			Vec3 n;  // outward unit normal
			double d;
			bool alive{ true };
		};

		bool MakeFace(const std::vector<Vec3>& p, int a, int b, int c, const Vec3& a_inside, Face& f)
		{
			Vec3         n = Cross(Sub(p[b], p[a]), Sub(p[c], p[a]));
			const double len = Length(n);
			if (len < 1e-12) {
				return false;
			}
			n = { n[0] / len, n[1] / len, n[2] / len };
			double d = -Dot(n, p[a]);
			if (Dot(n, a_inside) + d > 0.0) {  // facing in: turn it round
				std::swap(b, c);
				n = { -n[0], -n[1], -n[2] };
				d = -d;
			}
			f = { a, b, c, n, d };
			return true;
		}
	}

	bool ConvexHull(const std::vector<Vec3>& a_points, Hull& a_out)
	{
		a_out = {};
		// drop repeated points (a mesh repeats them at its seams)
		std::vector<Vec3> p;
		{
			std::set<std::array<long long, 3>> seen;
			for (const auto& v : a_points) {
				const std::array<long long, 3> key{ std::llround(v[0] * 1e5), std::llround(v[1] * 1e5), std::llround(v[2] * 1e5) };
				if (seen.insert(key).second) {
					p.push_back(v);
				}
			}
		}
		if (p.size() < 4) {
			return false;
		}

		double scale = 0.0;
		for (const auto& v : p) {
			scale = (std::max)(scale, (std::max)({ std::abs(v[0]), std::abs(v[1]), std::abs(v[2]) }));
		}
		const double eps = 1e-9 * (std::max)(scale, 1.0) + 1e-9;

		// a first tetrahedron: the two points furthest apart along x, the one furthest from their line, the one furthest
		// from their plane
		int i0 = 0, i1 = 0;
		for (int i = 1; i < static_cast<int>(p.size()); ++i) {
			if (p[i][0] < p[i0][0]) {
				i0 = i;
			}
			if (p[i][0] > p[i1][0]) {
				i1 = i;
			}
		}
		if (i0 == i1) {
			// all at one x: pick any two different points
			i1 = 1;
		}
		const Vec3 axis = Sub(p[i1], p[i0]);
		if (Length(axis) < eps) {
			return false;
		}
		int    i2 = -1;
		double best = 0.0;
		for (int i = 0; i < static_cast<int>(p.size()); ++i) {
			const double dist = Length(Cross(axis, Sub(p[i], p[i0])));
			if (dist > best) {
				best = dist;
				i2 = i;
			}
		}
		if (i2 < 0 || best < eps * Length(axis)) {
			return false;  // a line
		}
		const Vec3 n0 = Cross(axis, Sub(p[i2], p[i0]));
		int        i3 = -1;
		best = 0.0;
		for (int i = 0; i < static_cast<int>(p.size()); ++i) {
			const double dist = std::abs(Dot(n0, Sub(p[i], p[i0]))) / Length(n0);
			if (dist > best) {
				best = dist;
				i3 = i;
			}
		}
		if (i3 < 0 || best < 1e-6 * (std::max)(scale, 1.0)) {
			return false;  // flat
		}
		const Vec3 inside{ (p[i0][0] + p[i1][0] + p[i2][0] + p[i3][0]) / 4.0, (p[i0][1] + p[i1][1] + p[i2][1] + p[i3][1]) / 4.0,
			(p[i0][2] + p[i1][2] + p[i2][2] + p[i3][2]) / 4.0 };

		std::vector<Face> faces;
		for (const auto [a, b, c] : { std::array{ i0, i1, i2 }, std::array{ i0, i1, i3 }, std::array{ i0, i2, i3 }, std::array{ i1, i2, i3 } }) {
			Face f;
			if (!MakeFace(p, a, b, c, inside, f)) {
				return false;
			}
			faces.push_back(f);
		}

		// add the rest one at a time: the faces it can see go, and new ones join it to the edge of that hole
		for (int i = 0; i < static_cast<int>(p.size()); ++i) {
			if (i == i0 || i == i1 || i == i2 || i == i3) {
				continue;
			}
			std::vector<int> visible;
			for (int f = 0; f < static_cast<int>(faces.size()); ++f) {
				if (faces[f].alive && Dot(faces[f].n, p[i]) + faces[f].d > eps) {
					visible.push_back(f);
				}
			}
			if (visible.empty()) {
				continue;  // inside already
			}
			std::set<std::pair<int, int>> edges;
			for (const int f : visible) {
				const auto& fc = faces[f];
				edges.insert({ fc.a, fc.b });
				edges.insert({ fc.b, fc.c });
				edges.insert({ fc.c, fc.a });
			}
			for (const int f : visible) {
				faces[f].alive = false;
			}
			for (const auto& [a, b] : edges) {
				if (edges.contains({ b, a })) {
					continue;  // inside the hole
				}
				Face f;
				if (MakeFace(p, a, b, i, inside, f)) {
					faces.push_back(f);
				}
			}
		}

		// the corners, and one plane per flat side
		std::set<int> used;
		for (const auto& f : faces) {
			if (!f.alive) {
				continue;
			}
			used.insert(f.a);
			used.insert(f.b);
			used.insert(f.c);
			bool merged = false;
			for (const auto& q : a_out.planes) {
				if (Dot(q.normal, f.n) > 1.0 - 1e-6 && std::abs(q.offset - f.d) < 1e-5 * (std::max)(scale, 1.0)) {
					merged = true;
					break;
				}
			}
			if (!merged) {
				a_out.planes.push_back({ f.n, f.d });
			}
		}
		for (const int i : used) {
			a_out.corners.push_back(p[i]);
		}
		return a_out.planes.size() >= 4;
	}
}
