// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// The mesh splitter on its own: g++ -std=c++20 -O2 tests/nif_test.cpp src/nif/Nif.cpp src/nif/Hull.cpp && ./a.out
// With mesh paths after it (and an output folder last) it also splits real meshes: ./a.out in1.nif in2.nif out/
#include "../src/nif/Hull.h"
#include "../src/nif/Nif.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace nif;

namespace
{
	int g_failed = 0;

	void Check(bool a_ok, const char* a_what)
	{
		std::printf("%s  %s\n", a_ok ? "ok  " : "FAIL", a_what);
		if (!a_ok) {
			++g_failed;
		}
	}

	struct Bytes
	{
		std::vector<std::uint8_t> d;
		template <class T>
		Bytes& operator<<(const T& a_v)
		{
			const auto* b = reinterpret_cast<const std::uint8_t*>(&a_v);
			d.insert(d.end(), b, b + sizeof(T));
			return *this;
		}
		Bytes& Sized(const std::string& a_s)
		{
			*this << static_cast<std::uint32_t>(a_s.size());
			d.insert(d.end(), a_s.begin(), a_s.end());
			return *this;
		}
	};

	void AV(Bytes& a_b, std::int32_t a_name, std::vector<std::int32_t> a_extra, std::int32_t a_collision)
	{
		a_b << a_name << static_cast<std::uint32_t>(a_extra.size());
		for (auto e : a_extra) {
			a_b << e;
		}
		a_b << std::int32_t{ -1 } << std::uint32_t{ 14 };
		for (float f : { 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 1.f }) {
			a_b << f;
		}
		a_b << a_collision;
	}

	// A box from lo to hi as 8 vertices (16 bytes each: position and one more float) and 12 triangles, added to a shape.
	void Box(std::vector<std::array<float, 3>>& a_v, std::vector<std::array<std::uint16_t, 3>>& a_t, std::array<float, 3> lo, std::array<float, 3> hi)
	{
		const auto base = static_cast<std::uint16_t>(a_v.size());
		for (int i = 0; i < 8; ++i) {
			a_v.push_back({ i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2] });
		}
		const int f[12][3] = { { 0, 2, 1 }, { 1, 2, 3 }, { 4, 5, 6 }, { 5, 7, 6 }, { 0, 1, 4 }, { 1, 5, 4 }, { 2, 6, 3 }, { 3, 6, 7 }, { 0, 4, 2 }, { 2, 4, 6 }, { 1, 3, 5 }, { 3, 7, 5 } };
		for (const auto& t : f) {
			a_t.push_back({ static_cast<std::uint16_t>(base + t[0]), static_cast<std::uint16_t>(base + t[1]), static_cast<std::uint16_t>(base + t[2]) });
		}
	}

	std::vector<std::uint8_t> Shape(std::int32_t a_name, std::int32_t a_shader, std::int32_t a_alpha, const std::vector<std::array<float, 3>>& a_v,
		const std::vector<std::array<std::uint16_t, 3>>& a_t)
	{
		Bytes b;
		AV(b, a_name, {}, -1);
		for (float f : { 0.f, 0.f, 0.f, 500.f }) {
			b << f;
		}
		b << std::int32_t{ -1 } << a_shader << a_alpha;
		b << std::uint64_t{ 0x0004000000000004ull };  // 16-byte vertices, positions
		b << static_cast<std::uint16_t>(a_t.size()) << static_cast<std::uint16_t>(a_v.size())
		  << static_cast<std::uint32_t>(a_v.size() * 16 + a_t.size() * 6);
		for (const auto& v : a_v) {
			b << v[0] << v[1] << v[2] << 0.0f;
		}
		for (const auto& t : a_t) {
			b << t[0] << t[1] << t[2];
		}
		b << std::uint32_t{ 0 };  // particle data size
		return b.d;
	}

	// a field: two boxes of ice in one shape, a sheet of slush, a texture set, and one collision for the lot
	File Field()
	{
		File f;
		f.header = "Gamebryo File Format, Version 20.2.0.7";
		f.version = 0x14020007;
		f.userVersion = 12;
		f.bsVersion = 100;
		f.exportInfo = { 1, 0, 1, 0, 1, 0 };
		f.strings = { "Field", "BSX", "Ice:0", "Slush" };
		f.roots = { 0 };
		// 0 root, 1 BSXFlags, 2 ice shape, 3 shader, 4 texture set, 5 slush shape, 6 alpha, 7 collision object, 8 body, 9 shape
		Bytes root;
		AV(root, 0, { 1 }, 7);
		root << std::uint32_t{ 2 } << std::int32_t{ 2 } << std::int32_t{ 5 } << std::uint32_t{ 0 };
		Bytes bsx;
		bsx << std::int32_t{ 1 } << std::uint32_t{ 130 };
		std::vector<std::array<float, 3>>         iv;
		std::vector<std::array<std::uint16_t, 3>> it;
		Box(iv, it, { -500, -200, -80 }, { -100, 200, 30 });
		Box(iv, it, { 100, -150, -60 }, { 450, 250, 25 });
		std::vector<std::array<float, 3>>         sv{ { -800, -800, -2 }, { 800, -800, -2 }, { -800, 800, -2 }, { 800, 800, -2 } };
		std::vector<std::array<std::uint16_t, 3>> st{ { 0, 1, 2 }, { 1, 3, 2 } };
		Bytes shader;
		shader << std::uint32_t{ 0 } << std::int32_t{ -1 } << std::uint32_t{ 0 } << std::int32_t{ -1 } << std::uint32_t{ 0x82400301 } << std::uint32_t{ 0x8021 };
		shader << 0.f << 0.f << 1.f << 1.f << std::int32_t{ 4 };
		for (int k = 0; k < 20; ++k) {
			shader << 0.5f;  // the rest of a lighting shader, nothing pointing anywhere
		}
		Bytes tex;
		tex << std::uint32_t{ 2 };
		tex.Sized("textures\\ice.dds").Sized("textures\\ice_n.dds");
		Bytes alpha;
		alpha << std::int32_t{ -1 } << std::uint32_t{ 0 } << std::int32_t{ -1 } << std::uint16_t{ 0x12ec } << std::uint8_t{ 128 };
		Bytes co;
		co << std::int32_t{ 0 } << std::uint16_t{ 0x81 } << std::int32_t{ 8 };
		Bytes body;
		body << std::int32_t{ 9 };
		while (body.d.size() < 250) {
			body << std::uint8_t{ 0x11 };
		}
		Bytes cvs;
		cvs << std::uint32_t{ 1560365355 } << 0.01f;
		for (int k = 0; k < 6; ++k) {
			cvs << std::uint32_t{ 0 };
		}
		cvs << std::uint32_t{ 0 } << std::uint32_t{ 0 };
		f.blocks = { { "BSFadeNode", root.d }, { "BSXFlags", bsx.d }, { "BSTriShape", Shape(2, 3, -1, iv, it) }, { "BSLightingShaderProperty", shader.d },
			{ "BSShaderTextureSet", tex.d }, { "BSTriShape", Shape(3, 3, 6, sv, st) }, { "NiAlphaProperty", alpha.d }, { "bhkCollisionObject", co.d },
			{ "bhkRigidBody", body.d }, { "bhkConvexVerticesShape", cvs.d } };
		return f;
	}

	std::int32_t I32(const std::vector<std::uint8_t>& a_d, std::size_t a_o)
	{
		std::int32_t v;
		std::memcpy(&v, a_d.data() + a_o, 4);
		return v;
	}
	std::uint32_t U32(const std::vector<std::uint8_t>& a_d, std::size_t a_o) { return static_cast<std::uint32_t>(I32(a_d, a_o)); }

	int Count(const File& a_f, const char* a_type)
	{
		int n = 0;
		for (const auto& b : a_f.blocks) {
			n += b.type == a_type;
		}
		return n;
	}

	// the BSTriShapes the game draws: under the root, through its nodes
	std::vector<std::int32_t> DrawnShapes(const File& a_f)
	{
		std::vector<std::int32_t> out, todo{ 0 };
		while (!todo.empty()) {
			const auto i = todo.back();
			todo.pop_back();
			if (i < 0 || i >= static_cast<std::int32_t>(a_f.blocks.size())) {
				continue;
			}
			const auto& b = a_f.blocks[i];
			if (b.type == "BSTriShape") {
				out.push_back(i);
			} else if (b.type == "NiNode" || b.type == "BSFadeNode") {
				std::size_t o = 4;
				o += 4 + 4 * U32(b.data, o);  // extra data
				o += 4 + 4 + 52 + 4;          // controller, flags, transform, collision
				const auto n = U32(b.data, o);
				for (std::uint32_t k = 0; k < n; ++k) {
					todo.push_back(I32(b.data, o + 4 + 4 * k));
				}
			}
		}
		return out;
	}

	std::uint16_t VertsOf(const Block& a_b)
	{
		std::uint16_t nv;
		std::memcpy(&nv, a_b.data.data() + 4 + 4 + 4 * U32(a_b.data, 4) + 4 + 4 + 52 + 4 + 16 + 12 + 8 + 2, 2);
		return nv;
	}

	// vertex and triangle totals over every BSTriShape
	std::pair<long, long> Totals(const File& a_f)
	{
		long v = 0, t = 0;
		for (const auto& b : a_f.blocks) {
			if (b.type == "BSTriShape") {
				std::size_t o = 4 + 4 + 4 * U32(b.data, 4) + 4 + 4 + 52 + 4 + 16 + 12 + 8;
				std::uint16_t nt, nv;
				std::memcpy(&nt, b.data.data() + o, 2);
				std::memcpy(&nv, b.data.data() + o + 2, 2);
				v += nv;
				t += nt;
			}
		}
		return { v, t };
	}
}

int main(int argc, char** argv)
{
	// ---- the hull
	{
		Hull h;
		std::vector<Vec3> box;
		for (int i = 0; i < 8; ++i) {
			box.push_back({ i & 1 ? 2.0 : -1.0, i & 2 ? 1.5 : -0.5, i & 4 ? 0.4 : -1.2 });
		}
		box.push_back({ 0.5, 0.5, -0.4 });  // inside
		box.push_back({ 2.0, 1.5, 0.4 });   // a repeat
		Check(ConvexHull(box, h) && h.corners.size() == 8 && h.planes.size() == 6, "a box's hull: its 8 corners and 6 sides");

		std::mt19937                     rng(7);
		std::uniform_real_distribution<> u(-3.0, 3.0);
		std::vector<Vec3>                pts;
		for (int i = 0; i < 300; ++i) {
			pts.push_back({ u(rng), u(rng) * 0.6, u(rng) * 0.2 });
		}
		bool ok = ConvexHull(pts, h), inside = true;
		for (const auto& p : pts) {
			for (const auto& q : h.planes) {
				inside = inside && q.normal[0] * p[0] + q.normal[1] * p[1] + q.normal[2] * p[2] + q.offset < 1e-6;
			}
		}
		bool onHull = true;
		for (const auto& c : h.corners) {
			double best = -1e9;
			for (const auto& q : h.planes) {
				best = (std::max)(best, q.normal[0] * c[0] + q.normal[1] * c[1] + q.normal[2] * c[2] + q.offset);
			}
			onHull = onHull && std::abs(best) < 1e-6;
		}
		Check(ok && inside && onHull, "300 random points: every one inside the hull, every corner on it");

		std::vector<Vec3> flat{ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, { 0.5, 0.3, 0 } };
		Check(!ConvexHull(flat, h), "a flat sheet has no hull");
	}

	// ---- reading and writing
	{
		const File f = Field();
		const auto bytes = Write(f);
		File       back;
		std::string why;
		Check(Read(bytes, back, why) && back.blocks.size() == f.blocks.size() && Write(back) == bytes, "a mesh reads back exactly as written");
		std::vector<std::uint8_t> le{ 'x', '\n', 1, 2 };
		Check(!Read(le, back, why), "something that isn't a NIF is refused");
	}

	// ---- splitting a field
	{
		const File  f = Field();
		File        out;
		const auto  r = SplitIntoPieces(f, out, 56.0f);
		Check(r.split && r.pieces == 2 && r.flat == 0, "a field of two boxes splits into two pieces");
		std::string why;
		File        back;
		Check(Read(Write(out), back, why), "...and the result reads back");
		Check(Totals(f) == Totals(back), "...with every vertex and triangle kept");
		Check(Count(back, "NiNode") == 2 && Count(back, "bhkConvexVerticesShape") == 2 && Count(back, "bhkRigidBody") == 2 && Count(back, "bhkCollisionObject") == 2,
			"...each piece its own node, collision object, body and hull");
		Check(Count(back, "BSShaderTextureSet") == 1 && Count(back, "NiAlphaProperty") == 1 && Count(back, "BSXFlags") == 1,
			"...sharing the one texture set, alpha and flags");

		bool refsOk = true, hullsOk = true, namesOk = true;
		for (std::size_t i = 0; i < back.blocks.size(); ++i) {
			const auto& b = back.blocks[i];
			auto        typeAt = [&](std::int32_t a_r) { return a_r >= 0 && a_r < static_cast<std::int32_t>(back.blocks.size()) ? back.blocks[a_r].type : std::string("none"); };
			if (b.type == "BSTriShape") {
				const std::size_t o = 4 + 4 + 0 + 4 + 4 + 52 + 4 + 16 + 4;
				refsOk = refsOk && typeAt(I32(b.data, o)) == "BSLightingShaderProperty";
				const auto name = back.strings[I32(b.data, 0)];
				namesOk = namesOk && (name == "Ice:0" || name == "Slush");
			} else if (b.type == "bhkCollisionObject") {
				refsOk = refsOk && typeAt(I32(b.data, 0)) == "NiNode" && typeAt(I32(b.data, 6)) == "bhkRigidBody";
			} else if (b.type == "bhkRigidBody") {
				refsOk = refsOk && typeAt(I32(b.data, 0)) == "bhkConvexVerticesShape";
			} else if (b.type == "bhkConvexVerticesShape") {
				hullsOk = hullsOk && U32(b.data, 0) == 1560365355 && U32(b.data, 32) == 8 && U32(b.data, 36 + 8 * 16) == 6;
			} else if (b.type == "BSLightingShaderProperty") {
				refsOk = refsOk && typeAt(I32(b.data, 4 + 4 + 4 + 4 + 4 + 4 + 16)) == "BSShaderTextureSet";
			}
		}
		Check(refsOk, "...every reference points at the right kind of block");
		bool complex = false;
		for (const auto& b : back.blocks) {
			if (b.type == "BSXFlags") {
				complex = (U32(b.data, 4) & 8u) != 0 && (U32(b.data, 4) & 130u) == 130u;
			}
		}
		Check(complex, "...and its BSXFlags keep what they had and say Complex (a collision object per slab)");
		std::vector<std::int32_t> shaders;
		for (const auto& b : back.blocks) {
			if (b.type == "BSTriShape") {
				shaders.push_back(I32(b.data, 4 + 4 + 0 + 4 + 4 + 52 + 4 + 16 + 4));
			}
		}
		std::sort(shaders.begin(), shaders.end());
		Check(shaders.size() == 3 && std::adjacent_find(shaders.begin(), shaders.end()) == shaders.end(),
			"...each shape with a shader property of its own (the game draws only one of shapes sharing one)");
		Check(hullsOk, "...each hull is its box (8 corners, 6 sides) in the field's ice material");
		Check(namesOk, "...and the shapes keep their names (texture swaps still find them)");

		File one = Field();
		auto& root = one.blocks[0].data;
		// drop the second box: one piece, nothing to split
		File  single;
		{
			std::vector<std::array<float, 3>>         iv;
			std::vector<std::array<std::uint16_t, 3>> it;
			Box(iv, it, { -500, -200, -80 }, { -100, 200, 30 });
			one.blocks[2].data = Shape(2, 3, -1, iv, it);
		}
		(void)root;
		const auto r1 = SplitIntoPieces(one, single, 56.0f);
		Check(!r1.split && !r1.why.empty(), "one piece isn't split (and it says why)");

		// a snow cap lying on the first slab goes with it; a chunk lying on its own (no slab under it) stays put
		File capped = Field();
		{
			std::vector<std::array<float, 3>>         iv;
			std::vector<std::array<std::uint16_t, 3>> it;
			Box(iv, it, { -500, -200, -80 }, { -100, 200, 30 });
			Box(iv, it, { 100, -150, -60 }, { 450, 250, 25 });
			Box(iv, it, { -400, -100, 30 }, { -200, 100, 55 });   // the cap
			Box(iv, it, { 700, 600, 5 }, { 760, 650, 20 });       // the stray chunk
			capped.blocks[2].data = Shape(2, 3, -1, iv, it);
		}
		File       cappedOut;
		const auto rc = SplitIntoPieces(capped, cappedOut, 56.0f);
		Check(rc.split && rc.pieces == 2, "a snow cap rides with the slab under it, not as a slab of its own");
		Check(Totals(capped) == Totals(cappedOut), "...and nothing is lost (the stray chunk stays on the field)");
		int capNode = 0;
		for (const auto& b : cappedOut.blocks) {
			if (b.type == "BSTriShape" && b.data.size() > 200) {
				std::size_t o = 4 + 4 + 0 + 4 + 4 + 52 + 4 + 16 + 12 + 8;
				std::uint16_t nv;
				std::memcpy(&nv, b.data.data() + o + 2, 2);
				capNode += nv == 16;  // the slab and its cap: 16 vertices in one shape
			}
		}
		Check(capNode == 1, "...in the same shape under the slab's node");

		// one big floe with chips of ice round it (a 3D floe replacer) is one floe, not a field
		File chipped = Field();
		{
			std::vector<std::array<float, 3>>         iv;
			std::vector<std::array<std::uint16_t, 3>> it;
			Box(iv, it, { -900, -800, -40 }, { 800, 900, 30 });
			for (int k = 0; k < 12; ++k) {
				const float x = -1000.f + 170.f * static_cast<float>(k);
				Box(iv, it, { x, 1000, -5 }, { x + 60, 1070, 5 });  // a chip in the water, ~0.9 m
			}
			chipped.blocks[2].data = Shape(2, 3, -1, iv, it);
		}
		File       chippedOut;
		const auto rch = SplitIntoPieces(chipped, chippedOut, 56.0f);
		Check(rch.split && rch.single && rch.pieces == 1, "one big floe with chips of ice round it gets a piece of its own...");
		Check(Totals(chipped) == Totals(chippedOut), "...nothing lost (the original shape left emptied)");
		std::vector<int> shapeVerts;
		for (const auto i : DrawnShapes(chippedOut)) {
			shapeVerts.push_back(VertsOf(chippedOut.blocks[i]));
		}
		std::sort(shapeVerts.begin(), shapeVerts.end());
		Check(shapeVerts == std::vector<int>{ 4, 8, 96 },
			"...and the chips stay where they are, not in it (drawn: slush 4, floe 8, chips 96 vertices)");
		std::int32_t floeNode = -1;
		int          stays = 0;
		for (std::size_t i = 0; i < chippedOut.blocks.size(); ++i) {
			if (chippedOut.blocks[i].type == "NiNode") {
				const auto name = chippedOut.strings[I32(chippedOut.blocks[i].data, 0)];
				floeNode = name == "HFPiece000" ? static_cast<std::int32_t>(i) : floeNode;
				stays += name.starts_with("HFStay");
			}
		}
		Check(stays == 12, "...and each chip keeps collision of its own, holding still (12)");
		const auto& coBlock = chippedOut.blocks[7];  // the field's own collision object, kept where it was
		Check(coBlock.type == "bhkCollisionObject" && I32(coBlock.data, 0) == floeNode && Count(chippedOut, "bhkConvexVerticesShape") == 1 + stays &&
				  I32(chippedOut.blocks[0].data, 4 + 4 + 4 + 4 + 4 + 52) == -1,
			"...the floe keeps its own collision (moved onto its node), the root none");
		File        chippedBack;
		std::string chippedWhy;
		Check(Read(Write(chippedOut), chippedBack, chippedWhy), "...and it reads back");

		// a chip of ice floating at a slab's corner (inside its box) stays: only what lies on a slab goes with it
		File corner = Field();
		{
			std::vector<std::array<float, 3>>         iv;
			std::vector<std::array<std::uint16_t, 3>> it;
			Box(iv, it, { -500, -200, -80 }, { -100, 200, 30 });
			Box(iv, it, { 100, -150, -60 }, { 450, 250, 25 });
			Box(iv, it, { -495, -195, -6 }, { -470, -170, 6 });  // a chip, in the water, over the first slab's corner
			corner.blocks[2].data = Shape(2, 3, -1, iv, it);
		}
		File       cornerOut;
		const auto rco = SplitIntoPieces(corner, cornerOut, 56.0f);
		int        biggestPiece = 0;
		for (const auto& b : cornerOut.blocks) {
			if (b.type == "BSTriShape" && b.data.size() > 200) {
				std::uint16_t nv;
				std::memcpy(&nv, b.data.data() + 4 + 4 + 0 + 4 + 4 + 52 + 4 + 16 + 12 + 8 + 2, 2);
				biggestPiece = (std::max)(biggestPiece, static_cast<int>(nv));
			}
		}
		Check(rco.split && rco.pieces == 2 && biggestPiece == 8, "a chip in the water beside a slab stays where it is");

		// a slab sculpted in parts whose edges only nearly meet is still one slab
		File seams = Field();
		{
			std::vector<std::array<float, 3>>         iv;
			std::vector<std::array<std::uint16_t, 3>> it;
			Box(iv, it, { -500, -200, -80 }, { -300, 200, 30 });
			Box(iv, it, { -299.6f, -200, -80 }, { -100, 200, 30 });  // 0.4 units off its neighbour
			Box(iv, it, { 100, -150, -60 }, { 450, 250, 25 });
			seams.blocks[2].data = Shape(2, 3, -1, iv, it);
		}
		File       seamsOut;
		const auto rs = SplitIntoPieces(seams, seamsOut, 56.0f);
		Check(rs.split && rs.pieces == 2, "parts of a slab whose edges nearly meet stay one slab");

		Check(ModelTriangles(Field()).size() == 26, "a model's triangles can be read (two boxes and a sheet of slush: 26)");

		File noCol = Field();
		std::memcpy(noCol.blocks[0].data.data() + 4 + 4 + 4 + 4 + 4 + 52, "\xff\xff\xff\xff", 4);  // root collision: none
		File nc;
		Check(!SplitIntoPieces(noCol, nc, 56.0f).split, "a field with no collision isn't split");
	}

	// ---- real meshes, when given
	if (argc >= 3) {
		const std::filesystem::path outDir = argv[argc - 1];
		std::filesystem::create_directories(outDir);
		for (int i = 1; i < argc - 1; ++i) {
			std::ifstream             in(argv[i], std::ios::binary);
			std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			File                      f, out;
			std::string               why;
			if (!Read(data, f, why)) {
				std::printf("%s: can't read (%s)\n", argv[i], why.c_str());
				continue;
			}
			const auto r = SplitIntoPieces(f, out, 56.0f);
			if (!r.split) {
				std::printf("%s: not split (%s)\n", argv[i], r.why.c_str());
				continue;
			}
			const auto bytes = Write(out);
			const auto path = outDir / std::filesystem::path(argv[i]).filename();
			std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			const auto [v0, t0] = Totals(f);
			const auto [v1, t1] = Totals(out);
			std::printf("%s: %d pieces, %d flat; %ld/%ld vertices, %ld/%ld triangles -> %s\n", argv[i], r.pieces, r.flat, v1, v0, t1, t0, path.string().c_str());
		}
	}

	std::printf("%s\n", g_failed ? "SOME TESTS FAILED" : "all tests passed");
	return g_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
