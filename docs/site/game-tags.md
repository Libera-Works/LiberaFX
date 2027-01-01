---
title: Game tags and time
---

[Home](index.md) · [Game I/O](game-io.md) · [SDK and runtime reference](engine-integration.md)

# Game tags and time

> **Audience:** Effect Artists (the Game Tags card) & Game Programmers (acting on effects by tag, choosing the time source).

Games sort their effects by their own rules: effects of a battle, effects of the field map, effects shown during a cutscene. When the battle ends, its effects must go; during a cutscene some effects keep running and others wait. Game tags let you do this without writing your own effect manager: tag the effects, then hide, freeze, show, stop or find every effect that has a tag.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Game tags are not effect tags

An effect has two kinds of tags, and they never mix:

- **Effect tags** (on Fields and World Fields) are the effect designer's own rules inside the effect space. See [Fields](fields.md).
- **Game tags** are the team's game rules. They never take part in Fields, and effect tags never answer a game-tag operation.

## Tagging an effect

- **On the asset:** select the effect root and type tags in the **Game Tags** card, separated by commas or new lines, for example `Battle.Enemy, Cutscene.Keep`. A tag is free text: there is no list to pick from. Copy the names from your project's wiki; a game tag may be an enum, a hashed string or a Gameplay Tag on the game's side.
- **When the effect starts playing:** give more tags on the component or node (Unity: **Game Tags** on `LiberaFxEffect`; Unreal: **Game Tags** on the Libera Effect component; Godot: `game_tags` on `LiberaFxEffect`).

The effect's tags are both sets together. Up to 64 tags, each 1 to 255 bytes; a duplicate counts once. Tags the game never asks for are simply ignored.

**Hierarchy:** a query tag `Battle` matches `Battle` and `Battle.Enemy`, but `Battle.Enemy` does not match `Battle`.

## Acting on effects by tag

A query names tags and matches an effect that has **any** of them (or **all** of them, when asked). It can also list tags to **exclude**. No tags matches every playing effect. A paused effect matches too: Hide and Show change its picture at once, and it stays paused. If it gets a Stop Signal, it acts on it when it resumes.

| Operation | What happens |
|---|---|
| Hide | The effect draws nothing. Its simulation goes on, so it is right when shown again. |
| Hide and freeze | Hidden, and its effect time stands still. |
| Show | Undoes both. |
| Stop (Signal name) | See below. |
| Find | Returns the matching effects, for your own decisions. |

### Stop with a Signal name

Stop takes an optional Signal name:

- **Empty name:** the effect stops at once, and its resources (GPU buffers too) are released.
- **A name the effect has an input Signal for:** the effect gets that Signal once and ends itself the way its designer chose (a fade-out, a last burst). Stopping it again with the same name does nothing; stopping it with an empty name stops it at once.
- **A name the effect does not listen to:** it stops at once.

So a designer who does not care can leave the Signal out, and the game's Stop still works.

### Calling it

**Unity (C#)**

```csharp
LiberaFxGameTags.Hide(new[] { "Battle" });
LiberaFxGameTags.HideAndFreeze(new[] { "Battle.Enemy" });
LiberaFxGameTags.Show(new[] { "Battle" });
var result = LiberaFxGameTags.Stop(new[] { "Battle" }, "BattleEnd"); // matched, killed, signalled
var effects = LiberaFxGameTags.Find(new[] { "Field" }, matchAll: false, exclude: new[] { "Field.Keep" });
```

**Unreal Engine (Blueprint or C++):** `ULiberaGameTagsLibrary` — `HideEffectsByGameTags`, `HideAndFreezeEffectsByGameTags`, `ShowEffectsByGameTags`, `StopEffectsByGameTags` (returns Matched, Killed, Signalled) and `FindEffectsByGameTags`, each with Tags, Match All and Exclude.

**Godot (GDScript)**

```gdscript
LiberaGameTags.hide(["Battle"])
LiberaGameTags.hide_and_freeze(["Battle.Enemy"])
LiberaGameTags.show(["Battle"])
var result := LiberaGameTags.stop(["Battle"], "BattleEnd") # {matched, killed, signalled}
var players := LiberaGameTags.find(["Field"], false, ["Field.Keep"])
```

**Custom engines (C ABI):** `libera_spawnable_host_pool_acquire_with_options` takes the creation tags; `libera_effect_world_apply_game_tags` and `libera_effect_world_find_by_game_tags` act on the instances a shared effect world advanced; `libera_spawnable_host_matches_game_tags` and `libera_spawnable_host_apply_game_tag_operation` work on one instance (see `GameIo.h`).

## Time while paused

LIBERA FX advances each effect by the time its engine gives it. Which time that is, is a setting on the component or node, in each engine's own words:

| Engine | Setting | Effect |
|---|---|---|
| Unity | **Use Unscaled Time** | Off: `Time.deltaTime` (stands still while `Time.timeScale` is 0). On: `Time.unscaledDeltaTime` (keeps playing while the game is paused). |
| Godot | the node's **Process Mode**, plus **Ignore Time Scale** | Process Mode decides whether the effect runs while the tree is paused (Pausable / When Paused / Always). Ignore Time Scale advances by real time instead of the delta `Engine.time_scale` scales. |
| Unreal Engine | **Tick Even When Paused** (Component Tick), plus **Use Real Time** | Off: the game delta (Global Time Dilation × the owner's Custom Time Dilation). Use Real Time: the world's real delta, and the effect keeps running while the game is paused. It may change while the effect plays; in C++ use `SetUseRealTime`. With it off, Tick Even When Paused keeps the effect running on the game delta. |

A paused effect keeps drawing its last picture. The shared effect world always runs, so a paused effect and a running one can share it.

## Editor and MCP

- The Game Tags card is on the effect root's inspector; a change is one undo step and is saved in the `.lfxproj`.
- MCP: `libera_game_tags` reads the tags, or sets them (an empty string clears them). See [MCP guide](mcp-guide.md).
