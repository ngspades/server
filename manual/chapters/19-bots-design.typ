#import "/template.typ": *

#ch("05-bots")[Bots] is the owner's chapter: how many there are, how hard
they play, what commands control them. This chapter is the mechanism under
it — how a server-side player with no network connection sees, decides,
plans a way across the map, fights, builds, and takes the role the mode
gives it. The long design note behind it is #repo("docs/bots.md"), and the
bot sources are `server/Source/Server/Bot*.c` in this repository.

== What a bot is, mechanically

A bot is an ordinary player entry flagged `is_bot`, with no connection
behind it. It joins, spawns, shoots, digs and builds through the same paths
and the same validation as a client: a wall costs its real blocks, a dig
respects the spade's delays, a hit needs a real ray. Clients see it exactly
like a human (`CreatePlayer`, world updates), which is why bots need no
client support and why a plugin cannot tell one from a player except by its
name (`Bot_` plus two words) and the `bot` field. Bots only act while a
human is in the match (waiting, respawning or ready); with nobody in they
exist and stand still, and the log says `Bots paused`.

Each bot thinks in a loop, several times a second. A think runs four phases:
*sense* the world, *take the mode's goal*, *plan* a way to the goal, and
*act* — move, fight, dig, build — one step at a time until the next think
replaces the plan. Between thinks the bot keeps executing its current plan
and reacting: an enemy appearing mid-route breaks it out of the walk to
fight, whatever the plan said.

== Senses: seeing and hearing like a player

A bot notices a new enemy only inside a 150-degree cone in front of it, or
within 6 blocks at any angle — and only with a clear line from its eye to
the enemy's head, chest or legs, every block checked, out to the fog's end
(`[server] fog_distance`). Night and weather shorten that sight exactly as
they do a player's; in darkness it switches its flashlight on and sees a
little farther. It hears what a player hears: spade work at 30 blocks,
footsteps at 14 walking and 24 running. Hearing is separate from seeing — a
sound turns the bot's *attention* (it fights the moment the enemy shows)
without turning its head off its route.

Skill, rolled per bot at spawn inside the configured difficulty range
(ch. 5), drives the senses' sharpness along with the rest: aim error,
reaction time (0.45 s for the weakest to 0.15 s for the best), dodge rhythm
and wasted shots. A bot never threads a wall: it does not shoot what it
cannot see, and its memory of an enemy fades like a player's attention
instead of tracking through terrain.

== Getting there: planning on its own thread

A bot does not pathfind on the server tick. The planner runs on its own
thread against its own copy of the map (#repo("server/Source/Server/BotPlanner.c")),
so a long plan costs the match nothing; a think over 5 ms is logged as
`bot_slow`. The plan is a whole route to the goal, over the cells a player
can stand in, where each step is priced as it would cost a player: walking
cheap, swimming, a jump up, a drop, a bridge block, a stair block, a pillar,
a spade dig through. So the bot walks around when that is cheap, builds when
it must, and digs through what is in the way — and the price list is also
its manners:

- It never puts or digs a block where the map or the mode forbids it
  (protected sectors, a closed arena gate, Babel's platform), and it will
  not dig a block its own team has just placed or whose builder is still
  beside it: a fresh wall or stair is an obstacle to walk around, like a
  protected cell.
- It prefers a covered way — along walls, under roofs — to open ground,
  by enough margin that a covered detour up to about 1.8 times as long
  still wins; the intel carrier is the exception and takes the short way
  home.
- Building up (pillars, stairs) is planned only within 16 columns of the
  goal: like a player, it climbs onto what it wants to reach rather than
  staircasing across the map, and uses the map's own stairs for the rest.
- In water it plans out toward the goal and climbs at a shore it can jump
  onto; nothing is built or dug from inside the water.

Executing a plan aims at the furthest point it can walk to in a straight
line, not at each next cell, and turns its head at most 200 degrees a
second — a bot crossing the map walks like a player crossing it, not like a
cursor. Close to a step it looks along where the path goes next and steps
onto the cell sideways or backwards if that is the line; in the air it
keeps its heading. When the route is lost (the terrain changed under it, a
mate's wall closed the way), it stops, re-plans, and only then moves again.

== Fighting

Combat is inside the same think loop, not a separate state: a bot that
sees an enemy stops, aims and shoots with its gun's reach; seeks cover and
builds a wall before more shooting when cover is thin; throws a grenade
when the numbers promise damage; uses the spade up close; aims down the
sights past 12 blocks. It reloads an empty clip and, between fights, a clip
under half — the reload is audible, like a player's. In a fight it
charges, strafes and side-steps, but never steps off a drop of three blocks
or more to do it. With a jetpack (Rocketeer bots) it flies straight up to a
goal within about 20 blocks — onto roofs, over a wall — but it does not
plan flight across water or gaps on the way; the planner prices the way as
ground.

== Goals, intents and roles

The bot core is mode-blind. What a bot is *for* arrives as a goal: five
times a second the mode's `bot_goal` fills a goal struct
(#repo("server/Source/Server/BotGoal.h")) — a destination, an *intent*, a
*role*, and the facts the core needs — and the core plays it with the senses
and planner above. A zeroed goal means "nothing in particular": walk toward
the mode's patrol anchor and fight what you meet. The intents are the
verbs a mode can ask for:

#fields((
  ("TAKE", "intent", "Going to take the (enemy) objective. Close to it, it stops for no fight; next to it, it does the objective's work (puts the sentry or the dynamite by it)."),
  ("PUSH", "intent", "An attacker on its way: an enemy farther than 30 blocks does not stop it."),
  ("SQUAD", "intent", "On its squad's lane: picks enemies within 60 blocks only, and sneaks only off the lane."),
  ("WITH", "intent", "Keeping up with someone — a leader, a carrier: shoots on the move."),
  ("POST / GUARD / HOME", "intent", "Holding a post: fights from it like a camper and never steps aside; GUARD is the defender's post by home, HOME the defender's work at home, where its plans dig nothing."),
  ("CHASE", "intent", "After the enemy carrying our objective — a camper leaves its wall at once for this one."),
  ("COVER", "intent", "Covering a mate (the infiltrator's two)."),
  ("BRIEF", "intent", "Listening to the team's plan: holds still, looking at whoever talks."),
  ("PLANT", "intent", "Taking an explosive (a landmine) to where it goes."),
))

The *role* tunes the gun (without classes: rifle, SMG or shotgun), the
fighting style and which enemy comes first. In capture the flag the mode
seats bots by their place in the team — a defender behind a camouflaged
wall at the intel, an infiltrator who digs a hidden way in with its cover,
a camper holding a high spot that sees home, the rest rushers and attackers
on lanes; the dropped enemy intel sends the camper after it at once. Other
modes reuse the same intents: in king of the hill the bots raise a tower on
the hill and hold posts around it; in territory control they take the
nearest territory their team does not hold; in the zombie mode survivors
hold high ground and raise forts while zombies hunt in hordes; in the arena
and Plant the Bomb they play their sites and gates. With classes on
(ngCTF), each class plays its own way through the same goals — miners dig
and drill, rocketeers fly onto roofs, marksmen hold long sights.

== Building together

Some works are projects, not individual actions, and the bots staff them
like players would. Up to four raise a fortification — a ring, a bunker,
towers, a barricade — where the mode asks for one, each taking the next
block that can be put now, lowest first, standing on the work below; two
bots share a bridge, one building while the other crosses and takes the far
end. Babel is the visible case: each team builds its two-block-wide
staircase from the ground to its side of the sky slab together (the guard
at its foot, wallers joining as their wall completes, restocking at the
tent when out of blocks, nobody raising a private pillar while the
staircase is coming), then pillars onto the slab, crouches onto it, and
digs it down one block at a time under the intel. `[bots]
cooperative_bridges` and `cooperative_forts` switch the shared works off;
`build_chance`, `help_chance` and `build_cooldown` tune how eagerly a bot
starts or joins one.

== Steering bots from a plugin

A mode is not the only caller. A plugin (or a Lua game mode) asks for the
same thing through `bot_goal` in Lua — a table with a destination, an
intent name and a role, valid until the plugin replaces it
(#ch("13-api-modes-bots")[Game modes and bots in Lua]); `game.objective(x,
y)` is the shorthand that sends every bot to hold a point. The core cannot
tell a plugin's goal from a mode's: intents are the whole contract. Two
limits are structural. The planner prices the *map*, not the enemies — a
bot fights where it meets them, it does not route around a held position —
and bots never ping: pings are for people.

== Performance, by construction

Nothing a bot does runs on the match tick except the acts themselves
(movement, shots, blocks): senses and goals are cheap checks, and planning —
the one expensive part — is on the planner thread against a copied map.
Measured with 127 bots on a large map: 60 ticks a second at 0.6-0.7 ms a
tick on average, 5-8% of one core (chapter 5). That split is also why a bot
match is the server's own benchmark harness (#repo("tools/bench.py")): the
bots exercise the real game at full speed with nobody's network in the way.

#note[
  The design note, #repo("docs/bots.md"), records the behaviour mode by
  mode (CTF roles and seats, zombie hordes, arena sites, Plant the Bomb,
  helicopters on large maps, class play) with the numbers behind the senses
  and the planner prices. This chapter is the mechanism; the note is the
  field record.
]
