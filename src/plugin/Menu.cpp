// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Menu.h"

#include "Floaters.h"
#include "Settings.h"

#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace UI = ImGuiMCP;

		bool g_dirty = false;

		void Hint(const char* a_text)
		{
			UI::TextDisabled("%s", a_text);
			UI::Spacing();
		}
		void Changed(bool a_changed) { g_dirty |= a_changed; }

		void __stdcall Page()
		{
			auto& v = Settings::Edit();

			UI::SeparatorText("Boats and Floes");
			Changed(UI::Checkbox("Boats and Floes on", &v.enabled));
			Hint("Off: every boat and floe goes straight back to how the game placed it.");
			Changed(UI::Checkbox("Other people and creatures weigh them down too", &v.npcs));
			Changed(UI::SliderFloat("Range", &v.range, 1024.0f, 8192.0f, "%.0f units"));
			Hint("Boats and floes further than this from you are left as they are.");

			UI::SeparatorText("Right now");
			{
				const auto st = Floaters::GetStatus();
				UI::Text("Floating near you: %d boat%s, %d ice floe%s", st.boats, st.boats == 1 ? "" : "s", st.floes, st.floes == 1 ? "" : "s");
				Hint("Each slab of a Sea of Ghosts floe field counts as a floe of its own.");
				if (st.yourMass > 0.0f) {
					UI::Text("You weigh %.0f kg (%.0f kg of it armour and weapons)", st.yourMass, st.yourGear);
				} else {
					UI::TextDisabled("Walk up to a boat or floe and you're weighed.");
				}
				if (st.standing) {
					UI::Text("On %s (%s, %.1f x %.1f m, %.0f cm above the water)", st.on.c_str(), st.kind.c_str(), st.length, st.beam, st.freeboardCm);
					UI::Text("Sunk %.1f cm, tipped %.1f and %.1f degrees; %d thing%s riding on it", st.dipCm, std::abs(st.rollDeg), std::abs(st.pitchDeg), st.riders,
						st.riders == 1 ? "" : "s");
				} else {
					UI::TextDisabled("You aren't standing on one.");
				}
				Hint("Close the menu to watch: the numbers update while you play.");
			}

			UI::SeparatorText("Boats");
			Changed(UI::Checkbox("On##boats", &v.boats));
			Changed(UI::SliderFloat("Strength##boats", &v.boatStrength, 0.0f, 3.0f, "x%.2f"));
			Hint("What your weight does to a boat. Heavier armour always counts for more; things lying in a boat move with it.");
			Changed(UI::SliderFloat("Most it tips##boats", &v.boatMaxTilt, 2.0f, 35.0f, "%.0f degrees"));
			Changed(UI::SliderFloat("Low side may sink##boats", &v.boatLowSide, 0.1f, 1.0f, "%.2f of its freeboard"));
			Hint("How far the low gunwale may go down, as a share of its height above the water: below 1 it never ships water.");
			Changed(UI::SliderFloat("Landing##boats", &v.boatLanding, 0.0f, 4.0f, "x%.2f"));
			Hint("How hard jumping into one rocks it.");
			Changed(UI::SliderFloat("Rocking dies down##boats", &v.boatRockDamping, 0.03f, 1.0f, "%.2f"));
			Changed(UI::SliderFloat("Bobbing dies down##boats", &v.boatHeaveDamping, 0.03f, 1.0f, "%.2f"));
			Hint("Low: rocks on for a while after you move. 1: comes straight to rest.");
			Changed(UI::SliderFloat("Full weight up to##boats", &v.boatFullLength, 3.0f, 40.0f, "%.0f m long"));
			Hint("Longer boats take your weight less and less: twice as long, half. A 31 m longboat barely dips.");
			Changed(UI::SliderFloat("Out in open water##boats", &v.boatOpenWater, 0.0f, 2.0f, "x%.2f"));
			Hint("Boats away from the shore and docks bob, rock and drift slowly on their own, out to the Range at the top. "
				 "Moored ones much less; the drift stops while someone is aboard. 0: off.");

			UI::SeparatorText("Ice floes");
			Changed(UI::Checkbox("On##ice", &v.ice));
			Changed(UI::SliderFloat("Strength##ice", &v.iceStrength, 0.0f, 3.0f, "x%.2f"));
			Hint("Small slabs tip a lot, big ones barely move, whatever this is.");
			Changed(UI::SliderFloat("Most it tips##ice", &v.iceMaxTilt, 2.0f, 40.0f, "%.0f degrees"));
			Changed(UI::SliderFloat("Low edge goes under by##ice", &v.iceAwash, 0.0f, 80.0f, "%.0f cm"));
			Hint("Thin floes (sheets of ice on the water) also never lift an edge higher than they're deep.");
			Changed(UI::SliderFloat("Landing##ice", &v.iceLanding, 0.0f, 4.0f, "x%.2f"));
			Changed(UI::SliderFloat("Shoved across the water##ice", &v.icePush, 0.0f, 4.0f, "x%.2f"));
			Hint("Landing on a floe running, or jumping off one, pushes it across the water; it drifts back in time.");
			Hint("How hard jumping onto one tips it.");
			Changed(UI::SliderFloat("Rocking dies down##ice", &v.iceRockDamping, 0.03f, 1.0f, "%.2f"));
			Changed(UI::SliderFloat("Bobbing dies down##ice", &v.iceHeaveDamping, 0.03f, 1.0f, "%.2f"));

			UI::SeparatorText("Weight");
			Changed(UI::SliderFloat("Body", &v.bodyMass, 30.0f, 150.0f, "%.0f kg"));
			Hint("Someone of normal size, before armour. Small creatures weigh a third of it, horses and bears five times, giants and dragons thirty.");
			Changed(UI::SliderFloat("Armour and weapons", &v.armorKgPerWeight, 0.0f, 2.0f, "%.2f kg per unit of weight"));
			Hint("Worn armour, shield and weapons in hand. A full set of Daedric with its shield (about 95) adds over 50 kg; leather about 7.");
			Changed(UI::Checkbox("Count your pack too", &v.carried));
			UI::SameLine();
			Changed(UI::SliderFloat("##carried", &v.carriedKgPerWeight, 0.0f, 1.0f, "%.2f kg per unit of weight"));

			UI::SeparatorText("Swell");
			Changed(UI::Checkbox("Boats and floes rock gently on the water", &v.swell));
			Changed(UI::SliderFloat("Height", &v.swellHeight, 0.0f, 5.0f, "%.1f cm"));
			Changed(UI::SliderFloat("Tilt", &v.swellTilt, 0.0f, 3.0f, "%.1f degrees"));
			Changed(UI::SliderFloat("Range##swell", &v.swellRange, 512.0f, 4000.0f, "%.0f units"));
			Hint("For small ones; bigger ones rock less. Further than the range they keep still.");

			UI::Separator();
			Changed(UI::Checkbox("Log every boat and floe found (and why others don't float)", &v.debugLog));
			UI::Spacing();
			if (UI::Button("Save to BoatsAndFloes.ini")) {
				if (Settings::Save()) {
					g_dirty = false;
				}
			}
			UI::SameLine();
			if (UI::Button("Undo changes")) {
				SKSE::GetTaskInterface()->AddTask([]() {
					Settings::Load();
					Floaters::Reset();
				});
				g_dirty = false;
			}
			if (g_dirty) {
				UI::SameLine();
				UI::TextDisabled("(not saved yet: changes last until you quit)");
			}
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			SKSE::log::info("SKSE Menu Framework not installed: settings are in BoatsAndFloes.ini");
			return;
		}
		SKSEMenuFramework::SetSection("Boats and Floes");
		SKSEMenuFramework::AddSectionItem("Settings", Page);
		SKSE::log::info("Settings page added to SKSE Menu Framework");
	}
}
