Boats and Floes VR - boats and ice floes that react to your weight
by evodube - version 0.6.10

Step into a rowboat and it dips and tilts towards your feet. Jump onto a small ice floe and it tips, further the
heavier your armour. Big floes barely move; walk to the edge of a small one and it goes awash under you. Whatever is
lying in a boat rocks with it.

- Every rowboat, longboat and ice floe that's really floating: upright, in the water, not resting on the ground.
  Beached boats, wrecks and icebergs stay put. Modded boats (rafts, canoes, barges and the like) and floes are found
  by their model's name, with nothing to set up. Ship replacers that give the game's boats new models (DK's Realistic
  Nord Ships and the like) work too: the game's own boats float whatever they look like. The bigger the boat, the
  less your weight moves it: a longboat barely dips.
- The Sea of Ghosts floe fields are one mesh per field in the game. The first time the game starts with Boats and Floes,
  it makes a copy of each field split into one piece per slab, so every slab tips on its own. They look exactly as
  before, and you stand right on the ice. Whatever floe meshes you have installed are the ones split, so mesh
  replacers and modded floe fields work too. The copies go in Data\meshes\BoatsAndFloes\Split\ (with MO2, your
  overwrite folder; you can move them into a mod of their own) and are remade by themselves if a floe mesh changes.
  Nothing of the game's is replaced.
- Nets, buckets, crates, sacks and anything else lying in a boat move with it. Knock something or pick it up and it's
  yours again. A rope tied from a boat to a dock post follows the boat at its end, the dock end staying put.
- What you weigh is your body plus your worn armour, shield and weapons: a full set of Daedric adds over 50 kg,
  leather about 7. Your pack can count too (off by default).
- Followers, NPCs and creatures standing on them weigh them down too: a horse on a floe, a follower in your boat.
- A boat's floor never dips under the water, however you jump in: it rides up on its low side instead, so no water
  shows inside it.
- Jumping onto one hits it harder than stepping on. It rocks, bobs and settles like a boat on water, and comes back
  level when you step off.
- Boats and floes near you rock gently in the swell, a centimetre or so (it can be turned off).
- Boats out in open water bob, rock and slowly drift and swing round on their own, even with nobody near them. Moored
  ones by a dock or tied with a rope much less, and the drift stops while you're aboard.
- You stand on what you see: the boat's collision moves with it.
- Only the model and its collision move. Where the game placed the boat or floe never changes, so nothing goes into
  your save, and uninstalling leaves nothing behind.

This is the Skyrim VR download (1.4.15). For SE or AE, use the main download instead.
Requirements: SKSEVR and VR Address Library for SKSEVR. The SKSE Menu Framework settings page isn't available in VR:
change settings in the INI.
Optional: SKSE Menu Framework, for a settings page in game (every setting live, and what you weigh and how far what
you stand on has sunk and tipped).

Settings: Data\SKSE\Plugins\BoatsAndFloes.ini, or the SKSE Menu Framework page.
  [Boats] / [Ice]  Strength      how much your weight does (1 for both)
                   MaxTilt       never tips further than this (boats 8, ice 22 degrees)
                   Landing       how hard a jump lands
  [Weight]         BodyMass, ArmorKgPerWeight, Carried
  [Boats]          FullLength    longer boats than this take your weight less (10 m)
                   OpenWater     how much boats out in open water move on their own (1; 0 off)
  [Swell]          the gentle rocking, its height, tilt and range
  [Models]         the words in a model's path that make it float (boat, floe, raft, canoe...), and the ones
                   that don't; TetherWords: ropes tied to a boat (rope);
                   SplitFields splits floe fields into slabs (on)

Log: Documents\My Games\Skyrim Special Edition\SKSE\BoatsAndFloes.log. It says once per model whether it floats (or why
not), and the first time you stand on one, how big it is, what you weigh, and how far it sinks and tips under you.

License: GPL-3.0 (LICENSE.txt next to this file).
