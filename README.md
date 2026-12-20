# Boats and Floes

An SKSE plugin for Skyrim SE 1.5.97, AE 1.6.x and 1.7.x, and (a separate DLL, built with `-DBOATS_VR=ON` by
`.github/workflows/build-vr.yml` into the `dist-vr` branch) Skyrim VR 1.4.15: boats and ice floes that react to your weight. Step into a
rowboat and it dips and tilts towards your feet; jump onto a small ice floe and it tips, further the heavier your
armour. Big floes barely move.

- **What floats**: any static, movable static or activator whose model path has one of `[Models] Words` in it
  (`boat`, `floe`, and for modded boats `raft`, `canoe`, `kayak`, `skiff`, `dinghy`, `barge`, `pontoon`, `longship`,
  `tradeship`, `knarr`, `drakkar`) and none of `Exclude` (wrecks, animated versions, icebergs, docks, rafters,
  crafting...), so modded boats and floes are found without a list. A word in the record's editor ID counts too (when
  editor IDs are kept, e.g. by powerofthree's Tweaks). **Ship replacers**: the game's own boat and ship records
  (ShipRowBoat01, ShipLongBoat01/02, their Anim versions, ShipLarge01, ShipLargeDaintySload01, Dragonborn's
  DLC2ShipLongBoat01NoLOD) are boats whatever model a mod gives them (DK's Realistic Nord Ships points the longboats at
  `BSTamriel\...\shipnordtradeship.nif`, with no boat word in it), and so is any other record showing one of their
  models (its own ShipLongBoat03); their model still has to pass `Exclude`, and they're always boats, never ice. A model floats as one piece when its root has the collision, or as several when the root's
  children have collision of their own. Each piece must sit upright, partly in and partly out of the water, not
  resting on the ground (beached boats stay put: the land under its hull comes up to the water somewhere; a keel
  touching or sunk a little into a shallow bottom, as the game often places rowboats, still floats), be between 0.8 and 40 m long (the 31 m longboats float), and have fixed or keyframed
  collision.
  **Its size is the box its collision fills** (the bounds would count the slush ring round a floe, which is twice as
  wide as the ice).
- **Floe fields are split when the game starts** (`src/plugin/Split.cpp`, `src/nif/`). The Sea of Ghosts fields are one
  mesh per field (`icefloessolid02` holds 71 slabs, `icefloes01` 25, `icefloessolid01` 3, each with one collision for
  the lot). When the data has loaded, every ice model is read through the game's own file system (so whichever mesh
  is installed, vanilla, replacer or a mod's own field) and, if it's made of separate slabs, a copy is written to
  `Data/meshes/BoatsAndFloes/Split/` with each slab under its own node and its own fixed collision (its convex hull, the
  mesh's own ice material); the floes using it are pointed at the copy. Geometry is vertex-for-vertex the source's; the
  slush and anything see-through stay on the root. A slab is a part of the geometry that crosses the waterline and is at
  least `MinLength` across (vertices within 1 unit count as joined, so a sculpted slab whose parts only nearly meet is
  one); stray bits (a snow cap, a chunk on top: all of a part above the water, or all below, with its middle
  inside the slab's outline seen from above) go with the slab under them; chips floating at the waterline stay where
  they are, however close. A single floe with chips round it (Skyrim 3D Icefloes) is split too: the floe moves on its
  own under a node that takes the mesh's own collision (exact: a sculpted floe's top isn't flat), the chips stay. A
  mesh is only a field if two slabs come within 40% of the biggest one's size; otherwise the smaller would-be slabs
  count as chips. Every shape in the copy gets a shader property of its own (the game
  draws only one of the shapes sharing one; texture sets can be shared). `cache.txt` there records each source's hash, so a copy is
  only remade when its mesh (or the splitter) changes. Meshes the splitter doesn't understand (skinned, animated,
  anything but plain shapes under the root) are left whole, and the log says why. Nothing is shipped or overwritten.
- **The physics** (`src/sim/Float.cpp`, tested by `tests/float_test.cpp`): heave, roll and pitch around where it floats,
  each a spring (the water it pushes away: the waterplane area and its second moments) and a damper. Whoever stands on
  it is a load where their feet are; standing high up takes stability away. So a small slab tips a lot under someone
  at its edge and a big one barely moves. `Strength` multiplies the push of the weight (7 times for boats, 100 for ice
  at 1: Skyrim's rowboat is 9.7 m long and a 6 m slab weighs 40 tonnes), not the water. A boat longer than
  `FullLength` (10 m) takes that push less and less (twice as long, half), on top of what its own size does: a
  longboat barely dips under you. Ice takes it for an 8 m slab; a narrower one less, with its width to the power 2.5
  (a 3 m slab 9 degrees under someone near its edge, 6 m 7, 8 m 6), so small slabs never go straight over to
  `MaxTilt`. Floes sink by 15% of that push (15-26 cm on the smallest slab, bobbing: HeaveDamping 0.15) and rock faster than the water alone would have them
  (`Quickness`, 1.5 at default: a 3.5 m slab about 2.4 s from side to side, 1.2 about 3). Landing from a jump adds the fall's momentum; walking on hands the weight over in 0.3 seconds. A
  boat's low gunwale never goes under (`LowSide`), and **neither does its floor**: when a boat is found, its model is read
  once from its file and the top of its triangles found under 45 points (9 along, 5 across: its floor, seats and
  gunwales as you see them; crates in it don't count) to know how high each sits above the water (not by casting rays
  through Havok from the main thread: its ray code needs per-thread state only its own threads have, and crashes); whatever it does, the boat rides up just enough to keep every
  one of those points 2 cm out of the water, its tilt kept (the game draws water as one flat sheet, so a floor under
  it would fill with water); a floe's low edge may go under by `Awash`, and a thin floe (a sheet
  of ice on the water) never lifts an edge higher than it is deep. Neither tips past `MaxTilt`.
- **Weight**: body mass by race size (`BodyMass` for people; a third for small creatures, five times for horses and
  bears, thirty for giants and dragons) times scale cubed, plus worn armour, shields and weapons in hand at
  `ArmorKgPerWeight` kg per unit of weight (a full set of Daedric with its shield adds over 50 kg). Optionally your pack
  too. Followers, NPCs and creatures standing on them count as well.
- **Moving them**: each frame the piece's node is turned and lowered around its waterline, and every collision body
  under it (`bhkRigidBody::SetPositionAndRotation`, under the world lock) by the same amount, so you stand on what you
  see. See-through parts of a floe lying on the water (its slush) stay put; a boat's see-through parts are its hull
  (Realistic Nord Ships' blended keel and waterline) and move with it. **Things lying in or on a piece** (in the same
  cell: nets, buckets, crates, sacks, loose items) move with it, collision included; loose ones the physics owns are
  carried too, and let go of as soon as something knocks them or you pick them up. The references' own positions are
  never touched: nothing goes into the save, and everything is put back exactly once it settles, when you leave, when
  it's turned off, and before a game loads. If the game or a script moves one, it's let go. **A rope tied to a boat**
  (a model with one of `TetherWords`, short and thin: at most 3.5 m long and 60 cm across, like the vanilla mooring rope;
  not the ropes strung along a dock's edge; one end on the boat and the other off it; its ends are the middles of the two
  faces across its bounds' longest side) turns about its far end so the tied end follows the boat, stretched or
  shortened by at most 5%; its collision stays.
- **Who stands on what**: the character controller's support body (a piece's own, or one riding on it: a crate in the
  boat counts as the boat); failing that, being inside its footprint at deck height.
- **Swell** (on by default): boats and floes within about 17 m rock a centimetre or so with nobody on them, less the
  bigger they are. Further off they keep still; out of reach, only the model rocks, not the collision, and past 10 m
  every other frame.
- **Open water** (boats, `OpenWater`): when a boat is found, the land is sampled in eight directions a little way out
  from it; deep water all round is open water. Something solid right beside it (a dock, a jetty, another boat) or a
  rope tied to it makes it moored. Out in open water it bobs (6 cm for a 6 m hull), rocks (3 degrees) and slowly
  drifts (25 cm) and swings round (3 degrees for 10 m or shorter) wherever it is in `Range`, bigger boats less; moored,
  half the waves and a tenth of the drift. The drift has its own clock, which slows to a stop while someone is on it
  (the collision is moved without velocity, so a drifting deck would slide from under their feet).
- **SKSE Menu Framework page** (optional): every setting live, saved back into the INI; how many boats and floes float
  near you, what you weigh, and what you're standing on with how far it's sunk and tipped right now.
- **Log** (`BoatsAndFloes.log`): once per model, whether it floats (its size) or why not; the first time you stand on each
  model, its size, height above the water, hull mass and what rides on it, your weight, and how far it settles and tips
  under you. `[Debug] Log = 1` lists every single piece and rider found.

## Building

GitHub Actions (`.github/workflows/build.yml`) runs the physics tests on Linux and builds the DLL on Windows on every push
(Visual Studio 2022, vcpkg, CommonLibSSE-NG as a submodule). The installable package goes to the `dist` branch only when
the workflow is run by hand (Actions > build > Run workflow) or a commit message says `[dist]`.

Locally: `g++ -std=c++20 -O2 tests/float_test.cpp src/sim/Float.cpp && ./a.out` prints the tests and a table of how far
the rowboat and floe slabs of each size sink and tip under someone in no, light and heavy armour.

`g++ -std=c++20 -O2 -o nif_test tests/nif_test.cpp src/nif/Nif.cpp src/nif/Hull.cpp && ./nif_test` tests the NIF reader,
writer and splitter on made-up fields; `./nif_test <some.nif>... <out folder>` splits real meshes the way the game does
(to open in NifSkope or Blender).

## License

GPL-3.0 (LICENSE.txt). SKSE Menu Framework's header is under its own license (extern/SKSEMenuFramework/LICENSE.txt).
