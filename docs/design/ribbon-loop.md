# Ribbon loop: closed strips (#186)

A ribbon strip can be **closed**: a ring whose last point joins its first. Closure is a property of a topology strip,
and the Ribbon renderer's **Loop** setting closes every strip it draws on top of that.

## Meaning (Core)

- A strip is drawn closed when its own flag is set (`LIBERA_RIBBON_STRIP_CLOSED`) **or** the renderer's Loop is on.
- Only strips of three or more distinct points close. Fewer are drawn open. A last point that repeats the first is the
  join, not a segment of its own.
- A closed strip of *n* distinct points has *n* segments: one more than the open strip. Its vertices are *n* + 1 rings
  per plane; the last ring (the seam) repeats the first ring exactly (place, side, colour) and only its U differs.
- Tangents wrap: the first point's neighbours are the last and the second point. Width, colour, facing and twist are
  continuous across the join.
- U runs over the loop length (the open length plus the closing segment): Stretch 0..1 once round; Tile and 3-Slice use
  the loop length as the strip length.
- The topology's tail taper (Width / Opacity at the tail) runs along the open strip on CPU and GPU, because the CPU
  topology applies it before the renderer's Loop is known.
- In a ribbon Render Graph, Age / Life count the closing segment: the last point's Age is the closing length, the
  first point's is the loop length.
- A ring that the Filter (or the 4096-point strip limit) splits becomes open runs. Subdivisions on a ring also smooth
  the closing segment (Catmull-Rom neighbours wrap).

## Strip flag API

- C ABI (`LbRibbonDraw.h`): `LIBERA_RIBBON_STRIP_CLOSED`; `libera_ribbon_generate_strip` (one strip with flags),
  `libera_ribbon_tangents_strip`, `libera_ribbon_topology_strip_flags` (each strip's flags of the last update),
  `libera_ribbon_topology_generate_strips` (renderer flags ORed onto every strip).
- C++ inside Core: a topology rule adds a ring with `liberafx::ribbon_topology::addStyledStrip(topology, points, origin,
  LIBERA_RIBBON_STRIP_CLOSED)`, listing each point once; `LiberaRibbonTopology::flags` runs parallel to `starts`.
- Package: the ribbon definition's `loop` (CPU, Direct) and the GPU topology draw's `loop` (`LIBERA_GPU_TOPOLOGY_LOOP`
  for engines that read the payload through the C ABI). Absent means off; the format version stays 1.

## GPU

- GpuTopology's Build takes the Loop as bit 8 of its `Planes` constant (the 128-byte push block is full). A ring gets a
  seam point (the first point again, U at the loop length) and bit 31 on the strip's first index (third vector `.z`);
  `.w` is the seam's index. The point capacity grows by `points / 3 + 1`.
- Draw, Surface and Render mask bit 31 (`LiberaTopologyStripFirst`) and wrap the Catmull-Rom neighbours over the seam
  (`LiberaTopologyStripBefore` / `After`). Render evaluates the seam as the first point and copies the first point's
  final values (including the packed Normal) onto it, so the join cannot twist.
- `Core/tests/Renderer/Ribbon/RibbonLoopTests.cpp` runs the Build kernel through the C++ shim against the CPU generator (points,
  seam, segments and U in Stretch, Tile and 3-Slice).

## Engines

Engines carry only the flag: they copy `loop` from the payload, set `Planes | 256` on the Build and Args dispatches and
size the point buffers with the larger capacity. CPU ribbons need nothing in the engines: the shared ribbon adapter
reads `loop` from the description.
