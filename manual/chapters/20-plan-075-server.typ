#import "/template.typ": *

One binary runs two games. Started plainly it is the protocol 1.0 server
this manual is about; started with `--profile 075` (or `SP_PROFILE=075`) the
same program is a classic Ace of Spades *0.75 server*: original 0.75/0.76
clients and their forks join it, and it plays the classic game — with this
server's bots, plugins, maps and administration underneath. This chapter
explains how the profile works: what is shared, what the 0.75 wire changes,
which features exist there and which deliberately do not, and the extensions
it speaks. The 0.75 wire itself is documented in
#link(u-protocol + "protocol075")[protocol 0.75 at ngspades.github.io/protocol];
the design decisions behind the profile are recorded in
#repo("docs/plan-075-server.md").

== One switch, nothing shared between the two servers

The profile is chosen once, at start, and never falls back: an unknown value
stops the server rather than start the wrong game on the wrong port. The two
profiles are meant to run side by side on one machine, so everything that
could collide is separate:

#wide-table(
  (auto, 1fr, 1fr),
  table.header([], [*Protocol 1.0 (default)*], [*0.75 (`--profile 075`)*]),
  [Config], [`Resources/config.toml`], [`Resources/config-075.toml`],
  [Data folder], [the root], [`data-075/` in the root],
  [Game port], [32887 UDP], [32897 UDP],
  [Players], [up to 128], [up to 32 (the 0.75 wire's limit)],
  [Maps], [any size up to 2048 x 2048 x 256], [512 x 512 x 64 only (its wire carries no size; a bigger map is refused at start)],
  [Connects accepted], [protocol 1.0 handshakes only], [connect data 3 (0.75) and 4 (0.76) only],
)

A section of the other profile's config in your file is ignored with a
warning — `--check-config` lists every one — because a 1.0 key read by a
0.75 server (or the reverse) would silently move ports, folders and rules.
The shipped `config-075.toml` differs from `config.toml` in exactly the
places the classic game needs: its ports, the classic CTF rotation, the
public 0.75 masters, the extensions below, and a tolerant `[profile.075]`
preset (grief kicks at 20/40 points, AFK kick at 300 s, no spawn protection)
suited to original clients that predate this server's conduct rules.

== How it is put together: shared game, two wires

The profile is a runtime value, not a second build: one source tree, one
binary, so the game exists once. What differs is only how it talks:

- The *gameplay is shared*: bots and their planner, Lua plugins, game modes,
  map reading and metadata, physics, classes' figures, anti-abuse, lag
  compensation, the audit and the event log are one implementation, and a
  rule fixed in one profile is fixed in both.
- The *wire is per profile*: protocol 1.0 lives in
  #repo("server/Source/Server/Proto10/"), the 0.75 wire in
  #repo("server/Source/Server/Legacy/"). Shared code never formats a packet
  itself; it calls the profile's wire functions (a hit, a block, an entity
  update), and each profile renders them in its own protocol. A 1.0
  invention with no 0.75 packet to ride on is therefore *absent* in the
  profile — not hidden from old clients, not degraded: the calls that would
  grant it do not run.

A 0.75 join shows the shape: the client connects (ENet over UDP, or WebRTC
for a browser), receives `MapStart` and the map as zlib-deflated VXL in
`MapChunk`s — written from the live map a slice of columns at a time and
kept while the map is unchanged, so everyone joining at a map start shares
one compression (#repo("server/Source/Server/Legacy/Join075.c")) — then the
classic state data, and plays. There is no ngmap and no cache answer on this
wire: a joining player always receives the whole map, as every 0.75 server
sends it. The transfer comparison is in #ch("04-modes-maps")[Game modes and
maps]; the 1.0 transfer is #link(u-protocol + "protocol10")[protocol 1.0,
section 7].

== What the 0.75 profile plays

Built-in modes are the classic ones whose state a 0.75 client can be told
about: *capture the flag*, *territory control* and *Babel*. The 1.0 modes
(ngCTF, zombie, arena, Plant the Bomb, creative, team deathmatch, king of
the hill) are not registered: their state (perks, classes, round clocks,
squad wire) has no 0.75 packet. A Lua mode *can* run here, when the plugin
declares it with `game.supported_profiles("075")` — and a built-in name
shadowed by such a plugin resolves to the plugin.

Everything server-side that the classic wire does not prevent is present:
the bots with their classic roles (a bot without classes falls back to the
rifle, SMG and shotgun and the defender/infiltrator/camper seats), the
planner, cooperative building, map metadata from the pyspades `.txt` (intel
and tent positions, spawns, fog, protected sectors, water and boundary
damage), presets and rotations, the Lua API minus its 1.0-only calls, the
conduct and anticheat rules under the tolerant preset, bans, the audit and
`#raw("SP_EVENTLOG")` logging (`EVT wire profile=075 ...` lines narrate the
0.75 wire's own events).

And the 1.0 inventions are absent, each for the same reason — the wire has
nowhere to put it: no perks (jetpack, sentry, landmine, dynamite, machine
gun), no classes (every player plays the default figure), no squad names,
rally points or squad spawning, no kill assists, no 3D spotting, no revive.
A plugin that asks for a 1.0-only call on this profile is refused *with a
reason* (`EVT plugin action=refused why=profile what=game.set_class`, and the
call returns `nil`/`false` with that reason), so a plugin can tell the
profiles apart instead of failing silently; a mode the profile does not
register falls back the same way (`action=fallback`). `game.supported_profiles`
is the plugin-side half of the same contract (ch. 9).

== The extensions it speaks

Original 0.75 clients are joined by the community's extensions, negotiated
the way ZeroSpades registers them (the registry is
#link(u-protocol + "extensions")[the extensions page]). This server offers,
in #repo("server/Source/Server/Legacy/Ext075.c"):

#fields((
  ("ExtInfo (60)", "extension", "The capability announcement a client reads first: which of the extensions below this server speaks."),
  ("Player Properties (64)", "extension", "BetterSpades' per-player properties."),
  ("Damage Markers (96)", "extension", "Damage numbers shown to the shooter, ZeroSpades' format."),
  ("Teamplay (112)", "extension", "Config, ping and ESP marks: teammates' pings and markers, player 255 meaning the server's own ping."),
  ("Flashlight (114)", "extension", "Light, light state and light config packets; a flashlight is server state here, so bots and night play agree with clients."),
  ("Player Limit, Message Types, Kick Reason", "extension", "Packetless announcements: the player limit (announced as the server's real cap, which stays 32), typed chat messages, and a reason carried with a kick."),
  ("UTF-8 chat, version handshake", "extension", "Chat flagged UTF-8, and the Extra Packets version get (packet 33) with its extended answer — how a client asks which of the above a server has."),
))

Which of these a given client uses is that client's choice; a vanilla client
that speaks none of them still plays the classic game unchanged. The shipped
config gathers the switches under `[ext075]` (#ch("03-configuration")[Configuration]).

== The public lists

A 0.75 server announces to the classic public masters (`[master075]`; the
shipped config lists Build and Shoot and mastercgi) and, when `[master]` is
on, to ours as well — a server in both lists is shown once, as ours. The
classic announce carries hard limits the old masters enforce (player count
at most 32, name/mode/map cut to 31/7/20 bytes), which is why a 0.75 server
cannot list a 128-player 1.0 match anywhere. Browsers join a listed 0.75
server over WebRTC direct, from its list row, exactly as on 1.0
(#ch("07-network")[Network]); a join code, though, is a 1.0 room — on this
profile the server warns that a friend would need a forwarded port instead.

#note[
  The design record behind all of this — the decisions, the wire-by-wire
  account of the extensions, and the traps found along the way — is
  #repo("docs/plan-075-server.md"). Read it as the engineering history; this
  chapter is the operating picture.
]
