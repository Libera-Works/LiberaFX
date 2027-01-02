# Lines that show why a particle moves (#510)

Somebody stands in front of an effect that looks wrong, and asks:

| Question | Lines that answer it | State |
| --- | --- | --- |
| Where does it want to go, and how fast? | **Speed**: a line from the particle along its Velocity, as long as its way in the next 0.1 s. No line: Velocity is 0, something else moves it (a goal, a Position that is set). | built |
| Why does it stop, slide or jump here? Is the wall where I think it is? | **Collision shapes**: the outline of every Collide Plane, Sphere and Box, in the space of its particles. A particle stops its Radius before the line. | built |
| Who pushes it? | **Forces**: the change of Velocity in the last step. It needs the Velocity of the step before, which a particle does not keep: another value for each particle, only in the preview. | open |
| Why does the cloth hang like this, which link broke? | **Links** of a Constraint. They are a topology already, so a ribbon along it is the whole work. | open |
| In which order does the ribbon go? | The points of a topology, by number. | open |

What is drawn without this: **Debug Text** and **Debug Model** show a matrix that the author wires to them, in Unreal and Unity (not in
Godot). The preview *measures* the box of GPU draws and warns, but draws nothing. The Point Set window shows points in the editor, not in
the playing effect. Nobody draws lines, and nothing shows what a particle does.

## How

**The lines are cards.** `PreviewLineCards` (`Converter/Cpu/PreviewLineCards.cs`) adds them to the copy of the graph that is compiled for
the preview, before the step that sends a Particle card to the CPU or the GPU. Behind it nothing knows that they are lines:

- Speed is a Sprite Renderer in the particle's own card: **Facing** along the Velocity, Size from its length. So it is one rule for CPU and
  GPU particles and for all engines, Godot too, and for GPU particles the GPU does it where the particles are: no read-back.
- A shape is a Direct Draw with one ribbon through a Ribbon Point List, placed with the Draw Matrix of the Particle card.

*Why not a list of lines in Core that each plugin draws* (the first idea of the issue): each engine would need a new way to draw, GPU
particles a read-back or a second way, and Godot all of it. The price of cards: if the sprites or ribbons of an engine are broken, so are
the lines. An engine's own debug lines are the tool for that case.

**Who pays.** The switches are off at every start, are not saved and are in no project. `VfxCompileOptions.Lines` is set by the live
preview alone; an export, the converter and a live game transfer have none, so a package for a game has the same bytes as before. Switched on, a
system has one more draw, and about 1,024 lines at its full capacity: above that the Seed picks the same few particles in every frame,
and the others have a size of 0.

**What cannot be drawn.** The place of a shape can be a number, a value card or a pin of the Particle card. When the stage calculates it, each
particle can have another shape; then there is none to draw, and the Debug panel names the card. The same for a Normal on a wire. Collide
Scene Depth and Collide Field have no shape of their own. The old form of a GPU particle, a program without cards, has no lines.

A place on a wire from outside is a number that the editor sends to the engine without a compile, with lines too: the matrix of the outline
reads the same card. Numbers inside a Particle card always compile, so the outline moves with the shape.

The particles themselves play as without lines: the added cards read them and write nothing. `--preview-lines` holds the rules.
