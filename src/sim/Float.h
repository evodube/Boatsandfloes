// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include <vector>

// How a floating boat or ice floe answers the weight on it: plain C++ with no game code, so it is tested on its own
// (tests/float_test.cpp).
//
// The hull is a box seen from above: `length` along its u axis, `beam` along v, measured from the object's bounds. It
// moves three ways around where it floats at rest: heave (sinking), roll (about u, so the +v side goes down) and pitch
// (about v, so the +u side goes down). Each is a spring (the water it pushes away) and a damper (the water it stirs).
// Everything is in metres, kilograms, seconds and radians.
//
//   heave stiffness  rho g Cw L B          the waterplane area (less for a boat: its hull narrows below the gunwale)
//   roll stiffness   rho g Ci L B^3 / 12   the waterplane's second moment across the beam ...
//   pitch stiffness  rho g Ci B L^3 / 12   ... and along the length
//
// minus, for roll and pitch, what the people standing on it take away by standing high up (m g h each). So a small floe
// tips a lot under a heavy body standing at its edge, and a big one barely moves. `strength` multiplies the push of the
// weight (not the water, and not the standing-high part), so the effect can be made bigger without the bobbing turning
// slow and floaty or the hull capsizing.
namespace floatsim
{
	inline constexpr double kGravity = 9.81;
	inline constexpr double kWaterDensity = 1000.0;
	inline constexpr double kPi = 3.14159265358979323846;

	enum class Kind
	{
		kBoat,
		kIce
	};

	// What the plugin measures from the object.
	struct Hull
	{
		Kind   kind{ Kind::kBoat };
		double length{ 4.0 };     // along u
		double beam{ 1.5 };       // along v
		double height{ 0.8 };     // bottom to top
		double freeboard{ 0.4 };  // from the water up to the top, at rest
		double draft{ 0.4 };      // from the water down to the bottom, at rest
	};

	// Per kind of hull, from the settings.
	struct Params
	{
		double strength{ 1.0 };      // what a load does, times this
		double maxTilt{ 0.2 };       // radians: roll and pitch ease off towards this
		double awash{ 0.08 };        // ice: how far under the water its low edge may go (m)
		double edgeFraction{ 0.65 }; // boats: how much of the freeboard the low gunwale may lose
		bool   limitRise{ false };   // ice: the high edge lifts no further out of the water than the floe sat in it
		                             // (a thin floe would show it's a sheet; a thick slab never reaches it)
		double heaveDamping{ 0.3 };  // fraction of critical damping
		double rockDamping{ 0.12 };
		double landing{ 1.5 };       // how hard a landing hits it (times the fall's momentum)
		double fullLength{ 0.0 };    // m, boats: one longer than this takes the weight's push less and less (a hull
		                             // twice as long, half; on top of what its own size does); 0: no falloff
		double sizeRef{ 0.0 };       // m, ice: `strength` is for a slab this wide (its narrower side); a smaller one
		                             // takes less of it (with its width to the power 2.5, down to 3%), so small slabs
		                             // still tip more than big ones but never go straight over; 0: off
		double heaveShare{ 1.0 };    // the sinking takes this share of `strength` (the tipping all of it)
		double speed{ 1.0 };         // how quickly it answers: its rocking and bobbing this many times faster than the
		                             // water alone would have it (how far it goes is the same)
		double quickSize{ 0.0 };     // m, ice: a floe narrower than this answers quicker, in proportion (half as wide,
		                             // twice as quick, at most), how far it goes the same; 0: off
		double push{ 0.0 };          // someone landing on it moving, or jumping off, shoves it across the water: their
		                             // momentum times this (0: off); the water slows it and it drifts back in time
		double pushRange{ 1.0 };     // m: the furthest it goes from where it lay (it eases in towards this)
	};

	// How much of someone's weight is on it a_seconds after they stepped on: walking on, the weight comes over 0.3
	// seconds; landing from a jump, it's all there at once (and Impact adds the fall).
	double StepOnShare(double a_seconds);

	// Someone standing on it.
	struct Load
	{
		double u{ 0.0 };       // where they stand, from the centre (m)
		double v{ 0.0 };
		double mass{ 75.0 };   // kg, armour included
		double height{ 1.0 };  // how far their weight sits above the water (m)
	};

	// How far it is from rest.
	struct Pose
	{
		double heave{ 0.0 };  // m, + = lower in the water
		double roll{ 0.0 };   // rad, + = the +v side lower
		double pitch{ 0.0 };  // rad, + = the +u side lower
		// drifting on the water (from the swell, and from being shoved: see Push)
		double surge{ 0.0 };  // m along u
		double sway{ 0.0 };   // m along v
		double yaw{ 0.0 };    // rad about the vertical, + = anticlockwise seen from above
	};

	// The gentle rocking water gives everything, loaded or not; and, out in open water, waves and a slow drift.
	struct Swell
	{
		double height{ 0.0 };  // m, for a hull 6 m long or shorter (longer ones less)
		double tilt{ 0.0 };    // rad, likewise
		double phase{ 0.0 };   // per object, so neighbours don't rock together
		// open water
		double bob{ 0.0 };        // m, for a hull 6 m long or shorter (longer ones less)
		double rock{ 0.0 };       // rad, likewise
		double swing{ 0.0 };      // m: drifts about this far either way, sideways (half that lengthways)
		double turn{ 0.0 };       // rad: swings round about this far either way, for a hull 10 m long or shorter
		double driftTime{ 0.0 };  // s: the drift's own clock (stopped while someone is on it, so it doesn't slide
		                          // from under their feet)
	};

	// A point of a boat's floor (or deck, or a seat): where it is from the middle and how far above the water it sits at
	// rest (m). The game draws water as one flat sheet, through any hull: a floor that goes under it fills with water.
	struct DryPoint
	{
		double u{ 0.0 };
		double v{ 0.0 };
		double clearance{ 0.0 };
	};

	// Smoothly limits |a_x| to a_limit: unchanged below a_knee of it (60% unless given), easing in towards it above.
	double SoftLimit(double a_x, double a_limit, double a_knee = 0.6);

	class Floater
	{
	public:
		void Setup(const Hull& a_hull, const Params& a_params);
		void SetParams(const Params& a_params);  // live settings changes

		// Its floor, measured: what's shown then never puts any of it under the water (the boat rides up instead, its
		// tilt kept).
		void SetDryPoints(std::vector<DryPoint> a_points) { _dry = std::move(a_points); }
		const std::vector<DryPoint>& DryPoints() const { return _dry; }

		// Someone lands on it at (u, v) falling at a_fallSpeed m/s (positive downwards), after the Step that first
		// carries their weight.
		void Impact(double a_u, double a_v, double a_mass, double a_fallSpeed);

		// Someone of a_mass kg shoves it across the water at (a_vu, a_vv) m/s: landing on it moving gives their
		// velocity, jumping off it minus theirs.
		void Push(double a_mass, double a_vu, double a_vv);

		// Moves the simulation on by a_dt seconds with these people on it.
		void Step(double a_dt, const Load* a_loads, int a_count);

		// Where the simulation is, unlimited.
		const Pose& Raw() const { return _pose; }

		// What to show at time a_time: the simulation plus the swell, eased into the limits (the gunwale stays above
		// the water, an ice floe's low edge only just under it and its high edge no higher than it is deep, neither
		// tips further than maxTilt).
		Pose Shown(double a_time, const Swell& a_swell) const;

		// At rest with nobody on it: nothing to simulate until someone steps on again.
		bool Settled() const;

		// Puts it straight back at rest.
		void Reset();

		const Hull&   GetHull() const { return _hull; }
		const Params& GetParams() const { return _params; }
		double        HullMass() const { return _mass; }

		// For the log: how far a_mass kg standing at (u, v) sinks it and tips it, once it has settled.
		Pose Static(double a_u, double a_v, double a_mass, double a_height) const;

	private:
		struct Terms
		{
			double kh, kr, kp;  // stiffness
			double mh, ir, ip;  // inertia
			double fh, mr, mp;  // what the loads push with
		};
		Terms  Compute(const Load* a_loads, int a_count) const;
		double DropLimit() const;    // how far its lowest corner may go down (m)
		double SizeFalloff() const;  // the weight's push for its size: a boat past fullLength less, ice by sizeRef
		double Speed2() const;       // speed squared

		Hull   _hull{};
		Params _params{};
		double _mass{ 100.0 };  // the hull itself
		// the water's own stiffness (before what the loads take away)
		double _kh{ 1.0 };
		double _kr{ 1.0 };
		double _kp{ 1.0 };
		Pose                  _pose{};
		Pose                  _vel{};
		// shoved across the water: where it is from where it lay (m) and how fast it's going
		double _du{ 0.0 }, _dv{ 0.0 }, _dvu{ 0.0 }, _dvv{ 0.0 };
		std::vector<DryPoint> _dry;
		// the inertia of the last step, for impacts
		double _lastMh{ 1.0 };
		double _lastIr{ 1.0 };
		double _lastIp{ 1.0 };
		bool   _loaded{ false };
	};
}
