// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Reading and writing Skyrim SE meshes (NIF 20.2.0.7, BS version 100), and splitting a field of ice slabs into one piece
// per slab. Plain C++ with no game code, tested in tests/nif_test.cpp.
//
// Skyrim draws a whole field of floe slabs (the Sea of Ghosts' icefloessolid02.nif holds 71) as one shape with one
// collision, so no slab can move on its own. SplitIntoPieces writes the same field with each slab (each connected piece
// of its geometry) under its own NiNode with its own collision: a fixed bhkRigidBody with the field's own settings,
// holding a bhkConvexVerticesShape around the slab (its convex hull) in the field's collision material. The geometry
// is vertex for vertex the same, the slab shapes keep their name (so texture swaps still find them), and see-through
// shapes (the slush) stay on the root as they were. The plugin does this at startup to whatever floe meshes are
// installed, vanilla or modded, and points the floes at the result.
namespace nif
{
	struct Block
	{
		std::string               type;
		std::vector<std::uint8_t> data;
	};

	struct File
	{
		std::string               header;  // "Gamebryo File Format, Version 20.2.0.7"
		std::uint32_t             version{ 0 };
		std::uint32_t             userVersion{ 0 };
		std::uint32_t             bsVersion{ 0 };
		std::vector<std::uint8_t> exportInfo;  // author, process script, export script: kept as they are
		std::vector<std::string>  strings;
		std::vector<Block>        blocks;
		std::vector<std::int32_t> roots;
	};

	// False (and a reason) if it isn't a Skyrim SE mesh or can't be read.
	bool Read(std::span<const std::uint8_t> a_data, File& a_out, std::string& a_why);

	std::vector<std::uint8_t> Write(const File& a_file);

	struct SplitResult
	{
		bool        split{ false };
		int         pieces{ 0 };  // with collision of their own
		int         flat{ 0 };    // too flat for collision: left on the root as part of the field
		int         bigPieces{ 0 };
		bool        single{ false };  // one floe kept apart from the chips of ice round it (they stay where they are)
		std::string why;              // why not, when it isn't split
	};

	// Splits a_in into a_out when its root has collision and its opaque shapes hold at least two slabs (parts through
	// the water at least a_minPiece game units across, two of them near the biggest in size), or one with chips of ice
	// floating round it. Anything it doesn't understand leaves it unsplit (with the reason).
	SplitResult SplitIntoPieces(const File& a_in, File& a_out, float a_minPiece);

	// 64-bit FNV-1a, to know when a source mesh has changed
	std::uint64_t Hash(std::span<const std::uint8_t> a_data);

	// Every triangle of a model's opaque, unskinned shapes, in the model's own space (its root's frame, as the game
	// places it: the root's own transform left out), as three corners of x, y, z. For measuring what's visible, such as
	// a boat's floor. Shapes it can't read are skipped.
	std::vector<std::array<float, 9>> ModelTriangles(const File& a_file);
}
