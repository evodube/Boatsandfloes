// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Settings.h"

namespace Settings
{
	namespace
	{
		Values g_v;

		const std::filesystem::path kPath = "Data/SKSE/Plugins/BoatsAndFloes.ini";

		std::string Trim(std::string a_s)
		{
			const auto b = a_s.find_first_not_of(" \t\r\n");
			if (b == std::string::npos) {
				return {};
			}
			const auto e = a_s.find_last_not_of(" \t\r\n");
			return a_s.substr(b, e - b + 1);
		}

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		// [Section] key = value ; comment  (std::ifstream, so MO2's virtual Data folder works)
		std::map<std::string, std::string> Read(const std::filesystem::path& a_path)
		{
			std::map<std::string, std::string> kv;
			std::ifstream                      f(a_path);
			std::string                        line, section;
			while (std::getline(f, line)) {
				if (const auto c = line.find_first_of(";#"); c != std::string::npos) {
					line.resize(c);
				}
				line = Trim(line);
				if (line.empty()) {
					continue;
				}
				if (line.front() == '[' && line.back() == ']') {
					section = Lower(Trim(line.substr(1, line.size() - 2)));
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				kv[section + "." + Lower(Trim(line.substr(0, eq)))] = Trim(line.substr(eq + 1));
			}
			return kv;
		}

		std::vector<std::string> List(const std::string& a_s)
		{
			std::vector<std::string> out;
			std::string              cur;
			for (const char c : a_s + ",") {
				if (c == ',') {
					if (auto t = Lower(Trim(cur)); !t.empty()) {
						out.push_back(std::move(t));
					}
					cur.clear();
				} else {
					cur += c;
				}
			}
			return out;
		}

		std::string Join(const std::vector<std::string>& a_v)
		{
			std::string s;
			for (const auto& w : a_v) {
				s += (s.empty() ? "" : ", ") + w;
			}
			return s;
		}

		// every key with where it lives in the INI, so Load and Save can't drift apart
		template <class Fn>
		void ForEachKey(Values& a_v, Fn&& a_fn)
		{
			a_fn("general.enabled", a_v.enabled);
			a_fn("general.npcs", a_v.npcs);
			a_fn("general.range", a_v.range);

			a_fn("boats.enabled", a_v.boats);
			a_fn("boats.strength", a_v.boatStrength);
			a_fn("boats.maxtilt", a_v.boatMaxTilt);
			a_fn("boats.lowside", a_v.boatLowSide);
			a_fn("boats.heavedamping", a_v.boatHeaveDamping);
			a_fn("boats.rockdamping", a_v.boatRockDamping);
			a_fn("boats.landing", a_v.boatLanding);
			a_fn("boats.fulllength", a_v.boatFullLength);
			a_fn("boats.openwater", a_v.boatOpenWater);

			a_fn("ice.enabled", a_v.ice);
			a_fn("ice.strength", a_v.iceStrength);
			a_fn("ice.maxtilt", a_v.iceMaxTilt);
			a_fn("ice.awash", a_v.iceAwash);
			a_fn("ice.heavedamping", a_v.iceHeaveDamping);
			a_fn("ice.rockdamping", a_v.iceRockDamping);
			a_fn("ice.landing", a_v.iceLanding);
			a_fn("ice.quickness", a_v.iceQuickness);

			a_fn("weight.bodymass", a_v.bodyMass);
			a_fn("weight.armorkgperweight", a_v.armorKgPerWeight);
			a_fn("weight.carried", a_v.carried);
			a_fn("weight.carriedkgperweight", a_v.carriedKgPerWeight);

			a_fn("swell.enabled", a_v.swell);
			a_fn("swell.height", a_v.swellHeight);
			a_fn("swell.tilt", a_v.swellTilt);
			a_fn("swell.range", a_v.swellRange);

			a_fn("models.words", a_v.words);
			a_fn("models.icewords", a_v.iceWords);
			a_fn("models.exclude", a_v.exclude);
			a_fn("models.tetherwords", a_v.tetherWords);
			a_fn("models.maxlength", a_v.maxLength);
			a_fn("models.minlength", a_v.minLength);
			a_fn("models.maxplacedtilt", a_v.maxPlacedTilt);
			a_fn("models.splitfields", a_v.splitFields);

			a_fn("debug.log", a_v.debugLog);
		}

		void Clamp(Values& a_v)
		{
			a_v.range = std::clamp(a_v.range, 512.0f, 16384.0f);
			a_v.boatStrength = std::clamp(a_v.boatStrength, 0.0f, 5.0f);
			a_v.boatMaxTilt = std::clamp(a_v.boatMaxTilt, 1.0f, 45.0f);
			a_v.boatLowSide = std::clamp(a_v.boatLowSide, 0.05f, 1.0f);
			a_v.boatHeaveDamping = std::clamp(a_v.boatHeaveDamping, 0.02f, 2.0f);
			a_v.boatRockDamping = std::clamp(a_v.boatRockDamping, 0.02f, 2.0f);
			a_v.boatLanding = std::clamp(a_v.boatLanding, 0.0f, 5.0f);
			a_v.iceStrength = std::clamp(a_v.iceStrength, 0.0f, 5.0f);
			a_v.iceMaxTilt = std::clamp(a_v.iceMaxTilt, 1.0f, 45.0f);
			a_v.iceAwash = std::clamp(a_v.iceAwash, 0.0f, 100.0f);
			a_v.iceHeaveDamping = std::clamp(a_v.iceHeaveDamping, 0.02f, 2.0f);
			a_v.iceRockDamping = std::clamp(a_v.iceRockDamping, 0.02f, 2.0f);
			a_v.iceLanding = std::clamp(a_v.iceLanding, 0.0f, 5.0f);
			a_v.iceQuickness = std::clamp(a_v.iceQuickness, 0.5f, 3.0f);
			a_v.bodyMass = std::clamp(a_v.bodyMass, 10.0f, 500.0f);
			a_v.armorKgPerWeight = std::clamp(a_v.armorKgPerWeight, 0.0f, 5.0f);
			a_v.carriedKgPerWeight = std::clamp(a_v.carriedKgPerWeight, 0.0f, 5.0f);
			a_v.swellHeight = std::clamp(a_v.swellHeight, 0.0f, 20.0f);
			a_v.swellTilt = std::clamp(a_v.swellTilt, 0.0f, 10.0f);
			a_v.swellRange = std::clamp(a_v.swellRange, 256.0f, 16384.0f);
			a_v.maxLength = std::clamp(a_v.maxLength, 1.0f, 200.0f);
			a_v.minLength = std::clamp(a_v.minLength, 0.1f, a_v.maxLength);
			a_v.maxPlacedTilt = std::clamp(a_v.maxPlacedTilt, 0.0f, 90.0f);
		}
	}

	const Values& Get() { return g_v; }
	Values&       Edit() { return g_v; }

	void Load()
	{
		Values v;
		v.words = List("boat, floe, raft, canoe, kayak, skiff, dinghy, barge, pontoon, longship, tradeship, knarr, drakkar");
		v.iceWords = List("ice, floe");
		v.exclude = List("wreck, anim, lod, chunk, frost, berg, house, dock, ramp, rack, rafter, craft");
		v.tetherWords = List("rope");

		const auto kv = Read(kPath);
		ForEachKey(v, [&](const char* a_key, auto& a_out) {
			const auto it = kv.find(a_key);
			if (it == kv.end()) {
				return;
			}
			using T = std::remove_reference_t<decltype(a_out)>;
			if constexpr (std::is_same_v<T, bool>) {
				const auto s = Lower(it->second);
				a_out = s == "1" || s == "true" || s == "yes" || s == "on";
			} else if constexpr (std::is_same_v<T, float>) {
				try {
					a_out = std::stof(it->second);
				} catch (...) {
					SKSE::log::warn("{}: '{}' isn't a number, keeping {}", a_key, it->second, a_out);
				}
			} else {
				a_out = List(it->second);
			}
		});
		Clamp(v);
		g_v = std::move(v);
		SKSE::log::info("Settings read from {}", kPath.string());
	}

	bool Save()
	{
		std::map<std::string, std::string> out;  // section.key -> value
		Values                             v = g_v;
		Clamp(v);
		ForEachKey(v, [&](const char* a_key, auto& a_val) {
			using T = std::remove_reference_t<decltype(a_val)>;
			if constexpr (std::is_same_v<T, bool>) {
				out[a_key] = a_val ? "1" : "0";
			} else if constexpr (std::is_same_v<T, float>) {
				out[a_key] = std::format("{:g}", a_val);
			} else {
				out[a_key] = Join(a_val);
			}
		});

		// each "Key = value" line is rewritten in place; comments, order and everything else stay as they are
		std::vector<std::string> lines;
		{
			std::ifstream in(kPath);
			for (std::string line; std::getline(in, line);) {
				lines.push_back(line);
			}
		}
		std::string section;
		for (auto& line : lines) {
			const auto t = Trim(line);
			if (t.empty() || t.front() == ';' || t.front() == '#') {
				continue;
			}
			if (t.front() == '[' && t.back() == ']') {
				section = Lower(Trim(t.substr(1, t.size() - 2)));
				continue;
			}
			const auto eq = t.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto key = Trim(t.substr(0, eq));
			if (const auto it = out.find(section + "." + Lower(key)); it != out.end()) {
				line = key + " = " + it->second;
				out.erase(it);
			}
		}
		std::ofstream o(kPath, std::ios::trunc);
		for (const auto& line : lines) {
			o << line << "\n";
		}
		o.close();
		if (!o) {
			SKSE::log::error("Couldn't write {}", kPath.string());
			return false;
		}
		if (!out.empty()) {
			SKSE::log::warn("{} settings weren't in the INI, so weren't saved (an older INI?)", out.size());
		}
		SKSE::log::info("Settings saved to {}", kPath.string());
		return true;
	}

	floatsim::Params ParamsFor(floatsim::Kind a_kind)
	{
		// What Strength 1 means: the push of your weight is this many times what the water alone would give. Skyrim's
		// rowboat is 9.7 m long and its floe slabs are 4-8 m across and over a metre thick (a 6 m slab weighs 40 tonnes),
		// so the water alone would barely let them move; these make a 6 m slab tip about 7 degrees under someone in no
		// armour two metres from its middle (a 3 m one 9, an 8 m one 6: smaller slabs take less of the push, so they
		// never go straight over), and a rowboat 3 degrees under someone 0.9 m off its middle. A boat longer than
		// FullLength takes less (a 31 m longboat barely dips).
		constexpr double kBoatBase = 7.0;
		constexpr double kIceBase = 100.0;  // for an 8 m slab: smaller ones take less (sizeRef), so they tip smoothly
		constexpr double kDeg = floatsim::kPi / 180.0;
		const auto&      v = g_v;
		floatsim::Params p;
		if (a_kind == floatsim::Kind::kIce) {
			p.strength = v.iceStrength * kIceBase;
			p.sizeRef = 8.0;
			p.heaveShare = 0.15;  // a slab sinks and bobs under you (15-26 cm on the smallest), not most of its height
			p.speed = v.iceQuickness;  // and answers quicker than the water alone would have it (1.5: a 3.5 m slab about 2.4 s side to side, 1.2: 3)
			p.limitRise = true;
			p.maxTilt = v.iceMaxTilt * kDeg;
			p.awash = v.iceAwash / 100.0;
			p.heaveDamping = v.iceHeaveDamping;
			p.rockDamping = v.iceRockDamping;
			p.landing = v.iceLanding;
		} else {
			p.strength = v.boatStrength * kBoatBase;
			p.maxTilt = v.boatMaxTilt * kDeg;
			p.edgeFraction = v.boatLowSide;
			p.heaveDamping = v.boatHeaveDamping;
			p.rockDamping = v.boatRockDamping;
			p.landing = v.boatLanding;
			p.fullLength = v.boatFullLength;
		}
		return p;
	}
}
