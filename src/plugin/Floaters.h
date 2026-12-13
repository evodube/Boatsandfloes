// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include "../sim/Float.h"

// The boats and ice floes floating near you, and everyone standing on them.
//
// Any static, movable static or activator whose model path has one of the [Models] words in it (boat, floe) is a
// candidate, modded ones included. A model floats as one piece when its root has the collision, or as several when its
// root's children have collision of their own (a field of ice slabs, as in Boats and Floes's split field meshes). A piece
// floats if it sits upright, part in and part out of the water, not resting on the ground; its size is the box its
// collision fills (what you stand on, not the slush ring round a floe). Each one floating near you gets a float
// simulation (src/sim/Float.h); each frame, everyone standing on it is a load where their feet are, and its model, its
// collision, and anything lying in it (a net, a bucket, a crate) are turned and lowered together around its waterline.
// See-through parts lying on the water (the slush) stay put. Only the 3D moves: the references' own positions are never
// touched, so nothing goes into the save, and everything is put back exactly where it was once it settles, when you
// move away, and before a game loads.
namespace Floaters
{
	// main thread, once a frame
	void Update(float a_delta);

	// whether a base object floats, and as what, by its model path ([Models] words)
	std::optional<floatsim::Kind> KindOf(RE::TESBoundObject* a_base);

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
		int         riders = 0;       // things riding on it
	};
	Status GetStatus();
}
