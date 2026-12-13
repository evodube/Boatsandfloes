// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Float.h"

#include <algorithm>
#include <cmath>

namespace floatsim
{
	namespace
	{
		// The shape of each kind of hull, compared with the box its bounds make.
		struct Shape
		{
			double waterplane;  // Cw: how much of the box's footprint sits in the water at the waterline
			double moment;      // Ci: ...and its second moment
			double heaveSoft;   // a boat's hull is narrower at the waterline than at the gunwale: it sinks more easily
			double addedHeave;  // the water that moves with it, as a share of its own mass
			double addedRock;
		};

		constexpr Shape kBoatShape{ 0.70, 0.50, 0.60, 1.0, 2.0 };
		constexpr Shape kIceShape{ 0.75, 0.55, 1.00, 1.0, 0.5 };

		constexpr double kIceDensity = 917.0;       // kg/m^3
		constexpr double kBoatMassPerArea = 20.0;   // kg per m^2 of the box seen from above: a 4.5 x 1.5 m rowboat is 135 kg
		constexpr double kMaxStep = 1.0 / 120.0;    // longest physics step (s)
		constexpr double kMinStiffness = 0.3;       // people standing high never take away more than this much of it
		constexpr double kMaxFallSpeed = 15.0;      // m/s

		const Shape& ShapeOf(Kind a_kind) { return a_kind == Kind::kIce ? kIceShape : kBoatShape; }

		// one degree of freedom, semi-implicit Euler. With a_limit, the spring stiffens the further it goes (k times
		// 1 + kFirm (x / a_limit)^2): pushed hard it slows and swings back short of the limit, smoothly, instead of
		// running into it and sitting there
		constexpr double kFirm = 1.5;
		void Integrate(double& a_x, double& a_v, double a_force, double a_k, double a_inertia, double a_zeta, double a_h, double a_limit = 0.0)
		{
			const double c = 2.0 * a_zeta * std::sqrt(a_k * a_inertia);
			double       k = a_k;
			if (a_limit > 0.0) {
				const double r = a_x / a_limit;
				k *= 1.0 + kFirm * r * r;
			}
			const double a = (a_force - k * a_x - c * a_v) / a_inertia;
			a_v += a * a_h;
			a_x += a_v * a_h;
		}
	}

	// follows a_x up to a_knee of the limit, then bends over smoothly towards the limit (a lower knee: a softer,
	// longer give, a cushion rather than a wall)
	double SoftLimit(double a_x, double a_limit, double a_knee)
	{
		if (!(a_limit > 0.0)) {
			return 0.0;
		}
		const double a = std::abs(a_x);
		const double knee = a_knee * a_limit;
		if (a <= knee) {
			return a_x;
		}
		const double span = a_limit - knee;
		const double r = knee + span * std::tanh((a - knee) / span);
		return a_x < 0.0 ? -r : r;
	}

	double StepOnShare(double a_seconds)
	{
		constexpr double kStepOn = 0.3;
		const double     x = std::clamp(a_seconds / kStepOn, 0.0, 1.0);
		return x * x * (3.0 - 2.0 * x);
	}

	void Floater::Setup(const Hull& a_hull, const Params& a_params)
	{
		_hull = a_hull;
		_hull.length = (std::max)(_hull.length, 0.3);
		_hull.beam = (std::max)(_hull.beam, 0.3);
		_hull.height = (std::max)(_hull.height, 0.1);
		_hull.freeboard = (std::max)(_hull.freeboard, 0.05);
		_hull.draft = (std::max)(_hull.draft, 0.0);
		_params = a_params;

		const Shape& s = ShapeOf(_hull.kind);
		const double L = _hull.length;
		const double B = _hull.beam;
		if (_hull.kind == Kind::kIce) {
			const double thickness = std::clamp(_hull.height, 0.3, 2.0);
			_mass = kIceDensity * s.waterplane * L * B * thickness;
		} else {
			_mass = kBoatMassPerArea * L * B;
		}
		const double rg = kWaterDensity * kGravity;
		_kh = rg * s.heaveSoft * s.waterplane * L * B;
		_kr = rg * s.moment * L * B * B * B / 12.0;
		_kp = rg * s.moment * B * L * L * L / 12.0;
		Reset();
		const Terms t = Compute(nullptr, 0);
		_lastMh = t.mh;
		_lastIr = t.ir;
		_lastIp = t.ip;
	}

	void Floater::SetParams(const Params& a_params) { _params = a_params; }

	void Floater::Reset()
	{
		_pose = {};
		_vel = {};
		_du = _dv = _dvu = _dvv = 0.0;
		_loaded = false;
	}

	Floater::Terms Floater::Compute(const Load* a_loads, int a_count) const
	{
		const Shape& s = ShapeOf(_hull.kind);
		const double L = _hull.length;
		const double B = _hull.beam;
		const double H = _hull.height;
		const double G = (std::max)(_params.strength, 0.0) * SizeFalloff();
		const double Gh = (std::max)(_params.strength, 0.0) * std::clamp(_params.heaveShare, 0.0, 1.0);
		const double quick = 1.0 / Speed2();  // inertia divided by speed squared: the same springs, swinging faster

		double sumM = 0.0, sumMu = 0.0, sumMv = 0.0, sumMh = 0.0, rollI = 0.0, pitchI = 0.0;
		for (int i = 0; i < a_count; ++i) {
			const Load& l = a_loads[i];
			const double m = (std::max)(l.mass, 0.0);
			sumM += m;
			sumMu += m * l.u;
			sumMv += m * l.v;
			sumMh += m * (std::max)(l.height, 0.0);
			rollI += m * (l.v * l.v + l.height * l.height);
			pitchI += m * (l.u * l.u + l.height * l.height);
		}

		Terms t{};
		t.kh = _kh;
		// standing high up takes stiffness away (m g h each); `strength` scales what the weight pushes with, not this,
		// so a stronger effect tips further without making everything capsize
		t.kr = (std::max)(_kr - kGravity * sumMh, kMinStiffness * _kr);
		t.kp = (std::max)(_kp - kGravity * sumMh, kMinStiffness * _kp);
		t.mh = (_mass * (1.0 + s.addedHeave) + sumM) * quick;
		t.ir = (_mass * (B * B + H * H) / 12.0 * (1.0 + s.addedRock) + rollI) * quick;
		t.ip = (_mass * (L * L + H * H) / 12.0 * (1.0 + s.addedRock) + pitchI) * quick;
		t.fh = Gh * kGravity * sumM;
		t.mr = G * kGravity * sumMv;
		t.mp = G * kGravity * sumMu;
		return t;
	}

	void Floater::Impact(double a_u, double a_v, double a_mass, double a_fallSpeed)
	{
		const double fall = std::clamp(a_fallSpeed, 0.0, kMaxFallSpeed);
		// (divided by the speed: answering faster, the same landing still throws it as far)
		const double J = (std::max)(_params.strength, 0.0) * SizeFalloff() * std::clamp(_params.landing, 0.0, 4.0) * (std::max)(a_mass, 0.0) * fall /
		                 std::sqrt(Speed2());
		if (J <= 0.0) {
			return;
		}
		// the drop (heave) falls off with size more gently than the tipping: a big floe barely tips under a landing but
		// still visibly dips into the water and bobs back up
		_vel.heave += J / std::sqrt(SizeFalloff()) / _lastMh;
		_vel.roll += J * a_v / _lastIr;
		_vel.pitch += J * a_u / _lastIp;
		_loaded = true;
	}

	void Floater::Push(double a_mass, double a_vu, double a_vv)
	{
		const double share = (std::max)(_params.push, 0.0);
		const double m = (std::max)(a_mass, 0.0);
		if (share <= 0.0 || m <= 0.0) {
			return;
		}
		// their momentum, into it and the water it carries along (a tenth of its own mass, sliding flat)
		const double k = share * m / (_mass * 1.1 + m);
		_dvu += k * std::clamp(a_vu, -12.0, 12.0);
		_dvv += k * std::clamp(a_vv, -12.0, 12.0);
	}

	void Floater::Step(double a_dt, const Load* a_loads, int a_count)
	{
		if (!(a_dt > 0.0)) {
			return;
		}
		a_dt = (std::min)(a_dt, 0.25);

		// across the water: the water drags on it (more the faster it goes) and it drifts slowly back to where it lay,
		// over half a minute or so, as loose ice settles back among the rest
		if (_du != 0.0 || _dv != 0.0 || _dvu != 0.0 || _dvv != 0.0) {
			const int    n = static_cast<int>(std::ceil(a_dt / kMaxStep));
			const double h = a_dt / n;
			const double home = 2.0 * kPi / 30.0;  // rad/s
			for (int i = 0; i < n; ++i) {
				const double speed = std::sqrt(_dvu * _dvu + _dvv * _dvv);
				const double drag = 0.35 + 1.5 * speed;  // 1/s: slow drift lasts, a fast shove dies quickly
				_dvu += (-home * home * _du - drag * _dvu) * h;
				_dvv += (-home * home * _dv - drag * _dvv) * h;
				_du += _dvu * h;
				_dv += _dvv * h;
			}
			if (std::abs(_du) + std::abs(_dv) < 1e-4 && std::abs(_dvu) + std::abs(_dvv) < 1e-4) {
				_du = _dv = _dvu = _dvv = 0.0;
			}
		}

		const Terms t = Compute(a_loads, a_count);
		_lastMh = t.mh;
		_lastIr = t.ir;
		_lastIp = t.ip;
		_loaded = a_count > 0;

		// Past what's shown it hits a stop, like a hull whose deck has gone under: no further, and nothing carried on in
		// that direction, so it comes straight back once the weight is off.
		const double tiltStop = 1.5 * (std::max)(_params.maxTilt, 0.02);
		const double sinkStop = (_hull.kind == Kind::kIce ? 3.0 : 1.5) * DropLimit();
		auto stop = [](double& a_x, double& a_v, double a_lo, double a_hi) {
			if (a_x > a_hi) {
				a_x = a_hi;
				a_v = (std::min)(a_v, 0.0);
			} else if (a_x < a_lo) {
				a_x = a_lo;
				a_v = (std::max)(a_v, 0.0);
			}
		};

		// ice firms up towards its limits (the water taking it as its edge goes under), so it never pins against them
		const bool   ice = _hull.kind == Kind::kIce;
		const double firmTilt = ice ? (std::max)(_params.maxTilt, 0.02) : 0.0;
		const double firmSink = ice ? DropLimit() : 0.0;

		const int    n = (std::max)(1, static_cast<int>(std::ceil(a_dt / kMaxStep)));
		const double h = a_dt / n;
		for (int i = 0; i < n; ++i) {
			// The low edge going under: the ice there pushes up on that edge, harder the deeper it goes, lifting the
			// floe and righting it together (rather than either being cut off where it's shown)
			double fh = t.fh, mr = t.mr, mp = t.mp;
			if (ice) {
				const double down = DropLimit();
				const double hb = 0.5 * _hull.beam, hl = 0.5 * _hull.length;
				const double corner = _pose.heave + std::abs(_pose.roll) * hb + std::abs(_pose.pitch) * hl;
				const double knee = 0.5 * down;
				if (corner > knee) {
					const double e = (corner - knee) / down;
					const double lift = t.kh * down * 6.0 * e * e;  // N: at the limit, 1.5 times what holding it there takes
					const double sr = _pose.roll >= 0.0 ? 1.0 : -1.0, sp = _pose.pitch >= 0.0 ? 1.0 : -1.0;
					const double cv = _vel.heave + sr * _vel.roll * hb + sp * _vel.pitch * hl;  // how fast the edge goes down
					const double drag = cv > 0.0 ? 2.0 * std::sqrt(t.kh * t.mh) * 0.5 * e * cv : 0.0;  // the water it pushes into
					const double up = lift + drag;
					fh -= up;
					mr -= up * hb * sr;
					mp -= up * hl * sp;
				}
			}
			Integrate(_pose.heave, _vel.heave, fh, t.kh, t.mh, _params.heaveDamping, h, firmSink);
			Integrate(_pose.roll, _vel.roll, mr, t.kr, t.ir, _params.rockDamping, h, firmTilt);
			Integrate(_pose.pitch, _vel.pitch, mp, t.kp, t.ip, _params.rockDamping, h, firmTilt);
			stop(_pose.heave, _vel.heave, -_hull.freeboard, sinkStop);
			stop(_pose.roll, _vel.roll, -tiltStop, tiltStop);
			stop(_pose.pitch, _vel.pitch, -tiltStop, tiltStop);
		}
		// never let a runaway number reach the game
		auto sane = [](double& a_x, double& a_v, double a_cap) {
			if (!std::isfinite(a_x) || !std::isfinite(a_v)) {
				a_x = 0.0;
				a_v = 0.0;
			}
			a_x = std::clamp(a_x, -a_cap, a_cap);
		};
		sane(_pose.heave, _vel.heave, 5.0);
		sane(_pose.roll, _vel.roll, 1.2);
		sane(_pose.pitch, _vel.pitch, 1.2);
	}

	Pose Floater::Shown(double a_time, const Swell& a_swell) const
	{
		Pose p = _pose;
		const double L = _hull.length;
		const double B = _hull.beam;

		const double longest = (std::max)(L, B);
		const double w = 2.0 * kPi;
		const double ph = a_swell.phase;
		const double heaveSize = std::clamp(6.0 / longest, 0.2, 1.0);              // a long hull spans the waves
		const double tiltSize = std::clamp(std::pow(6.0 / longest, 1.5), 0.05, 1.0);
		if (a_swell.height > 0.0 || a_swell.tilt > 0.0) {
			const double heaveAmp = a_swell.height * heaveSize;
			const double tiltAmp = a_swell.tilt * tiltSize;
			p.heave += heaveAmp * (0.7 * std::sin(w * a_time / 5.3 + ph) + 0.3 * std::sin(w * a_time / 3.1 + 2.1 * ph));
			p.roll += tiltAmp * std::sin(w * a_time / 4.7 + 1.3 * ph + 0.5);
			p.pitch += tiltAmp * 0.6 * std::sin(w * a_time / 6.1 + 0.7 * ph + 1.9);
		}
		if (a_swell.bob > 0.0 || a_swell.rock > 0.0) {  // the waves out in open water: shorter and livelier
			const double bobAmp = a_swell.bob * heaveSize;
			const double rockAmp = a_swell.rock * tiltSize;
			p.heave += bobAmp * (0.6 * std::sin(w * a_time / 4.3 + 0.9 * ph) + 0.4 * std::sin(w * a_time / 2.7 + 1.7 * ph + 0.8));
			p.roll += rockAmp * (0.75 * std::sin(w * a_time / 3.7 + 1.1 * ph + 0.3) + 0.25 * std::sin(w * a_time / 2.3 + 0.4 * ph));
			p.pitch += rockAmp * 0.45 * std::sin(w * a_time / 5.9 + 0.6 * ph + 2.4);
		}
		if (a_swell.swing > 0.0 || a_swell.turn > 0.0) {  // drifting about where it lies, slowly
			const double t = a_swell.driftTime;
			p.sway = a_swell.swing * (0.65 * std::sin(w * t / 11.3 + ph) + 0.35 * std::sin(w * t / 17.9 + 2.3 * ph));
			p.surge = 0.5 * a_swell.swing * std::sin(w * t / 13.7 + 0.6 * ph + 1.2);
			p.yaw = a_swell.turn * std::clamp(10.0 / longest, 0.3, 1.0) *
			        (0.7 * std::sin(w * t / 15.1 + 1.4 * ph) + 0.3 * std::sin(w * t / 23.7 + 0.3 * ph + 0.9));
		}

		// shoved across the water, no further than pushRange from where it lay
		if (_du != 0.0 || _dv != 0.0) {
			const double d = std::sqrt(_du * _du + _dv * _dv);
			const double r = SoftLimit(d, (std::max)(_params.pushRange, 0.05), 0.5) / d;
			p.surge += _du * r;
			p.sway += _dv * r;
		}

		// no further than maxTilt either way
		p.roll = SoftLimit(p.roll, _params.maxTilt);
		p.pitch = SoftLimit(p.pitch, _params.maxTilt);

		// How far the tilt alone moves the corners up and down, and how far they may go: the low one down to the drop
		// limit (a boat's gunwale stays above the water, a floe's edge only just under it), the high one, for ice, no
		// higher than the floe is deep. The tilt keeps what room the two leave it; the sinking gives way first.
		const double down = DropLimit();
		const double up = _params.limitRise ? (std::max)(_hull.draft, 0.03) : 1.0e9;
		const double room = (std::min)(down, 0.5 * (down + up));
		const double tilt = std::abs(p.roll) * B * 0.5 + std::abs(p.pitch) * L * 0.5;
		double       corner = tilt;
		if (tilt > 1e-9) {
			corner = SoftLimit(tilt, room);
			p.roll *= corner / tilt;
			p.pitch *= corner / tilt;
		}
		if (const double sink = p.heave + corner; sink > 1e-9) {
			// (ice is kept within it by the water lifting its low edge, in Step: this only catches what gets past)
			p.heave = SoftLimit(sink, down, _hull.kind == Kind::kIce ? 0.85 : 0.6) - corner;
		}
		if (_params.limitRise && corner - p.heave > up) {
			// sink it a little rather than lift the high edge out of the water (the low edge still stays within
			// `down`: the corner is at most halfway between the two)
			p.heave = corner - up;
		}

		// bobbing back up: never more than half its freeboard out of the water
		if (p.heave < 0.0) {
			p.heave = -SoftLimit(-p.heave, (std::max)(0.5 * _hull.freeboard, 0.05));
		}

		// Its floor stays out of the water: where a point of it would go under (or nearer than kDryMargin), the boat
		// rides up just that much, easing in over the last kDryKnee. Its tilt stays as it is: it pivots on its low side.
		if (!_dry.empty()) {
			constexpr double kDryMargin = 0.02;
			constexpr double kDryKnee = 0.03;
			double           worst = -1.0e9;  // the deepest any point goes, past where it may go
			for (const auto& d : _dry) {
				worst = (std::max)(worst, p.heave + p.roll * d.v + p.pitch * d.u - (d.clearance - kDryMargin));
			}
			if (worst > -kDryKnee) {
				const double eased = -kDryKnee + kDryKnee * std::tanh((worst + kDryKnee) / kDryKnee);
				p.heave -= worst - eased;
			}
		}
		return p;
	}

	double Floater::SizeFalloff() const
	{
		if (_hull.kind == Kind::kIce) {
			if (!(_params.sizeRef > 0.0)) {
				return 1.0;
			}
			const double r = (std::min)(_hull.length, _hull.beam) / _params.sizeRef;
			return std::clamp(std::pow(r, 2.5), 0.03, 1.0);
		}
		const double longest = (std::max)(_hull.length, _hull.beam);
		if (!(_params.fullLength > 0.0) || longest <= _params.fullLength) {
			return 1.0;
		}
		return _params.fullLength / longest;
	}

	double Floater::Speed2() const
	{
		double s = std::clamp(_params.speed, 0.25, 4.0);
		if (_hull.kind == Kind::kIce && _params.quickSize > 0.0) {
			s *= std::clamp(_params.quickSize / (std::min)(_hull.length, _hull.beam), 1.0, 2.0);
		}
		return s * s;
	}

	double Floater::DropLimit() const
	{
		return _hull.kind == Kind::kIce ? _hull.freeboard + (std::max)(_params.awash, 0.0) :
		                                  std::clamp(_params.edgeFraction, 0.05, 1.0) * _hull.freeboard;
	}

	bool Floater::Settled() const
	{
		constexpr double kPos = 1e-4;  // 0.1 mm, 0.006 degrees
		constexpr double kVel = 1e-3;
		return !_loaded && std::abs(_pose.heave) < kPos && std::abs(_pose.roll) < kPos && std::abs(_pose.pitch) < kPos &&
		       std::abs(_vel.heave) < kVel && std::abs(_vel.roll) < kVel && std::abs(_vel.pitch) < kVel && _du == 0.0 && _dv == 0.0 &&
		       _dvu == 0.0 && _dvv == 0.0;
	}

	Pose Floater::Static(double a_u, double a_v, double a_mass, double a_height) const
	{
		const Load  l{ a_u, a_v, a_mass, a_height };
		const Terms t = Compute(&l, 1);
		Pose        p{ t.fh / t.kh, t.mr / t.kr, t.mp / t.kp };
		if (_hull.kind == Kind::kIce) {
			// the firming spring and the water lifting the low edge: let a copy settle under the load
			Floater f = *this;
			f.Reset();
			f._params.push = 0.0;
			for (int i = 0; i < 40 * 60; ++i) {
				f.Step(1.0 / 60.0, &l, 1);
			}
			p = f.Raw();
		}
		return p;
	}
}
