// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include "../sim/Float.h"

// Data/SKSE/Plugins/BoatsAndFloes.ini, read when the game starts; the SKSE Menu Framework page changes them live and can
// write them back.
namespace Settings
{
	struct Values
	{
		// [General]
		bool  enabled = true;
		bool  npcs = true;        // other people and creatures weigh them down too, not just you
		float range = 4096.0f;    // boats and floes further than this from you are left alone (game units)

		// [Boats]
		bool  boats = true;
		float boatStrength = 1.0f;   // what your weight does, times this
		float boatMaxTilt = 8.0f;    // degrees
		float boatLowSide = 0.65f;   // how much of its height above the water the low gunwale may lose
		float boatHeaveDamping = 0.3f;
		float boatRockDamping = 0.2f;
		float boatLanding = 0.8f;    // how hard a landing hits it
		float boatFullLength = 10.0f; // m: longer boats take your weight less and less (twice as long, half)
		float boatOpenWater = 1.0f;  // out in open water they bob, rock and drift on their own, times this (0: off)

		// [Ice]
		bool  ice = true;
		float iceStrength = 1.0f;
		float iceMaxTilt = 22.0f;    // degrees
		float iceAwash = 10.0f;      // cm: how far under the water its low edge may go
		float iceHeaveDamping = 0.15f;
		float iceRockDamping = 0.25f;
		float iceLanding = 2.0f;
		float iceQuickness = 1.5f;   // how quickly it answers: rocking and bobbing this many times quicker than the
		                             // water alone would have it (how far it goes is the same)

		// [Weight]
		float bodyMass = 75.0f;        // kg, a person of normal size (smaller and larger races scale from it)
		float armorKgPerWeight = 0.6f; // kg per unit of weight of worn armour, shields and weapons in hand
		bool  carried = false;         // also count what's in your pack
		float carriedKgPerWeight = 0.2f;

		// [Swell]
		bool  swell = true;
		float swellHeight = 1.2f;   // cm, for a small boat or floe (bigger ones less)
		float swellTilt = 0.8f;     // degrees, likewise
		float swellRange = 1200.0f; // game units

		// [Models]
		std::vector<std::string> words;     // a model path with one of these words floats...
		std::vector<std::string> iceWords;  // ...as ice if it also has one of these, otherwise as a boat
		std::vector<std::string> exclude;   // ...unless it has one of these
		std::vector<std::string> tetherWords;  // a rope (or the like) tied to a boat turns with it about its other end
		float                    maxLength = 40.0f;  // m: longer ones are left alone
		float                    minLength = 0.8f;   // m: so are smaller ones
		float                    maxPlacedTilt = 15.0f;  // degrees: one placed leaning more than this is beached or wrecked
		bool                     splitFields = true;     // floe fields made of separate slabs get a copy split into one piece each

		// [Debug]
		bool debugLog = false;
	};

	const Values& Get();
	Values&       Edit();  // the settings page, live

	void Load();
	bool Save();  // rewrites the values in the INI in place, keeping its comments

	floatsim::Params ParamsFor(floatsim::Kind a_kind);
}
