# Hearthfloat

An SKSE plugin for Skyrim SE 1.5.97, AE 1.6.x and 1.7.x: boats and ice floes that react to your weight. Step into a
rowboat and it dips and tilts towards your feet; jump onto a small ice floe and it tips, further the heavier your
armour. Big floes barely move.

- **What floats**: any static, movable static or activator whose model path has one of `[Models] Words` in it
  (`boat`, `floe`) and none of `Exclude` (wrecks, animated versions, icebergs, docks...), so modded boats and floes are
  found without a list. It must also sit upright, partly in and partly out of the water, not resting on the ground
  (beached boats stay put), be between 0.8 and 20 m long, and have fixed or keyframed collision. Its size comes from its
  bounds (OBND) and scale.
- **The physics** (`src/sim/Float.cpp`, tested by `tests/float_test.cpp`): heave, roll and pitch around where it floats,
  each a spring (the water it pushes away: the waterplane area and its second moments) and a damper. Whoever stands on
  it is a load where their feet are; standing high up takes stability away. So a small floe tips a lot under someone at
  its edge and a big one barely moves. `Strength` multiplies the push of the weight (not the water), so the effect can
  be made bigger without the rocking turning slow or the hull capsizing. Landing from a jump adds the fall's momentum;
  walking on hands the weight over in half a second. A boat's low gunwale never goes under (`LowSide`); a floe's low
  edge may go just under (`Awash`), and neither tips past `MaxTilt`.
- **Weight**: body mass by race size (`BodyMass` for people; a third for small creatures, five times for horses and
  bears, thirty for giants and dragons) times scale cubed, plus worn armour, shields and weapons in hand at
  `ArmorKgPerWeight` kg per unit of weight (a full set of Daedric with its shield adds over 50 kg). Optionally your pack
  too. Followers, NPCs and creatures standing on them count as well.
- **Moving them**: each frame the 3D root is turned and lowered around its waterline, and every collision body under it
  (`bhkRigidBody::SetPositionAndRotation`, under the world lock) by the same amount, so you stand on what you see. The
  reference's own position is never touched: nothing goes into the save, and everything is put back exactly once it
  settles, when you leave, when it's turned off, and before a game loads. If the game or a script moves one, it's let go.
- **Who stands on what**: the character controller's support body, found back to its reference; failing that, being
  inside its footprint at deck height.
- **Swell** (on by default): boats and floes within about 21 m rock a centimetre or so with nobody on them, less the
  bigger they are. Further off they keep still; out of reach, only the model rocks, not the collision.
- **SKSE Menu Framework page** (optional): every setting live, saved back into the INI; how many boats and floes float
  near you, what you weigh, and what you're standing on with how far it's sunk and tipped right now.
- **Log** (`Hearthfloat.log`): the first time you stand on each one, its size, height above the water and hull mass,
  your weight, and how far it settles and tips under you. `[Debug] Log = 1` lists every one found and why others don't
  float.

## Building

GitHub Actions (`.github/workflows/build.yml`) runs the physics tests on Linux and builds the DLL on Windows on every push
(Visual Studio 2022, vcpkg, CommonLibSSE-NG as a submodule). The installable package goes to the `dist` branch only when
the workflow is run by hand (Actions > build > Run workflow) or a commit message says `[dist]`.

Locally: `g++ -std=c++20 -O2 tests/float_test.cpp src/sim/Float.cpp && ./a.out` prints the tests and a table of how far
a rowboat and small, medium and large floes sink and tip under someone in no, light and heavy armour.

## License

GPL-3.0 (LICENSE.txt). SKSE Menu Framework's header is under its own license (extern/SKSEMenuFramework/LICENSE.txt).
