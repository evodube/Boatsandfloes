// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
//
// The float physics on its own: g++ -std=c++20 -O2 tests/float_test.cpp src/sim/Float.cpp && ./a.out
#include "../src/sim/Float.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace floatsim;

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

	double Deg(double a_rad) { return a_rad * 180.0 / kPi; }
	double Rad(double a_deg) { return a_deg * kPi / 180.0; }

	// the defaults the plugin ships with
	Params BoatParams()
	{
		Params p;
		p.strength = 7.0;  // Strength 1 in the INI
		p.maxTilt = Rad(8.0);
		p.edgeFraction = 0.65;
		p.heaveDamping = 0.3;
		p.rockDamping = 0.2;
		p.landing = 0.8;
		p.fullLength = 10.0;
		return p;
	}

	Params IceParams()
	{
		Params p;
		p.strength = 15.0;  // Strength 1 in the INI
		p.maxTilt = Rad(22.0);
		p.awash = 0.30;
		p.limitRise = true;
		p.heaveDamping = 0.10;
		p.rockDamping = 0.12;
		p.landing = 2.0;
		p.push = 4.0;
		p.pushRange = 1.0;
		p.quickSize = 6.0;
		return p;
	}

	// the vanilla ones, measured from their meshes: Skyrim's rowboat is 2.8 m across and 9.7 m long (2.2 m to the top of
	// its posts); the Sea of Ghosts slabs are 3-8 m across, about 0.4 m out of the water and 1-1.5 m under it; the
	// frozen marsh floes are thin sheets
	Hull Rowboat() { return { Kind::kBoat, 2.8, 9.7, 2.2, 1.9, 0.3 }; }
	Hull Longboat() { return { Kind::kBoat, 8.7, 31.3, 6.8, 6.0, 0.8 }; }  // 31 m with its mast and sail
	Hull SmallFloe() { return { Kind::kIce, 3.5, 3.5, 1.4, 0.35, 1.05 }; }
	Hull MediumFloe() { return { Kind::kIce, 6.0, 6.0, 1.7, 0.45, 1.25 }; }
	Hull LargeFloe() { return { Kind::kIce, 8.0, 8.0, 1.9, 0.5, 1.4 }; }
	Hull HugeFloe() { return { Kind::kIce, 14.0, 22.0, 2.8, 0.47, 2.3 }; }
	Hull SheetFloe() { return { Kind::kIce, 8.0, 9.0, 0.15, 0.07, 0.08 }; }
	Hull FieldSlab() { return { Kind::kIce, 2.8, 3.6, 1.7, 0.46, 1.24 }; }  // the smallest of icefloes01's 24 slabs

	// runs a_seconds with the same loads, returns the largest |value| each way seen and the end pose
	struct Run
	{
		Pose end;
		double maxHeave = 0.0;
		double maxRoll = 0.0;
		double maxPitch = 0.0;
		bool   finite = true;
	};

	Run Simulate(Floater& a_f, const std::vector<Load>& a_loads, double a_seconds, double a_dt = 1.0 / 60.0)
	{
		Run r;
		for (double t = 0.0; t < a_seconds; t += a_dt) {
			a_f.Step(a_dt, a_loads.data(), static_cast<int>(a_loads.size()));
			const Pose& p = a_f.Raw();
			r.finite = r.finite && std::isfinite(p.heave) && std::isfinite(p.roll) && std::isfinite(p.pitch);
			r.maxHeave = std::fmax(r.maxHeave, std::fabs(p.heave));
			r.maxRoll = std::fmax(r.maxRoll, std::fabs(p.roll));
			r.maxPitch = std::fmax(r.maxPitch, std::fabs(p.pitch));
		}
		r.end = a_f.Raw();
		return r;
	}

	Floater Make(const Hull& a_h, const Params& a_p)
	{
		Floater f;
		f.Setup(a_h, a_p);
		return f;
	}

	double Near(double a, double b) { return std::fabs(a - b) <= 0.02 * std::fmax(std::fabs(b), 1e-6) + 1e-6; }
}

int main()
{
	// ---- at rest
	{
		Floater f = Make(Rowboat(), BoatParams());
		Check(f.Settled(), "a new hull is settled");
		const Run r = Simulate(f, {}, 5.0);
		Check(r.maxHeave == 0.0 && r.maxRoll == 0.0 && r.maxPitch == 0.0, "nobody on it: it doesn't move");
		Check(f.Settled(), "...and stays settled");
	}

	// ---- standing in the middle: sinks, doesn't tip; settles where the springs say
	{
		Floater f = Make(Rowboat(), BoatParams());
		const std::vector<Load> loads{ { 0.0, 0.0, 90.0, 1.1 } };
		const Run r = Simulate(f, loads, 10.0);
		const Pose s = f.Static(0.0, 0.0, 90.0, 1.1);
		Check(r.end.heave > 0.0, "standing in it sinks it");
		Check(Near(r.end.heave, s.heave), "it settles at the static dip");
		Check(std::fabs(r.end.roll) < 1e-9 && std::fabs(r.end.pitch) < 1e-9, "standing in the middle doesn't tip it");
		Check(r.maxHeave > r.end.heave * 1.05, "stepping in dips past the rest point first (it bobs)");
		Check(!f.Settled(), "with someone on it, it's never settled");
	}

	// ---- standing off the middle tips it towards your feet
	{
		Floater f = Make(Rowboat(), BoatParams());
		Simulate(f, { { 0.0, 0.5, 90.0, 1.1 } }, 10.0);
		Check(f.Raw().roll > 0.0 && std::fabs(f.Raw().pitch) < 1e-9, "standing on the +v side lowers the +v side");
		Floater g = Make(Rowboat(), BoatParams());
		Simulate(g, { { -1.5, 0.0, 90.0, 1.1 } }, 10.0);
		Check(g.Raw().pitch < 0.0 && std::fabs(g.Raw().roll) < 1e-9, "standing at the -u end lowers the -u end");
		Floater h = Make(Rowboat(), BoatParams());
		Simulate(h, { { 1.0, -0.4, 90.0, 1.1 } }, 10.0);
		Check(h.Raw().pitch > 0.0 && h.Raw().roll < 0.0, "standing at a corner tips it towards that corner");
	}

	// ---- heavier armour, more tip
	{
		const Hull h = SmallFloe();
		const Floater f = Make(h, IceParams());
		const double cloth = f.Static(0.0, 1.0, 75.0, 1.2).roll;
		const double light = f.Static(0.0, 1.0, 75.0 + 15.0, 1.2).roll;
		const double heavy = f.Static(0.0, 1.0, 75.0 + 55.0, 1.2).roll;
		Check(cloth < light && light < heavy, "heavier armour tips it further");
	}

	// ---- small floes tip a lot, big ones barely
	{
		const double small = Make(SmallFloe(), IceParams()).Static(0.0, 1.3, 90.0, 1.2).roll;
		const double medium = Make(MediumFloe(), IceParams()).Static(0.0, 2.25, 90.0, 1.2).roll;
		const double large = Make(LargeFloe(), IceParams()).Static(0.0, 3.0, 90.0, 1.2).roll;
		const double huge = Make(HugeFloe(), IceParams()).Static(0.0, 8.25, 90.0, 1.2).roll;
		Check(small > medium && medium > large && large > 2.0 * huge, "a small slab tips more than a big one (each at 3/4 of the way to its edge)");
		Check(small < IceParams().maxTilt, "...but someone near a small slab's edge doesn't send it past its limit");
		Check(Deg(huge) < 1.0, "a huge slab barely moves (under a degree)");
	}

	// ---- a thin floe (a sheet on the water) tips without lifting its high edge out of the water
	{
		Floater f = Make(SheetFloe(), IceParams());
		Simulate(f, { { 0.0, 3.5, 131.0, 1.0 } }, 20.0);
		const Pose p = f.Shown(0.0, {});
		const Hull h = f.GetHull();
		const double corner = std::fabs(p.roll) * h.beam / 2 + std::fabs(p.pitch) * h.length / 2;
		Check(corner - p.heave <= h.draft + 0.01, "a thin floe's high edge lifts no higher than the floe is deep");
		Check(corner + p.heave <= h.freeboard + IceParams().awash + 1e-9, "...and its low edge goes no further under than Awash");
		Check(Deg(std::fabs(p.roll)) > 0.5, "...but it does tip");
		Params free = IceParams();
		free.limitRise = false;
		Floater g = Make(LargeFloe(), IceParams());
		Floater k = Make(LargeFloe(), free);
		Simulate(g, { { 0.0, 3.0, 131.0, 1.2 } }, 20.0);
		Simulate(k, { { 0.0, 3.0, 131.0, 1.2 } }, 20.0);
		Check(std::fabs(g.Shown(0.0, {}).roll - k.Shown(0.0, {}).roll) < 1e-9 && std::fabs(g.Shown(0.0, {}).heave - k.Shown(0.0, {}).heave) < 1e-9,
			"a thick slab isn't held down by that (its edge has room to rise)");
	}

	// ---- landing on it
	{
		const std::vector<Load> loads{ { 0.0, 1.5, 90.0, 1.2 } };
		// walking on: the weight comes over a moment, as the plugin hands it over
		Floater stepped = Make(MediumFloe(), IceParams());
		Run walk;
		for (double t = 0.0; t < 4.0; t += 1.0 / 60.0) {
			Load l = loads[0];
			l.mass *= StepOnShare(t);
			stepped.Step(1.0 / 60.0, &l, 1);
			walk.maxRoll = std::fmax(walk.maxRoll, std::fabs(stepped.Raw().roll));
			walk.maxHeave = std::fmax(walk.maxHeave, std::fabs(stepped.Raw().heave));
		}
		Check(StepOnShare(0.0) == 0.0 && StepOnShare(1.0) == 1.0 && StepOnShare(0.1) > 0.0, "walking on hands the weight over in a moment");
		Floater jumped = Make(MediumFloe(), IceParams());
		jumped.Step(1.0 / 60.0, loads.data(), 1);
		jumped.Impact(0.0, 1.5, 90.0, 4.0);
		const Run jump = Simulate(jumped, loads, 4.0);
		std::printf("      (6 m slab, 90 kg 1.5 m from the middle: walking on peaks at %.1f degrees and %.1f cm, jumping on at %.1f and %.1f)\n",
			Deg(walk.maxRoll), walk.maxHeave * 100.0, Deg(jump.maxRoll), jump.maxHeave * 100.0);
		Check(jump.maxRoll > walk.maxRoll * 1.15, "jumping onto it tips it further than walking on");
		Check(jump.maxHeave > walk.maxHeave * 1.15, "...and sinks it further");
		const Run later = Simulate(jumped, loads, 60.0);
		const Pose s = jumped.Static(0.0, 1.5, 90.0, 1.2);
		Check(Near(later.end.roll, s.roll) && Near(later.end.heave, s.heave), "after the landing it settles where standing would");
		Floater calm = Make(MediumFloe(), IceParams());
		calm.Step(1.0 / 60.0, loads.data(), 1);
		calm.Impact(0.0, 1.5, 90.0, -3.0);
		Floater still = Make(MediumFloe(), IceParams());
		still.Step(1.0 / 60.0, loads.data(), 1);
		Check(std::fabs(calm.Raw().heave - still.Raw().heave) < 1e-12, "moving upwards when you touch down is no impact");
	}

	// ---- stepping off: it bobs back and goes to sleep
	{
		Floater f = Make(Rowboat(), BoatParams());
		Simulate(f, { { 0.3, 0.3, 120.0, 1.1 } }, 5.0);
		Simulate(f, {}, 1.0);
		Check(!f.Settled(), "just after stepping off it's still moving");
		Simulate(f, {}, 40.0);
		Check(f.Settled(), "a while after stepping off it's settled");
	}

	// ---- limits on what's shown
	{
		Params p = BoatParams();
		p.strength = 200.0;  // absurd, to hit the limits
		Floater f = Make(Rowboat(), p);
		const Run r = Simulate(f, { { 2.0, 0.7, 300.0, 1.1 } }, 10.0);
		Check(r.finite, "an absurd load stays finite");
		const Pose shown = f.Shown(0.0, {});
		const Hull h = f.GetHull();
		const double sink = shown.heave + std::fabs(shown.roll) * h.beam / 2 + std::fabs(shown.pitch) * h.length / 2;
		Check(sink <= p.edgeFraction * h.freeboard + 1e-9, "the low gunwale never goes past its share of the freeboard");
		Check(std::fabs(shown.roll) <= p.maxTilt + 1e-9 && std::fabs(shown.pitch) <= p.maxTilt + 1e-9, "never tips past the max tilt");

		Params q = IceParams();
		q.strength = 300.0;
		Floater g = Make(SmallFloe(), q);
		Simulate(g, { { 1.4, 1.2, 300.0, 1.2 } }, 10.0);
		const Pose gs = g.Shown(0.0, {});
		const Hull gh = g.GetHull();
		const double gsink = gs.heave + std::fabs(gs.roll) * gh.beam / 2 + std::fabs(gs.pitch) * gh.length / 2;
		Check(gsink <= gh.freeboard + q.awash + 1e-9, "a floe's low edge goes no further under than Awash");
		Check(gsink > gh.freeboard, "...but it does go under (awash) when overloaded");

		Floater r2 = Make(Rowboat(), BoatParams());
		Simulate(r2, { { 0.0, 0.0, 90.0, 1.1 } }, 0.1);
		const Pose small = r2.Shown(0.0, {});
		Check(std::fabs(small.heave - r2.Raw().heave) < 1e-12, "small movements are shown exactly as simulated");
	}

	// ---- swell
	{
		Floater f = Make(Rowboat(), BoatParams());
		Swell s{ 0.012, Rad(0.8), 1.7 };
		double lo = 0.0, hi = 0.0;
		for (double t = 0.0; t < 30.0; t += 0.05) {
			const Pose p = f.Shown(t, s);
			lo = std::fmin(lo, p.heave);
			hi = std::fmax(hi, p.heave);
		}
		Check(hi > 0.005 && lo < -0.005 && hi < 0.02, "the swell rocks a resting boat by most of a centimetre");
		Floater big = Make(HugeFloe(), IceParams());
		double bigHi = 0.0;
		for (double t = 0.0; t < 30.0; t += 0.05) {
			bigHi = std::fmax(bigHi, std::fabs(big.Shown(t, s).roll));
		}
		Check(bigHi < Rad(0.2), "a huge slab hardly rocks in the swell");
	}

	// ---- big boats take your weight less
	{
		const Floater row = Make(Rowboat(), BoatParams());
		const Floater lng = Make(Longboat(), BoatParams());
		Check(lng.Static(0.0, 3.0, 131.0, 1.5).roll < 0.05 * row.Static(0.0, 0.9, 131.0, 1.1).roll,
			"a 31 m longboat tips a twentieth or less of what a rowboat does under the same person");
		Hull twenty = Rowboat();
		twenty.length = 20.0;
		Params off = BoatParams();
		off.fullLength = 0.0;
		const Floater with = Make(twenty, BoatParams());
		const Floater without = Make(twenty, off);
		Check(Near(with.Static(0.0, 0.9, 90.0, 1.1).roll, 0.5 * without.Static(0.0, 0.9, 90.0, 1.1).roll),
			"a boat twice FullLength takes half the push of the weight");
		const Floater small = Make(Rowboat(), BoatParams());
		const Floater smallOff = Make(Rowboat(), off);
		Check(Near(small.Static(0.0, 0.9, 90.0, 1.1).roll, smallOff.Static(0.0, 0.9, 90.0, 1.1).roll), "...and one shorter than it all of it");
		const Floater floe = Make(HugeFloe(), [] { Params p = IceParams(); p.fullLength = 10.0; return p; }());
		const Floater floeOff = Make(HugeFloe(), IceParams());
		Check(Near(floe.Static(1.0, 1.0, 90.0, 1.1).roll, floeOff.Static(1.0, 1.0, 90.0, 1.1).roll), "...ice never falls off with size that way");
	}

	// ---- open water: waves and a slow drift
	{
		Floater f = Make(Rowboat(), BoatParams());
		Swell s{ 0.012, Rad(0.8), 0.9 };
		s.bob = 0.06;
		s.rock = Rad(3.0);
		s.swing = 0.25;
		s.turn = Rad(3.0);
		double heave = 0.0, roll = 0.0, sway = 0.0, surge = 0.0, yaw = 0.0;
		for (double t = 0.0; t < 120.0; t += 0.05) {
			s.driftTime = t;
			const Pose p = f.Shown(t, s);
			heave = std::fmax(heave, std::fabs(p.heave));
			roll = std::fmax(roll, std::fabs(p.roll));
			sway = std::fmax(sway, std::fabs(p.sway));
			surge = std::fmax(surge, std::fabs(p.surge));
			yaw = std::fmax(yaw, std::fabs(p.yaw));
		}
		std::printf("      (rowboat out in open water: bobs %.1f cm, rocks %.1f deg, drifts %.0f cm sideways and %.0f lengthways, swings %.1f deg)\n",
			heave * 100.0, Deg(roll), sway * 100.0, surge * 100.0, Deg(yaw));
		Check(heave > 0.02 && heave < 0.08 && roll > Rad(1.0) && roll < Rad(3.0), "out in open water a rowboat bobs a few cm and rocks a degree or two");
		Check(sway > 0.15 && sway <= 0.25 + 1e-9 && surge <= 0.125 + 1e-9 && yaw > Rad(2.0) && yaw <= Rad(3.0) + 1e-9,
			"...and drifts and swings round slowly, no further than asked");
		s.driftTime = 7.0;
		const Pose a = f.Shown(10.0, s), b = f.Shown(30.0, s);
		Check(a.sway == b.sway && a.yaw == b.yaw && a.surge == b.surge, "with its drift clock stopped (someone on it), it stays where it drifted to");
		const Pose calm = f.Shown(10.0, Swell{ 0.012, Rad(0.8), 0.9 });
		Check(calm.sway == 0.0 && calm.surge == 0.0 && calm.yaw == 0.0, "the swell alone never moves it sideways or turns it");
		Floater lng = Make(Longboat(), BoatParams());
		double lngYaw = 0.0, lngHeave = 0.0;
		for (double t = 0.0; t < 120.0; t += 0.05) {
			s.driftTime = t;
			const Pose p = lng.Shown(t, s);
			lngYaw = std::fmax(lngYaw, std::fabs(p.yaw));
			lngHeave = std::fmax(lngHeave, std::fabs(p.heave));
		}
		Check(lngYaw < 0.5 * yaw && lngHeave < 0.5 * heave, "a longboat bobs and swings round less than a rowboat");
	}

	// ---- a boat's floor never goes under the water (the game would draw water in it)
	{
		std::vector<DryPoint> floor;
		for (double u = -4.0; u <= 4.01; u += 1.0) {
			for (double v = -1.0; v <= 1.01; v += 0.5) {
				floor.push_back({ u, v, 0.06 + 0.05 * std::fabs(v) });  // 6 cm above the water down the middle, higher at the sides
			}
		}
		Floater f = Make(Rowboat(), BoatParams());
		f.SetDryPoints(floor);
		Floater free = Make(Rowboat(), BoatParams());
		const std::vector<Load> me{ { 3.5, 0.9, 131.0, 1.1 } };  // heavy armour, jumped in at a far corner
		double worstDrop = -1.0, tilt = 0.0, freeWorst = -1.0;
		Swell s{ 0.012, Rad(0.8), 0.4 };
		s.bob = 0.06;
		s.rock = Rad(3.0);
		for (int i = 0; i < 600; ++i) {
			const double t = i / 60.0;
			f.Step(1.0 / 60.0, me.data(), 1);
			free.Step(1.0 / 60.0, me.data(), 1);
			if (i == 0) {
				f.Impact(3.5, 0.9, 131.0, 4.5);
				free.Impact(3.5, 0.9, 131.0, 4.5);
			}
			const Pose p = f.Shown(t, s), q = free.Shown(t, s);
			for (const auto& d : floor) {
				worstDrop = std::fmax(worstDrop, p.heave + p.roll * d.v + p.pitch * d.u - d.clearance);
				freeWorst = std::fmax(freeWorst, q.heave + q.roll * d.v + q.pitch * d.u - d.clearance);
			}
			tilt = std::fmax(tilt, std::fabs(p.roll) + std::fabs(p.pitch));
		}
		std::printf("      (jumping into a corner in heavy armour: floor %.1f cm under the water without the check, %.1f cm above it with; tilts %.1f deg)\n",
			freeWorst * 100.0, -worstDrop * 100.0, Deg(tilt));
		Check(freeWorst > 0.0, "jumping into a rowboat's corner would put its floor under the water...");
		Check(worstDrop < -0.005, "...but its floor stays out of the water");
		Check(tilt > Rad(2.0), "...and it still tips");
		Floater g = Make(Rowboat(), BoatParams());
		g.SetDryPoints(floor);
		const Pose rest = g.Shown(0.0, {});
		Check(rest.heave == 0.0 && rest.roll == 0.0 && rest.pitch == 0.0, "at rest the floor check changes nothing");
	}

	// ---- stability
	{
		Floater f = Make({ Kind::kIce, 0.9, 0.8, 0.4, 0.15 }, IceParams());
		const Run r = Simulate(f, { { 0.4, 0.35, 160.0, 1.3 } }, 30.0);
		Check(r.finite && r.maxRoll <= 1.5 * IceParams().maxTilt + 1e-9, "a heavy body on a tiny floe stays stable (it stops at the limit)");
		Simulate(f, {}, 30.0);
		Check(f.Settled(), "...and once they're off, it rights itself");
		Floater g = Make(Rowboat(), BoatParams());
		const Run big = Simulate(g, { { 0.5, 0.5, 120.0, 1.1 } }, 10.0, 0.25);
		Check(big.finite && Near(big.end.roll, g.Static(0.5, 0.5, 120.0, 1.1).roll), "a 4 fps frame rate still settles right");
	}

	// ---- soft limit
	{
		bool mono = true, bounded = true;
		double prev = -1.0;
		for (double x = 0.0; x < 10.0; x += 0.01) {
			const double y = SoftLimit(x, 1.0);
			mono = mono && y >= prev;
			bounded = bounded && y <= 1.0;
			prev = y;
		}
		Check(mono && bounded, "the soft limit rises steadily and never passes the limit");
		Check(SoftLimit(0.5, 1.0) == 0.5 && SoftLimit(-0.5, 1.0) == -0.5, "...and leaves small values alone");
		Check(std::fabs(SoftLimit(0.6001, 1.0) - 0.6001) < 1e-6, "...with no step at the knee");
	}

	// ---- the numbers, for tuning the defaults
	{
		struct Case { const char* name; Hull hull; Params params; double edge; };
		const Case cases[] = {
			{ "rowboat 2.8 x 9.7 m", Rowboat(), BoatParams(), 0.9 },
			{ "longboat 8.7 x 31 m", Longboat(), BoatParams(), 3.0 },
			{ "slab 2.8 x 3.6 m", FieldSlab(), IceParams(), 1.0 },
			{ "slab 3.5 m", SmallFloe(), IceParams(), 1.2 },
			{ "slab 6 m", MediumFloe(), IceParams(), 2.0 },
			{ "slab 8 m", LargeFloe(), IceParams(), 2.8 },
			{ "slab 14 x 22 m", HugeFloe(), IceParams(), 4.5 },
			{ "thin floe 8 x 9 m", SheetFloe(), IceParams(), 3.0 },
		};
		std::printf("\n%-24s %-14s %8s %8s %9s %8s %8s %8s\n", "hull", "who", "dip cm", "tilt", "shown", "period", "landing", "jump cm");
		for (const auto& c : cases) {
			for (const auto& [who, kg] : { std::pair{ "no armour", 75.0 }, std::pair{ "light armour", 92.0 }, std::pair{ "heavy armour", 131.0 } }) {
				Floater f = Make(c.hull, c.params);
				// across the narrower side
				const bool   alongU = c.hull.length < c.hull.beam;
				const double eu = alongU ? c.edge : 0.0, ev = alongU ? 0.0 : c.edge;
				auto         across = [&](const Pose& a_p) { return alongU ? a_p.pitch : a_p.roll; };
				const Pose   s = f.Static(0.0, 0.0, kg, 0.5 * c.hull.freeboard + 1.0);
				const Pose   e = f.Static(eu, ev, kg, 0.5 * c.hull.freeboard + 1.0);
				// roll period: count zero crossings after a push
				Floater p = Make(c.hull, c.params);
				const std::vector<Load> none;
				p.Step(1.0 / 120.0, none.data(), 0);
				p.Impact(eu, ev, kg, 2.0);
				double t = 0.0, last = 0.0, first = -1.0, second = -1.0;
				double prevRoll = 0.0;
				while (t < 20.0 && second < 0.0) {
					p.Step(1.0 / 240.0, none.data(), 0);
					t += 1.0 / 240.0;
					const double r = across(p.Raw());
					if (prevRoll > 0.0 && r <= 0.0) {
						if (first < 0.0) {
							first = t;
						} else {
							second = t;
						}
					}
					prevRoll = r;
					last = t;
				}
				(void)last;
				// landing from a normal jump (about 4 m/s)
				Floater j = Make(c.hull, c.params);
				const std::vector<Load> me{ { eu, ev, kg, 0.5 * c.hull.freeboard + 1.0 } };
				j.Step(1.0 / 60.0, me.data(), 1);
				j.Impact(eu, ev, kg, 4.0);
				double peak = 0.0;
				for (double u = 0.0; u < 4.0; u += 1.0 / 60.0) {
					j.Step(1.0 / 60.0, me.data(), 1);
					peak = std::fmax(peak, std::fabs(across(j.Shown(0.0, {}))));
				}
				// the most it drops jumping on in the middle
				Floater d = Make(c.hull, c.params);
				const std::vector<Load> mid{ { 0.0, 0.0, kg, 0.5 * c.hull.freeboard + 1.0 } };
				d.Step(1.0 / 60.0, mid.data(), 1);
				d.Impact(0.0, 0.0, kg, 4.0);
				double drop = 0.0;
				for (double u = 0.0; u < 4.0; u += 1.0 / 60.0) {
					d.Step(1.0 / 60.0, mid.data(), 1);
					drop = std::fmax(drop, d.Shown(0.0, {}).heave);
				}
				Floater shownF = Make(c.hull, c.params);
				Simulate(shownF, me, 20.0);
				std::printf("%-24s %-14s %8.1f %7.1f° %8.1f° %7.2fs %7.1f° %8.1f\n", c.name, who, s.heave * 100.0, Deg(std::fabs(across(e))),
					Deg(std::fabs(across(shownF.Shown(0.0, {})))), second > 0.0 ? second - first : 0.0, Deg(peak), drop * 100.0);
			}
		}
		std::printf("(tilt: standing that far from the middle across the narrower side, settled; shown: after the limits; landing: the\n"
		            " most it tips landing there from a normal jump; dip: standing in the middle; jump: the most it drops jumping on in the middle)\n\n");
	}

	// ---- shoved across the water
	{
		const Hull h = SmallFloe();
		Floater    f = Make(h, IceParams());
		f.Push(90.0, 5.0, 0.0);  // landing on it running
		double far = 0.0, at2 = 0.0, at60 = 0.0;
		const std::vector<Load> none;
		for (double t = 0.0; t < 60.0; t += 1.0 / 60.0) {
			f.Step(1.0 / 60.0, none.data(), 0);
			const double d = f.Shown(0.0, {}).surge;
			far = std::fmax(far, d);
			if (t < 2.0) {
				at2 = d;
			}
			at60 = d;
		}
		std::printf("      (3.5 m slab, 90 kg landing on it running at 5 m/s: slides %.0f cm, %.0f cm of it in 2 s, %.1f cm away a minute later)\n",
			far * 100.0, at2 * 100.0, at60 * 100.0);
		Check(far > 0.2 && far <= IceParams().pushRange + 1e-9, "landing on a small slab running shoves it across the water, within pushRange");
		Check(std::fabs(at60) < 0.05 && f.Settled(), "...and it drifts back and comes to rest");
		Floater big = Make(HugeFloe(), IceParams());
		big.Push(90.0, 5.0, 0.0);
		double bigFar = 0.0;
		for (double t = 0.0; t < 10.0; t += 1.0 / 60.0) {
			big.Step(1.0 / 60.0, none.data(), 0);
			bigFar = std::fmax(bigFar, big.Shown(0.0, {}).surge);
		}
		Check(bigFar < 0.1 * far, "a huge slab barely moves");
	}

	std::printf("%s\n", g_failed ? "SOME TESTS FAILED" : "all tests passed");
	return g_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
