# Notice

This server began as a fork of [SpadesX](https://github.com/SpadesX/SpadesX),
a server for Ace of Spades 0.75 and 0.76 written in C and released under the
GNU General Public License v3.0. SpadesX was written by its contributors
(Haxk20, Rakete, CircumScriptor, xtreme8000, rndtrash, lancilloty, jessehorne,
DarkNeutrino and others, see its `CONTRIBUTORS.md`); the project and its
history are credited here with thanks.

## Licence of this repository

MIT, see `LICENSE`.

## How the SpadesX-derived code was replaced

The files that descended from SpadesX (111 of them in `server/Source`, plus
`Main.c`, `Server.c` and `Legacy/Master075.c`) were rewritten in two separate
steps so the new text does not copy the old:

1. a first pass read each original and wrote only a behavioural specification
   (interface, observable behaviour, wire formats, constants), without code,
   comments or local names;
2. a second pass wrote the replacement from that specification and from the
   rest of this repository, without access to the originals.

`common/ngmap/ngmap.cpp`, which had been ported from the OpenSpades `ngspades`
branch (GPL-3.0, yvt, itself based on pysnip by Mathias Kaerlev), was rewritten
the same way from a byte-level description of the map format. The utility and
physics code that followed pyspades (`Util/Physics.*`, `Util/Line.*`) was
rewritten likewise.

What the new files still share with the old ones is what compatibility
requires: public function and type names, struct field names, packet layouts,
command names and their texts, and game constants. Those are facts of the
protocol and of this codebase's own interfaces.

This was a technical process, not a legal opinion. Before relying on the MIT
licence for a release, have the result reviewed by a lawyer, and get the
agreement of any contributor whose code you are not sure is covered.

## Other projects this one learned from

These were used as references for behaviour and wire formats, not copied:
pyspades and piqueserver (map script and territory control rules), ZeroSpades
(the 0.75 protocol extensions, `Legacy/Ext075.c`) and BattleSpades (the ideas
behind the cooperative building bots, whose AGPL code was never merged here).
Third-party code bundled in the tree keeps its own licence: see
`server/Extern/THIRD_PARTY.md`.
