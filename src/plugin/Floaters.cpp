// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Floaters.h"

#include "Settings.h"
#include "Split.h"

#include "../nif/Nif.h"

#include "../sim/Float.h"

namespace Floaters
{
	namespace
	{
		using floatsim::Kind;
		using StateType = RE::hkpCharacterStateType;
		using MotionType = RE::hkpMotion::MotionType;

		constexpr float  kUnits = 69.991249f;  // game units per metre
		constexpr double kDeg = floatsim::kPi / 180.0;

		// ---------------------------------------------------------------------------------------------------------
		// Rotations: quaternions (x, y, z, w) for Havok, NiMatrix3 for the scene graph, both turning a point p into M p

		struct Quat
		{
			double x{ 0.0 }, y{ 0.0 }, z{ 0.0 }, w{ 1.0 };
		};

		Quat FromRotationVector(const RE::NiPoint3& a_r)
		{
			const double angle = std::sqrt(static_cast<double>(a_r.x) * a_r.x + static_cast<double>(a_r.y) * a_r.y + static_cast<double>(a_r.z) * a_r.z);
			if (angle < 1e-9) {
				return {};
			}
			const double s = std::sin(angle * 0.5) / angle;
			return { a_r.x * s, a_r.y * s, a_r.z * s, std::cos(angle * 0.5) };
		}

		// b turned by a (a applied after b)
		Quat Mul(const Quat& a, const Quat& b)
		{
			return {
				a.w * b.x + b.w * a.x + a.y * b.z - a.z * b.y,
				a.w * b.y + b.w * a.y + a.z * b.x - a.x * b.z,
				a.w * b.z + b.w * a.z + a.x * b.y - a.y * b.x,
				a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
			};
		}

		RE::NiMatrix3 ToMatrix(const Quat& q)
		{
			RE::NiMatrix3 m;
			const double  xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
			const double  xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
			const double  wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
			m.entry[0][0] = static_cast<float>(1.0 - 2.0 * (yy + zz));
			m.entry[0][1] = static_cast<float>(2.0 * (xy - wz));
			m.entry[0][2] = static_cast<float>(2.0 * (xz + wy));
			m.entry[1][0] = static_cast<float>(2.0 * (xy + wz));
			m.entry[1][1] = static_cast<float>(1.0 - 2.0 * (xx + zz));
			m.entry[1][2] = static_cast<float>(2.0 * (yz - wx));
			m.entry[2][0] = static_cast<float>(2.0 * (xz - wy));
			m.entry[2][1] = static_cast<float>(2.0 * (yz + wx));
			m.entry[2][2] = static_cast<float>(1.0 - 2.0 * (xx + yy));
			return m;
		}

		RE::NiPoint3 ToPoint(const RE::hkVector4& a_v)
		{
			float f[4];
			_mm_storeu_ps(f, a_v.quad);
			return { f[0], f[1], f[2] };
		}

		Quat ToQuat(const RE::hkQuaternion& a_q)
		{
			float f[4];
			_mm_storeu_ps(f, a_q.vec.quad);
			return { f[0], f[1], f[2], f[3] };
		}

		RE::hkVector4 ToHk(const RE::NiPoint3& a_p) { return RE::hkVector4(a_p.x, a_p.y, a_p.z, 0.0f); }

		RE::hkQuaternion ToHk(const Quat& a_q)
		{
			RE::hkQuaternion q;
			q.vec = RE::hkVector4(static_cast<float>(a_q.x), static_cast<float>(a_q.y), static_cast<float>(a_q.z), static_cast<float>(a_q.w));
			return q;
		}

		float Dot(const RE::NiPoint3& a, const RE::NiPoint3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

		RE::NiPoint3 Cross(const RE::NiPoint3& a, const RE::NiPoint3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

		float Length(const RE::NiPoint3& a) { return std::sqrt(Dot(a, a)); }

		// the shortest turn taking direction a to direction b
		Quat FromTo(const RE::NiPoint3& a, const RE::NiPoint3& b)
		{
			const RE::NiPoint3 axis = Cross(a, b);
			const float        s = Length(axis);
			if (s < 1e-6f) {
				return {};
			}
			const float angle = std::atan2(s, Dot(a, b));
			return FromRotationVector(axis * (angle / s));
		}

		float FlatDistanceSq(const RE::NiPoint3& a, const RE::NiPoint3& b)
		{
			const float dx = a.x - b.x, dy = a.y - b.y;
			return dx * dx + dy * dy;
		}

		bool SamePlace(const RE::NiPoint3& a, const RE::NiPoint3& b, float a_tolerance)
		{
			return std::abs(a.x - b.x) <= a_tolerance && std::abs(a.y - b.y) <= a_tolerance && std::abs(a.z - b.z) <= a_tolerance;
		}

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		const char* KindName(Kind a_kind) { return a_kind == Kind::kIce ? "ice" : "boat"; }

		bool KindEnabled(Kind a_kind)
		{
			const auto& s = Settings::Get();
			return a_kind == Kind::kIce ? s.ice : s.boats;
		}

		std::string ModelOf(const RE::TESForm* a_base)
		{
			if (const auto model = a_base ? a_base->As<RE::TESModel>() : nullptr) {
				if (const char* path = model->GetModel(); path && *path) {
					return path;
				}
			}
			return {};
		}

		// Each thing worth saying about a model, said once a session (the Sea of Ghosts would say it hundreds of times).
		std::unordered_set<std::string> g_said;

		void SayOnce(const std::string& a_key, const std::string& a_text)
		{
			if (g_said.insert(a_key).second) {
				SKSE::log::info("{}", a_text);
			}
		}

		// ---------------------------------------------------------------------------------------------------------
		// Which base objects float, by their model path. Cached per base object; cleared when the settings load.

		std::unordered_map<RE::FormID, std::int8_t> g_classes;  // -1: doesn't float, else a Kind

		// The game's own boat and ship records. Ship replacers (DK's Realistic Nord Ships and the like) point these at
		// meshes of their own, often with no word of ours in the path (BSTamriel\...\shipnordtradeship.nif for the
		// longboats), so these are boats whatever model they have; the model still has to pass Exclude (the vanilla
		// animated rowboats stay out) and everything a boat has to be in the water. Any other record showing one of their
		// models is a boat too (a replacer's own copy of a record, Realistic Nord Ships' ShipLongBoat03).
		bool IsGameBoat(const RE::TESForm* a_base, const std::string& a_lowerPath)
		{
			static const std::unordered_set<RE::FormID> ids = [] {
				std::unordered_set<RE::FormID> set{
					0x00050368,  // ShipRowBoat01
					0x00089D23,  // ShipRowBoatAnim01
					0x00089D2B,  // ShipRowBoatAnim010000 (movable static)
					0x00050351,  // ShipLongBoat01
					0x00097ED4,  // ShipLongBoat02
					0x00089CD7,  // ShipLongBoatAnim01
					0x00089D29,  // ShipLongBoatAnim010000 (movable static)
					0x0004DD2D,  // ShipLarge01 (longer than MaxLength as the game has it)
					0x00050E87,  // ShipLargeDaintySload01
					0x00089D2A,  // ShipLarge01Anim01 (movable static)
				};
				if (const auto dh = RE::TESDataHandler::GetSingleton()) {
					if (const auto id = dh->LookupFormID(0x02B6F8, "Dragonborn.esm"); id != 0) {  // DLC2ShipLongBoat01NoLOD
						set.insert(id);
					}
				}
				return set;
			}();
			static const std::unordered_set<std::string> models = [] {
				std::unordered_set<std::string> set;
				for (const auto id : ids) {
					if (const auto path = Lower(ModelOf(RE::TESForm::LookupByID(id))); !path.empty()) {
						set.insert(path);
					}
				}
				return set;
			}();
			return a_base && (ids.contains(a_base->GetFormID()) || (!a_lowerPath.empty() && models.contains(a_lowerPath)));
		}

		std::optional<Kind> Classify(RE::TESBoundObject* a_base)
		{
			if (!a_base) {
				return std::nullopt;
			}
			const auto id = a_base->GetFormID();
			if (const auto it = g_classes.find(id); it != g_classes.end()) {
				return it->second < 0 ? std::nullopt : std::optional<Kind>(static_cast<Kind>(it->second));
			}
			std::optional<Kind> kind;
			switch (a_base->GetFormType()) {
			case RE::FormType::Static:
			case RE::FormType::MovableStatic:
			case RE::FormType::Activator:
				{
					const auto& s = Settings::Get();
					const auto  path = Lower(ModelOf(a_base));
					auto        in = [](const std::string& a_text, const std::vector<std::string>& a_words) {
                        return std::any_of(a_words.begin(), a_words.end(), [&](const std::string& w) { return a_text.find(w) != std::string::npos; });
					};
					// a record a mod adds for its own ship (ShipLongBoat03) has a boat word in its editor ID even when
					// its mesh hasn't (editor IDs are only there with a mod that keeps them, such as powerofthree's Tweaks)
					const char* edid = a_base->GetFormEditorID();
					const bool  game = IsGameBoat(a_base, path);
					const bool  named = in(path, s.words) || (edid && *edid && in(Lower(edid), s.words));
					if (!path.empty() && (game || named) && !in(path, s.exclude) && !in(path, s.tetherWords)) {  // a rope never floats
						kind = !game && in(path, s.iceWords) ? Kind::kIce : Kind::kBoat;
					}
				}
				break;
			default:
				break;
			}
			g_classes[id] = kind ? static_cast<std::int8_t>(*kind) : std::int8_t{ -1 };
			return kind;
		}

		// ---------------------------------------------------------------------------------------------------------
		// The floating pieces, and what rides on them

		struct Body
		{
			RE::NiPointer<RE::bhkRigidBody> body;
			RE::NiPoint3                    pos;  // at rest, Havok units
			Quat                            rot;
			bool                            loose{ false };  // left to the physics (a bucket, a basket): we carry it along
			RE::NiPoint3                    lastPos;         // where we last put it (loose bodies)
			bool                            placed{ false };
		};

		std::vector<Body> BodiesUnder(RE::NiAVObject* a_node, bool* a_anyLoose = nullptr)
		{
			std::vector<Body> bodies;
			RE::BSVisit::TraverseScenegraphCollision(a_node, [&](RE::bhkNiCollisionObject* a_co) {
				const auto wo = a_co ? a_co->body.get() : nullptr;
				const auto rb = wo ? wo->AsBhkRigidBody() : nullptr;
				const auto hkp = rb ? rb->GetRigidBody() : nullptr;
				if (!hkp) {
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				const auto type = hkp->motion.type.get();
				const bool loose = type != MotionType::kFixed && type != MotionType::kKeyframed;
				if (loose && a_anyLoose) {
					*a_anyLoose = true;
				}
				RE::hkVector4    p;
				RE::hkQuaternion q;
				rb->GetPosition(p);
				rb->GetRotation(q);
				bodies.push_back({ RE::NiPointer<RE::bhkRigidBody>(rb), ToPoint(p), ToQuat(q), loose });
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			return bodies;
		}

		// Something resting on or in a floating piece (a net, a bucket, a crate, a sack): it moves with the piece.
		struct Rider
		{
			RE::ObjectRefHandle           handle;
			RE::FormID                    id{ 0 };
			RE::NiPointer<RE::NiAVObject> root;
			RE::NiTransform               restLocal;
			RE::NiTransform               restWorld;
			RE::NiPoint3                  refPos;
			RE::NiPoint3                  refAngle;
			std::vector<Body>             bodies;
			bool                          gone{ false };  // picked up, knocked off, moved by the game: no longer ours
			// a rope tied to it: turns about its other end (anchor) so the end tied to the boat follows it
			bool                          tether{ false };
			RE::NiPoint3                  anchor;
			RE::NiPoint3                  tied;
		};

		// A part of the model that stays where it is while the rest moves: the slush or water ring around a floe.
		struct Fixed
		{
			RE::NiPointer<RE::NiAVObject> node;
			RE::NiTransform               restWorld;
		};

		struct Hit
		{
			double u, v, mass, fall;
		};

		struct Floater
		{
			std::uint64_t                 key{ 0 };
			RE::ObjectRefHandle           handle;
			RE::FormID                    id{ 0 };
			int                           piece{ 0 };
			RE::TESObjectCELL*            cell{ nullptr };
			std::string                   model;
			Kind                          kind{ Kind::kBoat };
			RE::NiPointer<RE::NiAVObject> refRoot;  // the reference's 3D, to know it's still the same
			RE::NiPointer<RE::NiAVObject> node;     // what moves: the whole model, or one slab of a field of them
			RE::NiTransform               restLocal;
			RE::NiTransform               restWorld;
			std::vector<Fixed>            fixed;
			std::vector<Body>             bodies;
			std::vector<Rider>            riders;
			RE::NiPoint3                  pivot;  // where it floats: the middle of its footprint, at the water
			RE::NiPoint3                  axisU;  // its two sides, flat
			RE::NiPoint3                  axisV;
			float                         radius{ 0.0f };  // half its diagonal (game units)
			float                         topZ{ 0.0f };    // its top at rest
			float                         bottomZ{ 0.0f };
			floatsim::Floater             sim;
			floatsim::Pose                shown;
			double                        phase{ 0.0 };
			float                         openWaves{ 0.0f };  // boats out in open water: how much of the waves...
			float                         openDrift{ 0.0f };  // ...and of the drift they get (less when moored)
			double                        driftClock{ 0.0 };  // the drift's own time: stops while someone is on it
			double                        driftRate{ 1.0 };
			std::vector<floatsim::Load>   loads;  // this frame's
			std::vector<Hit>              hits;
			bool                          moved{ false };
			bool                          collisionMoved{ false };
		};

		struct RefEntry
		{
			RE::ObjectRefHandle        handle;
			RE::NiPointer<RE::NiAVObject> root;
			RE::NiPoint3               refPos;
			RE::NiPoint3               refAngle;
			Kind                       kind{ Kind::kBoat };
			std::vector<std::uint64_t> pieces;
		};

		std::unordered_map<std::uint64_t, Floater>              g_floaters;
		std::unordered_map<RE::FormID, RefEntry>                g_refs;       // the references they belong to
		std::unordered_map<const RE::hkpRigidBody*, std::uint64_t> g_bodyOwner;  // collision body: the piece it is or rides on

		std::uint64_t KeyOf(RE::FormID a_id, int a_piece) { return (static_cast<std::uint64_t>(a_id) << 16) | static_cast<std::uint64_t>(a_piece & 0xFFFF); }

		// Candidates found in the loaded cells. A cell is looked through again when its number of references changes.
		struct Candidate
		{
			RE::ObjectRefHandle handle;
			RE::FormID          id{ 0 };
			Kind                kind{ Kind::kBoat };
			bool                rejected{ false };  // looked at it: it doesn't float (beached, sunk, too big...)
		};
		struct CellEntry
		{
			std::size_t            refCount{ static_cast<std::size_t>(-1) };
			std::vector<Candidate> candidates;
		};
		std::unordered_map<RE::TESObjectCELL*, CellEntry> g_cells;

		// The people near them.
		struct Track
		{
			float         prevZ{ 0.0f };
			bool          havePrev{ false };
			bool          airborne{ false };
			float         fall{ 0.0f };      // fastest fall (m/s) of the jump in progress
			double        footOn{ -100.0 };  // when their feet were last on it
			double        lastU{ 0.0 };      // where they stood on it then (m from its middle)
			double        lastV{ 0.0 };
			double        lastHeight{ 1.0 };
			float         lastFall{ 0.0f };  // ...and of the last one, kept a moment after touching down
			double        touchdown{ -100.0 };
			std::uint64_t on{ 0 };
			double        since{ 0.0 };      // when they got on it
			double        lastOn{ -100.0 };  // when they were last on it
			bool          landed{ false };   // got onto this one by landing on it
			float         mass{ 0.0f };
			float         gear{ 0.0f };
			float         height{ 1.0f };    // how high their weight sits above their feet (m)
			double        weighed{ -100.0 };
			double        seen{ 0.0 };
		};
		std::unordered_map<RE::FormID, Track> g_tracks;

		double        g_time = 0.0;
		double        g_nextScan = 0.0;
		double        g_nextRegister = 0.0;
		double        g_nextStatus = 0.0;
		std::uint64_t g_playerOn = 0;
		std::uint32_t g_frame = 0;

		std::mutex g_statusLock;
		Status     g_status;

		// ---------------------------------------------------------------------------------------------------------
		// Moving them

		void UpdateNode(RE::NiAVObject* a_node)
		{
			RE::NiUpdateData ctx{};
			ctx.time = 0.0f;
			a_node->Update(ctx);
		}

		// sets the node's local transform so it ends up at a_world under its parent (without updating it)
		void SetLocalFor(RE::NiAVObject* a_node, const RE::NiTransform& a_world)
		{
			if (const auto parent = a_node->parent) {
				const auto&         pw = parent->world;
				const RE::NiMatrix3 inv = pw.rotate.Transpose();
				const float         ps = pw.scale != 0.0f ? pw.scale : 1.0f;
				a_node->local.rotate = inv * a_world.rotate;
				a_node->local.translate = (inv * (a_world.translate - pw.translate)) * (1.0f / ps);
				a_node->local.scale = a_world.scale / ps;
			} else {
				a_node->local = a_world;
			}
		}

		void MoveBody(Body& a_b, const RE::NiMatrix3& a_R, const Quat& a_q, const RE::NiPoint3& a_P, const RE::NiPoint3& a_T)
		{
			const RE::NiPoint3 p = a_R * (a_b.pos - a_P) + a_P + a_T;
			auto               hp = ToHk(p);
			auto               hq = ToHk(Mul(a_q, a_b.rot));
			a_b.body->SetPositionAndRotation(hp, hq);
			if (a_b.loose) {
				const RE::hkVector4 zero(0.0f, 0.0f, 0.0f, 0.0f);
				a_b.body->SetLinearVelocity(zero);
				a_b.body->SetAngularVelocity(zero);
				a_b.lastPos = p;
				a_b.placed = true;
			}
		}

		void RestoreBody(Body& a_b)
		{
			auto hp = ToHk(a_b.pos);
			auto hq = ToHk(a_b.rot);
			a_b.body->SetPositionAndRotation(hp, hq);
			a_b.placed = false;
		}

		RE::bhkWorld* WorldOf(const Floater& a_f) { return a_f.cell ? a_f.cell->GetbhkWorld() : nullptr; }

		void RestoreBodies(Floater& a_f)
		{
			if (const auto world = WorldOf(a_f)) {
				RE::BSWriteLockGuard lock(world->worldLock);
				for (auto& b : a_f.bodies) {
					RestoreBody(b);
				}
				for (auto& r : a_f.riders) {
					if (!r.gone) {
						for (auto& b : r.bodies) {
							RestoreBody(b);
						}
					}
				}
			}
			a_f.collisionMoved = false;
		}

		void Restore(Floater& a_f)
		{
			a_f.node->local = a_f.restLocal;
			UpdateNode(a_f.node.get());
			for (auto& fx : a_f.fixed) {
				SetLocalFor(fx.node.get(), fx.restWorld);
				UpdateNode(fx.node.get());
			}
			for (auto& r : a_f.riders) {
				if (!r.gone) {
					r.root->local = r.restLocal;
					UpdateNode(r.root.get());
				}
			}
			RestoreBodies(a_f);  // loose riders were carried along whatever the collision did
			a_f.moved = false;
			a_f.shown = {};
		}

		// A loose rider (left to the physics) that something else moved since we last put it: it's no longer ours.
		bool Disturbed(const Rider& a_r)
		{
			for (const auto& b : a_r.bodies) {
				if (b.loose && b.placed) {
					RE::hkVector4 p;
					b.body->GetPosition(p);
					const RE::NiPoint3 now = ToPoint(p);
					if (!SamePlace(now, b.lastPos, 0.08f)) {  // 0.08 Havok units: about 6 cm
						return true;
					}
				}
			}
			return false;
		}

		// Turns and lowers the piece, its riders, and (when someone may touch it) their collision, around where it floats.
		void Apply(Floater& a_f, const floatsim::Pose& a_pose, bool a_collide)
		{
			// roll lowers the +v side: a turn about u by -roll; pitch lowers the +u end: a turn about v by +pitch
			// then the drift: a turn about the vertical and a shift along its sides
			const RE::NiPoint3  turn = a_f.axisU * static_cast<float>(-a_pose.roll) + a_f.axisV * static_cast<float>(a_pose.pitch);
			const Quat          q = Mul(FromRotationVector({ 0.0f, 0.0f, static_cast<float>(a_pose.yaw) }), FromRotationVector(turn));
			const RE::NiMatrix3 R = ToMatrix(q);
			const RE::NiPoint3  drop = RE::NiPoint3{ 0.0f, 0.0f, static_cast<float>(-a_pose.heave * kUnits) } +
			                          a_f.axisU * static_cast<float>(a_pose.surge * kUnits) + a_f.axisV * static_cast<float>(a_pose.sway * kUnits);
			auto                moved = [&](const RE::NiTransform& a_rest) {
                RE::NiTransform w = a_rest;
                w.rotate = R * a_rest.rotate;
                w.translate = R * (a_rest.translate - a_f.pivot) + a_f.pivot + drop;
                return w;
			};

			SetLocalFor(a_f.node.get(), moved(a_f.restWorld));
			a_f.node->local.scale = a_f.restLocal.scale;
			UpdateNode(a_f.node.get());
			for (auto& fx : a_f.fixed) {  // the slush stays on the water
				SetLocalFor(fx.node.get(), fx.restWorld);
				UpdateNode(fx.node.get());
			}
			for (auto& r : a_f.riders) {
				if (!r.gone && r.tether) {
					// turned about its far end so the tied end goes where that point of the boat went (and stretched or
					// shortened the little that takes)
					const RE::NiPoint3 from = r.tied - r.anchor;
					const RE::NiPoint3 to = R * (r.tied - a_f.pivot) + a_f.pivot + drop - r.anchor;
					const float        len = Length(from);
					const float        stretch = len > 1.0f ? std::clamp(Length(to) / len, 0.95f, 1.05f) : 1.0f;
					const RE::NiMatrix3 T = ToMatrix(FromTo(from, to));
					RE::NiTransform     w = r.restWorld;
					w.rotate = T * r.restWorld.rotate;
					w.translate = (T * (r.restWorld.translate - r.anchor)) * stretch + r.anchor;
					w.scale = r.restWorld.scale * stretch;
					SetLocalFor(r.root.get(), w);
					UpdateNode(r.root.get());
					continue;
				}
				if (!r.gone) {
					if (Disturbed(r)) {
						r.gone = true;  // knocked or grabbed: the physics has it now
						continue;
					}
					SetLocalFor(r.root.get(), moved(r.restWorld));
					r.root->local.scale = r.restLocal.scale;
					UpdateNode(r.root.get());
				}
			}
			a_f.moved = true;

			bool looseRiders = false;
			for (const auto& r : a_f.riders) {
				looseRiders |= !r.gone && std::any_of(r.bodies.begin(), r.bodies.end(), [](const Body& b) { return b.loose; });
			}
			if (!a_collide && !a_f.collisionMoved && !looseRiders) {
				return;  // only the model rocks out here: no need to touch the physics
			}
			const auto world = WorldOf(a_f);
			if (!world) {
				return;
			}
			const float        ws = RE::bhkWorld::GetWorldScale();
			const RE::NiPoint3 P = a_f.pivot * ws;
			const RE::NiPoint3 T = drop * ws;
			RE::BSWriteLockGuard lock(world->worldLock);
			if (a_collide) {
				for (auto& b : a_f.bodies) {
					MoveBody(b, R, q, P, T);
				}
			} else if (a_f.collisionMoved) {
				for (auto& b : a_f.bodies) {
					RestoreBody(b);
				}
			}
			for (auto& r : a_f.riders) {
				if (r.gone) {
					continue;
				}
				for (auto& b : r.bodies) {
					// a loose body drives its own model, so it always goes along; fixed ones only when they may be touched
					if (a_collide || b.loose) {
						MoveBody(b, R, q, P, T);
					} else if (a_f.collisionMoved) {
						RestoreBody(b);
					}
				}
			}
			a_f.collisionMoved = a_collide;
		}

		// ---------------------------------------------------------------------------------------------------------
		// Finding them

		void ScanCells()
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return;
			}
			std::unordered_set<RE::TESObjectCELL*> live;
			tes->ForEachCell([&](RE::TESObjectCELL* a_cell) {
				if (!a_cell) {
					return;
				}
				live.insert(a_cell);
				auto&      entry = g_cells[a_cell];
				const auto count = a_cell->GetRuntimeData().references.size();
				if (entry.refCount == count) {
					return;
				}
				entry.refCount = count;
				std::unordered_set<RE::FormID> rejected;
				for (const auto& c : entry.candidates) {
					if (c.rejected) {
						rejected.insert(c.id);
					}
				}
				entry.candidates.clear();
				a_cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
					if (a_ref && !a_ref->IsDeleted()) {
						if (const auto kind = Classify(a_ref->GetBaseObject())) {
							const auto id = a_ref->GetFormID();
							entry.candidates.push_back({ a_ref->GetHandle(), id, *kind, rejected.contains(id) });
						}
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			});
			std::erase_if(g_cells, [&](const auto& a_entry) { return !live.contains(a_entry.first); });
		}

		enum class Added
		{
			kYes,
			kNotYet,  // its 3D isn't there yet
			kNever,   // it doesn't float
		};

		Added Reject(const std::string& a_model, const std::string& a_why)
		{
			SayOnce(a_model + "|" + a_why, std::format("Not floating: {} ({})", a_model, a_why));
			return Added::kNever;
		}

		// The pieces of a model that float on their own. A field split by Boats and Floes (Split.cpp): its slabs, the nodes
		// named HFPiece###, wherever they are under the root. Otherwise the whole model when its root has the collision,
		// or else each node under it that has collision of its own (a modded field already made of separate pieces).
		std::vector<RE::NiAVObject*> PiecesOf(RE::NiAVObject* a_root)
		{
			std::vector<RE::NiAVObject*> pieces;
			std::function<void(RE::NiAVObject*)> slabs = [&](RE::NiAVObject* a_obj) {
				if (!a_obj) {
					return;
				}
				if (a_obj != a_root && a_obj->name.c_str() && std::string_view(a_obj->name.c_str()).starts_with("HFPiece")) {
					pieces.push_back(a_obj);
					return;
				}
				if (const auto node = a_obj->AsNode()) {
					for (auto& child : node->GetChildren()) {
						slabs(child.get());
					}
				}
			};
			slabs(a_root);
			if (!pieces.empty()) {
				return pieces;
			}
			if (a_root->GetCollisionObject()) {
				return { a_root };
			}
			RE::BSVisit::TraverseScenegraphCollision(a_root, [&](RE::bhkNiCollisionObject* a_co) {
				const auto owner = a_co ? a_co->sceneObject : nullptr;
				if (owner && owner != a_root && std::find(pieces.begin(), pieces.end(), owner) == pieces.end()) {
					pieces.push_back(owner);
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			if (pieces.empty()) {
				pieces.push_back(a_root);
			}
			return pieces;
		}

		// The box a piece's collision fills, in a frame of its own (origin, u, v, up); in Havok units.
		bool CollisionBox(const std::vector<Body>& a_bodies, const RE::NiPoint3& a_originHk, const RE::NiPoint3& a_u, const RE::NiPoint3& a_v,
			RE::NiPoint3& a_lo, RE::NiPoint3& a_hi)
		{
			const RE::NiPoint3 up{ 0.0f, 0.0f, 1.0f };
			bool               any = false;
			for (const auto& b : a_bodies) {
				const auto hkp = b.body->GetRigidBody();
				const auto shape = hkp ? hkp->GetShape() : nullptr;
				if (!shape) {
					continue;
				}
				// the body's own Havok transform (what its shape hangs off, any offset from its model included), seen from
				// the frame
				const auto&        bt = hkp->motion.motionState.transform;
				RE::hkTransform    t;
				const RE::NiPoint3 c0 = ToPoint(bt.rotation.col0), c1 = ToPoint(bt.rotation.col1), c2 = ToPoint(bt.rotation.col2);
				const RE::NiPoint3 d = ToPoint(bt.translation) - a_originHk;
				t.rotation.col0 = RE::hkVector4(Dot(c0, a_u), Dot(c0, a_v), Dot(c0, up), 0.0f);
				t.rotation.col1 = RE::hkVector4(Dot(c1, a_u), Dot(c1, a_v), Dot(c1, up), 0.0f);
				t.rotation.col2 = RE::hkVector4(Dot(c2, a_u), Dot(c2, a_v), Dot(c2, up), 0.0f);
				t.translation = RE::hkVector4(Dot(d, a_u), Dot(d, a_v), Dot(d, up), 0.0f);
				RE::hkAabb box;
				shape->GetAabbImpl(t, 0.0f, box);
				const RE::NiPoint3 lo = ToPoint(box.min), hi = ToPoint(box.max);
				if (!(hi.x >= lo.x && hi.y >= lo.y && hi.z >= lo.z) || std::abs(lo.x) > 1e4f || std::abs(hi.x) > 1e4f) {
					continue;
				}
				if (!any) {
					a_lo = lo;
					a_hi = hi;
					any = true;
				} else {
					a_lo = { (std::min)(a_lo.x, lo.x), (std::min)(a_lo.y, lo.y), (std::min)(a_lo.z, lo.z) };
					a_hi = { (std::max)(a_hi.x, hi.x), (std::max)(a_hi.y, hi.y), (std::max)(a_hi.z, hi.z) };
				}
			}
			return any;
		}

		// A boat's floor, as you see it: the top of its model (its floor, seats, gunwales) under 9 points along it by 5
		// across, and how far above the water each sits at rest. Measured on the model's own triangles, read once per
		// model from its file (never by casting rays through Havok: its ray code needs per-thread state the main thread
		// doesn't have). Points whose top is under the water at rest (outside the hull) are left out.
		std::unordered_map<std::string, std::shared_ptr<const std::vector<std::array<float, 9>>>> g_modelTriangles;

		std::shared_ptr<const std::vector<std::array<float, 9>>> TrianglesOf(const std::string& a_model)
		{
			const auto key = Lower(a_model);
			if (const auto it = g_modelTriangles.find(key); it != g_modelTriangles.end()) {
				return it->second;
			}
			auto tris = std::make_shared<std::vector<std::array<float, 9>>>();
			if (const auto data = Split::ReadGameFile("meshes\\" + a_model)) {
				nif::File   file;
				std::string why;
				if (nif::Read(*data, file, why)) {
					*tris = nif::ModelTriangles(file);
				}
			}
			g_modelTriangles[key] = tris;
			return tris;
		}

		std::vector<floatsim::DryPoint> MeasureFloor(const std::vector<std::array<float, 9>>& a_model, const RE::NiTransform& a_world, const RE::NiPoint3& a_pivot,
			const RE::NiPoint3& a_u, const RE::NiPoint3& a_v, float a_halfL, float a_halfB)
		{
			std::vector<floatsim::DryPoint> points;
			if (a_model.empty()) {
				return points;
			}
			// the triangles where the boat lies, and their boxes seen from above
			struct Tri
			{
				RE::NiPoint3 a, b, c;
				float        lo[2], hi[2];
			};
			std::vector<Tri> tris;
			tris.reserve(a_model.size());
			for (const auto& t : a_model) {
				Tri w{ a_world * RE::NiPoint3{ t[0], t[1], t[2] }, a_world * RE::NiPoint3{ t[3], t[4], t[5] }, a_world * RE::NiPoint3{ t[6], t[7], t[8] }, {}, {} };
				w.lo[0] = (std::min)({ w.a.x, w.b.x, w.c.x });
				w.hi[0] = (std::max)({ w.a.x, w.b.x, w.c.x });
				w.lo[1] = (std::min)({ w.a.y, w.b.y, w.c.y });
				w.hi[1] = (std::max)({ w.a.y, w.b.y, w.c.y });
				tris.push_back(w);
			}
			for (int i = 0; i < 9; ++i) {
				const float fu = -0.9f + 1.8f * static_cast<float>(i) / 8.0f;
				for (int j = 0; j < 5; ++j) {
					const float        fv = -0.85f + 1.7f * static_cast<float>(j) / 4.0f;
					const RE::NiPoint3 at = a_pivot + a_u * (fu * a_halfL) + a_v * (fv * a_halfB);
					float              top = -1.0e9f;
					for (const auto& t : tris) {
						if (at.x < t.lo[0] || at.x > t.hi[0] || at.y < t.lo[1] || at.y > t.hi[1]) {
							continue;
						}
						const float d = (t.b.y - t.c.y) * (t.a.x - t.c.x) + (t.c.x - t.b.x) * (t.a.y - t.c.y);
						if (std::abs(d) < 1e-6f) {
							continue;  // seen edge-on from above
						}
						const float w1 = ((t.b.y - t.c.y) * (at.x - t.c.x) + (t.c.x - t.b.x) * (at.y - t.c.y)) / d;
						const float w2 = ((t.c.y - t.a.y) * (at.x - t.c.x) + (t.a.x - t.c.x) * (at.y - t.c.y)) / d;
						const float w3 = 1.0f - w1 - w2;
						if (w1 < -1e-4f || w2 < -1e-4f || w3 < -1e-4f) {
							continue;
						}
						top = (std::max)(top, w1 * t.a.z + w2 * t.b.z + w3 * t.c.z);
					}
					if (top > -1.0e8f) {
						const double clearance = (top - a_pivot.z) / kUnits;
						if (clearance > 0.01) {
							points.push_back({ fu * a_halfL / kUnits, fv * a_halfB / kUnits, clearance });
						}
					}
				}
			}
			return points;
		}

		// Things lying in or on the pieces (in the same cell): they ride along. Never people (they're weight), doors,
		// other boats or floes, or anything bigger than the piece it would ride on.
		// A rope (a model with a TetherWords word) with one end on a boat and the other off it: it's tied to the boat.
		// Its ends are taken from its bounds: the middles of the two faces across its longest side.
		std::optional<std::pair<Floater*, Rider>> TetherOf(RE::TESObjectREFR* a_rope, RE::NiAVObject* a_3D, const std::vector<Floater*>& a_pieces)
		{
			const auto& s = Settings::Get();
			const auto  path = Lower(ModelOf(a_rope->GetBaseObject()));
			if (path.empty() || std::none_of(s.tetherWords.begin(), s.tetherWords.end(), [&](const std::string& w) { return path.find(w) != std::string::npos; })) {
				return std::nullopt;
			}
			const RE::NiPoint3 lo = a_rope->GetBoundMin(), hi = a_rope->GetBoundMax();
			const float        size[3]{ hi.x - lo.x, hi.y - lo.y, hi.z - lo.z };
			const int          k = size[0] >= size[1] && size[0] >= size[2] ? 0 : (size[1] >= size[2] ? 1 : 2);
			// only a short, thin rope tying a boat to a post (vanilla's is 2.6 m): not the ropes strung along a dock's edge
			// (4.8 m), or a model of posts with rope between them
			if (size[k] < 30.0f) {
				return std::nullopt;
			}
			for (int i = 0; i < 3; ++i) {
				if (i != k && size[i] > 60.0f) {
					return std::nullopt;
				}
			}
			RE::NiPoint3 e1 = (lo + hi) * 0.5f, e2 = e1;
			(k == 0 ? e1.x : k == 1 ? e1.y : e1.z) = (k == 0 ? lo.x : k == 1 ? lo.y : lo.z);
			(k == 0 ? e2.x : k == 1 ? e2.y : e2.z) = (k == 0 ? hi.x : k == 1 ? hi.y : hi.z);
			const auto&  w = a_3D->world;
			auto         toWorld = [&](const RE::NiPoint3& a_p) { return w.rotate * (a_p * w.scale) + w.translate; };
			RE::NiPoint3 a = toWorld(e1), b = toWorld(e2);
			if (Length(b - a) > 350.0f) {
				return std::nullopt;
			}
			for (auto* f : a_pieces) {
				if (f->kind != Kind::kBoat) {
					continue;
				}
				const auto& hull = f->sim.GetHull();
				const float halfL = 0.5f * static_cast<float>(hull.length) * kUnits, halfB = 0.5f * static_cast<float>(hull.beam) * kUnits;
				auto        onIt = [&](const RE::NiPoint3& a_p) {
                    const RE::NiPoint3 d = a_p - f->pivot;
                    return std::abs(Dot(d, f->axisU)) <= halfL + 30.0f && std::abs(Dot(d, f->axisV)) <= halfB + 30.0f && a_p.z > f->bottomZ - 80.0f &&
                           a_p.z < f->topZ + 120.0f;
				};
				const bool aOn = onIt(a), bOn = onIt(b);
				if (aOn == bOn) {
					continue;  // both ends off it (not tied to it), or both on it (a coil lying in it: that rides)
				}
				Rider r;
				r.handle = a_rope->GetHandle();
				r.id = a_rope->GetFormID();
				r.root = RE::NiPointer<RE::NiAVObject>(a_3D);
				r.restLocal = a_3D->local;
				r.restWorld = a_3D->world;
				r.refPos = a_rope->GetPosition();
				r.refAngle = a_rope->GetAngle();
				r.tether = true;
				r.tied = aOn ? a : b;
				r.anchor = aOn ? b : a;
				return std::pair{ f, std::move(r) };
			}
			return std::nullopt;
		}

		// How far out in open water a boat lies: the waves and drift it gets. Deep water all round, a little way out from
		// it, is open; land near it on some sides, some of that. Moored (tied with a rope, or something solid right
		// beside it: a dock, a jetty, another boat) it bobs half as much and barely drifts.
		void OpenWater(Floater& a_f, RE::TESObjectREFR* a_ref)
		{
			a_f.openWaves = a_f.openDrift = 0.0f;
			const auto tes = RE::TES::GetSingleton();
			if (a_f.kind != Kind::kBoat || !tes) {
				return;
			}
			const float water = a_f.pivot.z;
			const float out = a_f.radius + 300.0f;
			int         deep = 0;
			for (int k = 0; k < 8; ++k) {
				const float        angle = static_cast<float>(k) * 0.25f * static_cast<float>(floatsim::kPi);
				const RE::NiPoint3 p = a_f.pivot + RE::NiPoint3{ std::cos(angle) * out, std::sin(angle) * out, 0.0f };
				if (float land = 0.0f; !tes->GetLandHeight(p, land) || land < water - 150.0f) {
					++deep;
				}
			}
			const float open = static_cast<float>(deep) / 8.0f;

			bool moored = std::any_of(a_f.riders.begin(), a_f.riders.end(), [](const Rider& r) { return r.tether; });
			if (!moored) {
				std::unordered_set<RE::FormID> riders;
				for (const auto& r : a_f.riders) {
					riders.insert(r.id);
				}
				const float reach = a_f.radius + 600.0f;
				tes->ForEachReferenceInRange(a_ref, reach + std::sqrt(FlatDistanceSq(a_ref->GetPosition(), a_f.pivot)), [&](RE::TESObjectREFR* a_other) {
					if (moored || !a_other || a_other == a_ref || a_other->IsDisabled() || a_other->IsDeleted() || a_other->IsActor() || riders.contains(a_other->GetFormID()) ||
						FlatDistanceSq(a_other->GetPosition(), a_f.pivot) > (reach + 2000.0f) * (reach + 2000.0f)) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					const auto o3D = a_other->Get3D();
					if (!o3D || o3D->worldBound.radius < 40.0f || Lower(ModelOf(a_other->GetBaseObject())).find("water") != std::string::npos) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					const auto& bound = o3D->worldBound;
					const float gap = std::sqrt(FlatDistanceSq(bound.center, a_f.pivot)) - bound.radius - a_f.radius;
					if (gap < 80.0f && bound.center.z + bound.radius > water - 20.0f && bound.center.z - bound.radius < water + 300.0f && !BodiesUnder(o3D).empty()) {
						moored = true;
						return RE::BSContainer::ForEachResult::kStop;
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}
			a_f.openWaves = open * (moored ? 0.5f : 1.0f);
			a_f.openDrift = open * (moored ? 0.1f : 1.0f);
		}

		// Whether all of something lies over the piece seen from above (every corner of its bounds within its footprint,
		// give or take a little): a crate or a net in the boat does, a dock beside it or under it never does.
		bool WithinFootprint(RE::TESObjectREFR* a_other, RE::NiAVObject* a_3D, const Floater& a_f, float a_halfL, float a_halfB)
		{
			constexpr float kSlack = 30.0f;  // units: a net hanging over the gunwale a little
			const auto      lo = a_other->GetBoundMin();
			const auto      hi = a_other->GetBoundMax();
			if (!(hi.x > lo.x) && !(hi.y > lo.y)) {
				// no bounds: its centre and size
				const RE::NiPoint3 d = a_3D->worldBound.center - a_f.pivot;
				const float        r = a_3D->worldBound.radius;
				return std::abs(Dot(d, a_f.axisU)) + r <= a_halfL + kSlack && std::abs(Dot(d, a_f.axisV)) + r <= a_halfB + kSlack;
			}
			for (int i = 0; i < 8; ++i) {
				const RE::NiPoint3 corner{ (i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z };
				const RE::NiPoint3 d = a_3D->world * corner - a_f.pivot;
				if (std::abs(Dot(d, a_f.axisU)) > a_halfL + kSlack || std::abs(Dot(d, a_f.axisV)) > a_halfB + kSlack) {
					return false;
				}
			}
			return true;
		}

		// Never cargo, whatever lies over a boat: the structures boats are moored at.
		bool IsMooring(const std::string& a_model)
		{
			static constexpr std::array kWords{ "dock", "pier", "jetty", "wharf", "boardwalk", "gangplank", "walkway" };
			const auto m = Lower(a_model);
			return std::any_of(kWords.begin(), kWords.end(), [&](const char* w) { return m.find(w) != std::string::npos; });
		}

		void FindRiders(RE::TESObjectREFR* a_ref, std::vector<Floater*>& a_pieces)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes || a_pieces.empty()) {
				return;
			}
			const auto  root = a_ref->Get3D();
			const float reach = (root ? root->worldBound.radius : 0.0f) + 1000.0f;  // a rope tied to it can reach a way off
			std::unordered_set<RE::FormID> taken;
			for (auto& [key, f] : g_floaters) {
				for (const auto& r : f.riders) {
					taken.insert(r.id);
				}
			}
			const RE::NiPoint3 centre = root ? root->worldBound.center : a_ref->GetPosition();
			const float        offset = std::sqrt(FlatDistanceSq(centre, a_ref->GetPosition()));
			tes->ForEachReferenceInRange(a_ref, reach + offset, [&](RE::TESObjectREFR* a_other) {
				if (!a_other || a_other == a_ref || a_other->IsDisabled() || a_other->IsDeleted() || a_other->IsActor() || taken.contains(a_other->GetFormID()) ||
					FlatDistanceSq(a_other->GetPosition(), centre) > reach * reach) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const auto base = a_other->GetBaseObject();
				const auto other3D = a_other->Get3D();
				if (!base || !other3D || base->Is(RE::FormType::Door) || Classify(base)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const RE::NiPoint3 at = a_other->GetPosition();
				if (const auto tether = TetherOf(a_other, other3D, a_pieces)) {
					auto& [f, r] = *tether;
					if (Settings::Get().debugLog) {
						SKSE::log::info("  {:08X} {} is tied to {} piece {}: {:08X}", f->id, ModelOf(base), f->model, f->piece, r.id);
					}
					f->riders.push_back(std::move(r));
					taken.insert(a_other->GetFormID());
					return RE::BSContainer::ForEachResult::kContinue;
				}
				if (IsMooring(ModelOf(base))) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				for (auto* f : a_pieces) {
					const auto&        hull = f->sim.GetHull();
					const RE::NiPoint3 d = at - f->pivot;
					const float        u = Dot(d, f->axisU), v = Dot(d, f->axisV);
					const float        halfL = 0.5f * static_cast<float>(hull.length) * kUnits, halfB = 0.5f * static_cast<float>(hull.beam) * kUnits;
					if (std::abs(u) > halfL + 10.0f || std::abs(v) > halfB + 10.0f || at.z < f->bottomZ - 20.0f || at.z > f->topZ + 150.0f ||
						other3D->worldBound.radius > (std::max)(halfL, halfB) || !WithinFootprint(a_other, other3D, *f, halfL, halfB)) {
						continue;
					}
					Rider r;
					r.handle = a_other->GetHandle();
					r.id = a_other->GetFormID();
					r.root = RE::NiPointer<RE::NiAVObject>(other3D);
					r.restLocal = other3D->local;
					r.restWorld = other3D->world;
					r.refPos = at;
					r.refAngle = a_other->GetAngle();
					r.bodies = BodiesUnder(other3D);
					for (const auto& b : r.bodies) {
						if (const auto hkp = b.body->GetRigidBody()) {
							g_bodyOwner[hkp] = f->key;  // standing on a crate in the boat is standing in the boat
						}
					}
					if (Settings::Get().debugLog) {
						SKSE::log::info("  {:08X} rides on {} piece {}: {:08X} {}", f->id, f->model, f->piece, r.id, ModelOf(base));
					}
					f->riders.push_back(std::move(r));
					taken.insert(a_other->GetFormID());
					break;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}

		std::string FloorNote(const Floater& a_f)
		{
			const auto& dry = a_f.sim.DryPoints();
			if (a_f.kind != Kind::kBoat) {
				return {};
			}
			if (dry.empty()) {
				return ", no floor found (water may show in it when it dips)";
			}
			double lowest = 1e9;
			for (const auto& d : dry) {
				lowest = (std::min)(lowest, d.clearance);
			}
			return std::format(", its floor {:.0f} cm above the water at its lowest", lowest * 100.0);
		}

		Added TryAdd(RE::TESObjectREFR* a_ref, Kind a_kind, RE::TESObjectCELL* a_cell)
		{
			const auto root = a_ref->Get3D();
			if (!root) {
				return Added::kNotYet;
			}
			const auto  model = ModelOf(a_ref->GetBaseObject());
			const auto& s = Settings::Get();
			if (!a_cell) {
				return Reject(model, "no cell");
			}
			// A persistent reference (many of the Sea of Ghosts floes, the longboats) belongs to its worldspace's
			// persistent cell, which isn't anywhere: its water and Havok world are those of the loaded cell it lies in.
			const auto tes = RE::TES::GetSingleton();
			auto       cellAt = [&](const RE::NiPoint3& a_p) -> RE::TESObjectCELL* {
                if (a_cell->IsInteriorCell()) {
                    return a_cell;
                }
                const auto c = tes ? tes->GetCell(a_p) : nullptr;
                return c && c->IsAttached() ? c : nullptr;
			};
			const auto home = cellAt(a_ref->GetPosition());
			if (!home) {
				return Added::kNotYet;  // the cell it lies in isn't loaded yet
			}

			const RE::NiPoint3 up = root->world.rotate * RE::NiPoint3(0.0f, 0.0f, 1.0f);
			if (up.z < std::cos(s.maxPlacedTilt * static_cast<float>(kDeg))) {
				return Reject(model, "placed leaning or upside down: beached or wrecked");
			}

			const float           ws = RE::bhkWorld::GetWorldScale();
			const float           toUnits = 1.0f / ws;  // Havok units to game units
			std::vector<Floater*> added;
			std::string           firstWhy;
			int                   left = 0;  // pieces that don't float
			const auto            pieces = PiecesOf(root);
			int                   index = 0;
			for (auto* node : pieces) {
				const int piece = index++;
				auto      why = [&](std::string a_why) {
                    ++left;
                    if (firstWhy.empty()) {
                        firstWhy = std::move(a_why);
                    }
				};

				bool loose = false;
				auto bodies = BodiesUnder(node, &loose);
				if (loose) {
					why("has loose physics parts");
					continue;
				}
				if (bodies.empty()) {
					why("no collision");
					continue;
				}

				// its own flat frame, and the box its collision fills in it: that's what you stand on (the bounds would
				// count the slush ring round a floe, which is much bigger)
				RE::NiPoint3 axisU = node->world.rotate * RE::NiPoint3(1.0f, 0.0f, 0.0f);
				axisU.z = 0.0f;
				const float ul = std::sqrt(axisU.x * axisU.x + axisU.y * axisU.y);
				if (ul < 1e-3f) {
					why("no length");
					continue;
				}
				axisU = axisU * (1.0f / ul);
				const RE::NiPoint3 axisV{ -axisU.y, axisU.x, 0.0f };
				const RE::NiPoint3 origin = node->world.translate;
				RE::NiPoint3       lo, hi;
				if (!CollisionBox(bodies, origin * ws, axisU, axisV, lo, hi)) {
					why("no collision shape");
					continue;
				}
				const double L = (hi.x - lo.x) * toUnits / kUnits;
				const double B = (hi.y - lo.y) * toUnits / kUnits;
				const double H = (hi.z - lo.z) * toUnits / kUnits;
				if ((std::max)(L, B) > s.maxLength) {
					why(std::format("{:.1f} m long, longer than MaxLength", (std::max)(L, B)));
					continue;
				}
				if ((std::min)(L, B) < s.minLength) {
					why(std::format("{:.1f} m wide, narrower than MinLength", (std::min)(L, B)));
					continue;
				}
				const RE::NiPoint3 centre = origin + axisU * (0.5f * (lo.x + hi.x) * toUnits) + axisV * (0.5f * (lo.y + hi.y) * toUnits);
				const float        bottom = origin.z + lo.z * toUnits;
				const float        top = origin.z + hi.z * toUnits;

				// the water here: what the game says at this point, or else the cell's own water (a cell that takes its
				// worldspace's default water height doesn't give one for a point)
				const auto here = cellAt(centre) ? cellAt(centre) : home;
				float      water = 0.0f;
				if (!here->GetWaterHeight(centre, water) || !(water > -1.0e6f && water < 1.0e6f)) {
					water = here->GetExteriorWaterHeight();
					if (!(water > -1.0e6f && water < 1.0e6f)) {
						why(std::format("no water here, cell {:08X}", here->GetFormID()));
						continue;
					}
				}
				if (bottom > water + 10.0f) {
					why("above the water");
					continue;
				}
				if (top < water + 1.0f) {
					why("under the water");
					continue;
				}
				// Resting on the ground: land rises out of the water somewhere under it (a boat pulled up on a beach, a
				// floe frozen onto the shore), or the bottom comes right up to the water under its middle. A keel or one
				// end over a shallow bottom, or sunk into it a little as the game often places boats, still floats.
				float highest = -1.0e9f, middle = -1.0e9f;
				if (tes) {
					const float halfU = 0.45f * (hi.x - lo.x) * toUnits, halfV = 0.4f * (hi.y - lo.y) * toUnits;
					for (const auto [fu, fv] : { std::pair{ 0.0f, 0.0f }, std::pair{ 1.0f, 0.0f }, std::pair{ -1.0f, 0.0f }, std::pair{ 0.9f, 1.0f }, std::pair{ 0.9f, -1.0f },
							 std::pair{ -0.9f, 1.0f }, std::pair{ -0.9f, -1.0f } }) {
						const RE::NiPoint3 p = centre + axisU * (fu * halfU) + axisV * (fv * halfV);
						if (float land = 0.0f; tes->GetLandHeight(p, land)) {
							highest = (std::max)(highest, land);
							if (fu == 0.0f && fv == 0.0f) {
								middle = land;
							}
						}
					}
				}
				if (highest > water + 5.0f) {
					why("resting on the ground (on land above the water)");
					continue;
				}
				if (middle > water - 12.0f) {
					why("resting on the ground (the bottom comes up to the water under its middle)");
					continue;
				}

				Floater f;
				f.key = KeyOf(a_ref->GetFormID(), piece);
				f.handle = a_ref->GetHandle();
				f.id = a_ref->GetFormID();
				f.piece = piece;
				f.cell = here;  // for its Havok world
				f.model = model;
				f.kind = a_kind;
				f.refRoot = RE::NiPointer<RE::NiAVObject>(root);
				f.node = RE::NiPointer<RE::NiAVObject>(node);
				f.restLocal = node->local;
				f.restWorld = node->world;
				f.bodies = std::move(bodies);
				f.pivot = { centre.x, centre.y, water };
				f.axisU = axisU;
				f.axisV = axisV;
				f.radius = 0.5f * std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y)) * toUnits;
				f.topZ = top;
				f.bottomZ = bottom;
				f.sim.Setup({ a_kind, L, B, H, (top - water) / kUnits, (water - bottom) / kUnits }, Settings::ParamsFor(a_kind));
				if (a_kind == Kind::kBoat && node == root) {  // keep the water out of it
					f.sim.SetDryPoints(MeasureFloor(*TrianglesOf(model), root->world, f.pivot, axisU, axisV, 0.5f * (hi.x - lo.x) * toUnits, 0.5f * (hi.y - lo.y) * toUnits));
				}
				f.phase = static_cast<double>(((f.id + 7919u * static_cast<std::uint32_t>(piece)) * 2654435761u) % 10000u) / 10000.0 * 2.0 * floatsim::kPi;

				// the whole model moves: the see-through parts lying on the water (a floe's slush ring) stay put. Ice only: a
				// boat's see-through parts are its own hull (a modded hull's blended keel and waterline, Realistic Nord
				// Ships' Hullalpha and Keelalpha), which have to go where the boat goes
				if (node == root && a_kind == Kind::kIce) {
					RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geo) {
						const auto alpha = a_geo ? a_geo->GetGeometryRuntimeData().alphaProperty.get() : nullptr;
						if (alpha && (alpha->GetAlphaBlending() || alpha->GetAlphaTesting()) && std::abs(a_geo->worldBound.center.z - water) < 20.0f &&
							a_geo->worldBound.radius > 0.4f * f.radius) {
							f.fixed.push_back({ RE::NiPointer<RE::NiAVObject>(a_geo), a_geo->world });
						}
						return RE::BSVisit::BSVisitControl::kContinue;
					});
				}

				for (const auto& b : f.bodies) {
					if (const auto hkp = b.body->GetRigidBody()) {
						g_bodyOwner[hkp] = f.key;
					}
				}
				if (s.debugLog) {
					SKSE::log::info("Floating: {:08X} {} piece {} ({}, {:.1f} x {:.1f} m, {:.1f} m deep, {:.0f} cm out of the water, hull {:.0f} kg, {} collision bodies, {} parts kept on the water)",
						f.id, model, piece, KindName(a_kind), L, B, H, (top - water) / kUnits * 100.0f, f.sim.HullMass(), f.bodies.size(), f.fixed.size());
				}
				auto [it, ok] = g_floaters.emplace(f.key, std::move(f));
				added.push_back(&it->second);
			}

			if (added.empty()) {
				return Reject(model, (firstWhy.empty() ? std::string("nothing to float") : firstWhy) +
				                         (pieces.size() > 1 ? std::format("; none of its {} pieces float", pieces.size()) : std::string()));
			}
			if (left > 0 && pieces.size() > 1) {
				firstWhy = std::format("{} of them, the first {}", left, firstWhy);
			}
			FindRiders(a_ref, added);
			for (auto* f : added) {
				OpenWater(*f, a_ref);
			}

			RefEntry entry;
			entry.handle = a_ref->GetHandle();
			entry.root = RE::NiPointer<RE::NiAVObject>(root);
			entry.refPos = a_ref->GetPosition();
			entry.refAngle = a_ref->GetAngle();
			entry.kind = a_kind;
			int riders = 0;
			for (auto* f : added) {
				entry.pieces.push_back(f->key);
				riders += static_cast<int>(f->riders.size());
			}
			g_refs[a_ref->GetFormID()] = std::move(entry);

			const auto& first = added.front()->sim.GetHull();
			SayOnce(model, pieces.size() > 1 ?
			                   std::format("Floating: {} ({}, {} of its {} pieces, the first {:.1f} x {:.1f} m){}", model, KindName(a_kind), added.size(), pieces.size(),
								   first.length, first.beam, firstWhy.empty() ? "" : std::format("; not {}", firstWhy)) :
			                   std::format("Floating: {} ({}, {:.1f} x {:.1f} m, {:.1f} m deep, {:.0f} cm out of the water, hull {:.0f} kg){}{}{}", model, KindName(a_kind),
								   first.length, first.beam, first.height, first.freeboard * 100.0, added.front()->sim.HullMass(),
								   riders ? std::format(", {} things riding in it", riders) : "",
								   FloorNote(*added.front()),
								   a_kind != Kind::kBoat ? "" :
			                       added.front()->openWaves <= 0.0f                          ? ", by the shore (keeps still)" :
			                       added.front()->openDrift < 0.5f * added.front()->openWaves ? std::format(", moored ({:.0f}% open water)", added.front()->openWaves * 200.0f) :
			                                                                                   std::format(", {:.0f}% open water", added.front()->openWaves * 100.0f)));
			return Added::kYes;
		}

		void Register(const RE::NiPoint3& a_from)
		{
			const auto& s = Settings::Get();
			const float range2 = s.range * s.range;
			for (auto& [cell, entry] : g_cells) {
				for (auto& c : entry.candidates) {
					if (c.rejected || !KindEnabled(c.kind) || g_refs.contains(c.id)) {
						continue;
					}
					const auto ref = c.handle.get();
					if (!ref || ref->IsDisabled() || ref->IsDeleted() || ref->GetPosition().GetSquaredDistance(a_from) > range2) {
						continue;
					}
					if (TryAdd(ref.get(), c.kind, cell) == Added::kNever) {
						c.rejected = true;
					}
				}
			}
			for (auto& [key, f] : g_floaters) {
				f.sim.SetParams(Settings::ParamsFor(f.kind));  // the settings page changes them live
			}
		}

		void Forget(std::uint64_t a_key)
		{
			const auto it = g_floaters.find(a_key);
			if (it == g_floaters.end()) {
				return;
			}
			std::erase_if(g_bodyOwner, [&](const auto& a_e) { return a_e.second == a_key; });
			g_floaters.erase(it);
		}

		// lets go of the ones that have gone, been moved by the game, been turned off, or that you've left behind
		void DropGone(const RE::NiPoint3& a_from)
		{
			const auto& s = Settings::Get();
			const float dropBeyondSq = (s.range + 1024.0f) * (s.range + 1024.0f);
			for (auto it = g_refs.begin(); it != g_refs.end();) {
				auto&      e = it->second;
				const auto ref = e.handle.get();
				bool       drop = false;
				bool       restore = false;
				if (!ref || ref->Get3D() != e.root.get()) {
					drop = true;  // unloaded or rebuilt: nothing of ours left on it
				} else if (!SamePlace(ref->GetPosition(), e.refPos, 1.0f) || !SamePlace(ref->GetAngle(), e.refAngle, 0.001f)) {
					drop = true;  // the game moved it: its 3D is the game's now, putting ours back would undo the move
					if (s.debugLog) {
						SKSE::log::info("{:08X} was moved by the game: letting go of it", it->first);
					}
				} else if (ref->IsDisabled() || !KindEnabled(e.kind) || ref->GetPosition().GetSquaredDistance(a_from) > dropBeyondSq) {
					drop = true;
					restore = true;
				}
				if (!drop) {
					// riders taken, knocked off or moved by the game are no longer carried
					for (auto key : e.pieces) {
						if (const auto f = g_floaters.find(key); f != g_floaters.end()) {
							for (auto& r : f->second.riders) {
								if (!r.gone) {
									// (a loose one's position follows its body as we carry it: knocks are caught by Disturbed)
									const auto rref = r.handle.get();
									const bool loose = std::any_of(r.bodies.begin(), r.bodies.end(), [](const Body& b) { return b.loose; });
									if (!rref || rref->IsDisabled() || rref->Get3D() != r.root.get() || (!loose && !SamePlace(rref->GetPosition(), r.refPos, 1.0f))) {
										r.gone = true;
									}
								}
							}
						}
					}
					++it;
					continue;
				}
				for (auto key : e.pieces) {
					if (const auto f = g_floaters.find(key); f != g_floaters.end()) {
						if (restore && f->second.moved) {
							Restore(f->second);
						}
					}
					Forget(key);
				}
				it = g_refs.erase(it);
			}
		}

		// ---------------------------------------------------------------------------------------------------------
		// Who stands on them

		bool NearAnyFloater(const RE::NiPoint3& a_pos)
		{
			for (const auto& [key, f] : g_floaters) {
				const float r = f.radius + 300.0f;
				if (FlatDistanceSq(a_pos, f.pivot) < r * r) {
					return true;
				}
			}
			return false;
		}

		Floater* FloaterUnder(RE::bhkCharacterController* a_ctrl, const RE::NiPoint3& a_pos)
		{
			if (const auto body = a_ctrl->supportBody.get()) {
				if (const auto it = g_bodyOwner.find(body); it != g_bodyOwner.end()) {
					const auto f = g_floaters.find(it->second);
					return f != g_floaters.end() ? &f->second : nullptr;
				}
				if (const auto col = body->GetCollidable(); col && RE::TESHavokUtilities::FindCollidableRef(*col)) {
					return nullptr;  // standing on something else
				}
			}
			// the controller didn't say what it stands on: inside one's footprint, at its deck, counts
			for (auto& [key, f] : g_floaters) {
				const RE::NiPoint3 d = a_pos - f.pivot;
				const auto&        hull = f.sim.GetHull();
				const float        u = Dot(d, f.axisU) / kUnits;
				const float        v = Dot(d, f.axisV) / kUnits;
				const float        deck = f.topZ - static_cast<float>(f.shown.heave) * kUnits;
				if (std::abs(u) <= 0.5f * hull.length && std::abs(v) <= 0.5f * hull.beam && a_pos.z > deck - 45.0f && a_pos.z < deck + 25.0f) {
					return &f;
				}
			}
			return nullptr;
		}

		// kg of worn armour and weapons in hand (the game's weight units)
		float GearWeight(RE::Actor* a_actor)
		{
			float      weight = 0.0f;
			const auto inv = a_actor->GetInventory([](RE::TESBoundObject& a_obj) { return a_obj.IsArmor() || a_obj.IsWeapon(); });
			for (const auto& [item, data] : inv) {
				if (item && data.second && data.second->IsWorn()) {
					weight += (std::max)(item->GetWeight(), 0.0f);
				}
			}
			return weight;
		}

		void Weigh(RE::Actor* a_actor, Track& a_tr)
		{
			const auto& s = Settings::Get();
			float       base = s.bodyMass;
			float       height = 1.0f;
			if (const auto race = a_actor->GetRace()) {
				switch (race->data.raceSize.get()) {
				case RE::RACE_SIZE::kSmall:
					base = s.bodyMass / 3.0f;  // dogs, foxes, skeevers
					height = 0.35f;
					break;
				case RE::RACE_SIZE::kLarge:
					base = s.bodyMass * 5.0f;  // horses, bears, trolls
					height = 1.3f;
					break;
				case RE::RACE_SIZE::kExtraLarge:
					base = s.bodyMass * 30.0f;  // giants, mammoths, dragons
					height = 3.0f;
					break;
				default:
					break;
				}
			}
			const float scale = std::clamp(a_actor->GetScale(), 0.3f, 3.0f);
			const float gearWeight = GearWeight(a_actor);
			a_tr.gear = gearWeight * s.armorKgPerWeight;
			a_tr.mass = base * scale * scale * scale + a_tr.gear;
			if (s.carried) {
				a_tr.mass += (std::max)(a_actor->GetWeightInContainer() - gearWeight, 0.0f) * s.carriedKgPerWeight;
			}
			a_tr.height = height * scale;
			a_tr.weighed = g_time;
		}

		void ProcessActor(RE::Actor* a_actor, float a_dt, bool a_player)
		{
			const auto id = a_actor->GetFormID();
			const auto ctrl = a_actor->GetCharController();
			const auto pos = a_actor->GetPosition();
			if (!ctrl || a_actor->IsDead() || a_actor->IsOnMount() || !NearAnyFloater(pos)) {
				g_tracks.erase(id);
				return;
			}
			auto& tr = g_tracks[id];
			tr.seen = g_time;
			const float vz = tr.havePrev ? (pos.z - tr.prevZ) / a_dt / kUnits : 0.0f;
			tr.prevZ = pos.z;
			tr.havePrev = true;

			const auto state = ctrl->context.currentState;
			const bool grounded = state == StateType::kOnGround;
			const bool airborne = state == StateType::kInAir || state == StateType::kJumping;
			if (airborne) {
				tr.fall = (std::max)(tr.fall, -vz);
			} else if (grounded && tr.airborne) {
				tr.lastFall = tr.fall;
				tr.touchdown = g_time;
				tr.fall = 0.0f;
			}
			tr.airborne = airborne;

			Floater* on = grounded ? FloaterUnder(ctrl, pos) : nullptr;
			if (!on) {
				// The floe dropping away under them faster than they fall (or the game losing their footing a moment
				// as it moves): they're still on it, not jumping off. Their weight stays where they stood, so it
				// doesn't spring up and slam back into them as they come down, over and over; and coming down again
				// isn't a fresh landing. A jump of their own, or a fall lasting longer, takes them off it.
				if (state != StateType::kJumping && tr.on && g_time - tr.footOn < 0.4) {
					if (const auto it = g_floaters.find(tr.on); it != g_floaters.end()) {
						it->second.loads.push_back({ tr.lastU, tr.lastV, tr.mass, tr.lastHeight });
						tr.lastOn = g_time;
					}
				}
				return;
			}
			tr.footOn = g_time;
			// a moment off it (stepping over a seam, a hop) doesn't count as getting on again
			const bool fresh = tr.on != on->key || g_time - tr.lastOn > 0.25;
			tr.lastOn = g_time;
			if (fresh) {
				tr.on = on->key;
				tr.since = g_time;
				tr.landed = g_time - tr.touchdown < 0.3 && tr.lastFall > 1.0f;  // touched down on it a moment ago
			}
			if (fresh || g_time - tr.weighed > 3.0) {
				Weigh(a_actor, tr);
			}
			const RE::NiPoint3 d = pos - on->pivot;
			const double       u = Dot(d, on->axisU) / kUnits;
			const double       v = Dot(d, on->axisV) / kUnits;
			const double       share = tr.landed ? 1.0 : floatsim::StepOnShare(g_time - tr.since);
			const double       height = 0.5 * on->sim.GetHull().freeboard + tr.height;
			on->loads.push_back({ u, v, tr.mass * share, height });
			tr.lastU = u;
			tr.lastV = v;
			tr.lastHeight = height;
			float landedAt = 0.0f;
			if (fresh && tr.landed) {
				landedAt = tr.lastFall;
				on->hits.push_back({ u, v, tr.mass, tr.lastFall });
				tr.lastFall = 0.0f;
			}

			if (a_player) {
				g_playerOn = on->key;
				if (fresh) {
					// once per model a session: how it should behave under you, for tuning
					const auto&  hull = on->sim.GetHull();
					const bool   alongU = hull.length < hull.beam;  // across the narrower side
					const double side = 0.375 * (std::min)(hull.length, hull.beam);
					const auto   centre = on->sim.Static(0.0, 0.0, tr.mass, height);
					const auto   edge = on->sim.Static(alongU ? side : 0.0, alongU ? 0.0 : side, tr.mass, height);
					SayOnce("on|" + on->model,
						std::format("You're on {} ({}, {:.1f} x {:.1f} m, {:.1f} m deep, {:.0f} cm out of the water, hull {:.0f} kg, {} things riding on it). "
									"You weigh {:.0f} kg ({:.0f} of it armour and weapons): standing in the middle it settles {:.1f} cm lower, {:.1f} m to the side it tips {:.1f} degrees{}",
							on->model, KindName(on->kind), hull.length, hull.beam, hull.height, hull.freeboard * 100.0, on->sim.HullMass(), on->riders.size(), tr.mass, tr.gear,
							centre.heave * 100.0, side, std::abs(alongU ? edge.pitch : edge.roll) / kDeg,
							landedAt > 0.0f ? std::format(" (you landed on it falling at {:.1f} m/s)", landedAt) : std::string()));
				}
			}
		}

		void GatherLoads(RE::PlayerCharacter* a_player, float a_dt)
		{
			for (auto& [key, f] : g_floaters) {
				f.loads.clear();
				f.hits.clear();
			}
			g_playerOn = 0;
			ProcessActor(a_player, a_dt, true);
			if (Settings::Get().npcs) {
				if (const auto lists = RE::ProcessLists::GetSingleton()) {
					lists->ForEachHighActor([&](RE::Actor* a_actor) {
						if (a_actor && a_actor != a_player && a_actor->Get3D()) {
							ProcessActor(a_actor, a_dt, false);
						}
						return RE::BSContainer::ForEachResult::kContinue;
					});
				}
			}
			std::erase_if(g_tracks, [](const auto& a_entry) { return g_time - a_entry.second.seen > 3.0; });
		}

		// ---------------------------------------------------------------------------------------------------------

		void StepAndApply(const RE::NiPoint3& a_from, float a_dt)
		{
			const auto& s = Settings::Get();
			const float swellRange2 = s.swellRange * s.swellRange;
			++g_frame;
			for (auto& [key, f] : g_floaters) {
				f.sim.Step(a_dt, f.loads.data(), static_cast<int>(f.loads.size()));
				for (const auto& h : f.hits) {
					f.sim.Impact(h.u, h.v, h.mass, h.fall);
				}
				const bool  loaded = !f.loads.empty();
				const bool  settled = !loaded && f.sim.Settled();
				const float dist2 = FlatDistanceSq(a_from, f.pivot);
				const bool  swell = s.swell && dist2 < swellRange2;
				// out in open water a boat bobs and drifts wherever it is in range (its drift slows to a stop while
				// someone is on it, and picks up again once they're off)
				const bool  open = s.boats && s.boatOpenWater > 0.0f && f.openWaves > 0.0f;
				f.driftRate += ((loaded ? 0.0 : 1.0) - f.driftRate) * (std::min)(1.0, static_cast<double>(a_dt) * 1.5);
				f.driftClock += static_cast<double>(a_dt) * f.driftRate;
				if (settled && !swell && !open) {
					if (f.moved) {
						Restore(f);
					}
					continue;
				}
				// only rocking in the swell, a little way off: every other frame is plenty for a centimetre
				if (settled && dist2 > 700.0f * 700.0f && ((g_frame + static_cast<std::uint32_t>(key)) & 1u)) {
					continue;
				}
				floatsim::Swell sw{};
				sw.phase = f.phase;
				if (swell) {
					sw.height = s.swellHeight / 100.0;
					sw.tilt = s.swellTilt * kDeg;
				}
				if (open) {
					const double waves = static_cast<double>(s.boatOpenWater) * f.openWaves;
					const double drift = static_cast<double>(s.boatOpenWater) * f.openDrift;
					sw.bob = 0.06 * waves;
					sw.rock = 3.0 * kDeg * waves;
					sw.swing = 0.25 * drift;
					sw.turn = 3.0 * kDeg * drift;
					sw.driftTime = f.driftClock;
				}
				f.shown = f.sim.Shown(g_time, sw);
				// The collision moves too when someone is on it, it's still moving from someone, or you could step on
				// it next; one only rocking in the swell further off moves its model alone (cheaper, and a centimetre of
				// difference nobody can stand on doesn't matter).
				const float touchRange = f.radius + 400.0f;
				Apply(f, f.shown, !settled || dist2 < touchRange * touchRange);
			}
		}

		void UpdateStatus(RE::PlayerCharacter* a_player)
		{
			Status st;
			for (const auto& [id, e] : g_refs) {
				if (e.kind == Kind::kIce) {
					st.floes += static_cast<int>(e.pieces.size());  // each slab of a field counts
				} else {
					++st.boats;
				}
			}
			if (const auto it = g_tracks.find(a_player->GetFormID()); it != g_tracks.end()) {
				st.yourMass = it->second.mass;
				st.yourGear = it->second.gear;
			}
			if (const auto it = g_floaters.find(g_playerOn); g_playerOn && it != g_floaters.end()) {
				const auto& f = it->second;
				const auto& hull = f.sim.GetHull();
				st.standing = true;
				st.on = f.model;
				st.kind = KindName(f.kind);
				st.dipCm = static_cast<float>(f.shown.heave * 100.0);
				st.rollDeg = static_cast<float>(f.shown.roll / kDeg);
				st.pitchDeg = static_cast<float>(f.shown.pitch / kDeg);
				st.length = static_cast<float>(hull.length);
				st.beam = static_cast<float>(hull.beam);
				st.freeboardCm = static_cast<float>(hull.freeboard * 100.0);
				for (const auto& r : f.riders) {
					st.riders += r.gone ? 0 : 1;
				}
			}
			std::scoped_lock l(g_statusLock);
			g_status = std::move(st);
		}
	}

	void Update(float a_delta)
	{
		if (!(a_delta > 0.0f)) {
			return;
		}
		const float dt = (std::min)(a_delta, 0.1f);
		g_time += dt;

		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Get3D() || !player->GetParentCell()) {
			return;
		}
		const auto& s = Settings::Get();
		if (!s.enabled) {
			if (!g_floaters.empty() || !g_cells.empty()) {
				Reset();
			}
			return;
		}

		const auto from = player->GetPosition();
		if (g_time >= g_nextScan) {
			g_nextScan = g_time + 0.5;
			ScanCells();
		}
		if (g_time >= g_nextRegister) {
			g_nextRegister = g_time + 0.25;
			Register(from);
		}
		DropGone(from);
		if (!g_floaters.empty()) {
			GatherLoads(player, dt);
			StepAndApply(from, dt);
		} else {
			g_tracks.clear();
			g_playerOn = 0;
		}
		if (g_time >= g_nextStatus) {
			g_nextStatus = g_time + 0.25;
			UpdateStatus(player);
		}
	}

	void Reset()
	{
		for (auto& [id, e] : g_refs) {
			const auto ref = e.handle.get();
			if (!ref || ref->Get3D() != e.root.get()) {
				continue;
			}
			for (auto key : e.pieces) {
				if (const auto f = g_floaters.find(key); f != g_floaters.end() && f->second.moved) {
					Restore(f->second);
				}
			}
		}
		g_floaters.clear();
		g_refs.clear();
		g_bodyOwner.clear();
		g_cells.clear();
		g_tracks.clear();
		g_classes.clear();  // the [Models] words may have changed
		g_playerOn = 0;
		std::scoped_lock l(g_statusLock);
		g_status = {};
	}

	std::optional<floatsim::Kind> KindOf(RE::TESBoundObject* a_base) { return Classify(a_base); }

	Status GetStatus()
	{
		std::scoped_lock l(g_statusLock);
		return g_status;
	}
}
