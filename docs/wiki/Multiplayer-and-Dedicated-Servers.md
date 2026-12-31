# Multiplayer and dedicated servers

- The server and every player need the **same version** of the mod.
- Every player uses their own AI and key, and has their own chat. Keys never go to the server or to other players.
- The AI acts as the player who asked: with their materials, and within 100 m of them.

## Hosts: look only

Turn off **Let the AI change things** in the pause menu > **Mod Savegame Settings**. Every AI can then still look and answer, but not change or build.

## Dedicated servers

1. Stop the server.
2. Unpack `FactoryVibecoder-<version>-LinuxServer.zip` or `-WindowsServer.zip` into `FactoryGame/Mods/FactoryVibecoder`. SML has to be there too.
3. Start the server.

No key and no AI goes on the server: each player's game talks to their own.
