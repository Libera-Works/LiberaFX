# How many places does one change touch?

The aim of foundation 2 is that one addition touches **one place**. This page asks the history which steps bring that, not the count of lines. Written on 2027-01-01 from git alone: nothing was built or run for it.

**What was counted.** All commits `feat` and `fix` since the start of batch 16 (`aff910f55c`, 2026-12-24) that touch code of a plugin written by hand: 229 commits. Generated files, tests, samples, documents and shader files do not count.
A cell says files: lines added and removed. Unreal's count holds one-line files that only include a file of Core; each new file of Core still needs one, whatever step is done, and "no plugin" below does not count it. A feature that landed as one commit for each engine counts as three commits, so features that touch all engines are more than the numbers say.

## The answer in short

- **F2 saves the most.** Of the newest 15 changes, 4 would have touched no plugin with F2 alone, and 2 more only in part. The fields for them stand in Core's frame (`GpuFrame.h` on `feat/f2-frame-values`) already.
- Today 1 of the newest 15 changes needs no code in a plugin. After F2, F5 and F6 it would be 7.
- **No step helps with most faults.** Of 114 faults, 94 (82 %) were mended in one engine only, and by their titles about 82 of these are the engine's own: when its buffers go, its cameras, its materials that still compile, its packaged game. Shared code does not take these away.
- F4, G1, G4, G5, G6, H1 and H3 would have saved a place in none of the 18 changes below. They have other reasons: fewer lines, a smaller finished game, less to read, and for some of them a few faults.

## The changes

Numbers 1 to 15 are the newest ones, in order, without a choice (left out: `9c32b82d54`, one line that repairs number 11, and two whose code in the plugins is generated: `311edd0377`, `b682278b2f`). Numbers 16 to 18 are older. They were **chosen**, because
none of the newest 15 is a new renderer or a new thing that is read back. The differences of all 18 were read, those of the largest in part.

| | Change | Core | Converter | Editor | Unreal | Unity | Godot | In the plugins | Step that makes it one place |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- | --- |
| 1 | `0ce9a67b1a` #624 births of an emitter that stands still are spread too | 14: +62 −33 | 2: +9 −8 | 7: +10 −8 | 1: +1 −1 | 1: +1 −2 | – | same rule in each | **F2**, all of it |
| 2 | `7d79fdd9c8` #625 mirrored models (fault) | – | – | – | 15: +308 −26 | – | – | engine's own | none: Unreal picks the front side once for a primitive |
| 3 | `1c874f3bcb` #626 a picture on a ribbon stands upright (fault) | 1: +4 −0 | – | – | 3: +5 −3 | – | 5: +9 −6 | same rule in each (two) | F6, a part |
| 4 | `d0c0318402` #627 scene depth without perspective (fault) | 6: +45 −20 | – | – | 5: +13 −7 | 1: +12 −6 | 2: +11 −6 | same rule in each, and a part of the engine's own | none, see "A gap" |
| 5 | `a6d2e85be9` #562 Read Particle By ID, Current Phase on the GPU | 8: +103 −12 | 9: +58 −20 | 8: +49 −20 | 3: +5 −0 | 2: +4 −1 | 3: +3 −0 | value passed on | **F2**, all of it |
| 6 | `61cce163b7` #562 Width and Tint wires of GPU ribbons | 10: +49 −25 | 8: +46 −9 | 7: +48 −1 | 5: +32 −0 | 5: +23 −3 | 3: +22 −5 | same rule in each (read, check, refuse) | **F2**, all of it |
| 7 | `84be2cb40f` #562 ages, step length and Particle ID in every Render Graph | 26: +140 −59 | 4: +43 −3 | 8: +12 −9 | 24: +80 −60 | 15: +80 −46 | 12: +30 −14 | value passed on | **F2** the GPU half; F5 and F6 the CPU half |
| 8 | `31b7b78e60` #562 one random value for a particle (fault) | 16: +27 −50 | – | 1: +1 −1 | 3: +6 −7 | 5: +6 −28 | 5: +3 −24 | same rule in each | **F5**, all but the CPU models (F6) |
| 9 | `9250f9ca22` #581 a soft library that cannot be loaded | 6: +48 −7 | – | – | 4: +38 −25 | 3: +22 −9 | – | engine's own (find the asset, warn once) | none; G2 only the text |
| 10 | `46cd440644` #581 a wrong calculation gives 0 | 40: +600 −253 | – | 6: +16 −4 | 1: +2 −0 | – | – | Core only | one place already |
| 11 | `a47caef687` #581 a wrong number of births | 44: +628 −158 | – | 10: +134 −21 | 5: +19 −11 | 2: +14 −4 | 2: +4 −5 | same rule in each (Unity and Unreal twice) | **F2**, all of it |
| 12 | `d326916bf4` #562 any number of renderers; Warmup on the GPU | 13: +211 −82 | 1: +2 −1 | 7: +6 −22 | 10: +82 −89 | 15: +171 −157 | 13: +174 −112 | same rule in each | **F2** the Warmup; F5 and F6 a part of the renderers |
| 13 | `2d34f27d50` Draw Stack far from the origin (fault) | – | – | – | – | 1: +4 −1 | – | engine's own | none |
| 14 | `be745be1f6` GPU lights and decals twice as far away (fault) | – | – | – | – | – | 2: +10 −11 | a shared rule, wrong in one engine | F6 |
| 15 | `088f60a0ae` Draw Stack with two cameras (fault) | – | – | – | – | – | 4: +11 −1 | engine's own | none |
| 16 | `1888b4dd0f` #150 GPU particles as lights (Unity, Godot) | 8: +118 −9 | – | 9: +75 −8 | 2: +8 −0 | 9: +300 −29 | 26: +530 −132 | same rule in each for the rows; the drawing is the engine's own | F3 the read-back, F6 the choice of lights |
| 17 | `59196701f4` #399 spray of water | 14: +85 −50 | – | 20: +303 −15 | 19: +193 −26 | 12: +242 −8 | 11: +100 −6 | same rule in each | F3 the counter that is read back, F7 the pass, F1 the description |
| 18 | `bd745f5739` #590 a fluid is a Field source from its first frame (fault) | 4: +17 −6 | – | 1: +1 −1 | 10: +53 −26 | 2: +10 −9 | 2: +33 −32 | same rule in each | **F2** the place, F3 the hand-over |

"Same rule in each": every plugin got the same decision, written again. "Value passed on": no decision, but a number that travels through the layers of each plugin.

**A gap.** Number 4 is saved by no step. Each plugin marks a camera without perspective with negative numbers and tests for them, and F2 leaves the rows of the scene depth to the engine. If the engine gave Core its projection for the depth picture, as it does for the
cameras of the frame, Core could write these rows. How the depth picture itself is made stays with the engine. That is a small addition to F2.

## All faults since batch 16

| Mended in | Faults | Of them a step could reach |
| --- | ---: | --- |
| One engine | 94 (Unreal 41, Unity 29, Godot 24) | about 12: F7 3, G1 3, F2 2, F6 2, G4 2 |
| Two or three engines | 20 | 17: F3 4, F6 4, F7 3, F2 2, F4 2, F5 2 |

Each fault is counted at the step that would do most for it. The 94 were sorted by title, the 20 by title and files; only some of their differences were read. So these are judgements, right to a few faults, not measurements.

## The steps, by the changes that they save

"Whole": no plugin would have been touched. "Part": fewer places. Lines are those of the runtime that go away.

| Order | Step | Whole | Part | Faults in two or three engines | Cost and lines |
| ---: | --- | --- | --- | ---: | --- |
| 1 | **F2** values of a step | 4 (1, 5, 6, 11) | 3 (7, 12, 18) | 2 | Core's part is written, not landed. Unity about 320 lines (tried); Unreal 1,000 and Godot 450 are estimates. Danger: births and times |
| 2 | **F3** read-backs | 0 | 3 (16, 17, 18) | 4 | Core's part is written, Unity's is in work and counts about 1,010 (its branch: 1,830 with the 818 of G3). Unreal 590, Godot 920 estimated |
| 3 | **F5** draw list, sprites | 0; 1 with F6 (8) | 2 (7, 12) | 2 | Not tried in a plugin. Estimates: Unreal 1,080, Unity 840, Godot 1,060. The hottest path; its trial in Unreal has a stop rule |
| 4 | **F6** the other renderers | 0 | 6 (3, 7, 8, 12, 14, 16) | 4 | Only after F5. Unity about 540 (one file tried); Unreal and Godot not estimated |
| 5 | **F7** fluids | 0 | 1 (17) | 3 | Unity about 90 (tried), so no step of its own there. Unreal 150, Godot 700 estimated |
| 6 | **F4** one compute list | 0 | 0 | 2 | Estimates: Unreal 70, Unity 410, Godot 130 |
| 7 | **F1** descriptions in place | 0 | 1 (17) | 0 | Unity about 600 (one file tried); Godot 249 so far (GPU programs and renderers tried), 1,200 estimated; Unreal 1,600 estimated. F2 needs a part of it: a system holds the description |
| 8 | **G1** playback | 0 | 0 | 0 | 3 faults of one engine. Unity 500 estimated |
| 9 | **G4** Render Targets | 0 | 0 | 0 | 2 faults of one engine. Unity about 40 (tried), Godot 900 estimated |
| 10 | **G2** messages and checks | 0 | the text of 9 | 0 | Unity 300 estimated |
| – | **G3** generated calls, Unity | 0 | 0 | 0 | Done: 818. A new call of Core needs less C# by hand, but it is still one more place |
| – | G5, G6, H1, H3, F8 | 0 | 0 | 0 | Other reasons, see above. G6 is done: 399 |
| – | H2 | 0 | 0 | 0 | Dropped in Unity: 0 lines |

## What follows

- **A last goal that can be reached:** a new value, a new rule of births or time, and a new node touch no plugin. That is F2, then F5 and F6 for what CPU particles draw.
- **What will always touch a plugin:** a new kind of thing in the engine's scene (a light, a decal), a new pass over the picture, finding an asset of the project, and the engine's own faults. "One place" is not a goal for them.
- F3 comes second for the faults, not for new features: four of the 20 shared faults were in the way back from the graphics card.
- F5 and F6 together save more than their places say, but nobody has tried them in a plugin. Their trial decides, not this table.
- The sample is eight days of one kind of work: many of the newest changes come from #562, which made GPU particles equal to CPU particles, and that favours F2. In a time of new renderers F6 and F3 would stand higher.
