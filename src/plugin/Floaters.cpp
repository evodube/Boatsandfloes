// Hearthfloat - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Floaters.h"

#include "Settings.h"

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

		// a then b... as b applied after a: Mul(b, a)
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

		float Dot(const RE::NiPoint3& a, const RE::NiPoint3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

		float FlatDistanceSq(const RE::NiPoint3& a, const RE::NiPoint3& b)
		{
			const float dx = a.x - b.x, dy = a.y - b.y;
			return dx * dx + dy * dy;
		}

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		const char* KindName(Kind a_kind) { return a_kind == Kind::kIce ? "ice floe" : "boat"; }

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

		// ---------------------------------------------------------------------------------------------------------
		// Which base objects float, by their model path. Cached per base object; cleared when the settings load.

		std::unordered_map<RE::FormID, std::int8_t> g_classes;  // -1: doesn't float, else a Kind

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
					auto        has = [&](const std::vector<std::string>& a_words) {
                        return std::any_of(a_words.begin(), a_words.end(), [&](const std::string& w) { return path.find(w) != std::string::npos; });
					};
					if (!path.empty() && has(s.words) && !has(s.exclude)) {
						kind = has(s.iceWords) ? Kind::kIce : Kind::kBoat;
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
		// The floating ones

		struct Body
		{
			RE::NiPointer<RE::bhkRigidBody> body;
			RE::NiPoint3                    pos;  // at rest, Havok units
			Quat                            rot;
		};

		struct Hit
		{
			double u, v, mass, fall;
		};

		struct Floater
		{
			RE::ObjectRefHandle           handle;
			RE::FormID                    id{ 0 };
			RE::TESObjectCELL*            cell{ nullptr };
			std::string                   model;
			Kind                          kind{ Kind::kBoat };
			RE::NiPointer<RE::NiAVObject> root;
			RE::NiTransform               restLocal;
			RE::NiTransform               restWorld;
			RE::NiPoint3                  refPos;    // the reference's own position and angle when it was found: if a
			RE::NiPoint3                  refAngle;  // script moves it, it's the game's again
			std::vector<Body>             bodies;
			RE::NiPoint3                  pivot;  // where it floats: the middle of its footprint, at the water
			RE::NiPoint3                  axisU;  // its length and beam, flat
			RE::NiPoint3                  axisV;
			float                         radius{ 0.0f };     // half its diagonal (game units)
			float                         topZ{ 0.0f };       // its top at rest
			floatsim::Floater             sim;
			floatsim::Pose                shown;
			double                        phase{ 0.0 };
			std::vector<floatsim::Load>   loads;  // this frame's
			std::vector<Hit>              hits;
			bool                          moved{ false };
			bool                          collisionMoved{ false };
			bool                          announced{ false };
		};

		std::unordered_map<RE::FormID, Floater> g_floaters;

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
			float      prevZ{ 0.0f };
			bool       havePrev{ false };
			bool       airborne{ false };
			float      fall{ 0.0f };       // fastest fall (m/s) of the jump in progress
			float      lastFall{ 0.0f };   // ...and of the last one, kept a moment after touching down
			double     touchdown{ -100.0 };
			RE::FormID on{ 0 };
			double     since{ 0.0 };        // when they got on it
			double     lastOn{ -100.0 };    // when they were last on it
			bool       landed{ false };    // got onto this one by landing on it
			float      mass{ 0.0f };
			float      gear{ 0.0f };
			float      height{ 1.0f };     // how high their weight sits above their feet (m)
			double     weighed{ -100.0 };
			double     seen{ 0.0 };
		};
		std::unordered_map<RE::FormID, Track> g_tracks;

		double     g_time = 0.0;
		double     g_nextScan = 0.0;
		double     g_nextRegister = 0.0;
		double     g_nextStatus = 0.0;
		RE::FormID g_playerOn = 0;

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

		// the node's local transform for a world transform, under its parent
		void SetWorld(RE::NiAVObject* a_node, const RE::NiTransform& a_world, float a_localScale)
		{
			if (const auto parent = a_node->parent) {
				const auto&         pw = parent->world;
				const RE::NiMatrix3 inv = pw.rotate.Transpose();
				const float         ps = pw.scale != 0.0f ? pw.scale : 1.0f;
				a_node->local.rotate = inv * a_world.rotate;
				a_node->local.translate = (inv * (a_world.translate - pw.translate)) * (1.0f / ps);
			} else {
				a_node->local.rotate = a_world.rotate;
				a_node->local.translate = a_world.translate;
			}
			a_node->local.scale = a_localScale;
			UpdateNode(a_node);
		}

		RE::bhkWorld* WorldOf(const Floater& a_f) { return a_f.cell ? a_f.cell->GetbhkWorld() : nullptr; }

		void RestoreBodies(Floater& a_f)
		{
			if (const auto world = WorldOf(a_f)) {
				RE::BSWriteLockGuard lock(world->worldLock);
				for (auto& b : a_f.bodies) {
					RE::hkVector4    p(b.pos.x, b.pos.y, b.pos.z, 0.0f);
					RE::hkQuaternion q;
					q.vec = RE::hkVector4(static_cast<float>(b.rot.x), static_cast<float>(b.rot.y), static_cast<float>(b.rot.z), static_cast<float>(b.rot.w));
					b.body->SetPositionAndRotation(p, q);
				}
			}
			a_f.collisionMoved = false;
		}

		void Restore(Floater& a_f)
		{
			a_f.root->local = a_f.restLocal;
			UpdateNode(a_f.root.get());
			if (a_f.collisionMoved) {
				RestoreBodies(a_f);
			}
			a_f.moved = false;
		}

		// Turns and lowers the model, and (when someone may touch it) its collision, around where it floats.
		void Apply(Floater& a_f, const floatsim::Pose& a_pose, bool a_collide)
		{
			// roll lowers the +v side: a turn about u by -roll; pitch lowers the +u end: a turn about v by +pitch
			const RE::NiPoint3  turn = a_f.axisU * static_cast<float>(-a_pose.roll) + a_f.axisV * static_cast<float>(a_pose.pitch);
			const Quat          q = FromRotationVector(turn);
			const RE::NiMatrix3 R = ToMatrix(q);
			const RE::NiPoint3  drop{ 0.0f, 0.0f, static_cast<float>(-a_pose.heave * kUnits) };

			RE::NiTransform world = a_f.restWorld;
			world.rotate = R * a_f.restWorld.rotate;
			world.translate = R * (a_f.restWorld.translate - a_f.pivot) + a_f.pivot + drop;
			SetWorld(a_f.root.get(), world, a_f.restLocal.scale);
			a_f.moved = true;

			if (!a_collide) {
				if (a_f.collisionMoved) {
					RestoreBodies(a_f);
				}
				return;
			}
			const auto world3D = WorldOf(a_f);
			if (!world3D) {
				return;
			}
			const float        ws = RE::bhkWorld::GetWorldScale();
			const RE::NiPoint3 P = a_f.pivot * ws;
			const RE::NiPoint3 T = drop * ws;
			RE::BSWriteLockGuard lock(world3D->worldLock);
			for (auto& b : a_f.bodies) {
				const RE::NiPoint3 p = R * (b.pos - P) + P + T;
				const Quat         r = Mul(q, b.rot);
				RE::hkVector4      hp(p.x, p.y, p.z, 0.0f);
				RE::hkQuaternion   hq;
				hq.vec = RE::hkVector4(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z), static_cast<float>(r.w));
				b.body->SetPositionAndRotation(hp, hq);
			}
			a_f.collisionMoved = true;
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

		Added Reject(RE::TESObjectREFR* a_ref, const std::string& a_model, std::string_view a_why)
		{
			if (Settings::Get().debugLog) {
				SKSE::log::info("Not floating: {:08X} {} ({})", a_ref->GetFormID(), a_model, a_why);
			}
			return Added::kNever;
		}

		Added TryAdd(RE::TESObjectREFR* a_ref, Kind a_kind, RE::TESObjectCELL* a_cell)
		{
			const auto root = a_ref->Get3D();
			if (!root) {
				return Added::kNotYet;
			}
			const auto  base = a_ref->GetBaseObject();
			const auto  model = ModelOf(base);
			const auto& s = Settings::Get();

			const auto&        bd = base->boundData;
			const RE::NiPoint3 mn{ static_cast<float>(bd.boundMin.x), static_cast<float>(bd.boundMin.y), static_cast<float>(bd.boundMin.z) };
			const RE::NiPoint3 mx{ static_cast<float>(bd.boundMax.x), static_cast<float>(bd.boundMax.y), static_cast<float>(bd.boundMax.z) };
			const RE::NiPoint3 ext = mx - mn;
			if (ext.x <= 0.0f || ext.y <= 0.0f || ext.z <= 0.0f) {
				return Reject(a_ref, model, "no bounds");
			}

			const auto&        W = root->world;
			const float        scale = W.scale > 0.0f ? W.scale : 1.0f;
			const RE::NiPoint3 up = W.rotate * RE::NiPoint3(0.0f, 0.0f, 1.0f);
			if (up.z < std::cos(s.maxPlacedTilt * static_cast<float>(kDeg))) {
				return Reject(a_ref, model, "placed leaning or upside down");
			}
			RE::NiPoint3 axisU = W.rotate * RE::NiPoint3(1.0f, 0.0f, 0.0f);
			axisU.z = 0.0f;
			const float ul = std::sqrt(axisU.x * axisU.x + axisU.y * axisU.y);
			if (ul < 1e-3f) {
				return Reject(a_ref, model, "no length");
			}
			axisU = axisU * (1.0f / ul);
			const RE::NiPoint3 axisV{ -axisU.y, axisU.x, 0.0f };

			const double L = ext.x * scale / kUnits;
			const double B = ext.y * scale / kUnits;
			const double H = ext.z * scale / kUnits;
			if ((std::max)(L, B) > s.maxLength) {
				return Reject(a_ref, model, std::format("{:.1f} m long, longer than MaxLength", (std::max)(L, B)));
			}
			if ((std::min)(L, B) < s.minLength) {
				return Reject(a_ref, model, std::format("{:.1f} m wide, narrower than MinLength", (std::min)(L, B)));
			}

			const RE::NiPoint3 centre = W.translate + W.rotate * ((mn + mx) * (0.5f * scale));
			const float        halfH = ext.z * scale * 0.5f * up.z;
			const float        bottom = centre.z - halfH;
			const float        top = centre.z + halfH;

			float water = 0.0f;
			if (!a_cell || !a_cell->GetWaterHeight(centre, water) || !(water > -1.0e6f && water < 1.0e6f)) {
				return Reject(a_ref, model, "no water here");
			}
			if (water <= bottom + 1.0f) {
				return Reject(a_ref, model, "above the water");
			}
			if (water >= top - 1.0f) {
				return Reject(a_ref, model, "under the water");
			}
			// resting on the ground (a beached boat, a floe frozen onto the shore)
			if (const auto tes = RE::TES::GetSingleton()) {
				for (const auto [fu, fv] : { std::pair{ 0.0f, 0.0f }, std::pair{ 0.4f, 0.4f }, std::pair{ 0.4f, -0.4f }, std::pair{ -0.4f, 0.4f }, std::pair{ -0.4f, -0.4f } }) {
					const RE::NiPoint3 p = centre + axisU * (fu * ext.x * scale) + axisV * (fv * ext.y * scale);
					if (float land = 0.0f; tes->GetLandHeight(p, land) && land > bottom + 8.0f) {
						return Reject(a_ref, model, "resting on the ground");
					}
				}
			}

			std::vector<Body> bodies;
			bool              loose = false;
			RE::BSVisit::TraverseScenegraphCollision(root, [&](RE::bhkNiCollisionObject* a_co) {
				const auto wo = a_co ? a_co->body.get() : nullptr;
				const auto rb = wo ? wo->AsBhkRigidBody() : nullptr;
				const auto hkp = rb ? rb->GetRigidBody() : nullptr;
				if (!hkp) {
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				const auto type = hkp->motion.type.get();
				if (type != MotionType::kFixed && type != MotionType::kKeyframed) {
					loose = true;  // part of it is left to the physics: not ours to move
					return RE::BSVisit::BSVisitControl::kStop;
				}
				RE::hkVector4    p;
				RE::hkQuaternion q;
				rb->GetPosition(p);
				rb->GetRotation(q);
				bodies.push_back({ RE::NiPointer<RE::bhkRigidBody>(rb), ToPoint(p), ToQuat(q) });
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			if (loose) {
				return Reject(a_ref, model, "has loose physics parts");
			}
			if (bodies.empty()) {
				return Reject(a_ref, model, "no collision");
			}

			Floater f;
			f.handle = a_ref->GetHandle();
			f.id = a_ref->GetFormID();
			f.cell = a_cell;
			f.model = model;
			f.kind = a_kind;
			f.root = RE::NiPointer<RE::NiAVObject>(root);
			f.restLocal = root->local;
			f.restWorld = root->world;
			f.refPos = a_ref->GetPosition();
			f.refAngle = a_ref->GetAngle();
			f.bodies = std::move(bodies);
			f.pivot = { centre.x, centre.y, water };
			f.axisU = axisU;
			f.axisV = axisV;
			f.radius = 0.5f * std::sqrt(ext.x * ext.x + ext.y * ext.y) * scale;
			f.topZ = top;
			f.sim.Setup({ a_kind, L, B, H, (top - water) / kUnits }, Settings::ParamsFor(a_kind));
			f.phase = static_cast<double>((f.id * 2654435761u) % 10000u) / 10000.0 * 2.0 * floatsim::kPi;

			if (s.debugLog) {
				SKSE::log::info("Floating: {:08X} {} ({}, {:.1f} x {:.1f} m, {:.1f} m tall, {:.0f} cm above the water, hull {:.0f} kg, {} collision bodies)",
					f.id, model, KindName(a_kind), L, B, H, (top - water) / kUnits * 100.0f, f.sim.HullMass(), f.bodies.size());
			}
			g_floaters.emplace(f.id, std::move(f));
			return Added::kYes;
		}

		void Register(const RE::NiPoint3& a_from)
		{
			const auto& s = Settings::Get();
			const float range2 = s.range * s.range;
			for (auto& [cell, entry] : g_cells) {
				for (auto& c : entry.candidates) {
					if (c.rejected || !KindEnabled(c.kind) || g_floaters.contains(c.id)) {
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
			for (auto& [id, f] : g_floaters) {
				f.sim.SetParams(Settings::ParamsFor(f.kind));  // the settings page changes them live
			}
		}

		bool SamePlace(const RE::NiPoint3& a, const RE::NiPoint3& b, float a_tolerance) { return std::abs(a.x - b.x) <= a_tolerance && std::abs(a.y - b.y) <= a_tolerance && std::abs(a.z - b.z) <= a_tolerance; }

		// lets go of the ones that have gone, been moved by the game, been turned off, or that you've left behind
		void DropGone(const RE::NiPoint3& a_from)
		{
			const auto& s = Settings::Get();
			const float dropBeyondSq = (s.range + 1024.0f) * (s.range + 1024.0f);
			std::erase_if(g_floaters, [&](auto& a_entry) {
				auto&      f = a_entry.second;
				const auto ref = f.handle.get();
				if (!ref || ref->Get3D() != f.root.get()) {
					return true;  // unloaded or rebuilt: nothing of ours left on it
				}
				const bool moved = !SamePlace(ref->GetPosition(), f.refPos, 1.0f) || !SamePlace(ref->GetAngle(), f.refAngle, 0.001f);
				if (moved) {
					if (s.debugLog) {
						SKSE::log::info("{:08X} {} was moved by the game: letting go of it", f.id, f.model);
					}
					return true;  // its 3D is the game's now; putting ours back would undo the move
				}
				if (ref->IsDisabled() || !KindEnabled(f.kind) || ref->GetPosition().GetSquaredDistance(a_from) > dropBeyondSq) {
					if (f.moved) {
						Restore(f);
					}
					return true;
				}
				return false;
			});
		}

		// ---------------------------------------------------------------------------------------------------------
		// Who stands on them

		bool NearAnyFloater(const RE::NiPoint3& a_pos)
		{
			for (const auto& [id, f] : g_floaters) {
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
				if (const auto col = body->GetCollidable()) {
					if (const auto ref = RE::TESHavokUtilities::FindCollidableRef(*col)) {
						const auto it = g_floaters.find(ref->GetFormID());
						return it != g_floaters.end() ? &it->second : nullptr;  // something else
					}
				}
			}
			// the controller didn't say what it stands on: inside one's footprint, at its deck, counts
			for (auto& [id, f] : g_floaters) {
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
				return;
			}
			// a moment off it (stepping over a seam, a hop) doesn't count as getting on again
			const bool fresh = tr.on != on->id || g_time - tr.lastOn > 0.25;
			tr.lastOn = g_time;
			if (fresh) {
				tr.on = on->id;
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
			float landedAt = 0.0f;
			if (fresh && tr.landed) {
				landedAt = tr.lastFall;
				on->hits.push_back({ u, v, tr.mass, tr.lastFall });
				tr.lastFall = 0.0f;
			}

			if (a_player) {
				g_playerOn = on->id;
				if (!on->announced) {
					on->announced = true;
					const auto&  hull = on->sim.GetHull();
					const double side = 0.375 * hull.beam;
					const auto   centre = on->sim.Static(0.0, 0.0, tr.mass, height);
					const auto   edge = on->sim.Static(0.0, side, tr.mass, height);
					SKSE::log::info("You're on {} ({}, {:.1f} x {:.1f} m, {:.0f} cm above the water, hull {:.0f} kg). You weigh {:.0f} kg ({:.0f} of it armour and weapons): "
					                "standing in the middle it settles {:.1f} cm lower, {:.1f} m to the side it tips {:.1f} degrees{}",
						on->model, KindName(on->kind), hull.length, hull.beam, hull.freeboard * 100.0, on->sim.HullMass(), tr.mass, tr.gear,
						centre.heave * 100.0, side, edge.roll / kDeg, landedAt > 0.0f ? std::format(" (you landed on it falling at {:.1f} m/s)", landedAt) : std::string());
				}
			}
		}

		void GatherLoads(RE::PlayerCharacter* a_player, float a_dt)
		{
			for (auto& [id, f] : g_floaters) {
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
			for (auto& [id, f] : g_floaters) {
				f.sim.Step(a_dt, f.loads.data(), static_cast<int>(f.loads.size()));
				for (const auto& h : f.hits) {
					f.sim.Impact(h.u, h.v, h.mass, h.fall);
				}
				const bool  loaded = !f.loads.empty();
				const float dist2 = FlatDistanceSq(a_from, f.pivot);
				const bool  swell = s.swell && dist2 < swellRange2;
				if (!loaded && !swell && f.sim.Settled()) {
					if (f.moved) {
						Restore(f);
						f.shown = {};
					}
					continue;
				}
				floatsim::Swell sw{};
				if (swell) {
					sw = { s.swellHeight / 100.0, s.swellTilt * kDeg, f.phase };
				}
				f.shown = f.sim.Shown(g_time, sw);
				// The collision moves too when someone is on it, it's still moving from someone, or you could step on
				// it next; a floe only rocking in the swell further off moves its model alone (cheaper, and a centimetre
				// of difference nobody can stand on doesn't matter).
				const float touchRange = f.radius + 400.0f;
				Apply(f, f.shown, loaded || !f.sim.Settled() || dist2 < touchRange * touchRange);
			}
		}

		void UpdateStatus(RE::PlayerCharacter* a_player)
		{
			Status st;
			for (const auto& [id, f] : g_floaters) {
				(f.kind == Kind::kIce ? st.floes : st.boats)++;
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
		for (auto& [id, f] : g_floaters) {
			const auto ref = f.handle.get();
			if (f.moved && ref && ref->Get3D() == f.root.get()) {
				Restore(f);
			}
		}
		g_floaters.clear();
		g_cells.clear();
		g_tracks.clear();
		g_classes.clear();  // the [Models] words may have changed
		g_playerOn = 0;
		std::scoped_lock l(g_statusLock);
		g_status = {};
	}

	Status GetStatus()
	{
		std::scoped_lock l(g_statusLock);
		return g_status;
	}
}
