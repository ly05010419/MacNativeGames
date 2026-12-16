"""What the ports MNG Launcher builds through their own games/<game>/build.py share: Super Mario Odyssey, Animal Crossing
and Echoes of Wisdom (2026-11-18; until then each carried a copy); Kirby, Mario vs. Donkey Kong, Super Mario Bros.
Wonder, Super Smash Bros. Ultimate, Octopath Traveler 0 and Ori and the Blind Forest since 2026-12-01, whose build.py runs
the game's own one-command script (adapter.relay); Pokémon Violet, Pokémon Legends: Arceus, Unicorn Overlord, Bayonetta 3,
Astral Chain, Luigi's Mansion 3 and Persona 5 Royal the same day, whose build.py runs the steps of the game's README;
Mario Kart 8 Deluxe since 2026-12-09 (its build.py runs scripts/build_mk8dx.py, then scripts/package_app.py).

  adapter.py  the launcher's side of build.py: arguments, the work folder, its venv and the run inside it, stage lines,
              the express update's entry (--update-app, update_runtime.py)
  bundle.py   the packager's plumbing: APFS clones, the launcher compiled, the icon, Info.plist and its update keys, the
              ad hoc signature with the bundle ID as designated requirement, staging beside the app, Launch Services
  make_path.py  the work folder as make can name it (a link without spaces): every port's `make ... WORK=`, the ones
              outside this list too (Ocarina of Time, Smash, Dread, Kirby, OT0, TMNT, Tomodachi; issue #2284)

Each game's own steps, files, checks and tuning stay in its folder. The C side of the app launcher is
shared/app/app_launcher.h (shared/ holds files games link; this folder holds Python the games import, as build_app.py
at the repository root is)."""
