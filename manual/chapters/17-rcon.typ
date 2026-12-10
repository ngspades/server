#import "/template.typ": *

A dedicated server usually runs without a terminal — as a service, in a
container — so its console is not reachable by hand. The *remote console*
(rcon) is the server's answer: one TCP connection that runs the console's
commands for a tool that manages the machine. #link(u-sadctl)[sadctl] is that
tool for hosting several instances (#ch("15-hosting")[Hosting a server]);
a monitor or a shell script can be the other end just as well. Nothing else
is in the server: no HTTP, no JSON-RPC, no tokens. This chapter explains how
it works; #ch("06-administration")[Administration] covers the commands it
runs.

== Turning it on

```toml
[rcon]
enabled = true
bind = "127.0.0.1"
port = 32890          # the 0.75 profile's config uses 32900
password = "at least sixteen characters"
```

`SP_RCON_PASSWORD` (which also turns it on), `SP_RCON_PORT` and
`SP_RCON_BIND` win over the file. A password shorter than sixteen characters
logs a warning and leaves the console off — there is no weaker mode, because
the password is the only authentication there is. The remote console is not
built on Windows. The implementation is #repo("server/Source/Server/Rcon.c").

== How a session works

The wire is plain text, one line at a time, at most 1000 bytes a line:

+ Connect and send `auth <password>`. The answer is `ok`, or `denied` after
  a second's pause (so guessing costs time), and the connection closes.
+ Send one command per line, with or without the leading `/` (`addbot 4
  blue`, `/kick #3`, `/say hello`). The answer is everything the command
  printed on the console — up to 64 KB — followed by an EOT byte (`0x04`)
  and a newline, which is how the reader knows the answer ended. A command
  that prints nothing answers `(done, nothing printed)`.
+ The line `status` is the one exception: instead of a command it returns
  the server's state as a single JSON object — name, map, mode, profile,
  uptime, score, limits, and every player (id, team, bot, alive, hp, kills,
  deaths, assists, captures, score, and for humans ip and ping). A tool
  that only watches the server never needs to run a command at all.

A try by hand:

```sh
(printf 'auth %s\nstatus\n' "$PW"; sleep 1) | nc 127.0.0.1 32890
```

== What runs there, and where it runs

A line runs *on the server's tick*: the connection thread hands the line
over and waits (at most five seconds) while the game loop executes it as the
console would, with the console's full permissions — the remote console is
for the owner, not for staff. Three commands are refused outright from here:
`/shutdown`, `/login` and `/logout`. Commands a plugin adds with
`game.command` are also not available over the remote console (they answer
`no such command`): the console check runs against the server's own command
registry, so a remote tool manages the server itself, not its plugins'
additions. One client is served at a time; a quiet connection is closed
after a minute; a slow or stuck line cannot hold the server's shutdown up.

Every line, successful or not, is written to the admin audit
(`logs/admin.log`, `actor=rcon`) and to the event log (`EVT rcon`), and the
password is never written anywhere. That audit trail is what makes a
shared-password tool acceptable: who ran what is always answerable from the
log, even though the wire itself cannot tell callers apart.

== Keeping it safe

The password is the only authentication, it travels in the clear, and every
command runs with full rights — so the port must never be reachable from the
internet. Keep `bind = "127.0.0.1"` and reach it from another machine
through an SSH tunnel:

```sh
ssh -L 32890:127.0.0.1:32890 host
```

An SSH tunnel gives the same protection as the one used for any other
loopback-only service, and it is also how sadctl is meant to be pointed at a
server it does not run beside (#link(u-sadctl)[sadctl]). On the same machine
no tunnel is needed: loopback is the boundary. The note in this repository,
#repo("docs/rcon.md"), is the short version of this chapter.
