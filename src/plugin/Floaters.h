// Hearthfloat - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// The boats and ice floes floating near you, and everyone standing on them.
//
// Any static, movable static or activator whose model path has one of the [Models] words in it (boat, floe) is a
// candidate, modded ones included. It floats if it sits upright, part in and part out of the water, not resting on the
// ground. Each one floating near you gets a float simulation (src/sim/Float.h); each frame, everyone standing on it is
// a load where their feet are, and its model and its collision are turned and lowered together around its waterline.
// Only the 3D moves: the reference's own position is never touched, so nothing of it goes into the save, and it is put
// back exactly where it was once it settles, when you move away, and before a game loads.
namespace Floaters
{
	// main thread, once a frame
	void Update(float a_delta);

	// main thread: puts everything back where it was and forgets it (before a game loads, or turned off)
	void Reset();

	// what the settings page shows
	struct Status
	{
		int         boats = 0;
		int         floes = 0;
		float       yourMass = 0.0f;  // kg, armour included
		float       yourGear = 0.0f;  // kg of it from armour and weapons
		bool        standing = false;
		std::string on;               // model of what you stand on
		std::string kind;
		float       dipCm = 0.0f;
		float       rollDeg = 0.0f;
		float       pitchDeg = 0.0f;
		float       length = 0.0f;
		float       beam = 0.0f;
		float       freeboardCm = 0.0f;
	};
	Status GetStatus();
}
