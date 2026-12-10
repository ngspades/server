#import "/template.typ": *

The map is the server's largest structure and its most-read one: physics,
the bots, rays and the collapse check ask "is this cell solid?" millions of
times a second, while colours are asked rarely and edits happen a few
thousand times a match. How the server keeps the map follows from that
shape. This chapter explains the representation and the paths through it;
the measurements behind the choices are collected at the end, with the full
method in #repo("docs/map-memory.md").

== How the live map is stored

The live map is a *libvxl* map (#repo("common/vxl/")), held behind
#repo("server/Source/Server/MapStore.h") — the one header through which the
game reads and writes it, so the rest of the server never sees the layout:

- *Solid cells are a bitset*: one bit per cell, air and buried ground
  included. That is 2 MiB at 512 x 512 and 8 MiB at 1024 x 1024, and a bit
  test fits in a CPU cache line, which is why the hottest query (`is_solid`)
  stays fast at both sizes.
- *Colours exist only where a VXL file has one*: a cell that touches the air.
  They are kept, per 16 x 16 column chunk, as a short sorted list of
  (position, colour) pairs. Reading a colour is a binary search in that
  list; building or digging inserts or removes a pair. A buried cell keeps
  no colour and reads back as the default dirt colour, exactly as a VXL
  file itself behaves — which is why a cell dug out after being buried can
  change colour, on this server and on every client alike.

The alternative the server started from — a dense array of four bytes for
*every* cell, colour and solid bit together — costs the same for air as for
the surface a player stands on: 64 MiB at 512 x 512, 256 MiB at 1024 x 1024,
and its `is_solid` gets *slower* as the map grows because the array spills
out of cache. A third shape measured along the way (dense colours, columns
as single 64-bit words) is the fastest at everything and keeps most of that
memory, with the map size fixed at compile time; the bitset is the shape
whose memory follows what the map actually shows.

== How a map file becomes this map

At load (`#repo("server/Source/Server/Map.c")`, `map_load`) the server fills
the store from whichever form the folder has, and keeps the encoded stream
for protocol 1.0 joins at the same time (the transfer itself is in
#ch("04-modes-maps")[Game modes and maps]):

+ *From its `.ngmap`*, when the folder has one (the maps repository's maps
  do): the stream is decoded column by column straight into the store —
  #repo("common/ngmap/ngmap.h")'s `ngmap_decode_columns` feeding
  #repo("common/ngmap/ngmap_libvxl.h") — with no VXL bytes in between, and
  the stream itself is kept to send as it is.
+ *From its `.vxl`*: the classic file is walked into the store column by
  column. If the data folder already holds an encoding of this exact VXL
  (`ngmap/<crc32>-<bytes>.ngmap`), that stream is kept for joins; otherwise
  the map is encoded once, at load, on a background thread, and kept there
  for the next load.
+ *From a download*: the maps repository ships ngmap at quality 100, so a
  downloaded folder arrives with both files — the server decodes the ngmap
  into the `.vxl` beside it (a 0.75 profile needs the VXL) and plays the map
  from its own stream (#repo("server/Source/Server/MapDownload.c")).

Two consumers read the store without ever owning it. The bots' planner works
on its own copy of the map on its own thread (#ch("19-bots-design")[Bots: how
they decide]), refreshed at each map load. And to *write* a map out — a
0.75 join, a fresh ngmap encoding — the store is serialised a slice of
columns at a time (#repo("common/ngmap/vxl.h") for the file form), never by
copying the whole map into one buffer on the tick.

== Edits, and what they cost

Every terrain change — a spade dig, a placed block, damage, a collapse —
goes through the store and, on protocol 1.0, through the one function that
also tells the clients (`proto10_world_cell`): a cell cannot change silently
on one profile and loudly on the other. In the store an edit is a bit flip
plus, when the cell's visibility changes, an insertion or removal in one
chunk's colour list: fractions of a microsecond, against the millions of
reads a tick. That asymmetry — reads are the hot path, edits are rare — is
the whole reason the representation is shaped as it is.

== What it costs, measured

Same machine, same maps, each library in its own process (full method and
every number in #repo("docs/map-memory.md")):

#wide-table(
  (auto, auto, auto),
  table.header([*Map*], [*Dense array (the old server)*], [*libvxl + stored ngmap (this server)*]),
  [512 x 512], [64 MiB for the map; a join wrote and re-encoded the map (0.2-0.7 s of CPU)], [6.5-8.8 MiB; a join sends the stored stream (0 ms on the tick), and a client that has it receives 0 bytes],
  [1024 x 1024], [256 MiB for the map (294 MiB for the process); 1.1 s of CPU a join], [29-34 MiB for the map (about 60 MiB for the process); 0 ms a join],
  [`is_solid`], [5-12 ns, slower as the map grows], [about 3.5 ns at both sizes],
)

On the wire the same choice shows up as size: the maps in
#link(u-maps)[github.com/ngspades/maps] total about a seventh as many
bytes as ngmap at quality 100 as they did as VXL. Why the codec achieves
that — and what it trades for it — is #ch("21-ngmap")[ngmap: the map codec]. Decoding a large ngmap also leaves allocator
memory behind (the decoder's own model, freed but kept by the allocator) —
tens of MiB on a 1024 map — which is part of why a freshly loaded server's
resident size is the map plus a constant, and why decoding straight into the
store, as above, matters. Reproducing the match-level figures is what
#repo("tools/bench.py") is for; the library-level method is the note's.
