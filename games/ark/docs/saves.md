# ARK saves

The port writes ARK's save data to the game's own save folder.

## Where

- **Mac app:** `~/Library/Application Support/MacNativeGames/ARK/save/<user-id>/`
- **`build/ark-native` from a work folder:** `user-data/save/<user-id>/`

`<user-id>` is the two 64-bit halves of the local account UID in hex (32 characters). A profile in this checkout is `user-data/save/4853d762023ce54c5c94394ae5f8697e/`.

The folder holds `MenuPlayerLocalData.arkprofile`, `GameUserSettings.ini`, `Game.ini`, and the world saves the game writes.

## Backup and restore

Quit the game, copy the whole `ARK` folder (app) or `user-data` folder (development build), and copy it back to the same place. There is no ARK save converter; do not use the Tears of the Kingdom `save_manager.py` or its `slot_00` profiles with this game.
