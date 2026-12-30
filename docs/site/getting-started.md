---
title: Install and start
---

# Install and start

Go from a download to your first editable effect. Explore graphs before connecting
an engine; set up an engine preview when you want to see particle rendering.

![LIBERA FX workflow: install editor, open .lfxproj, live preview, export .lfxp](images/diagrams/getting-started-workflow.png)

<span id="install-the-editor"></span>

## 1. Install the editor

Download your OS package from [GitHub Releases](https://github.com/Libera-Works/LiberaFX/releases).
Choose the editor and SDKs from the **same release**. Read the [release notes](release-notes.md)
when updating an existing project.

| Platform | Open the editor |
| --- | --- |
| Windows x64 | Install the MSI and open **LIBERA FX** from Start, or extract the whole portable ZIP and open its top-level `LiberaFx.exe`. Keep `Editor` and `Converter` together. The MSI also registers `.lfxproj` files with their own icon, so double-clicking one opens it in LIBERA FX; uninstalling removes the association. The portable ZIP does not register file types. |
| macOS, Apple Silicon | Extract the ZIP and open the `.app`. The Preview app is unsigned and not notarized. Once macOS has seen the app, `.lfxproj` files open in it with their own icon. |
| Linux x64 | Extract the tarball and run `Editor/LiberaFx` in a desktop environment with standard system graphics libraries. |

For supported platforms (phones and the web are not supported yet) and engine SDK setup, see [SDK installation](engine-integration.md#platforms).

## 2. Open a sample and save a copy

1. Choose **Window → Local projects**. It lists all samples of the editor. Type `CpuFountain` in the search box and double-click the sample.
   (With **File → Open**, the samples are in the folder `Assets/Samples` beside the editor.)
2. Choose **File → Save As** and save a copy in your working folder.
3. The document opens on its root cards (**Attribute Graph**, **World Graph**, **Effect Graph**,
   **Local Graph** and **Draw**). On the **Effect Graph** card, choose **Edit Graph**.
4. Select a node to show its values in an Inspector. Use [the workspace tour](workspace-tour.md)
   to locate panels, connect pins and return from child graphs.

Keep the `.lfxproj`: it is the editable project. An exported `.lfxp` is the package
loaded by the game, not the file to use for further graph editing.

The page [Samples](samples.md) shows all of them with pictures.

![A new document in LIBERA FX, open on its root cards: Attribute Graph, World Graph, Effect Graph, and Local Graph](images/editor/new-document-en.png)

### The first node in a new project

Choose **File → New**. The new document opens on its root cards; on the **Effect Graph** card,
choose **Edit Graph**. The Effect Graph starts with one **On Start** node.
It sends a Signal from `Then` once when the effect starts.
If you delete it, use **Ctrl+Z** immediately or search for **On Start** in the node list and add it again.
Reconnect `Then` after recreating it. Only one direct On Start is supported per scope.
See [On Start](node-reference.md#node-onstart) for its role inside a Spawnable too.

## 3. Choose a preview route

Follow [Connect and deliver](production-workflow.md) for your engine:

| Engine | Start with |
| --- | --- |
| Unreal Engine | The dedicated **LIBERA FX Preview** window and **Connect to Libera**. |
| Unity | The **LIBERA FX Preview** window and **Connect to LIBERA FX**. |
| Godot | The **LIBERA FX** bottom panel and **Connect to LIBERA FX**; the effect plays in the editor's 3D viewport. |

A connection badge means the editors can communicate. Confirm the image and movement
in the engine viewport too. Textures, meshes and materials need their engine bindings.

An effect does not follow the actor that plays it unless the graph says so: an unconnected
**Emitter Matrix** or **Draw Matrix** is the world origin. Most bundled samples wire an
**Owner Matrix** node for you; in your own graphs, connect **Owner Matrix** to the particle's
**Emitter Matrix** (or to the **Draw Matrix** of a fluid or Direct Draw).

<span id="read-the-sample-graph"></span>
<span id="watch-the-sample-in-unreal"></span>

## 4. Make your first change

Continue with [Make a fountain](first-fountain.md). It shows where to change emission,
velocity, gravity, size and lifetime, and what each change should look like.
Then read [Fireworks](fireworks.md) to follow delayed Signals and child lifetimes.
If nothing appears, start with [Troubleshooting](troubleshooting.md).
