---
title: Your first tour of the editor
---

# Your first tour of the editor

Open a sample and follow the steps below to learn which window does what. You do not need to write code or JSON.
Then try [Build your first fountain](first-fountain.md).

## 1. Open a sample and save your own copy

1. Choose **File → Open**.
2. Open `Assets/Samples/CpuFountain.lfxproj` from the editor distribution.
3. Choose **File → Save As** and save a copy in your own working folder.
4. The document opens on its root cards. On the **Effect Graph** card, select **Edit Graph**.

**Check:** the breadcrumb reads `CpuFountain.lfxproj › Effect Graph` and the graph contains a node named `Fountain`.
If the file is missing, use an updated Preview that includes this sample.

## 2. Select something in the graph

![The CpuFountain Effect Graph in the centre, with the Inspector at right and the Timeline below](images/editor/workspace-en.png)

This is an example workspace layout; the graph contents depend on the sample you open.

1. Click `Fountain` once.
2. Look for its selection outline.
3. Compare its title with the type label at the bottom. Renaming a node changes the title;
   the type label still tells you that it is a **CPU Particle**.

Pan and zoom gestures are configurable. If moving around feels unfamiliar, check the graph controls under
**Edit → Settings** rather than assuming a particular mouse button.

## 3. Change a value in an Inspector

An Inspector is the settings sheet for the selected item.

1. Open an Inspector from **Window → Inspectors**.
2. Select `Fountain` and find **Particle capacity**.
3. Change `4096` to `2048`, then press Enter or click another field.
4. Choose **Edit → Undo** to restore the value.

**Check:** the setting changes and Undo restores it. Check the visual difference in the engine preview.
If a field cannot be edited, check the Inspector's pinned selection, node/parameter locks and incoming connections.
A connected field gets its value from the other node.

## 4. Enter a particle node and return

1. Double-click `Fountain`.
2. Find the **Emission**, **Spawn**, **Update** and **Topology** cards, followed by the renderer cards.
3. On Spawn, choose **Edit Graph**.
4. Look at the breadcrumbs above the graph to see your current location.
5. Select the `Fountain` breadcrumb to return to its Flow, **Effect Graph** to return to the Effect Graph, and the document name to return to the root cards.

Emission decides how many particles are born. Spawn sets up new particles. Update moves living particles. The renderers control their appearance.

## 5. Find and connect nodes

1. Open **Window → Node List**.
2. Search for `CPU` or `Velocity`. Node names and categories can also be found
   by their English names, regardless of the display language.
3. Drag a node into the graph.
4. Click its star to add a frequently used node to favourites.

**Edit → Search anything**, normally `Ctrl+P`, also searches commands and assets.
Drag from one round pin to a compatible pin to connect them. You can start at either end: from an output to an input, or from an input to an output. Alt+click a pin to remove its wires.
Orange Signal connections determine when operations run; value connections provide numbers, colours and other data.
An operation that sets a particle attribute needs a Signal connection as well as its values.

## 6. Browse content

Content lists reusable resources; the Node List lists graph-building tools.

1. Choose **View → Content**.
2. Select **Project and local resources**.
3. Choose **Local folder**, then use the folder button to select `Assets/Samples`.
4. Click Refresh and select `CpuFountain`.
5. Inspect its graph on the right and choose **Open effect document**.

Selecting an image previews the image. Selecting a group lets you insert it into the current graph.
For engine assets, select a connected editor in **Connected engine assets**, search, select an asset,
then explicitly assign it to the intended target. Seeing an asset in the list does not assign it.

Engine results use pages of 32; physical folders use pages of 128. The selected
asset takes priority. Thumbnails also load for rows currently visible in the
engine list, and follow the viewport when you scroll. Offscreen rows wait;
one list thumbnail is fetched at a time and up to 64 images are cached per browser.

To limit an Unreal connection to a content folder, expand **Engine content scope**,
click **Load folders**, select `/Game` and choose **Open selected folder**.
Continue to the folder you want, then choose **Use this folder**. Its descendants
are included; **All folders** clears the restriction. You can also use the folder
button beside an asset search to select the current asset's parent folder.
The engine applies this scope before counting and paging results; tags are optional.
Registered engine projects remember the choice locally under their project ID.
Unregistered connections keep it for the current session. This browses engine
metadata and thumbnails; it does not copy content files into the effect project.
Folder browsing requires the matching updated Unreal adapter.

## 7. Play and inspect the result

1. Open **Window → Timeline**.
2. In the transport bar at the bottom, set **Preview range** to `0`–`600` and **FPS** to `60` for a ten-second range.
3. Open the connected game engine's preview window.
4. Play, pause and move the playhead.
5. Set **Speed ×** to `0.25` to inspect timing slowly; `1` restores normal speed.

A moving playhead does not by itself show rendered particles. Complete the
[engine connection steps](production-workflow.md) to see the result.

## 8. Find the next tool

| Task | Window | First action |
| --- | --- | --- |
| Undo the last edit | Edit → Undo | Undo; use Redo to reapply. |
| Return to an older state | History | Select an entry. Click a compressed block to reveal its entries. |
| Find a node by name | Outliner | Select it from the list and inspect its hierarchy. |
| Animate a value over time | F-Curve | Select a curve and move its keys. |
| Choose a colour | Inspector colour field | Open its colour swatch and change colour/opacity. |
| Inspect generated textures or shapes | Procedural Flow | Select a stage and adjust its local preview. |
| Investigate a missing result | Debug (engine connection), Log | Check the connection and the latest message. Check the Owner Matrix wiring if the effect stays at the world origin. |
| Investigate slow work | Native preview profiler | Compare operations with the measurements. |
| Find where an asset is used | Content → Asset usage and references | Select a resource and inspect its uses. |
| Personalise the editor | Settings | Change appearance, language or shortcuts. |

See the [window reference](editor-reference.md) for individual panels.
Continue with [Build your first fountain](first-fountain.md) to edit Emission, Spawn and Update yourself.
