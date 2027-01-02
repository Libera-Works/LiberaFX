# Models

- Procedural Model, Texture and Material need no imported assets. An **Engine Model** or engine material needs a
  connected engine ([assets-and-engines](assets-and-engines.md)).
- A Procedural Model is a graph (`childGraph`): Shape and modifier nodes (`Geometry*`), **Merge** (`GeometryMerge`,
  inputs `geometry1` to `geometry8`) and **Copy to Points** (`GeometryCopyToPoints`, inputs `geometry` and `points`),
  wired into `GeometryResult`. Limits: 64 nodes that reach the result; 65,536 vertices, or 16,384 when a value is
  driven while playing or a Twist, Wave or Noise has a `speed` (Twist: degrees per second) (copies multiply them).
  Sample `DirectPetals`; docs procedural-resources. Copy to Points can also take its points from a Point Set of the
  Attribute Graph: `pointsFrom` = `pointSet` and `pointSet` = its name, without a `points` wire. Only a Procedural
  Model, an engine mesh without a skeleton or a spline; the points are read once, and the model draws nothing until
  they are there.
- **Sweep** (`GeometrySweep`) starts a branch like a Shape: `path` `line`, `circle`, `helix`, or `pointSet` with
  `pointSet` = the name of a spline Point Set (a Procedural Spline is read once, sample `DirectVine`; an Engine Spline
  is followed while the game moves it, at most 16,384 vertices; a beam of light is a ribbon instead, sample
  `CpuSplineBeam`); `section` `round` or `strip`; `radiusCurve` and `twistCurve` are lists of keys
  (`{"time":0,"value":1,"interpolation":"linear"}`, time 0 to 1) that multiply `radius` and `twist`. `radius`,
  `twist`, `start` and `end` can be pins. Sample `DirectTornado`.
- **Revolve** (`GeometryRevolve`) starts a branch too and turns a profile round the up axis: `path` `upright`
  (`height`; `radiusOrHeight` × `radiusCurve` is the distance from the axis), `flat` (`innerRadius` to `outerRadius`;
  they are the height, which can be negative) or `pointSet` (a spline; a factor, use 1). `segments` go along the
  profile and `sides` (3 to 128) round the axis; `sweepDegrees` below 360 is a slice, `flipped` turns the faces.
  `radiusOrHeight`, `twist`, `start` and `end` can be pins. Sample `DirectDomeBurst`.
- **Fill** (`GeometryFill`) starts a branch too and makes a flat surface inside closed lines: `pointSet`, a
  Procedural Spline, a Text with `points` `curves`, or several lines from a Join Lines node ([point-sets.md](point-sets.md)); an
  Engine Spline is refused. `holes` `byDirection` (an inner line that runs the other way is a hole) or `everyInnerLine`;
  `precision` in metres; `innerPoints` with `distance` for a surface that bends. A `GeometrySolidify` after it gives thickness.
  Letters of a Text are filled one by one: UV1 is the place in the letter, and the faces carry `Letter`, `Line`, `LetterPlace`
  and `LetterCenter`. For particles from the faces make the model a Point Set and emit from its `surface`.
- **Geometry Part** (`GeometryPart`) selects a part, and every modifier after it changes only that part, up to the next Part,
  a Merge, a Copy to Points or a Keep Part: `by` `box` (`center`, `size`), `direction` (`direction`, `angle`), `uv`, `every`
  (`first`, `run` out of `every` triangles) or `everything` (ends the part); `rest` takes the others. **Geometry Keep Part**
  (`GeometryKeepPart`) removes what is not in the part. Array, Subdivide, Solidify and a Mirror with its original are refused on a part.
- The shape `RoundedBox` is a box with round edges: `tubeRadius` 0 to 0.5 of its shortest side, `segmentsU` on the flat part,
  `segmentsV` on half an edge.
- A model that moves by itself (#351: a flag, a breaking box): add a **Vertex Animation** node, wire it to the Model
  input of a CPU Model Renderer or a Direct Draw and call `libera_vertex_animation` (nodeId, file). It reads an
  animated .glb (parts, bones, morph targets) and plays by itself; `start: random` gives each particle its own beat.
  To drive it, wire 0..1 to `animation` on the Render Output of that renderer. Colour it with a Procedural Material.
  Sample CpuButterflies.
