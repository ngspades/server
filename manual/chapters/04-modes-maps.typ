#import "/template.typ": *

== The game modes

A *game mode* is the rule set of a match: how it is won, what a spawn is, what bots go for. The mode is chosen at start; the rotation changes the map, not the mode (a plugin may change either, see `game.set_mode`).

Pick one with `[server] gamemode = <number>`, with `--gamemode <name>` (wins over the config and a preset), or through a preset.

#wide-table(
  (auto, auto, 1fr, auto),
  table.header([*Name*], [*Number*], [*What it is*], [*Profiles*]),
  [`ctf`], [0], [Classic capture the flag, the 0.75 rules as they were: two intels, two tents, no perks or assists. The squads' bots keep their lanes, but a respawn lands at the team's spawn.], [both],
  [`ngctf`], [6], [Next gen CTF: the same game with perks (jetpack, sentry, machine gun), kill assists, 3D spotting, respawn next to a squadmate and a rally point, classes (Commando, Rocketeer, Marksman, Miner). Plays only large maps: the two spawn areas at least 200 blocks apart.], [1.0],
  [`tc`], [1], [Territory control (pyspades' rules): 3 to 7 territories in a line between the spawns; standing in one pushes it to your team; holding all wins, or the most at the time limit (1200 s).], [both],
  [`babel`], [2], [Capture the flag on a platform in the sky (Babel maps), built up with staircases and pillars by the players and the bots.], [both],
  [`arena`], [3], [Elimination rounds with no respawn on Counter-Strike style maps; the map's gates open and close.], [1.0],
  [`zombie`], [4], [Rounds where one survivor turns zombie; every survivor killed joins the zombies. Played at night with flashlights and night vision; optional classes.], [1.0],
  [`creative`], [7], [Building only: spade and blocks, free flight, no guns, no bots, on the `Creative_Flat` map.], [1.0],
  [`tdm`], [8], [Team deathmatch; its limit is a number of kills (default 100 in the shipped preset).], [1.0],
  [`koth`], [9], [King of the hill: a team alone on the moving hill scores a point a second; first to 60 wins the round; three rounds win the map.], [1.0],
  [`ptb`], [10], [Plant the Bomb, Counter-Strike's defusal on the arena's maps: terrorists plant, counter-terrorists defuse; the sides swap at halftime.], [1.0],
  [any Lua mode], [-], [A plugin with `mode = true`, started with `--gamemode <plugin name>`. See #ch("13-api-modes-bots")[Game modes and bots in Lua].], [both],
)

The 0.75 profile registers `ctf`, `tc` and `babel`, plus Lua modes that declare `game.supported_profiles("075")`; any other built-in name falls back to `ctf` (`EVT gamemode action=fallback`) or is refused (`why=profile`). Plugin modes written for 1.0 declare `game.supported_profiles("10")` and are refused there. How the profile is put together is #ch("20-plan-075-server")[The 0.75 profile].

#note[
  `ngctf`, `koth` and `tc` can run with the *classes* when the host turns them on (`--classes 1` or `/classes on`, `[zombie] classes = true` for the zombie mode).
]

=== Mode settings

Each mode with settings has a section of its own in the config, with tables in #ch("03-configuration")[Configuration]: `[zombie]`, `[arena]`, `[ptb]`, `[squads]`, `[perks]`, `[classes.<name>]`, `[sentry]`, `[jetpack]`. A map may narrow a few of them with tables of its own in its `.toml` (`[arena]`, `[ptb]`).

=== Presets

A preset bundles a mode, a rotation, a limit and plugins under one name:

```toml
[presets.koth]
gamemode = 9
maps = ["Normandie", "hiesville", "20thCenturyTown"]
capture_limit = 90
bot_difficulty = "normal"
plugins = []
```

Start with `ngspades-server --preset koth`, or set `[server] preset = "koth"`. A preset's `plugins` list replaces `[plugins] load` (the `[plugins.<name>]` settings stay global). `--gamemode` and `--map` still win over a preset. The 1.0 file ships `ngctf`, `zombie`, `tdm`, `arena`, `babel` and `koth`; the 0.75 file `ctf` and `babel`.

== Maps

A map is a folder under `Resources/maps/` named for the map, holding files of the same name. This section is about the files; how protocol 1.0 turns one of them into the stream a joining player receives is in "How a map reaches a joining player", below, and what that stream (ngmap) contains is right after it. The measured cost of keeping and sending maps is a different note: #ch("18-map-memory")[Map memory].

#fields((
  ("<Name>.vxl", "file", "The map in the classic VXL format (512 x 512 x 64 on 0.75; on 1.0 any size up to 2048 x 2048 x 255 that its `map_size` says). Or `<Name>.ngmap`, the compressed format protocol 1.0 sends; a folder with only an ngmap is unpacked beside itself at start."),
  ("<Name>.toml", "file", "Metadata: `[map] modes = [...]`, `author`, `fog_color`, `map_size`, `capture_limit`, and `[spawnpoints]` with `team1` and `team2` rectangles."),
  ("<Name>.txt", "file", "Optional pyspades metadata (extensions: water damage, boundary damage, arena gates and spawns, protected sectors, intel and tent positions). The server reads it itself and never runs Python."),
))

The folder name, the `.vxl` and the `.toml` must match exactly. The repository keeps five example maps (Busan_Port, Normandie, Titanic_Arena, babelstairs, Creative_Flat); between them every mode can be played.

=== Choosing the maps

```toml
[server]
maps = ["Busan_Port", "Raindance"]
map_rotation_mode = "toml"     # "toml" (in order), "alphabetic" or "random"
```

`--map <Name>` plays one map instead of the rotation. At the end of a match the next map loads, or, on 1.0 with two or more other maps in the rotation, a vote opens: after the match summary the players vote for the next map among up to five, and the most voted loads (a tie or no vote draws).

A mode may refuse a map that does not suit it: `Map 'X' does not suit the ngctf mode` is logged and the map leaves the rotation (an empty rotation takes the mode's catalog). ngCTF wants spawn areas at least 200 blocks apart; the zombie mode wants maps tagged `zombie`; the arena and Plant the Bomb want maps with gates or sites; Babel wants Babel maps.

=== How a map reaches a joining player (protocol 1.0)

On protocol 1.0 a joining player does not receive the map file, and never a VXL the server wrote for him: he receives one stored byte stream per map, the map's *ngmap* (next section), sent exactly as it is kept. There are three sources for that stream, in this order, all in #repo("server/Source/Server/Map.c") and #repo("server/Source/Server/Proto10/Session.c"):

+ *The map folder's own `.ngmap`.* At load the server looks for `<Name>.ngmap` beside `<Name>.vxl` (the maps repository's maps have both). It decodes that stream straight into the live map, column by column (#repo("common/ngmap/ngmap_libvxl.h") on top of #repo("common/ngmap/ngmap.h")), with no VXL bytes in between, and keeps the stream itself: every join of this load sends those bytes unchanged.
+ *The server's ngmap cache.* A VXL-only map is encoded once, at load, on a background thread (#repo("common/ngmap/ngmap.cpp"), `ngmap_encode`), and the result is kept in the data folder as `ngmap/<crc32>-<vxl-bytes>.ngmap`, keyed by the VXL it came from. The next load of the same VXL finds it there and sends it as it is.
+ *A fresh encoding.* If neither exists, the load itself starts the encoding (above) instead of the first join waiting for it. If that cannot run, the first join starts it and waits in the `preparing_map` state, sending nothing until the stream exists, because a second header during a transfer is not allowed and a failed encoding must still be able to fall back to VXL (next section).

Whatever the source, the player is sent a snapshot: the stored stream, plus every cell changed since the snapshot was taken. Every terrain edit goes through one function on the server and is logged against the snapshot, so a joiner is brought up to date with one `TerrainUpdate` replayed right after the header (the cells are read back from the live map, so a cell edited twice is sent once, with its last state). While the transfer runs, new edits keep arriving as live `TerrainUpdate`s; the client holds them until its map is decoded and applies them, in order, before it acknowledges. A kept stream stays usable while at most 4096 edits separate it from the live map; past that it is dropped and the map is encoded again from a new snapshot, and a new map load drops every kept stream. The whole sequence, on the wire, is:

#fields((
  ("GameStateHeader", "packet 6", "The map's description first: `map-name`, `map-format` (`ngmap`), `map-size`, `map-bytes` (the exact stream length) and `map-crc32` (the CRC32 of the exact stream). The client can show progress and look its cache up before a byte arrives."),
  ("map-cached 1|0", "answer", "If the client already holds a stream with that CRC32 and length, it answers `map-cached 1` and the server sends *no* `MapData` at all: straight to `MapDataFinal`, and the join goes on. `map-cached 0`, or no answer within 3 seconds, sends the fragments below. A map a player has seen before is instant."),
  ("MapData", "packet 7, repeated", "The stream cut into fragments of at most 8192 bytes. They are paced by what the connection still holds: while it holds less than 64 KiB, up to 64 fragments a tick, so a fast link gets the map at once and a slow one is not buried under a queue it cannot drain."),
  ("MapDataFinal", "packet 11", "The stream is in (or the client said it already has it). The client decodes the whole map, applies the edits it held back, and answers `MapDataAcknowledge` (10)."),
  ("GameStateFinal", "packet 8", "Only now, after the acknowledge, the entities, the players already in the match and the world parameters. The connection is in the game."),
))

Two fallbacks send VXL instead of ngmap, announced as `map-format=vxl` in the same header (so the cache answer above still applies, to the `.vxlz` the client keeps): a map above ngmap's limits (2048 x 2048 x 64), or an encoding that failed or could not start. The client must always honour `map-format`, never what it asked for: since the stored stream is always quality 100, the handshake's old `mapQuality` byte is no longer read by this server at all. The wire format of every packet above is the protocol's, section 7: #link(u-protocol + "protocol10")[Protocol 1.0, section 7] in the protocol documentation, and #repo("docs/protocol-1.0.md")[section 7 of the protocol note in this repository].

On the *0.75 profile* there is no ngmap and no cache answer: the wire is the classic one, a `MapStart` and the VXL deflated into `MapChunk`s, written from the live map a slice of columns at a time and kept while the map is unchanged, so the joins at a map start cost one compression between them (#repo("server/Source/Server/Legacy/Join075.c")). A joining 0.75 player always receives the whole map. What the two profiles cost per join, measured, is in #ch("18-map-memory")[Map memory]; the numbers are that note's subject, not this section's.

=== What ngmap is

ngmap is protocol 1.0's map format: one compressed stream that carries a map's *geometry exactly* and its *colours to within a step*. It comes from the ngspades branch of OpenSpades (2014); the codec here is a C++ port behind a C API in #repo("common/ngmap/ngmap.h") (`ngmap_encode`, `ngmap_decode`, `ngmap_decode_columns`; #repo("common/ngmap/ngmap.cpp")), with its own VXL reader/writer, round-trip and fuzz tests in #repo("common/ngmap/tests/") and a command-line tool (#repo("common/ngmap/tools/ngmap_cli.c"): `ngmap_cli encode <in.vxl> <out.ngmap> [quality]`, `decode` the other way) for looking at one map without the game. The complete format is written down in the protocol documentation (#link(u-protocol + "protocol10")[section 7.5]); this is the shape of it:

- The stream is *one zstd frame* (version 2) or, for older clients, *one zlib stream* (version 1, header and Adler-32 trailer included). Decompressed, it is: a signature (`0x1145148A`), the dimensions (`u16` width, height, depth; depth at most 64, because a column is a 64-bit mask), the quality byte, the geometry, the length and bytes of a JPEG image, and the colour blocks.
- *Geometry, one entry per column*, in snake order (rows alternate direction). An entry is a format byte and then either an RLE list of the depths where solidity toggles, or a bitmap of the non-empty 16-voxel slices; the encoder writes whichever is shorter. Nothing is approximated: the solid cells a client rebuilds are the map's, cell for cell.
- *Colours, only where a colour exists.* A buried cell or air has no colour in a VXL file, so ngmap stores none: which voxels need one (solid, with at least one empty neighbour) is derived from the geometry by a rule both sides compute identically. The map is cut into 8 x 8 x 8 cells, and each cell with flagged voxels is written in the cheapest format that fits the quality's error budget: one constant colour, a gradient or a plane between a few colours, a tile of the JPEG image, or the raw voxels. The budget tightens with quality (`(34 - quality/3)^2`); at the served quality 100 a visible voxel's colour is within 1 per channel of the map's.
- *Decoding is safe on hostile input.* The decoder bounds-checks every read and rejects over-limit dimensions before allocating, so a server can decode (and a client accept) a stream from anywhere. Its two exits are the ones above: to VXL bytes (#repo("common/ngmap/vxl.h"), used when a downloaded ngmap is unpacked beside its folder), or column by column into a libvxl map (#repo("common/ngmap/ngmap_libvxl.h"), used for the live map at load).

That shape is also why the stream is small: no bytes for air or buried ground, geometry bit-packed instead of a colour entry per voxel, and colour only on the surface. The maps repository keeps its maps ngmap-only at quality 100 for exactly that reason; how much smaller, and what keeping the stream costs in memory and CPU, is measured in #ch("18-map-memory")[Map memory] and in the #repo("docs/map-memory.md")[map-memory note]. The codec on its own — the stream layout, the old VXL way, and what ngmap costs — is #ch("21-ngmap")[ngmap: the map codec].

=== Downloading maps

Every map a rotation names that is not on disk is downloaded at start-up, synchronously, one log line per map, from #link(u-maps)[github.com/ngspades/maps] (`raw.githubusercontent.com`, https only, no redirects; #repo("server/Source/Server/MapDownload.c")). The repository keeps ngmap files at quality 100: the server keeps that `.ngmap` in the map's folder *and* decodes it into a `.vxl` beside it (without the `.vxl` a 0.75 profile server could not play the map at all, and the folder's own ngmap is what 1.0 joins send). Each file goes to a `.part` file first; the `.toml` must parse, the VXL must walk to its exact end for the declared size, and only then is it renamed into place. A failure leaves nothing behind.

#fields((
  ("[maps] download", "bool", "`true` by default; `false` plays only the maps on disk. `SP_MAP_DOWNLOAD=0|1` wins."),
  ("where", "folder", "`Resources/maps/<Name>/`, or the data folder's `maps/` when the first cannot be written (a read-only app bundle)."),
  ("limits", "bytes", "64 MB for the `.vxl`, 1 MB for the others; names are letters, digits, `_`, `-`, `.`."),
  ("/map <Name>", "command", "Loads a map now; one that is not installed starts a download in the background, and you run `/map` again when it is there."),
  ("--maps-dir <dir>", "option", "A folder of your own maps, searched before `Resources/maps/`. Downloads land there too when it is writable."),
  ("SP_MAPS_URL", "env", "Points downloads at a copy of the maps repository (https, or http on 127.0.0.1) for a test."),
))

=== One map, many names

A map goes by many names: the folder is `2Fort_CTF`, a site titles it "2Fort CTF", an old server's file is `2fort.vxl`. The maps repository keeps an `aliases.json` (`{"<alias>": "<folder>"}`) and the server resolves a name it does not have before downloading it. Names are compared with case and punctuation dropped (`2Fort CTF` is `2fortctf`). The resolved folder replaces the name in the rotation, in `--map` and in `/map`, logged as `Map '2fortctf' is 2Fort_CTF (alias)`. A name two folders answer to is left out of the list. `SP_MAP_DOWNLOAD=0` limits aliasing to the folders on disk.

=== Your own maps

Copy a map folder from #link(u-maps)[github.com/ngspades/maps], or make one with #repo("tools/gen_maps.py"):

```sh
tools/gen_maps.py --kind caves --size 512 --seed 1 --out server/Resources/maps
```

then name it in `maps`. A folder with only a `.ngmap` is fine too: on the 1.0 profile the server plays it from its stream (and unpacks a `.vxl` beside it), which is also how a downloaded map arrives. To convert a map by hand, #repo("common/ngmap/tools/ngmap_cli.c")\'s `ngmap_cli encode` and `decode` run the same codec the server and the client use. Map files from outside are data, not code: nothing downloaded or copied is ever executed.

=== Map metadata the server applies

From the map's `.txt`: the intel and tent positions (`get_entity_location`), spawn points (`get_spawn_location`), `fog`, `protected` sectors that nobody can build on or dig, `water_damage`, `boundary_damage`, arena gates and spawns, rules written as `on_block_destroy` and `on_block_build_attempt`. A precedence rule: the `.txt` wins over the `.toml` for the same thing; the `.toml` keeps the server's extras (capture limit, arena timings). Anything it could not read is listed once in a warning: `map script rules not applied: ...`.
