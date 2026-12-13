// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Nif.h"

#include "Hull.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace nif
{
	namespace
	{
		constexpr std::uint32_t kVersion = 0x14020007;
		constexpr std::uint32_t kSkyrimSE = 100;
		constexpr float         kHavokScale = 69.99f;          // game units per Havok unit in Skyrim's collision data
		constexpr std::uint32_t kIceMaterial = 1560365355;     // SKY_HAV_MAT_ICE, when the mesh doesn't say
		constexpr int           kMaxPieces = 400;              // slabs in one mesh
		constexpr int           kMaxStays = 400;               // clusters of pieces holding still with collision of their own
		constexpr std::size_t   kMaxParts = 20000;             // connected parts in one mesh, before they're sorted into slabs
		constexpr double        kWeld = 1.0;                   // game units: vertices this close are joined
		constexpr std::uint32_t kBsxComplex = 1u << 3;         // BSXFlags: more than one collision object
		constexpr double        kFieldShare = 0.4;             // a field has two slabs at least this share of the biggest across

		struct Bad : std::runtime_error
		{
			using std::runtime_error::runtime_error;
		};

		// ---- reading and writing little-endian data

		class In
		{
		public:
			In(std::span<const std::uint8_t> a_data, std::size_t a_pos = 0) :
				_d(a_data), _p(a_pos) {}

			template <class T>
			T Get()
			{
				Need(sizeof(T));
				T v;
				std::memcpy(&v, _d.data() + _p, sizeof(T));
				_p += sizeof(T);
				return v;
			}

			std::vector<std::uint8_t> Bytes(std::size_t a_n)
			{
				Need(a_n);
				std::vector<std::uint8_t> v(_d.begin() + _p, _d.begin() + _p + a_n);
				_p += a_n;
				return v;
			}

			std::string Sized()
			{
				const auto n = Get<std::uint32_t>();
				Need(n);
				std::string s(reinterpret_cast<const char*>(_d.data() + _p), n);
				_p += n;
				return s;
			}

			void        Skip(std::size_t a_n) { Need(a_n), _p += a_n; }
			std::size_t Pos() const { return _p; }
			std::size_t Left() const { return _d.size() - _p; }

		private:
			void Need(std::size_t a_n) const
			{
				if (_p + a_n > _d.size()) {
					throw Bad("cut short");
				}
			}

			std::span<const std::uint8_t> _d;
			std::size_t                   _p;
		};

		class Out
		{
		public:
			template <class T>
			void Put(const T& a_v)
			{
				const auto* b = reinterpret_cast<const std::uint8_t*>(&a_v);
				data.insert(data.end(), b, b + sizeof(T));
			}
			void Bytes(const std::vector<std::uint8_t>& a_b) { data.insert(data.end(), a_b.begin(), a_b.end()); }
			void Sized(const std::string& a_s)
			{
				Put(static_cast<std::uint32_t>(a_s.size()));
				data.insert(data.end(), a_s.begin(), a_s.end());
			}

			std::vector<std::uint8_t> data;
		};

		// ---- the blocks we take apart

		// NiObjectNET + NiAVObject (Skyrim SE)
		struct AV
		{
			std::int32_t              name{ -1 };
			std::vector<std::int32_t> extra;
			std::int32_t              controller{ -1 };
			std::uint32_t             flags{ 14 };
			float                     trans[3]{ 0, 0, 0 };
			float                     rot[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			float                     scale{ 1.0f };
			std::int32_t              collision{ -1 };
		};

		void ReadAV(In& a_in, AV& a_av)
		{
			a_av.name = a_in.Get<std::int32_t>();
			const auto nex = a_in.Get<std::uint32_t>();
			if (nex > 1000) {
				throw Bad("bad extra data count");
			}
			a_av.extra.resize(nex);
			for (auto& e : a_av.extra) {
				e = a_in.Get<std::int32_t>();
			}
			a_av.controller = a_in.Get<std::int32_t>();
			a_av.flags = a_in.Get<std::uint32_t>();
			for (auto& t : a_av.trans) {
				t = a_in.Get<float>();
			}
			for (auto& r : a_av.rot) {
				r = a_in.Get<float>();
			}
			a_av.scale = a_in.Get<float>();
			a_av.collision = a_in.Get<std::int32_t>();
		}

		void WriteAV(Out& a_out, const AV& a_av)
		{
			a_out.Put(a_av.name);
			a_out.Put(static_cast<std::uint32_t>(a_av.extra.size()));
			for (const auto e : a_av.extra) {
				a_out.Put(e);
			}
			a_out.Put(a_av.controller);
			a_out.Put(a_av.flags);
			for (const auto t : a_av.trans) {
				a_out.Put(t);
			}
			for (const auto r : a_av.rot) {
				a_out.Put(r);
			}
			a_out.Put(a_av.scale);
			a_out.Put(a_av.collision);
		}

		struct Node
		{
			AV                        av;
			std::vector<std::int32_t> children;
			std::vector<std::int32_t> effects;
			std::vector<std::uint8_t> tail;
		};

		Node ReadNode(const Block& a_b)
		{
			In   in(a_b.data);
			Node n;
			ReadAV(in, n.av);
			const auto nc = in.Get<std::uint32_t>();
			if (nc > 100000) {
				throw Bad("bad child count");
			}
			n.children.resize(nc);
			for (auto& c : n.children) {
				c = in.Get<std::int32_t>();
			}
			const auto ne = in.Get<std::uint32_t>();
			if (ne > 100000) {
				throw Bad("bad effect count");
			}
			n.effects.resize(ne);
			for (auto& e : n.effects) {
				e = in.Get<std::int32_t>();
			}
			n.tail = in.Bytes(in.Left());
			return n;
		}

		std::vector<std::uint8_t> WriteNode(const Node& a_n)
		{
			Out out;
			WriteAV(out, a_n.av);
			out.Put(static_cast<std::uint32_t>(a_n.children.size()));
			for (const auto c : a_n.children) {
				out.Put(c);
			}
			out.Put(static_cast<std::uint32_t>(a_n.effects.size()));
			for (const auto e : a_n.effects) {
				out.Put(e);
			}
			out.Bytes(a_n.tail);
			return out.data;
		}

		struct Shape
		{
			AV                                     av;
			float                                  sphere[4]{};
			std::int32_t                           skin{ -1 }, shader{ -1 }, alpha{ -1 };
			std::uint64_t                          desc{ 0 };
			std::uint32_t                          vsize{ 0 };
			std::vector<std::vector<std::uint8_t>> verts;
			std::vector<std::array<std::uint16_t, 3>> tris;
			std::vector<std::uint8_t>              tail;  // SSE particle data size (0), and anything after
		};

		Shape ReadShape(const Block& a_b)
		{
			In    in(a_b.data);
			Shape s;
			ReadAV(in, s.av);
			for (auto& f : s.sphere) {
				f = in.Get<float>();
			}
			s.skin = in.Get<std::int32_t>();
			s.shader = in.Get<std::int32_t>();
			s.alpha = in.Get<std::int32_t>();
			s.desc = in.Get<std::uint64_t>();
			const auto ntri = in.Get<std::uint16_t>();
			const auto nverts = in.Get<std::uint16_t>();
			const auto dsize = in.Get<std::uint32_t>();
			s.vsize = static_cast<std::uint32_t>(s.desc & 0xF) * 4;
			if (s.vsize < 12 || dsize != nverts * s.vsize + ntri * 6u) {
				throw Bad("unexpected vertex data");
			}
			s.verts.resize(nverts);
			for (auto& v : s.verts) {
				v = in.Bytes(s.vsize);
			}
			s.tris.resize(ntri);
			for (auto& t : s.tris) {
				for (auto& i : t) {
					i = in.Get<std::uint16_t>();
					if (i >= nverts) {
						throw Bad("triangle past the vertices");
					}
				}
			}
			s.tail = in.Bytes(in.Left());
			return s;
		}

		std::vector<std::uint8_t> WriteShape(const Shape& a_s)
		{
			Out out;
			WriteAV(out, a_s.av);
			for (const auto f : a_s.sphere) {
				out.Put(f);
			}
			out.Put(a_s.skin);
			out.Put(a_s.shader);
			out.Put(a_s.alpha);
			out.Put(a_s.desc);
			out.Put(static_cast<std::uint16_t>(a_s.tris.size()));
			out.Put(static_cast<std::uint16_t>(a_s.verts.size()));
			out.Put(static_cast<std::uint32_t>(a_s.verts.size() * a_s.vsize + a_s.tris.size() * 6));
			for (const auto& v : a_s.verts) {
				out.Bytes(v);
			}
			for (const auto& t : a_s.tris) {
				for (const auto i : t) {
					out.Put(i);
				}
			}
			out.Bytes(a_s.tail);
			return out.data;
		}

		Vec3 Position(const std::vector<std::uint8_t>& a_v)
		{
			float f[3];
			std::memcpy(f, a_v.data(), sizeof(f));  // Skyrim SE: positions are always full floats
			return { f[0], f[1], f[2] };
		}

		// the shape's own transform applied to a vertex: where it is under the root
		Vec3 UnderRoot(const AV& a_av, const Vec3& a_v)
		{
			const auto& m = a_av.rot;
			const double x = a_v[0] * a_av.scale, y = a_v[1] * a_av.scale, z = a_v[2] * a_av.scale;
			return { m[0] * x + m[1] * y + m[2] * z + a_av.trans[0], m[3] * x + m[4] * y + m[5] * z + a_av.trans[1],
				m[6] * x + m[7] * y + m[8] * z + a_av.trans[2] };
		}

		// Renumbers the references of an NiObjectNET at a_offset (its extra data and controller); fails on a controller.
		template <class Remap>
		void RemapNET(std::vector<std::uint8_t>& a_b, std::size_t a_offset, Remap&& a_remap)
		{
			In         in(a_b, a_offset + 4);
			const auto nex = in.Get<std::uint32_t>();
			for (std::uint32_t k = 0; k < nex; ++k) {
				std::int32_t e;
				std::memcpy(&e, a_b.data() + a_offset + 8 + 4 * k, 4);
				e = a_remap(e);
				std::memcpy(a_b.data() + a_offset + 8 + 4 * k, &e, 4);
			}
			std::int32_t controller;
			std::memcpy(&controller, a_b.data() + a_offset + 8 + 4 * nex, 4);
			if (controller >= 0) {
				throw Bad("animated property");
			}
		}

		std::size_t LightingTextureSetOffset(const std::vector<std::uint8_t>& a_b)
		{
			// BSLightingShaderProperty (SSE): shader type, NiObjectNET, flags 1 and 2, UV offset and scale, texture set
			In         in(a_b, 8);
			const auto nex = in.Get<std::uint32_t>();
			const auto o = 4 + 4 + 4 + 4 * static_cast<std::size_t>(nex) + 4 + 4 + 4 + 8 + 8;
			if (o + 4 > a_b.size()) {
				throw Bad("short shader");
			}
			return o;
		}

		bool IsExtraData(const std::string& a_t)
		{
			return a_t == "BSXFlags" || a_t == "NiStringExtraData" || a_t == "NiIntegerExtraData" || a_t == "NiBooleanExtraData" ||
			       a_t == "NiFloatExtraData" || a_t == "BSInvMarker" || a_t == "BSBound";
		}

		std::optional<std::uint32_t> ShapeMaterial(const File& a_f, std::int32_t a_shape, int a_depth = 0)
		{
			if (a_shape < 0 || a_shape >= static_cast<std::int32_t>(a_f.blocks.size()) || a_depth > 4) {
				return std::nullopt;
			}
			const auto& b = a_f.blocks[a_shape];
			In          in(b.data);
			if (b.type == "bhkMoppBvTreeShape") {
				return ShapeMaterial(a_f, in.Get<std::int32_t>(), a_depth + 1);
			}
			if (b.type == "bhkConvexVerticesShape" || b.type == "bhkBoxShape" || b.type == "bhkSphereShape" || b.type == "bhkCapsuleShape") {
				return in.Get<std::uint32_t>();
			}
			return std::nullopt;
		}

		std::optional<std::uint32_t> CollisionMaterial(const File& a_f, std::int32_t a_bodyShape)
		{
			for (const auto& b : a_f.blocks) {
				if (b.type == "bhkCompressedMeshShapeData") {
					In in(b.data);
					in.Skip(4 * 4 + 4 + 32 + 2);  // bit counts and masks, error, bounds, welding and material types
					for (int k = 0; k < 3; ++k) {  // 32-, 16- and 8-bit materials
						in.Skip(4 * static_cast<std::size_t>(in.Get<std::uint32_t>()));
					}
					if (in.Get<std::uint32_t>() > 0) {
						return in.Get<std::uint32_t>();  // the first chunk material
					}
				}
			}
			return ShapeMaterial(a_f, a_bodyShape);
		}

		// The connected pieces of a shape, as triangle lists. Vertices closer than kWeld count as one: a mesh splits its
		// vertices at UV seams, and a sculpted one often has the edges of its parts only nearly meeting.
		std::vector<std::vector<std::array<std::uint16_t, 3>>> Pieces(const Shape& a_s)
		{
			const auto       n = a_s.verts.size();
			std::vector<int> parent(n);
			for (std::size_t i = 0; i < n; ++i) {
				parent[i] = static_cast<int>(i);
			}
			auto find = [&](int a) {
				while (parent[a] != a) {
					parent[a] = parent[parent[a]];
					a = parent[a];
				}
				return a;
			};
			auto join = [&](int a, int b) {
				a = find(a);
				b = find(b);
				if (a != b) {
					parent[b] = a;
				}
			};
			std::vector<Vec3>                                     pos(n);
			std::map<std::array<long long, 3>, std::vector<int>> grid;
			for (std::size_t i = 0; i < n; ++i) {
				pos[i] = Position(a_s.verts[i]);
				const std::array<long long, 3> cell{ static_cast<long long>(std::floor(pos[i][0] / kWeld)), static_cast<long long>(std::floor(pos[i][1] / kWeld)),
					static_cast<long long>(std::floor(pos[i][2] / kWeld)) };
				for (long long dx = -1; dx <= 1; ++dx) {
					for (long long dy = -1; dy <= 1; ++dy) {
						for (long long dz = -1; dz <= 1; ++dz) {
							const auto it = grid.find({ cell[0] + dx, cell[1] + dy, cell[2] + dz });
							if (it == grid.end()) {
								continue;
							}
							for (const int j : it->second) {
								const double ex = pos[i][0] - pos[j][0], ey = pos[i][1] - pos[j][1], ez = pos[i][2] - pos[j][2];
								if (ex * ex + ey * ey + ez * ez <= kWeld * kWeld) {
									join(j, static_cast<int>(i));
								}
							}
						}
					}
				}
				grid[cell].push_back(static_cast<int>(i));
			}
			for (const auto& t : a_s.tris) {
				join(t[0], t[1]);
				join(t[0], t[2]);
			}
			std::map<int, std::vector<std::array<std::uint16_t, 3>>> groups;
			for (const auto& t : a_s.tris) {
				groups[find(t[0])].push_back(t);
			}
			std::vector<std::vector<std::array<std::uint16_t, 3>>> out;
			for (auto& [root, tris] : groups) {
				out.push_back(std::move(tris));
			}
			return out;
		}
	}

	std::vector<std::array<float, 9>> ModelTriangles(const File& a_file)
	{
		std::vector<std::array<float, 9>> out;
		if (a_file.blocks.empty() || a_file.blocks[0].type.find("Node") == std::string::npos) {
			return out;
		}
		struct Frame
		{
			double rot[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			double trans[3]{ 0, 0, 0 };
			double scale{ 1.0 };
		};
		// a child's frame inside its parent's: p_parent = R (s p) + t
		auto inside = [](const Frame& a_parent, const AV& a_av) {
			Frame f;
			for (int i = 0; i < 3; ++i) {
				for (int j = 0; j < 3; ++j) {
					double v = 0.0;
					for (int k = 0; k < 3; ++k) {
						v += a_parent.rot[3 * i + k] * a_av.rot[3 * k + j];
					}
					f.rot[3 * i + j] = v;
				}
			}
			for (int i = 0; i < 3; ++i) {
				double v = 0.0;
				for (int k = 0; k < 3; ++k) {
					v += a_parent.rot[3 * i + k] * a_av.trans[k];
				}
				f.trans[i] = a_parent.trans[i] + a_parent.scale * v;
			}
			f.scale = a_parent.scale * a_av.scale;
			return f;
		};
		std::vector<std::pair<std::int32_t, Frame>> todo;
		std::vector<bool>                           seen(a_file.blocks.size(), false);
		try {
			for (const auto c : ReadNode(a_file.blocks[0]).children) {
				todo.push_back({ c, Frame{} });
			}
		} catch (const std::exception&) {
			return out;
		}
		while (!todo.empty() && out.size() < 200000) {
			const auto [i, parent] = todo.back();
			todo.pop_back();
			if (i < 0 || i >= static_cast<std::int32_t>(a_file.blocks.size()) || seen[i]) {
				continue;
			}
			seen[i] = true;
			const auto& b = a_file.blocks[i];
			try {
				if (b.type == "BSTriShape") {
					const Shape s = ReadShape(b);
					if (s.skin >= 0) {
						continue;
					}
					const Frame f = inside(parent, s.av);
					std::vector<std::array<float, 3>> pts(s.verts.size());
					for (std::size_t v = 0; v < s.verts.size(); ++v) {
						const auto p = Position(s.verts[v]);
						for (int r = 0; r < 3; ++r) {
							pts[v][r] = static_cast<float>(f.trans[r] + f.scale * (f.rot[3 * r] * p[0] + f.rot[3 * r + 1] * p[1] + f.rot[3 * r + 2] * p[2]));
						}
					}
					for (const auto& t : s.tris) {
						out.push_back({ pts[t[0]][0], pts[t[0]][1], pts[t[0]][2], pts[t[1]][0], pts[t[1]][1], pts[t[1]][2], pts[t[2]][0], pts[t[2]][1], pts[t[2]][2] });
					}
				} else if (b.type.find("Node") != std::string::npos) {
					const Node  n = ReadNode(b);
					const Frame f = inside(parent, n.av);
					for (const auto c : n.children) {
						todo.push_back({ c, f });
					}
				}
			} catch (const std::exception&) {
				// a block it doesn't understand: left out
			}
		}
		return out;
	}

	std::uint64_t Hash(std::span<const std::uint8_t> a_data)
	{
		std::uint64_t h = 1469598103934665603ull;
		for (const auto c : a_data) {
			h ^= c;
			h *= 1099511628211ull;
		}
		return h;
	}

	bool Read(std::span<const std::uint8_t> a_data, File& a_out, std::string& a_why)
	{
		try {
			a_out = {};
			const auto nl = std::find(a_data.begin(), a_data.end(), std::uint8_t{ '\n' });
			if (nl == a_data.end() || nl - a_data.begin() > 128) {
				throw Bad("no header");
			}
			a_out.header.assign(a_data.begin(), nl);
			if (a_out.header.rfind("Gamebryo File Format", 0) != 0) {
				throw Bad("not a NIF");
			}
			In in(a_data, static_cast<std::size_t>(nl - a_data.begin()) + 1);
			a_out.version = in.Get<std::uint32_t>();
			in.Get<std::uint8_t>();  // endian: little
			a_out.userVersion = in.Get<std::uint32_t>();
			const auto nblocks = in.Get<std::uint32_t>();
			a_out.bsVersion = in.Get<std::uint32_t>();
			if (a_out.version != kVersion || a_out.bsVersion != kSkyrimSE) {
				throw Bad("not a Skyrim SE mesh");
			}
			const auto infoStart = in.Pos();
			for (int k = 0; k < 3; ++k) {
				in.Skip(in.Get<std::uint8_t>());
			}
			a_out.exportInfo.assign(a_data.begin() + infoStart, a_data.begin() + in.Pos());
			const auto               ntypes = in.Get<std::uint16_t>();
			std::vector<std::string> types(ntypes);
			for (auto& t : types) {
				t = in.Sized();
			}
			std::vector<std::uint16_t> index(nblocks);
			for (auto& i : index) {
				i = in.Get<std::uint16_t>();
				if (i >= ntypes) {
					throw Bad("bad block type");
				}
			}
			std::vector<std::uint32_t> sizes(nblocks);
			for (auto& s : sizes) {
				s = in.Get<std::uint32_t>();
			}
			const auto nstrings = in.Get<std::uint32_t>();
			in.Get<std::uint32_t>();  // longest string
			a_out.strings.resize(nstrings);
			for (auto& s : a_out.strings) {
				s = in.Sized();
			}
			in.Skip(4 * static_cast<std::size_t>(in.Get<std::uint32_t>()));  // groups
			a_out.blocks.resize(nblocks);
			for (std::uint32_t i = 0; i < nblocks; ++i) {
				a_out.blocks[i].type = types[index[i]];
				a_out.blocks[i].data = in.Bytes(sizes[i]);
			}
			const auto nroots = in.Get<std::uint32_t>();
			a_out.roots.resize(nroots);
			for (auto& r : a_out.roots) {
				r = in.Get<std::int32_t>();
			}
			return true;
		} catch (const std::exception& e) {
			a_why = e.what();
			return false;
		}
	}

	std::vector<std::uint8_t> Write(const File& a_f)
	{
		Out out;
		out.data.assign(a_f.header.begin(), a_f.header.end());
		out.data.push_back('\n');
		out.Put(a_f.version);
		out.Put(std::uint8_t{ 1 });
		out.Put(a_f.userVersion);
		out.Put(static_cast<std::uint32_t>(a_f.blocks.size()));
		out.Put(a_f.bsVersion);
		out.Bytes(a_f.exportInfo);
		std::vector<std::string> types;
		for (const auto& b : a_f.blocks) {
			if (std::find(types.begin(), types.end(), b.type) == types.end()) {
				types.push_back(b.type);
			}
		}
		out.Put(static_cast<std::uint16_t>(types.size()));
		for (const auto& t : types) {
			out.Sized(t);
		}
		for (const auto& b : a_f.blocks) {
			out.Put(static_cast<std::uint16_t>(std::find(types.begin(), types.end(), b.type) - types.begin()));
		}
		for (const auto& b : a_f.blocks) {
			out.Put(static_cast<std::uint32_t>(b.data.size()));
		}
		std::uint32_t longest = 0;
		for (const auto& s : a_f.strings) {
			longest = (std::max)(longest, static_cast<std::uint32_t>(s.size()));
		}
		out.Put(static_cast<std::uint32_t>(a_f.strings.size()));
		out.Put(longest);
		for (const auto& s : a_f.strings) {
			out.Sized(s);
		}
		out.Put(std::uint32_t{ 0 });  // groups
		for (const auto& b : a_f.blocks) {
			out.Bytes(b.data);
		}
		out.Put(static_cast<std::uint32_t>(a_f.roots.size()));
		for (const auto r : a_f.roots) {
			out.Put(r);
		}
		return out.data;
	}

	namespace
	{
		// Some triangles of a shape as a shape of their own (its other settings kept), moved to sit under a node at a_at
		// in the root's frame, with its own bounding sphere. Its collision is dropped; shader and alpha are left as they
		// were (the caller points them where they go).
		Shape Cut(const Shape& a_src, const std::vector<std::array<std::uint16_t, 3>>& a_tris, const Vec3& a_at)
		{
			std::vector<std::uint16_t> used;
			for (const auto& t : a_tris) {
				used.insert(used.end(), t.begin(), t.end());
			}
			std::sort(used.begin(), used.end());
			used.erase(std::unique(used.begin(), used.end()), used.end());
			std::unordered_map<std::uint16_t, std::uint16_t> local;
			for (std::size_t k = 0; k < used.size(); ++k) {
				local[used[k]] = static_cast<std::uint16_t>(k);
			}
			Shape s = a_src;
			s.av.collision = -1;
			for (int k = 0; k < 3; ++k) {
				s.av.trans[k] = static_cast<float>(a_src.av.trans[k] - a_at[k]);
			}
			s.verts.clear();
			for (const auto i : used) {
				s.verts.push_back(a_src.verts[i]);
			}
			s.tris.clear();
			for (const auto& t : a_tris) {
				s.tris.push_back({ local[t[0]], local[t[1]], local[t[2]] });
			}
			double l[3]{ 1e30, 1e30, 1e30 }, h[3]{ -1e30, -1e30, -1e30 };  // its bounding sphere, in its own coordinates
			for (const auto& v : s.verts) {
				const auto p = Position(v);
				for (int k = 0; k < 3; ++k) {
					l[k] = (std::min)(l[k], p[k]);
					h[k] = (std::max)(h[k], p[k]);
				}
			}
			double r = 0.0;
			for (const auto& v : s.verts) {
				const auto p = Position(v);
				double     d = 0.0;
				for (int k = 0; k < 3; ++k) {
					d += (p[k] - (l[k] + h[k]) / 2.0) * (p[k] - (l[k] + h[k]) / 2.0);
				}
				r = (std::max)(r, std::sqrt(d));
			}
			for (int k = 0; k < 3; ++k) {
				s.sphere[k] = static_cast<float>((l[k] + h[k]) / 2.0);
			}
			s.sphere[3] = static_cast<float>(r);
			return s;
		}

		// A node that holds still with collision of its own: the hull of a_points (in the root's frame), for a part that
		// stays where it is (a chip, a floe just under the water) and was covered by the field's one collision before.
		// One too flat for a hull gets some depth below it. Returns the node, or -1.
		std::int32_t FixedCollision(File& a_out, const std::string& a_name, const std::vector<Vec3>& a_points, std::uint32_t a_material,
			const std::vector<std::uint8_t>& a_bodyBytes, std::uint16_t a_coFlags, float a_havokScale)
		{
			if (a_points.size() < 4) {
				return -1;
			}
			Vec3 lo{ 1e30, 1e30, 1e30 }, hi{ -1e30, -1e30, -1e30 };
			for (const auto& p : a_points) {
				for (int k = 0; k < 3; ++k) {
					lo[k] = (std::min)(lo[k], p[k]);
					hi[k] = (std::max)(hi[k], p[k]);
				}
			}
			const Vec3        centre{ (lo[0] + hi[0]) / 2.0, (lo[1] + hi[1]) / 2.0, 0.0 };
			std::vector<Vec3> hk;
			for (const auto& p : a_points) {
				hk.push_back({ (p[0] - centre[0]) / a_havokScale, (p[1] - centre[1]) / a_havokScale, (p[2] - centre[2]) / a_havokScale });
			}
			Hull hull;
			if (!ConvexHull(hk, hull)) {
				const std::size_t n = hk.size();
				for (std::size_t i = 0; i < n; ++i) {
					hk.push_back({ hk[i][0], hk[i][1], hk[i][2] - 15.0 / a_havokScale });
				}
				if (!ConvexHull(hk, hull)) {
					return -1;
				}
			}
			auto add = [&](std::string a_type, std::vector<std::uint8_t> a_data) {
				a_out.blocks.push_back({ std::move(a_type), std::move(a_data) });
				return static_cast<std::int32_t>(a_out.blocks.size() - 1);
			};
			Out convex;
			convex.Put(a_material);
			convex.Put(0.01f);
			for (int k = 0; k < 6; ++k) {
				convex.Put(std::uint32_t{ 0 });
			}
			convex.Put(static_cast<std::uint32_t>(hull.corners.size()));
			for (const auto& c : hull.corners) {
				convex.Put(static_cast<float>(c[0]));
				convex.Put(static_cast<float>(c[1]));
				convex.Put(static_cast<float>(c[2]));
				convex.Put(0.0f);
			}
			convex.Put(static_cast<std::uint32_t>(hull.planes.size()));
			for (const auto& p : hull.planes) {
				convex.Put(static_cast<float>(p.normal[0]));
				convex.Put(static_cast<float>(p.normal[1]));
				convex.Put(static_cast<float>(p.normal[2]));
				convex.Put(static_cast<float>(p.offset));
			}
			const auto convexIndex = add("bhkConvexVerticesShape", std::move(convex.data));
			auto       body = a_bodyBytes;
			std::memcpy(body.data(), &convexIndex, 4);
			const float zero[4]{ 0, 0, 0, 0 }, identity[4]{ 0, 0, 0, 1 };
			std::memcpy(body.data() + 52, zero, 16);
			std::memcpy(body.data() + 68, identity, 16);
			const auto bodyIndex = add("bhkRigidBody", std::move(body));
			Node node;
			node.av.name = static_cast<std::int32_t>(a_out.strings.size());
			a_out.strings.push_back(a_name);
			node.av.flags = 14;
			node.av.trans[0] = static_cast<float>(centre[0]);
			node.av.trans[1] = static_cast<float>(centre[1]);
			const auto nodeIndex = add("NiNode", {});
			Out        co;
			co.Put(nodeIndex);
			co.Put(a_coFlags);
			co.Put(bodyIndex);
			node.av.collision = add("bhkCollisionObject", std::move(co.data));
			a_out.blocks[nodeIndex].data = WriteNode(node);
			return nodeIndex;
		}

	}

	SplitResult SplitIntoPieces(const File& a_in, File& a_out, float a_minPiece)
	{
		SplitResult result;
		try {
			const auto& blocks = a_in.blocks;
			if (a_in.roots.empty() || a_in.roots[0] != 0 || blocks.empty() || (blocks[0].type != "BSFadeNode" && blocks[0].type != "NiNode")) {
				throw Bad("its root isn't a plain node");
			}
			Node root = ReadNode(blocks[0]);
			if (!root.tail.empty() || !root.effects.empty() || root.av.controller >= 0) {
				throw Bad("its root has more to it than a plain node");
			}
			if (root.av.collision < 0) {
				throw Bad("its root has no collision");
			}
			auto valid = [&](std::int32_t a_i) { return a_i >= 0 && a_i < static_cast<std::int32_t>(blocks.size()); };

			// the collision we replace: its body's settings, its collision object's flags, its material
			if (!valid(root.av.collision) || blocks[root.av.collision].type != "bhkCollisionObject") {
				throw Bad("unusual collision");
			}
			In         col(blocks[root.av.collision].data);
			col.Get<std::int32_t>();  // target
			const auto coFlags = col.Get<std::uint16_t>();
			const auto bodyIndex = col.Get<std::int32_t>();
			if (!valid(bodyIndex) || (blocks[bodyIndex].type != "bhkRigidBody" && blocks[bodyIndex].type != "bhkRigidBodyT") ||
				blocks[bodyIndex].data.size() < 84) {
				throw Bad("unusual collision body");
			}
			const auto& bodyBytes = blocks[bodyIndex].data;
			std::int32_t bodyShape;
			std::memcpy(&bodyShape, bodyBytes.data(), 4);
			const auto material = CollisionMaterial(a_in, bodyShape).value_or(kIceMaterial);

			// the shapes: the opaque ones are split, the see-through ones (slush) stay as they are
			std::vector<std::int32_t> opaque, seeThrough;
			for (const auto c : root.children) {
				if (c < 0) {
					continue;
				}
				if (!valid(c) || blocks[c].type != "BSTriShape") {
					throw Bad(valid(c) ? "a " + blocks[c].type + " under its root" : "a bad child");
				}
				const Shape s = ReadShape(blocks[c]);
				if (s.skin >= 0 || !s.av.extra.empty() || s.av.controller >= 0) {
					throw Bad("skinned or animated shapes");
				}
				(s.alpha >= 0 ? seeThrough : opaque).push_back(c);
			}

			// The parts of each opaque shape. A slab reaches down through the water line (the root's z = 0, where the
			// game sets a floe) and is at least a_minPiece across; a part lying on top of one (a snow cap, a chunk of
			// ice) goes with the slab under it, and one with no slab under it (a chip of ice in the water) stays where it
			// is. A mesh with nothing through z = 0 (made to be placed some other way) has every part taken as a slab.
			// It's only a field if at least two slabs come near the biggest one in size: one floe with chips of ice
			// round it is left whole.
			struct Piece
			{
				std::int32_t                              shape;
				std::vector<std::array<std::uint16_t, 3>> tris;
				double                                    lo[3]{ 1e30, 1e30, 1e30 };
				double                                    hi[3]{ -1e30, -1e30, -1e30 };
				bool                                      slab{ false };
			};
			std::vector<Piece> pieces;
			for (const auto c : opaque) {
				const Shape s = ReadShape(blocks[c]);
				for (auto& tris : Pieces(s)) {
					Piece p{ c, std::move(tris) };
					for (const auto& t : p.tris) {
						for (const auto i : t) {
							const auto v = UnderRoot(s.av, Position(s.verts[i]));
							for (int k = 0; k < 3; ++k) {
								p.lo[k] = (std::min)(p.lo[k], v[k]);
								p.hi[k] = (std::max)(p.hi[k], v[k]);
							}
						}
					}
					p.slab = p.lo[2] < 0.0 && p.hi[2] > 0.0;
					pieces.push_back(std::move(p));
				}
			}
			if (std::none_of(pieces.begin(), pieces.end(), [](const Piece& p) { return p.slab; })) {
				for (auto& p : pieces) {
					p.slab = true;
				}
			}
			auto across = [](const Piece& a_p) { return (std::min)(a_p.hi[0] - a_p.lo[0], a_p.hi[1] - a_p.lo[1]); };
			double biggest = 0.0;
			for (auto& p : pieces) {
				p.slab = p.slab && across(p) >= a_minPiece;
				if (p.slab) {
					biggest = (std::max)(biggest, across(p));
				}
			}
			if (pieces.size() > kMaxParts) {
				throw Bad(std::to_string(pieces.size()) + " parts, too many");
			}
			// How many slabs come near the biggest: two or more, it's a field (every slab floats on its own, small ones
			// too); one, it's one floe, and if chips of ice float round it, it's split all the same, so the floe floats
			// on its own and the chips stay where they are (the smaller would-be slabs with them).
			auto isChip = [&](const Piece& a_p) { return !a_p.slab && a_p.lo[2] < 0.0 && a_p.hi[2] > 0.0; };  // in the water, small
			for (const auto& p : pieces) {
				if (p.slab && across(p) >= kFieldShare * biggest) {
					++result.bigPieces;
				}
			}
			if (result.bigPieces < 2) {
				for (auto& p : pieces) {
					p.slab = p.slab && across(p) >= kFieldShare * biggest;
				}
				if (std::none_of(pieces.begin(), pieces.end(), isChip)) {
					throw Bad("it's one piece");
				}
				result.single = true;
			}

			// each slab with what lies on it; -1: stays where it is
			std::vector<int> group(pieces.size(), -1);
			std::vector<int> slabs;
			for (std::size_t i = 0; i < pieces.size(); ++i) {
				if (pieces[i].slab) {
					group[i] = static_cast<int>(slabs.size());
					slabs.push_back(static_cast<int>(i));
				}
			}
			if (static_cast<int>(slabs.size()) > kMaxPieces) {
				throw Bad(std::to_string(slabs.size()) + " slabs, too many");
			}
			// A part lying on a slab (a snow cap, a lump of ice) goes with it: its middle over the slab, and its bottom on
			// the slab's top there (within 15 units). A floe beside a slab, in a notch of it or just under the water stays
			// where it is (or is a slab of its own), however close.
			std::vector<std::vector<std::array<double, 9>>> slabTris;
			for (const int sl : slabs) {
				const Shape                          src = ReadShape(blocks[pieces[sl].shape]);
				std::vector<std::array<double, 9>> tri;
				for (const auto& t : pieces[sl].tris) {
					std::array<double, 9> w{};
					for (int c = 0; c < 3; ++c) {
						const auto p = UnderRoot(src.av, Position(src.verts[t[c]]));
						w[3 * c] = p[0];
						w[3 * c + 1] = p[1];
						w[3 * c + 2] = p[2];
					}
					tri.push_back(w);
				}
				slabTris.push_back(std::move(tri));
			}
			auto topAt = [](const std::vector<std::array<double, 9>>& a_tris, double a_x, double a_y) {
				double top = -1e30;
				for (const auto& t : a_tris) {
					const double d = (t[4] - t[7]) * (t[0] - t[6]) + (t[6] - t[3]) * (t[1] - t[7]);
					if (std::abs(d) < 1e-9) {
						continue;
					}
					const double w1 = ((t[4] - t[7]) * (a_x - t[6]) + (t[6] - t[3]) * (a_y - t[7])) / d;
					const double w2 = ((t[7] - t[1]) * (a_x - t[6]) + (t[0] - t[6]) * (a_y - t[7])) / d;
					const double w3 = 1.0 - w1 - w2;
					if (w1 >= -1e-6 && w2 >= -1e-6 && w3 >= -1e-6) {
						top = (std::max)(top, w1 * t[2] + w2 * t[5] + w3 * t[8]);
					}
				}
				return top;
			};
			for (std::size_t i = 0; i < pieces.size(); ++i) {
				if (pieces[i].slab || isChip(pieces[i])) {
					continue;
				}
				const double cx = (pieces[i].lo[0] + pieces[i].hi[0]) / 2.0, cy = (pieces[i].lo[1] + pieces[i].hi[1]) / 2.0;
				for (std::size_t g = 0; g < slabs.size(); ++g) {
					const double top = topAt(slabTris[g], cx, cy);
					if (top > -1e29 && std::abs(pieces[i].lo[2] - top) <= 15.0 + 0.5 * (pieces[i].hi[2] - pieces[i].lo[2])) {
						group[i] = static_cast<int>(g);
						break;
					}
				}
			}

			// What stays where it is keeps collision of its own (fixed): each part of an opaque shape left on the root
			// that's big enough to stand on.
			auto stayCollision = [&](std::vector<std::int32_t>& a_children) {
				// the parts left where they are, big enough to stand on, gathered into clusters: parts of the same shape
				// within 40 units of each other (a patch of slush broken into bits) share one hull
				std::vector<std::size_t> stay;
				for (std::size_t i = 0; i < pieces.size(); ++i) {
					if (group[i] < 0 && (std::max)(pieces[i].hi[0] - pieces[i].lo[0], pieces[i].hi[1] - pieces[i].lo[1]) >= 30.0) {
						stay.push_back(i);
					}
				}
				std::vector<std::size_t> parent(stay.size());
				for (std::size_t k = 0; k < stay.size(); ++k) {
					parent[k] = k;
				}
				auto find = [&](std::size_t a) {
					while (parent[a] != a) {
						parent[a] = parent[parent[a]];
						a = parent[a];
					}
					return a;
				};
				for (std::size_t a = 0; a < stay.size(); ++a) {
					for (std::size_t b = a + 1; b < stay.size(); ++b) {
						const auto& p = pieces[stay[a]];
						const auto& q = pieces[stay[b]];
						if (p.shape == q.shape && p.lo[0] - 40.0 <= q.hi[0] && q.lo[0] - 40.0 <= p.hi[0] && p.lo[1] - 40.0 <= q.hi[1] && q.lo[1] - 40.0 <= p.hi[1]) {
							parent[find(b)] = find(a);
						}
					}
				}
				std::map<std::size_t, std::vector<Vec3>> clusters;
				for (std::size_t k = 0; k < stay.size(); ++k) {
					const auto& piece = pieces[stay[k]];
					const Shape src = ReadShape(blocks[piece.shape]);
					auto&       pts = clusters[find(k)];
					for (const auto& t : piece.tris) {
						for (const auto v : t) {
							pts.push_back(UnderRoot(src.av, Position(src.verts[v])));
						}
					}
				}
				int n = 0;
				for (const auto& [root, pts] : clusters) {
					if (n >= kMaxStays) {
						break;
					}
					char name[32];
					std::snprintf(name, sizeof(name), "HFStay%03d", n);
					if (const auto node = FixedCollision(a_out, name, pts, material, bodyBytes, coFlags, kHavokScale); node >= 0) {
						a_children.push_back(node);
						++n;
					}
				}
			};

			// One floe with chips round it: the file as it was, its floe moved under a node of its own that takes the
			// floe's own collision (exact, unlike a hull: a sculpted floe's top isn't flat), the chips left on the root.
			// The original shapes stay in the file, unused.
			if (result.single) {
				a_out = a_in;
				auto add = [&](std::string a_type, std::vector<std::uint8_t> a_data) {
					a_out.blocks.push_back({ std::move(a_type), std::move(a_data) });
					return static_cast<std::int32_t>(a_out.blocks.size() - 1);
				};
				std::unordered_map<std::int32_t, bool> taken;
				for (const auto c : seeThrough) {
					taken[ReadShape(blocks[c]).shader] = true;
				}
				auto shaderOf = [&](std::int32_t a_old) {
					if (a_old < 0 || !taken[a_old]) {
						taken[a_old] = true;
						return a_old;
					}
					const auto copy = a_out.blocks[a_old];
					return add(copy.type, copy.data);
				};
				auto shapes = [&](int a_group) {
					std::map<std::int32_t, std::vector<std::array<std::uint16_t, 3>>> perShape;
					for (std::size_t i = 0; i < pieces.size(); ++i) {
						if (group[i] == a_group) {
							auto& t = perShape[pieces[i].shape];
							t.insert(t.end(), pieces[i].tris.begin(), pieces[i].tris.end());
						}
					}
					std::vector<std::int32_t> made;
					for (auto& [shape, tris] : perShape) {
						const Shape src = ReadShape(blocks[shape]);
						Shape       cut = Cut(src, tris, { 0.0, 0.0, 0.0 });
						cut.shader = shaderOf(src.shader);
						made.push_back(add("BSTriShape", WriteShape(cut)));
					}
					return made;
				};
				for (const auto c : opaque) {  // the original shapes, now unused: emptied, pointing nowhere
					Shape e = ReadShape(blocks[c]);
					e.verts.clear();
					e.tris.clear();
					e.shader = -1;
					e.alpha = -1;
					a_out.blocks[c].data = WriteShape(e);
				}
				Node floe;
				floe.av.name = static_cast<std::int32_t>(a_out.strings.size());
				a_out.strings.push_back("HFPiece000");
				floe.av.flags = 14;
				floe.children = shapes(0);
				floe.av.collision = root.av.collision;
				const auto floeIndex = add("NiNode", WriteNode(floe));
				std::memcpy(a_out.blocks[root.av.collision].data.data(), &floeIndex, 4);  // the collision object's target

				Node outRoot = root;
				outRoot.av.collision = -1;
				outRoot.children.assign(seeThrough.begin(), seeThrough.end());
				for (const auto c : shapes(-1)) {
					outRoot.children.push_back(c);
				}
				outRoot.children.push_back(floeIndex);
				stayCollision(outRoot.children);
				a_out.blocks[0].data = WriteNode(outRoot);
				for (auto& b : a_out.blocks) {
					if (b.type == "BSXFlags" && b.data.size() >= 8) {
						std::uint32_t flags;
						std::memcpy(&flags, b.data.data() + 4, 4);
						flags |= kBsxComplex;
						std::memcpy(b.data.data() + 4, &flags, 4);
					}
				}
				result.split = true;
				result.pieces = 1;
				return result;
			}

			// the blocks kept as they are, renumbered: the root's extra data, the slush shapes, the shapes' properties
			std::vector<std::int32_t> keep{ 0 };
			auto                      keepBlock = [&](std::int32_t a_i) {
                if (a_i >= 0 && std::find(keep.begin(), keep.end(), a_i) == keep.end()) {
                    if (!valid(a_i)) {
                        throw Bad("a bad reference");
                    }
                    keep.push_back(a_i);
                }
			};
			for (const auto e : root.av.extra) {
				if (e >= 0 && (!valid(e) || !IsExtraData(blocks[e].type))) {
					throw Bad(valid(e) ? "extra data of type " + blocks[e].type : "bad extra data");
				}
				keepBlock(e);
			}
			for (const auto c : seeThrough) {
				keepBlock(c);
			}
			for (const auto c : seeThrough) {
				const Shape s = ReadShape(blocks[c]);
				keepBlock(s.shader);
				keepBlock(s.alpha);
			}
			for (const auto c : opaque) {
				const Shape s = ReadShape(blocks[c]);
				keepBlock(s.shader);  // the first shape made from it uses it, the others a copy (see shaderFor)
				keepBlock(s.alpha);
			}
			for (std::size_t k = 0; k < keep.size(); ++k) {  // texture sets of the lighting shaders
				if (blocks[keep[k]].type == "BSLightingShaderProperty") {
					std::int32_t tex;
					std::memcpy(&tex, blocks[keep[k]].data.data() + LightingTextureSetOffset(blocks[keep[k]].data), 4);
					keepBlock(tex);
				}
			}
			std::unordered_map<std::int32_t, std::int32_t> renum;
			for (std::size_t k = 0; k < keep.size(); ++k) {
				renum[keep[k]] = static_cast<std::int32_t>(k);
			}
			auto remap = [&](std::int32_t a_r) {
				if (a_r < 0) {
					return a_r;
				}
				const auto it = renum.find(a_r);
				if (it == renum.end()) {
					throw Bad("a reference to a block it drops");
				}
				return it->second;
			};

			a_out = {};
			a_out.header = a_in.header;
			a_out.version = a_in.version;
			a_out.userVersion = a_in.userVersion;
			a_out.bsVersion = a_in.bsVersion;
			a_out.exportInfo = a_in.exportInfo;
			a_out.strings = a_in.strings;
			a_out.blocks.resize(keep.size());
			a_out.roots = { 0 };
			auto addString = [&](const std::string& a_s) {
				a_out.strings.push_back(a_s);
				return static_cast<std::int32_t>(a_out.strings.size() - 1);
			};
			auto addBlock = [&](std::string a_type, std::vector<std::uint8_t> a_data) {
				a_out.blocks.push_back({ std::move(a_type), std::move(a_data) });
				return static_cast<std::int32_t>(a_out.blocks.size() - 1);
			};

			for (std::size_t k = 1; k < keep.size(); ++k) {
				const auto& b = blocks[keep[k]];
				Block       nb{ b.type, b.data };
				if (b.type == "BSTriShape") {
					Shape s = ReadShape(b);
					s.av.collision = -1;
					s.shader = remap(s.shader);
					s.alpha = remap(s.alpha);
					nb.data = WriteShape(s);
				} else if (b.type == "BSLightingShaderProperty") {
					RemapNET(nb.data, 4, remap);
					const auto   o = LightingTextureSetOffset(nb.data);
					std::int32_t tex;
					std::memcpy(&tex, nb.data.data() + o, 4);
					tex = remap(tex);
					std::memcpy(nb.data.data() + o, &tex, 4);
				} else if (b.type == "BSEffectShaderProperty" || b.type == "NiAlphaProperty") {
					RemapNET(nb.data, 0, remap);
				} else if (b.type == "BSXFlags" && nb.data.size() >= 8) {
					// it now has a collision object per slab, not one on the root: the Complex flag says so
					std::uint32_t flags;
					std::memcpy(&flags, nb.data.data() + 4, 4);
					flags |= kBsxComplex;
					std::memcpy(nb.data.data() + 4, &flags, 4);
				} else if (b.type == "BSShaderTextureSet" || IsExtraData(b.type)) {
					// nothing in them points anywhere
				} else {
					throw Bad("a " + b.type + " it can't renumber");
				}
				a_out.blocks[k] = std::move(nb);
			}

			std::vector<std::int32_t> children;
			for (const auto c : seeThrough) {
				children.push_back(remap(c));
			}
			// Each shape needs a shader property of its own: the game draws only one of the shapes sharing one. The
			// texture set can be shared.
			std::unordered_map<std::int32_t, bool> shaderTaken;
			for (const auto c : seeThrough) {
				shaderTaken[ReadShape(blocks[c]).shader] = true;
			}
			auto shaderFor = [&](std::int32_t a_old) {
				const auto kept = remap(a_old);
				if (a_old < 0 || !shaderTaken[a_old]) {
					shaderTaken[a_old] = true;
					return kept;
				}
				const auto copy = a_out.blocks[kept];
				return addBlock(copy.type, copy.data);
			};
			// one shape (in the field's own coordinates, under a_at) from some triangles of a source shape
			auto subShape = [&](const Piece& a_piece, const std::vector<std::array<std::uint16_t, 3>>& a_tris, const Vec3& a_at) {
				const Shape src = ReadShape(blocks[a_piece.shape]);
				Shape       s = Cut(src, a_tris, a_at);
				s.shader = shaderFor(src.shader);
				s.alpha = remap(src.alpha);
				return s;
			};
			// the pieces of one group, gathered per source shape (one shape each under the group's node)
			auto shapesOf = [&](const std::vector<std::size_t>& a_members) {
				std::map<std::int32_t, std::vector<std::array<std::uint16_t, 3>>> perShape;
				for (const auto i : a_members) {
					auto& t = perShape[pieces[i].shape];
					t.insert(t.end(), pieces[i].tris.begin(), pieces[i].tris.end());
				}
				return perShape;
			};
			auto pieceOf = [&](std::int32_t a_shape) -> const Piece& {
				for (const auto& p : pieces) {
					if (p.shape == a_shape) {
						return p;
					}
				}
				throw Bad("lost a shape");
			};

			// what stays where it is: on the root, without collision
			auto stay = [&](const std::vector<std::size_t>& a_members) {
				for (auto& [shape, tris] : shapesOf(a_members)) {
					children.push_back(addBlock("BSTriShape", WriteShape(subShape(pieceOf(shape), tris, { 0.0, 0.0, 0.0 }))));
				}
			};
			std::vector<std::size_t> loose;
			for (std::size_t i = 0; i < pieces.size(); ++i) {
				if (group[i] < 0) {
					loose.push_back(i);
				}
			}
			if (!loose.empty()) {
				stay(loose);
			}

			int made = 0;
			for (std::size_t g = 0; g < slabs.size(); ++g) {
				std::vector<std::size_t> members;
				double                   lo[2]{ 1e30, 1e30 }, hi[2]{ -1e30, -1e30 };
				for (std::size_t i = 0; i < pieces.size(); ++i) {
					if (group[i] == static_cast<int>(g)) {
						members.push_back(i);
						for (int k = 0; k < 2; ++k) {
							lo[k] = (std::min)(lo[k], pieces[i].lo[k]);
							hi[k] = (std::max)(hi[k], pieces[i].hi[k]);
						}
					}
				}
				const Vec3 centre{ (lo[0] + hi[0]) / 2.0, (lo[1] + hi[1]) / 2.0, 0.0 };

				// its collision: the hull of all of it (what lies on the slab is what you stand on)
				std::vector<Vec3> hk;
				for (const auto i : members) {
					const Shape src = ReadShape(blocks[pieces[i].shape]);
					for (const auto& t : pieces[i].tris) {
						for (const auto v : t) {
							const auto p = UnderRoot(src.av, Position(src.verts[v]));
							hk.push_back({ (p[0] - centre[0]) / kHavokScale, (p[1] - centre[1]) / kHavokScale, (p[2] - centre[2]) / kHavokScale });
						}
					}
				}
				Hull hull;
				if (!ConvexHull(hk, hull)) {
					stay(members);  // too flat to stand on: part of the field, without collision
					++result.flat;
					continue;
				}

				char name[32];
				std::snprintf(name, sizeof(name), "HFPiece%03d", made);
				Node node;
				node.av.name = addString(name);
				node.av.flags = 14;
				node.av.trans[0] = static_cast<float>(centre[0]);
				node.av.trans[1] = static_cast<float>(centre[1]);
				node.av.trans[2] = 0.0f;
				const auto nodeIndex = addBlock("NiNode", {});
				for (auto& [shape, tris] : shapesOf(members)) {
					node.children.push_back(addBlock("BSTriShape", WriteShape(subShape(pieceOf(shape), tris, centre))));  // keeps its name
				}

				Out convex;
				convex.Put(material);
				convex.Put(0.01f);  // radius
				for (int k = 0; k < 6; ++k) {
					convex.Put(std::uint32_t{ 0 });  // vertex and normal properties
				}
				convex.Put(static_cast<std::uint32_t>(hull.corners.size()));
				for (const auto& c : hull.corners) {
					convex.Put(static_cast<float>(c[0]));
					convex.Put(static_cast<float>(c[1]));
					convex.Put(static_cast<float>(c[2]));
					convex.Put(0.0f);
				}
				convex.Put(static_cast<std::uint32_t>(hull.planes.size()));
				for (const auto& p : hull.planes) {
					convex.Put(static_cast<float>(p.normal[0]));
					convex.Put(static_cast<float>(p.normal[1]));
					convex.Put(static_cast<float>(p.normal[2]));
					convex.Put(static_cast<float>(p.offset));
				}
				const auto convexIndex = addBlock("bhkConvexVerticesShape", std::move(convex.data));

				auto body = bodyBytes;
				std::memcpy(body.data(), &convexIndex, 4);
				const float zero[4]{ 0, 0, 0, 0 }, identity[4]{ 0, 0, 0, 1 };
				std::memcpy(body.data() + 52, zero, 16);  // no offset: the hull is in the node's own frame
				std::memcpy(body.data() + 68, identity, 16);
				const auto bodyNew = addBlock("bhkRigidBody", std::move(body));

				Out co;
				co.Put(nodeIndex);
				co.Put(coFlags);
				co.Put(bodyNew);
				node.av.collision = addBlock("bhkCollisionObject", std::move(co.data));
				a_out.blocks[nodeIndex].data = WriteNode(node);
				children.push_back(nodeIndex);
				++made;
			}
			if (made < (result.single ? 1 : 2)) {
				throw Bad(result.single ? "the floe has no depth" : "fewer than two pieces have any depth");
			}
			stayCollision(children);

			Node outRoot = root;
			for (auto& e : outRoot.av.extra) {
				e = remap(e);
			}
			outRoot.av.collision = -1;
			outRoot.children = std::move(children);
			a_out.blocks[0] = { blocks[0].type, WriteNode(outRoot) };
			result.split = true;
			result.pieces = made;
		} catch (const std::exception& e) {
			result = { false, 0, 0, result.bigPieces, false, e.what() };
			a_out = {};
		}
		return result;
	}
}
