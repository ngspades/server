#import "/template.typ": *

When a player hosts a match from the client's menu — a listen server, running
on his own machine with bots filling the teams — he owns that match: he is
its host, with every staff permission and no `/login`. The *host commands*
are the small set of match controls his pause menu offers (the "Bots"
section): how many bots, on which teams, at what difficulty, and whether the
match stays full. This chapter explains how that menu talks to the server
and what each control does. For the owner of a dedicated server the same
operations exist as console commands (#ch("06-administration")[Administration]);
the wire contract itself is #repo("docs/host-commands.md") in this
repository, and #link(u-client)[the client] is on the other end of it.

== How the menu reaches the server

On protocol 1.0 there is no special packet for this. The menu sends the
request as a `GenericCommand` in the chat-command stream:

```text
host <command> <arg1> <arg2>
```

The sender is the authority — an identity argument is neither sent nor
needed, because the connection already says who is asking, and only the host
(or staff, in a dedicated server) may use these. The server applies the
request to its own bot state (see #ch("05-bots")[Bots]) and, so the menu is
never guessing, pushes its current view of the match back: `host-status
<bots> <humans> <autofill> <flags> <difficulty>` and `host-bots <team1>
<team2>`. The push is a per-player diff, sent only when something changed,
so a bot added from the console or by autofill shows in the menu within a
tick, and an autofill trim appears as the human count moves. The menu shows
its Bots section only when a flag bit in `host-status` says the server
supports the controls (a listen server on our server does; a foreign 0.75
server answers with the classic packets this design descends from).

== What the controls do

#wide-table(
  (auto, 1fr),
  table.header([*Menu control*], [*What happens on the server*]),
  [Add bots], [Adds bots up to the server's player limit: a number balanced over both teams, or a number per team. New bots spawn with the difficulty in force and join like any player.],
  [Fill teams to N], [Tops *both* teams up to N players each with bots. Humans already there count toward the total.],
  [Remove bots], [Removes all bots, or one bot by its player id. Players' own added bots are server players like any other, so this is the same removal the console's `/kickbots` does.],
  [Keep the match full (autofill)], [Holds a target total per team: when a human joins and pushes a team over the target, a bot of that team leaves; when one leaves, a bot comes back. The trim happens at the human's spawn, never inside the loops that walk the player list, and a bot's own spawn never trims — so bots the host added by hand stay until he removes them. The count in the menu applies only while its box is ticked.],
  [Difficulty], [Sets the skill range new bots roll in, the aim-error factor, and re-rolls the bots already playing (chapter 5). The server starts from `[bots] difficulty` (`SP_BOT_DIFFICULTY` or a preset wins); the client's menu remembers the level the host last picked.],
)

The same operations from a dedicated server's console or chat, with the role
each needs, are `/addbot`, `/botfill`, `/autofill`, `/bots`, `/kickbot`,
`/kickbots` and the difficulty setting — the table in
#ch("06-administration")[Administration] lists who may run them. There is one
server-side implementation behind both doors: the menu's `host` commands and
the console commands queue into the same bot operations, so the menu cannot
do anything the console cannot, and vice versa.

== Why it is shaped this way

Three properties are worth knowing because the menu relies on them:

- *Bots are ordinary players.* A bot added by the menu is a `player_t` with
  no network peer: it appears on the scoreboard, spawns, and can be kicked
  by id exactly like a human. That is why filling, trimming and removing
  need no menu-specific cases in the server.
- *The server's view wins.* The menu sends requests, the server answers
  with its resulting state (`host-status`), and the menu displays that. If a
  request was refused (the server is full, the sender is not the host), the
  next push simply shows the unchanged numbers.
- *Difficulty is a range, not a bot.* Changing it re-rolls the skill each
  playing bot carries, so a match gets harder or easier at once instead of
  only for the next spawns.

The wire layout behind the words above — command ids, argument order, the
classic 0.75 packets this replaces on protocol 1.0, and the client's side of
the menu — is the contract in #repo("docs/host-commands.md");
the server half is #repo("server/Source/Server/Proto10/Bridge.c") (which
turns `host` commands into the same queue the console uses) and
#repo("server/Source/Server/HostPackets.h").
