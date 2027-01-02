# Preview pictures (#354)

An AI that builds an effect through MCP has to see it. `libera_preview_pictures` asks a connected engine for pictures of
the open effect at given times and returns them as one contact sheet. Before this, MCP could read counters and states, and
photograph the graph, but not the effect.

## What was there

| Part | Why it is not enough |
|---|---|
| `libera_preview_playback` | Moves the shared timeline; nothing comes back but the frame number |
| `libera_render_status`, `gpu_runtime_status` | States and counts, no picture |
| `libera_asset_thumbnail` | A picture of an asset, up to 256 px; its request and reply travel over the preview connection |
| Captures of the engine tests (#279) | Only in a test run |
| Live Game | Sends an effect to a running game; the game's camera and scene decide what is seen |

The request and reply of the asset browser fit: a `Scene` frame with a request id to the engine, a JSON text back. So this is
**one new request type on the existing path**, no new frame kind, no C entry and no change of the package format.

## The contract

An engine that can do it says `previewPictures` in the capabilities of its hello.

Request:

```json
{"type": "preview_pictures", "requestId": "<guid>", "times": [0, 0.05, 0.1], "size": 256, "seed": 1,
 "background": [0.35, 0.35, 0.35], "camera": [0, 0, -10], "target": [0, 0, 0]}
```

- `times`: 1 to 16 seconds after the start, rising, each a whole number of steps of 1/60 s, at most 30. The editor rounds what the
  caller asks to that step, so that the same effect takes the same steps whatever times are asked for.
- `size`: the edge of each square picture, 64 to 512 pixels. The field of view is 45 degrees.
- `seed`: the instance seed. It wins over the effect's Use Seed, as a seed set on a placed effect does.
- `background`: sRGB, 0 to 1.
- `camera`, `target`: effect space (metres, X right, Y up, Z forward). Up is Y, or Z for a view straight along Y.

Reply:

```json
{"type": "preview_pictures_result", "requestId": "<guid>", "operation": "pictures", "programSequence": 12,
 "mime": "image/jpeg", "size": 256, "images": ["<base64>"], "ended": [false], "error": null}
```

- `programSequence` is the package that was drawn. The editor refuses pictures of an older one, so an edit is never judged by
  the picture of what was there before it.
- `ended[i]`: the effect had finished at that time. An empty picture then has a reason.
- `error` is a text for the caller: nothing received yet, the effect does not compile, another request is still running, the
  pictures do not fit into one message (1 MiB).

What the engine does, the same in each:

1. A player of its own, in a world of its own that holds only the background, one directional light and a little ambient light.
   The preview the user is looking at, its timeline and the open scene are not touched. No tone curve, no bloom: the picture
   shows what the effect gives.
2. The package, bindings and quality tier of the live preview. Not its motion, and no signals sent by hand.
3. It plays once up to the last time without keeping anything, so that shaders are compiled, and once more for the pictures.
4. Steps of exactly 1/60 s.

The editor puts the time above each picture and makes the sheet. `compare` puts the pictures of the previous call above the
new ones when size, times, seed, background and camera are the same, so one sheet shows before and after.

## A sequence of pictures (#400)

For a fluid written as pictures (`fluid-images.md`) the same request has a second form. An engine that can do it says
`previewPictureSequence` in its hello.

```json
{"type": "preview_pictures", "requestId": "<guid>", "format": "rgb16f", "package": "<base64 of zlib>", "packageBytes": 81234,
 "steps": [0, 2, 4], "width": 256, "height": 256, "seed": 1,
 "view": {"center": [0.5, 0.5, 0.5], "forward": [0, 0, 1], "up": [0, 1, 0], "width": 1, "height": 1, "depth": 1}}
```

- `package`: the effect to draw comes with the request. The one on show stays. Together at most 1 MiB.
- `steps`: whole steps of 1/60 s from the start, rising, up to 4,200. There is no limit on their number.
- `view`: a box in effect space, seen without perspective. The camera stands in front of it.

Each picture is drawn twice, before black and before white. It comes as one or more messages, in order, each with some of its rows:

```json
{"type": "preview_pictures_part", "requestId": "<guid>", "operation": "pictureSequence", "index": 0, "row": 0, "rows": 213,
 "black": "<base64 of zlib>", "white": "<base64 of zlib>"}
```

- Three half floats for each pixel, linear light, not cut at 1. The editor takes the light from the black picture and the cover from
  the difference, so an engine needs no rule for the alpha of its target.
- The last message is a `preview_pictures_result` with `operation` `pictureSequence`, the number of `pictures`, and `error`.
- `{"type": "preview_pictures_cancel", "requestId": "<guid>"}` stops the engine. No result follows. The editor sends it after a cancel,
  after a broken message, and when nothing has come for 90 seconds.
- The engine waits while the connection is full, so a slow editor never loses a picture.

## Engines

The single sheet (#354) is drawn by Godot only (`liberafx_preview_pictures.gd`); with another engine the tool says that the connected
engine cannot do it. The sequence (#400) has the same contract in all three:

| | Godot | Unity | Unreal |
|---|---|---|---|
| Who draws | `liberafx_preview_pictures.gd` | `LiberaFxPreviewPictures.cs` | `LiberaPreviewPictures.cpp` |
| The scene | a viewport with its own world | a preview scene with its own light settings | a preview scene |
| Linear light | a half float target | a half float target; a project in Gamma colour space is refused | the end of the post-process chain with a fixed exposure and no tone curve |
| White behind the effect | the background colour | the background colour | a white wall behind the box. A picture of the wall alone says what light 1 is |
| Light from all around | 0.3 | 0.3 | none: Unreal does not tell a sky light to the fluid, which then uses its own value |

Unity gets the package as its preview does: behind the bindings of the project's assets (`LFXU`).

## Limits

- Lit materials are seen in the light of step 1, not in the light of the user's scene.
- An effect that needs something from the game (a target, a spline, a World Field of another effect) is drawn without it.
- Two runs are the same picture on the same machine and engine; between GPUs the last bit of a colour may differ.
