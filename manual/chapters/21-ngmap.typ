#import "/template.typ": *

ngmap is the map format of protocol 1.0: one compressed stream that carries a
map's *geometry exactly* and its *colours to within a step*, in roughly a
seventh of the bytes of the classic format it replaces. This page is only
about the codec — what the stream contains, how the old way worked, why this
one is smaller, faster to send and safe to decode, and what it costs. How the
stream reaches a joining player is in #ch("04-modes-maps")[Game modes and
maps]; what the live map costs in memory is in #ch("18-map-memory")[The map
in memory]; the exact wire layout is protocol documentation
#link(u-protocol + "protocol10")[section 7.5]. The codec itself is
#repo("common/ngmap/ngmap.cpp") behind the C API in #repo("common/ngmap/ngmap.h"),
ported from the ngspades branch of OpenSpades (2014), whose
`GameMap_ngmap.cpp` is the original.

== The old way: VXL, written and compressed per join

The classic Ace of Spades map file is *VXL*, column by column. Each column is
a list of spans: a four-byte header, then four bytes (B, G, R, A) for every
voxel of the span's top colour run and its bottom colour run; solid voxels
between the runs carry no colour, and everything below the last span is solid
(#repo("common/ngmap/vxl.cpp") is this reader/writer). A VXL file is stored
uncompressed; on the 0.75 wire it is deflated as-is (`MapStart`/`MapChunk`),
and that is still exactly what the 0.75 profile sends.

For a 1.0 server that was never going to be enough. Writing a VXL out of the
live map and deflating it *for every joining player* costs a fifth of a
second to over a second of CPU on the tick — and a working buffer of
hundreds of MiB on a 1024 x 1024 map — to produce bytes the previous joiner
already received. The map's colours also ride along at four bytes a voxel
for every span boundary, buried or not, because the format has nowhere to
say "this colour repeats" or "nobody can see this".

== What the stream is

One ngmap is one compressed stream. In *version 2* it is a zstd frame; in
*version 1*, which older clients read, a zlib stream (2-byte header and
Adler-32 trailer included, not raw deflate). The first bytes tell them apart
and what is inside is the same, so `ngmap_repack` turns one into the other
without loss. Version 2 is smaller (Villages at 1024 x 1024: 3.29 MB against
4.06 MB) because zstd finds repeats across the whole map where zlib looks
32 KiB back. The server sends version 2 to a client that says it reads it, and
version 1 to the others. Decompressed, little-endian:

#fields((
  ("signature", "u32", "0x1145148A — the format's magic."),
  ("width, height, depth", "u16 x3", "The map's dimensions. The codec rejects anything above 2048 x 2048 x 256 (a Voxlap map) before allocating; protocol 1.0 sends at most 64 of depth."),
  ("quality", "u8", "1 to 100. It budgets colour error only (below); geometry is exact at every quality. This server serves quality 100."),
  ("geometry", "per column", "One entry per column (one per 64 voxels of depth, top first, in a deeper map), in snake (boustrophedon) order: rows alternate direction, which keeps neighbouring columns' entries near each other in the stream."),
  ("jpegLength + JPEG", "u32 + bytes", "A JPEG image holding the colour tiles some cells use (below)."),
  ("colour blocks", "to the end", "One block per 8 x 8 x 8 cell that holds a voxel needing a colour, in cell order (odd-x cell columns walk the depth bottom-up)."),
))

== Geometry: exact, and bit-packed

A column's solidity is a 64-bit mask — bit *z* set means voxel *z* is solid,
*z* growing downwards from the top. Each column is written in whichever of
two forms is shorter for that column:

#fields((
  ("RLE", "format 0", "A list of depths where solidity toggles. The first byte carries 0x80 when the column starts solid at z = 0; the last byte is always the depth, which terminates the column. Flat ground and deep earth — most columns on most maps — toggle once or twice."),
  ("Bitmap", "format & 1", "Bits 1-4 of the format byte mark which 16-voxel slices of the column are non-empty; each such slice follows as a u16 mask, top slice first. Noisy columns (rubble, staircases) are cheaper this way."),
))

Nothing here is approximated: the solid cells a client rebuilds are the
map's, cell for cell, at any quality. That is the design's first
property — *shape is data, colour is an approximation*, and the two never
trade against each other.

== Colour: only the surface, fitted per cell

Most of a map cannot be seen: air, and every solid voxel with solid
neighbours all around. A buried voxel has no colour in a VXL file either
(it reads back as the default dirt colour), so ngmap stores colours only
for *visible* voxels — solid with at least one empty neighbour. Which
voxels those are is derived from the geometry alone by a rule both sides
compute identically (`ComputeNeedsColor` in the codec), ceilings and the
bottom layer included; the encoder and decoder therefore agree on the set
without spending a byte on it.

The map is cut into 8 x 8 x 8 cells. Each cell that holds a flagged voxel is
written in the *cheapest format whose error stays within the quality's
budget* — the budget is `(34 - quality/3)^2`, compared against the squared
RGB spread of the cell:

#fields((
  ("Constant (0x00)", "one colour", "Every visible voxel in the cell takes the same colour. Flat water rock, sand, snowfields."),
  ("Linear X/Y/Z (0x01-0x03)", "gradient or raw line", "A gradient between two colours along an axis, or the raw 1D colours."),
  ("Planar X/Y/Z (0x04-0x06)", "plane, JPEG tile or raw image", "A four-corner interpolated plane, a tile of the stream's JPEG image, or the raw 2D colours."),
  ("Volumetric (0x07)", "raw voxels", "The flagged voxels' colours one by one. (The listed 8-corner interpolation sub-format was never implemented by either side.)"),
))

At the served quality 100, a visible voxel's colour comes back within one
step per channel of the map's. At lower qualities the budget loosens and
individual high-contrast voxels can be off by far more — that is the knob
the byte trades against, and geometry is never it. A cell with no visible
voxel costs nothing at all.

== Decoding: two exits, safe on bad data

#fields((
  ("`ngmap_decode`", "stream -> VXL bytes", "The codec's general exit: a VXL file's bytes, with the default brown where a voxel has no stored colour. Used to unpack a downloaded ngmap beside its map folder."),
  ("`ngmap_decode_columns`", "stream -> columns", [Calls back per column (solid mask, coloured mask, colours) with no VXL in between. The server and the client build their libvxl map directly from it (#repo("common/ngmap/ngmap_libvxl.h")), so a load never materialises the map twice.]),
))

The decoder reads data from servers and downloads it did not make, so every
read is bounds-checked, inflation is streamed, and allocations are capped
before they happen: dimensions above the limits, more than 64 million
coloured voxels (128 million in a map deeper than 64), or a JPEG larger than
the colour count can explain are
rejected, not accommodated. Malformed input returns an error code
(`NGMAP_ERR_CORRUPT` and friends, named by `ngmap_strerror`); the test
suite in #repo("common/ngmap/tests/") round-trips real maps, decodes
straight into libvxl and compares, and fuzzes truncations and bit flips
under the sanitizers.

== Why it is better than the old way

#wide-table(
  (auto, 1fr, 1fr),
  table.header([*Aspect*], [*VXL, written per join (the old way)*], [*ngmap, stored and sent as it is*]),
  [Size], [Four bytes per coloured voxel plus span headers, buried boundaries included; the maps repository's maps total about 2273 MiB as VXL.], [No bytes for air or buried ground, geometry as bit masks, colours fitted per cell: about 324 MiB for the same maps at quality 100 — roughly a seventh. A 512 map is 385-648 KB on the wire; a 1024 map 2.5-2.7 MB.],
  [Cost of a join], [Write the whole map and deflate it per joiner: 0.2-0.7 s of CPU at 512 x 512, about 1.1 s at 1024, on a tick everyone feels.], [Nothing is encoded at a join. The stream was made once (at load, on a background thread, or shipped in the map folder) and kept; sending it costs 0 ms on the tick.],
  [A player who has it], [The classic wire has no way to skip the map: everybody downloads it whole, every time.], [The header carries the stream's CRC32 and exact length; a client holding those bytes answers `map-cached 1` and receives *0 bytes*.],
  [Colour fidelity], [Exact — every stored colour round-trips.], [Within the quality's budget: at q100 within 1 step per channel on visible voxels. Geometry is exact at every quality.],
  [Downloads], [The repository would ship gigabytes of VXL.], [The maps repository ships ngmap only; a server downloads a seventh of the bytes and unpacks the VXL locally for its 0.75 profile.],
)

The measured numbers behind the table — method, per-map sizes, join costs —
are #ch("18-map-memory")[in The map in memory] and in
#repo("docs/map-memory.md").

== What it costs

Honesty about the price, since the codec is not free:

- *Colour is lossy below the top quality, and slightly lossy at it.*
  Quality is spent per cell against an error budget; at q100 the worst
  visible voxel is a step away per channel, and lower qualities accept
  visible outliers on high-contrast cells. Maps that must round-trip
  colour-exactly should not use ngmap as their archive copy — although the
  served stream at q100 is the map folder's own bytes, not a re-encode of a
  decode.
- *Encoding is work.* A fresh encode is a few hundred milliseconds to over
  a second depending on the map. The server pays it once, on a thread, at
  load — and caches the result on disk keyed by the VXL it came from
  — instead of paying it per join.
- *The format has quirks that must match bit-for-bit.* The visible-voxel
  rule (including its bottom-layer and shallow-map behaviours), the snake
  column order, the odd-x bottom-up cell walk, and JPEG tiles stored
  bottom-up and upside-down are all load-bearing for compatibility.
  Protocol documentation says it plainly: do not re-implement ngmap from a
  summary — port or link the codec, and test against real maps.
- *Hard limits.* At most 2048 x 2048 x 256, the size of a Voxlap (Voxed)
  map; coloured voxels capped at 64 million, 128 million in a map deeper than
  64. The server plays and sends every size up to that limit (a VXL
  fallback only up to 255 deep: a span's bytes are 8 bit); the 0.75 profile
  stays at 512 x 512 x 64.

== Using it

The C API (#repo("common/ngmap/ngmap.h")) is six functions:
`ngmap_encode` (VXL bytes to a stream at a quality), `ngmap_decode`
(stream to VXL bytes), `ngmap_decode_columns` (stream to per-column
callbacks), `ngmap_version` and `ngmap_repack` (between the two versions),
and `ngmap_strerror`. For looking at one map without the game,
#repo("common/ngmap/tools/ngmap_cli.c")\'s `ngmap_cli` encodes and decodes
files with the same code the server and the client run; it reads the header
of a Voxlap `.vxl`, and `decode <in> <out> voxlap` writes one. In this
repository the codec's callers are the map load and the ngmap cache in
#repo("server/Source/Server/Map.c"), the download unpack in
#repo("server/Source/Server/MapDownload.c"), and the join transfer in
#repo("server/Source/Server/Proto10/Session.c"); the client decodes with
the same codec built from `common/` (#link(u-client)[client repository]).
