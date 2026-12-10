#import "/template.typ": *

This chapter is the hosting decision in one place: what machine to rent, which
ports to open, what the server already protects itself with, and how to run
one server — or several — for a community. The mechanics it builds on are in
the chapters they point to: #ch("02-install")[Installing and first start] for
getting the program, #ch("07-network")[Network] for ports, the list and
browsers, #ch("06-administration")[Administration] for commands and roles,
and #ch("08-operations")[Operations] for logs, updates and backups.

== What a server needs

The server is one small program with no database and no state beyond its
data folder. A 128-player match on a large map measured about 50-80 MB of
memory and roughly 5% of one core with the bots playing, so the smallest VPS
with 1 vCPU and 1 GB of RAM is enough; CPU matters before memory as the
player count grows, and the map in memory (see #ch("18-map-memory")[The map
in memory]) is the largest single block. What actually limits a public
server is rarely the machine:

- *Latency.* Players feel the distance to the machine, not its speed. Rent
  near the audience.
- *Upload.* Each player receives a per-player stream (about 26 KB/s measured
  with 127 bots on a large map, ch. 7). A full server's upload is that figure
  times its players.
- *A network that filters attacks.* No setting in any server can stop a
  volume attack: gigabits of UDP fill the machine's link before the program
  sees a packet. Only the network in front of the machine can. Providers
  that filter in their own network at no extra cost include OVHcloud (with
  its "Anti-DDoS Game" filter for UDP game traffic on game servers),
  Hetzner (protection on every server), Path.net based hosts, and
  Cloudflare Spectrum (paid). A home connection works for friends, but it
  exposes the home address and usually has no filtering.

== Getting it installed

Three ways, one result (a folder with the binary and `Resources/`, run by
systemd): the release archive, the Docker image, or building from source —
all covered step by step in #ch("02-install")[Installing and first start].
On a rented Linux machine the shortest path is the install script in this
repository (#repo("tools/install_server.sh")):

```sh
curl -fsSL https://raw.githubusercontent.com/ngspades/server/main/tools/install_server.sh -o install_server.sh
bash install_server.sh
```

It checks the machine, gets the server (newest `ngspades-server-v*` release,
or `--binary`, or `--from-source`), asks for the server's name, mode, bots,
port and passwords, does a test start off the public list, installs a
systemd service and prints a summary. Unlike a hand install it is resumable:
an interrupted run picks up from its state file, and `--reset` (which is also
how you update, see #ch("08-operations")[Operations]) starts over without
losing the settings you keep.

== Ports and the firewall

Open the game's UDP port (32887 on protocol 1.0, 32897 on the 0.75 profile),
and the WebRTC port next to it (the game's + 1) only if browsers are enabled.
The remote console's TCP port is *never* opened to the internet (#ch("17-rcon")[The
remote console]). Outgoing, the server needs https to GitHub (the maps
download) and to the master named in `[master] url`. Both the machine's
firewall and the provider's panel must allow the same ports:

```sh
ufw allow 32887/udp
ufw allow 32888/udp      # only with [webrtc] enabled
```

The full port table, including what to change when `[server] port` moves, is
in #ch("02-install")[Installing and first start] and #ch("07-network")[Network].

== Being findable, and who may join

`[master] enabled = true` lists the server on our public list
(#link(u-site)[ngspades.obex.pw]'s server list, from
#link(u-master)[github.com/ngspades/master-server]). The server announces
itself signed with `master.key`; keep that file like a password. A browser
player can then join a listed server directly over WebRTC from its list row,
with no signalling in between. Because listing makes the server reachable by
everyone, a join from the internet over UDP also needs a connect token from
the master (the game asks for it by itself, one per join, under the master's
per-address limit); LAN players, browsers and joins while the master is
unreachable need none, and `[master] connect_tokens = false` turns the
requirement off. `SP_MASTER=0` keeps any run — tests above all — off the list.

== What the server already limits

A public server is abused in small ways long before it is attacked in large
ones, and the server handles the small ones by itself (details in
#ch("07-network")[Network]): per-player token buckets for packets, chat and
commands; a per-address connection guard (`[net] max_connections_per_ip`);
short deadlines for unfinished handshakes; and UDP list queries that answer
never more than they were asked, so the server cannot be used to amplify an
attack against someone else. On top of that, a host configures the human
rules: `[conduct]` for AFK and team-griefing kicks, `[anticheat]` for
counters and protocol-violation kicks, and the five role passwords in
`[passwords]` (the server warns at every start while one is still
`changeme...`). The flood numbers themselves are fixed in the program
(#repo("server/Source/Server/Flood.c")); only the per-address guard and
`max_players` are settings.

== Several servers on one machine

Each server instance is a folder of its own — its `config.toml`, its data
folder, its ports — started by its own systemd unit, so one machine can run
a 1.0 server and a 0.75 server side by side (they differ in port, config and
data folder by design, ch. 1), or several public servers with different
modes. #link(u-sadctl)[sadctl] is the tool that manages that: it creates and
removes instances, gives each its ports and configuration, and drives them
through the remote console (#ch("17-rcon")[The remote console]). By hand the
same thing is two folders, two units and two configs; sadctl only removes
the repetition.

== Keeping it running

Logs go to the journal (`journalctl -u ngspades-server -f`) or to
`docker compose logs`; the event log (`SP_EVENTLOG=1`) answers most "what
happened" questions, and the troubleshooting table in
#ch("08-operations")[Operations] covers the failures that actually occur
(ports in use, wrong-profile clients, missing maps, plugin errors). Back up
the configs, `Bans.json`, `master.key`, `webrtc.pem` and the plugins with
their stores; maps need no backup because they download again. Updates keep
those files: rerun the install script with `--reset`, unpack a new archive
over the folder, or rebuild the container — the three recipes are in
#ch("08-operations")[Operations].

#note[
  The longer hosting note this chapter is drawn from is #repo("docs/hosting.md"),
  with the same steps in a single page; this manual keeps the why and the
  cross-references, the note keeps the recipes.
]
