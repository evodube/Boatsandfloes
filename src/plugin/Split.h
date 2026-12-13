// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// When the game's data has loaded, before any cell: every ice model made of separate slabs (the Sea of Ghosts floe
// fields, or a modded field) gets a split copy, one piece per slab with its own collision (src/nif/Nif.h), and the floes
// using it are pointed at the copy. Whatever mesh is installed is the one split, vanilla or a replacer.
//
// The copies are made once and kept in Data/meshes/BoatsAndFloes/Split/ (MO2: the overwrite folder), with cache.txt
// recording what each was made from; one is remade when its source mesh or the splitter changes. Nothing of the game's
// own is replaced. A mesh that is one piece, or that the splitter doesn't understand, is left as it is (the log says
// why).
namespace Split
{
	void Run();

	// A file through the game's own file system (loose files, MO2's included, over archives): exactly its bytes.
	std::optional<std::vector<std::uint8_t>> ReadGameFile(const std::string& a_path);
}
