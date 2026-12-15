# Godot editor live preview (#237)

Goal: Godot live preview is as easy as Unreal's: enable the plugin, press one button, see the effect in the
Godot editor's 3D viewport without running the game, with the same live features.

## 1. How the other engines connect today

| | Unreal | Unity | Godot before #237 |
|---|---|---|---|
| Find the editor | Named-pipe discovery: `\\.\pipe\LiberaFX.Preview.<pid>`, request `liberafx_preview_connection\n`, reply = invitation JSON line. The server must be the same Windows user and `LiberaFx.exe` | Paste the invitation (Tools ▸ LiberaFx ▸ Preview ▸ Connect) | Paste invitation **and** the PEM certificate into the dock |
| Trust | Pin the SHA-256 fingerprint during the TLS handshake | Same (SslStream callback) | `TLSOptions.client(trusted PEM)`: Godot's WebSocketPeer cannot pin a fingerprint, so it needs the certificate itself, then checks its SHA-256 against the invitation |
| One button | "Connect to Libera", "Connect on startup", a picker when several editors run, "Paste Connection" as the advanced path | No | No |
| Where it draws | Its own preview tab (preview scene) | Its own preview window | A small SubViewport in the bottom dock, or a player the user placed in a running game |

## 2. Discovery for Godot

- The editor's discovery pipe answers a second request, `liberafx_preview_certificate\n`, with the public
  certificate PEM. The invitation itself stays exactly 6 fields (Core's parser, Unreal and Unity are unchanged).
  The certificate is public; the token stays only in the invitation, behind the same-user pipe.
- The pipe server reads one request line (at most 64 bytes, ending in `\n`) and answers the matching one; anything
  else gets no answer, as before.
- The GDExtension gets `LiberaPreviewDiscovery` (C++, Windows): enumerate `\\.\pipe\LiberaFX.Preview.*`, check the
  server process (same user, `LiberaFx.exe`; a test override pipe name is accepted like Unreal's
  `-LiberaPreviewDiscoveryPipe=`), ask for the invitation and the certificate, validate the invitation with Core's
  parser and check that the certificate's SHA-256 equals the invitation fingerprint before returning it.
  Other platforms return no candidates; the manual paste path stays.
- Discovery runs on a worker thread so the editor never blocks (2 s limit per pipe, as Unreal).

## 3. Running in the editor viewport

- The plugin (`plugin.cfg` → `liberafx_editor_plugin.gd`, `@tool`) owns the preview. Nothing is added to the
  edited scene: the preview root is an **internal** child (`INTERNAL_MODE_BACK`, no owner) of the first 3D editor
  viewport (`EditorInterface.get_editor_viewport_3d(0)`), so it is never saved, never shown in the Scene dock and
  survives scene tab switches.
- That SubViewport renders the edited scene's world, so the effect shows among the scene's objects, and
  `get_viewport().get_camera_3d()` inside it is the **editor camera**: every camera input LIBERA reads (Current
  Camera, sort, LOD views, scene depth, render views) follows the editor camera with no new code.
- `liberafx_live_preview.gd` becomes `@tool` so its `_process` (socket poll and the package tick) runs in the
  editor. It changes nothing in a game.
- The plugin keeps the editor redrawing while a preview plays (the 3D viewport is redrawn on change; the player's
  instance updates mark it changed).

### Placement

- "World origin" (default) or "Selected node": the preview root follows the global transform of the Node3D
  selected when the option is chosen (it keeps following it; choosing again re-picks). Matches Unreal's preview
  actor at the origin plus Godot's natural "put it here" workflow.

## 4. Feature parity

The package path already carries: program edits, timeline (seek, play, pause, catch-up), Send, quality tier,
preview motion, engine resource requests (#97 `assets`, `resourceIdentity`), resync. They run unchanged because
the same `liberafx_live_preview.gd` / `liberafx_package_preview.gd` drive the player. #146 adds
`preview_lod_distance` inside `liberafx_package_preview.gd` on its own branch; #237 does not edit that file, so the
two merge cleanly.

Statistics: the Godot dock shows the player's statistics overlay, as before.

## 5. The old paths

- **In-game preview** (`connect_package_local` from a running scene): **keep**. It is the only way to preview on
  a running game build and in a game's own lighting and gameplay, and the smokes use it. The editor viewport is
  the default and the docs lead with it.
- **Dock SubViewport preview**: **removed**. The editor viewport replaces it; one place to look.
- **Manual paste** (invitation + certificate): kept under "Advanced", as Unreal's "Paste Connection", for other
  platforms and for a remote editor.

## 6. Tests

- .NET `--preview-discovery` (or the existing pipe test): the certificate request returns the PEM; the invitation
  request is unchanged; a bad request gets nothing.
- Godot editor smoke (driven by `--godot-editor-preview <godot> <dll>`): the driver starts a PreviewHost and a
  discovery pipe with a test name, stages a project with the plugin enabled, starts the Godot **editor** (window,
  `--editor`) with the override pipe name. The plugin's test hook presses Connect, waits for the package, checks
  that the preview root is internal under the editor viewport, that the camera the player sees is the editor
  camera, and that the effect draws in the editor viewport (pixels differ from the empty viewport), then writes a
  result file and quits.
- `--godot-package-preview` keeps checking the in-game path.
