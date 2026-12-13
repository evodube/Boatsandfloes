# Hearthfloat

An SKSE plugin for Skyrim SE 1.5.97, AE 1.6.x and 1.7.x: boats and ice floes that react to your weight. Step into a
rowboat and it dips and tilts towards your feet; jump onto a small ice floe and it tips, further the heavier your
armour. Big floes barely move.

- **What floats**: any static, movable static or activator whose model path has one of `[Models] Words` in it
  (`boat`, `floe`) and none of `Exclude` (wrecks, animated versions, icebergs, docks...), so modded boats and floes are
  found without a list. A model floats as one piece when its root has the collision, or as several when the root's
  children have collision of their own. Each piece must sit upright, partly in and partly out of the water, not
  resting on the ground (beached boats stay put), be between 0.8 and 30 m long, and have fixed or keyframed collision.
  **Its size is the box its collision fills** (the bounds would count the slush ring round a floe, which is twice as
  wide as the ice).
- **The Sea of Ghosts floe fields** are one mesh per field in the game (`icefloessolid02` holds 71 slabs, `icefloes01`
  25, `icefloessolid01` 3, each with one collision for the lot). Hearthfloat ships them split
  (`assets/meshes/landscape/ice/`, made by `tools/split_floes.py` from the vanilla meshes): each slab under its own node
  with its own fixed collision (its convex hull, the game's ice material), the slush left on the root. Geometry is
  vertex-for-vertex the vanilla one. So each slab tips on its own.
- **The physics** (`src/sim/Float.cpp`, tested by `tests/float_test.cpp`): heave, roll and pitch around where it floats,
  each a spring (the water it pushes away: the waterplane area and its second moments) and a damper. Whoever stands on
  it is a load where their feet are; standing high up takes stability away. So a small slab tips a lot under someone
  at its edge and a big one barely moves. `Strength` multiplies the push of the weight (12 times for boats, 60 for ice
  at 1: Skyrim's rowboat is 9.7 m long and a 6 m slab weighs 40 tonnes), not the water, so the rocking stays at the
  hull's own pace. Landing from a jump adds the fall's momentum; walking on hands the weight over in half a second. A
  boat's low gunwale never goes under (`LowSide`); a floe's low edge may go under by `Awash`, and a thin floe (a sheet
  of ice on the water) never lifts an edge higher than it is deep. Neither tips past `MaxTilt`.
- **Weight**: body mass by race size (`BodyMass` for people; a third for small creatures, five times for horses and
  bears, thirty for giants and dragons) times scale cubed, plus worn armour, shields and weapons in hand at
  `ArmorKgPerWeight` kg per unit of weight (a full set of Daedric with its shield adds over 50 kg). Optionally your pack
  too. Followers, NPCs and creatures standing on them count as well.
- **Moving them**: each frame the piece's node is turned and lowered around its waterline, and every collision body
  under it (`bhkRigidBody::SetPositionAndRotation`, under the world lock) by the same amount, so you stand on what you
  see. See-through parts lying on the water (a floe's slush) stay put. **Things lying in or on a piece** (in the same
  cell: nets, buckets, crates, sacks, loose items) move with it, collision included; loose ones the physics owns are
  carried too, and let go of as soon as something knocks them or you pick them up. The references' own positions are
  never touched: nothing goes into the save, and everything is put back exactly once it settles, when you leave, when
  it's turned off, and before a game loads. If the game or a script moves one, it's let go.
- **Who stands on what**: the character controller's support body (a piece's own, or one riding on it: a crate in the
  boat counts as the boat); failing that, being inside its footprint at deck height.
- **Swell** (on by default): boats and floes within about 17 m rock a centimetre or so with nobody on them, less the
  bigger they are. Further off they keep still; out of reach, only the model rocks, not the collision, and past 10 m
  every other frame.
- **SKSE Menu Framework page** (optional): every setting live, saved back into the INI; how many boats and floes float
  near you, what you weigh, and what you're standing on with how far it's sunk and tipped right now.
- **Log** (`Hearthfloat.log`): once per model, whether it floats (its size) or why not; the first time you stand on each
  model, its size, height above the water, hull mass and what rides on it, your weight, and how far it settles and tips
  under you. `[Debug] Log = 1` lists every single piece and rider found.

## Building

GitHub Actions (`.github/workflows/build.yml`) runs the physics tests on Linux and builds the DLL on Windows on every push
(Visual Studio 2022, vcpkg, CommonLibSSE-NG as a submodule). The installable package goes to the `dist` branch only when
the workflow is run by hand (Actions > build > Run workflow) or a commit message says `[dist]`.

Locally: `g++ -std=c++20 -O2 tests/float_test.cpp src/sim/Float.cpp && ./a.out` prints the tests and a table of how far
the rowboat and floe slabs of each size sink and tip under someone in no, light and heavy armour.

The split floe meshes: `python tools/split_floes.py <vanilla icefloessolid01.nif icefloessolid02.nif icefloes01.nif>
assets/meshes/landscape/ice` (Python 3 with numpy and scipy; the vanilla meshes extracted from `Skyrim - Meshes1.bsa`).
The package puts them in `Data/meshes/landscape/ice/`.

## License

GPL-3.0 (LICENSE.txt). SKSE Menu Framework's header is under its own license (extern/SKSEMenuFramework/LICENSE.txt).
