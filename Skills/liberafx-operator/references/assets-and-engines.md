# Assets and engine materials

Select an explicit connected engine peer using `libera_preview_clients`. Asset tools depend on the engine's advertised
capabilities; not every engine offers asset search.

- Browse with `libera_asset_folders` and `libera_assets_search`, then read `libera_asset_details` before choosing a
  mesh, texture or material. `libera_asset_thumbnail` returns a small preview only when needed.
- `libera_asset_metadata_search` / `libera_asset_metadata_set` keep LIBERA-only descriptions, tags and sprite atlas
  layouts (columns, rows, FPS). They never edit engine assets. Use them to choose textures by meaning (for example a
  flame or hitmark) instead of guessing from filenames.
- Do not guess asset paths or treat an absolute filesystem path as a portable asset identity. A binding that works in
  a saved scene may not exist in live Preview.
- Prefer `libera_render_create_model` (Engine Model wired to a new Direct Draw) and `libera_render_create_sprite`
  (Direct Draw sprite with atlas playback); `libera_render_assign_asset` changes the asset on an existing draw node
  and keeps compatible material links.
- Dynamic material pins come from the material's actual parameters. After an assignment, re-read the graph for current
  pin IDs. Scalar and vector values can be driven by wires; texture properties are resources, not numeric pins. Do not
  write internal material-schema JSON by hand. To give a texture property a texture, wire an **Engine Texture** node
  into its pin.
- **Engine assets are per engine.** An effect has target engines (`libera_target_engines`; all engines by default).
  Each asset slot holds one asset per target engine, set from that engine while it is connected:
  `libera_render_assign_asset` records the asset for the engine it came from. With Unreal and Godot both connected,
  assign once from each. An asset can't be set for an engine that isn't connected. Export VFX writes
  `Name.<engine>.lfxp` per target engine and stops, naming the engine and node, when a used asset is missing for one;
  set it or remove that engine from the targets. Engines are JSON definition files (built-in Unreal, Unity, Godot).
- **Each engine's space is in its definition** (#204): `libera_target_engines` lists every engine's `coordinates`
  (axes, unitsPerMetre, up, rightHanded). A game with its own space (Z up, other units) changes the basis on the
  component or player in the engine, not in the effect. A mesh basis warning in the editor log means an adapter or a
  game disagrees with its definition.
