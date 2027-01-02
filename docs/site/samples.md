---
title: Samples
---

# Samples

These effects come with the editor. Find one that is close to what you want, open it, and change it.

**Window → Local projects** lists them all: double-click one to open it. (With **File → Open**, they are in `Assets/Samples` beside the editor.) The note **Sample guide** in its Effect Graph says how it is made. An AI client can put a sample into your graph with [`libera_create_particle_sample`](mcp-guide.md).

Below each sample stands whether its particles run on the **CPU** or the **GPU**, and the pages that explain it. The pictures are from Godot; the other engines draw the same effects with their own light and materials.

<!-- samples:begin -->
## Fire and smoke {#fire}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![ReferenceFire](images/samples/ReferenceFire.jpg){: loading="lazy"}

ReferenceFire
{: .doc-card-title}

Flames, smoke and sparks in three layers. The effect that the page "Make a fire" builds.  
CPU · [Make a fire](first-fire.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceToonFlame](images/samples/ReferenceToonFlame.jpg){: loading="lazy"}

ReferenceToonFlame
{: .doc-card-title}

A flame with hard edges and flat colours, drawn by a Masked Procedural Material.  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceMagicFire](images/samples/ReferenceMagicFire.jpg){: loading="lazy"}

ReferenceMagicFire
{: .doc-card-title}

A campfire that follows the camera's exposure beside a magic fire that keeps its brightness: Exposure Compensation.  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceSmoke](images/samples/ReferenceSmoke.jpg){: loading="lazy"}

ReferenceSmoke
{: .doc-card-title}

Smoke that rises, grows and thins out. The base for smoke of your own.  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceExplosion](images/samples/ReferenceExplosion.jpg){: loading="lazy"}

ReferenceExplosion
{: .doc-card-title}

Flash, fireball, sparks, smoke and a burnt mark on the ground, each at its own time.  
CPU · [Draw Order](draw-order.md) · [Decal](decal-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceMuzzleFlash](images/samples/ReferenceMuzzleFlash.jpg){: loading="lazy"}

ReferenceMuzzleFlash
{: .doc-card-title}

The flash of a gun: over after a tenth of a second, with a little smoke behind it.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceLandingDust](images/samples/ReferenceLandingDust.jpg){: loading="lazy"}

ReferenceLandingDust
{: .doc-card-title}

A ring of dust that spreads over the ground when something lands.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DarkFlame](images/samples/DarkFlame.jpg){: loading="lazy"}

DarkFlame
{: .doc-card-title}

A flame of darkness. Its picture is a Procedural Texture made of Noise, Displace and a Color Ramp.  
CPU · [Draw a flame with nodes](flame-picture.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ToonFlame](images/samples/ToonFlame.jpg){: loading="lazy"}

ToonFlame
{: .doc-card-title}

The same flame as DarkFlame, painted in a few clear steps of colour.  
CPU · [Draw a flame with nodes](flame-picture.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SimpleFlame](images/samples/SimpleFlame.jpg){: loading="lazy"}

SimpleFlame
{: .doc-card-title}

A flame out of only a few nodes, to see how one picture becomes a fire.  
CPU · [Make a flame from a glow](simple-flame.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CandleFlame](images/samples/CandleFlame.jpg){: loading="lazy"}

CandleFlame
{: .doc-card-title}

The small flame of a candle. The noise in its picture flows upward and makes it flicker.  
CPU · [Make a flame from a glow](simple-flame.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FlameInWind](images/samples/FlameInWind.jpg){: loading="lazy"}

FlameInWind
{: .doc-card-title}

A flame and its smoke that a gust bends to the side: a Procedural Material reads the air of a Fluid 2D.  
CPU + GPU · [Make a flame from a glow](simple-flame.md) · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FireBreath](images/samples/FireBreath.jpg){: loading="lazy"}

FireBreath
{: .doc-card-title}

A stream of fire that burns until the game calls Finish.  
CPU · [Make a fire breath and a lightning strike](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FootstepDust](images/samples/FootstepDust.jpg){: loading="lazy"}

FootstepDust
{: .doc-card-title}

A puff of dust under a foot. An animation starts it at each step.  
CPU · [Effects in animations and cutscenes](animations-and-cutscenes.md)
{: .doc-card-desc}

</div>
</div>

## Beams and trails {#beams}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![ReferenceBeam](images/samples/ReferenceBeam.jpg){: loading="lazy"}

ReferenceBeam
{: .doc-card-title}

A beam between two moving points, with light that runs along it.  
CPU · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuSplineBeam](images/samples/CpuSplineBeam.jpg){: loading="lazy"}

CpuSplineBeam
{: .doc-card-title}

A beam that follows a spline of the game.  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceTrail](images/samples/ReferenceTrail.jpg){: loading="lazy"}

ReferenceTrail
{: .doc-card-title}

A light that flies and draws a trail, which gets thin towards its end.  
CPU · [Ribbon](ribbon-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuGlowTrails](images/samples/CpuGlowTrails.jpg){: loading="lazy"}

CpuGlowTrails
{: .doc-card-title}

Glowing trails that stay equally long at every speed: Trail Max Length.  
CPU · [Ribbon](ribbon-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuTrailLights](images/samples/CpuTrailLights.jpg){: loading="lazy"}

CpuTrailLights
{: .doc-card-title}

Flying sparks that light the ground: the Light Renderer.  
CPU · [Light](light-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ProceduralSlash](images/samples/ProceduralSlash.jpg){: loading="lazy"}

ProceduralSlash
{: .doc-card-title}

The light of one sword stroke that runs along an arc.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![LightningStrike](images/samples/LightningStrike.jpg){: loading="lazy"}

LightningStrike
{: .doc-card-title}

One realistic strike of lightning, over by itself.  
CPU · [Make a fire breath and a lightning strike](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![LightningStrikeToon](images/samples/LightningStrikeToon.jpg){: loading="lazy"}

LightningStrikeToon
{: .doc-card-title}

A painted strike of lightning, violet with a soft light.  
CPU · [Make a fire breath and a lightning strike](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![LightningStrikeInk](images/samples/LightningStrikeInk.jpg){: loading="lazy"}

LightningStrikeInk
{: .doc-card-title}

The painted strike in light blue, with a dark line around it.  
CPU · [Make a fire breath and a lightning strike](breath-and-lightning.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SwordTrail](images/samples/SwordTrail.jpg){: loading="lazy"}

SwordTrail
{: .doc-card-title}

The trail of a blade, for the two ends of a sword in an animation. Without one, only its sparks show.  
CPU · [Effects in animations and cutscenes](animations-and-cutscenes.md)
{: .doc-card-desc}

</div>
</div>

## Hits {#hits}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![HitMarkBasic](images/samples/HitMarkBasic.jpg){: loading="lazy"}

HitMarkBasic
{: .doc-card-title}

A hit in 0.2 seconds: core and light first, largest at 0.05 s, then an empty middle.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitMarkCritical](images/samples/HitMarkCritical.jpg){: loading="lazy"}

HitMarkCritical
{: .doc-card-title}

A critical hit on the same clock, with a broken ring and a long cross.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitMarkFire](images/samples/HitMarkFire.jpg){: loading="lazy"}

HitMarkFire
{: .doc-card-title}

A hit of fire with torn flames and black smoke.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitShield](images/samples/HitShield.jpg){: loading="lazy"}

HitShield
{: .doc-card-title}

A dome of hexagons. The Signal ShieldHit starts a wave of light where the shield was hit.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ElementHits](images/samples/ElementHits.jpg){: loading="lazy"}

ElementHits
{: .doc-card-title}

Hits of fire, ice and thunder out of one effect that keeps playing; the game sends one Signal for each.  
CPU · [Emit without new effects](emit-without-new-effects.md) · [Graph and Spawnable Groups](groups.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![HitFlash](images/samples/HitFlash.jpg){: loading="lazy"}

HitFlash
{: .doc-card-title}

The whole screen flashes and blurs, and its corners get dark: Post Process.  
CPU · [SDK and runtime reference](engine-integration.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![BlastField](images/samples/BlastField.jpg){: loading="lazy"}

BlastField
{: .doc-card-title}

Big and small explosions all over a field, each with a radial blur of its own size.  
CPU · [Overview](draw.md) · [SDK and runtime reference](engine-integration.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ProceduralEnergyBall](images/samples/ProceduralEnergyBall.jpg){: loading="lazy"}

ProceduralEnergyBall
{: .doc-card-title}

A ball of energy that glows only at its rim: Fresnel.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ProceduralShockwave](images/samples/ProceduralShockwave.jpg){: loading="lazy"}

ProceduralShockwave
{: .doc-card-title}

A ring that runs over the ground and fades.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DistortionShockwave](images/samples/DistortionShockwave.jpg){: loading="lazy"}

DistortionShockwave
{: .doc-card-title}

A ring of bent air: the picture behind it is distorted.  
CPU · [Render Target](render-targets.md)
{: .doc-card-desc}

</div>
</div>

## Weather and camera {#weather}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuCollideRain](images/samples/CpuCollideRain.jpg){: loading="lazy"}

CpuCollideRain
{: .doc-card-title}

Rain that hits a roof, runs down and splashes.  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherRain](images/samples/WeatherRain.jpg){: loading="lazy"}

WeatherRain
{: .doc-card-title}

Rain at night in three depths, with rings and droplets where it hits the ground and mist above it.  
CPU · [Time and determinism](time-and-determinism.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherSnow](images/samples/WeatherSnow.jpg){: loading="lazy"}

WeatherSnow
{: .doc-card-title}

Snow that sways in the wind, comes to lie on white ground and melts. The flakes in front are snow crystals, each one different.  
CPU · [Time and determinism](time-and-determinism.md) · [Overview](procedural.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SnowCrystals](images/samples/SnowCrystals.jpg){: loading="lazy"}

SnowCrystals
{: .doc-card-title}

Snow crystals that grow while they sink. The group Snow Crystal calculates nine of them at export.  
CPU · [Overview](procedural.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuSnowGlobe](images/samples/CpuSnowGlobe.jpg){: loading="lazy"}

CpuSnowGlobe
{: .doc-card-title}

A snow globe to shake: a dinosaur pops out of its present, a child is surprised, and Santa has slipped off the chimney. A Signal stirs up the snow.  
CPU · [World Field](fields.md) · [Vertex Animation](vertex-animation.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherClouds](images/samples/WeatherClouds.jpg){: loading="lazy"}

WeatherClouds
{: .doc-card-title}

Three white clouds out of three sprites. Form and light are pictures that are drawn once.  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![WeatherCloudsOpen](images/samples/WeatherCloudsOpen.jpg){: loading="lazy"}

WeatherCloudsOpen
{: .doc-card-title}

A dark cloud opens around the light behind it: a hole pushes it aside and eats it.  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CameraRainVolume](images/samples/CameraRainVolume.jpg){: loading="lazy"}

CameraRainVolume
{: .doc-card-title}

Rain in a box around the camera. Drops that leave it come in again on the other side.  
CPU · [Game I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CameraSnowFollow](images/samples/CameraSnowFollow.jpg){: loading="lazy"}

CameraSnowFollow
{: .doc-card-title}

Snow around the camera that also stays right when the camera jumps.  
CPU · [Game I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CameraDustAhead](images/samples/CameraDustAhead.jpg){: loading="lazy"}

CameraDustAhead
{: .doc-card-title}

Fine dust in front of the camera, wherever it looks.  
CPU · [Game I/O](game-io.md)
{: .doc-card-desc}

</div>
</div>

## Sparks, magic and others {#magic}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuWaterMagic](images/samples/CpuWaterMagic.jpg){: loading="lazy"}

CpuWaterMagic
{: .doc-card-title}

Water gathers, circles and bursts into drops. Metaballs melt into each other.  
CPU · [Overview](draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuToonSmoke](images/samples/CpuToonSmoke.jpg){: loading="lazy"}

CpuToonSmoke
{: .doc-card-title}

The smoke of a drawn explosion, out of lumpy models with painted tones. One setting goes from light dust to heavy smoke.  
CPU · [Overview](draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuFountain](images/samples/CpuFountain.jpg){: loading="lazy"}

CpuFountain
{: .doc-card-title}

The first sample to open: particles are born, rise, fall and fade.  
CPU · [Make a fountain](first-fountain.md) · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuRadial](images/samples/CpuRadial.jpg){: loading="lazy"}

CpuRadial
{: .doc-card-title}

One burst in all directions, and the effect ends by itself.  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceSparks](images/samples/ReferenceSparks.jpg){: loading="lazy"}

ReferenceSparks
{: .doc-card-title}

Sparks that fly up, fall and draw thin lines.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuCollideSparks](images/samples/CpuCollideSparks.jpg){: loading="lazy"}

CpuCollideSparks
{: .doc-card-title}

Sparks that bounce off a floor and a box.  
CPU · [CPU Particle](cpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![Fireworks](images/samples/Fireworks.jpg){: loading="lazy"}

Fireworks
{: .doc-card-title}

Two rockets, one after the other, and a burst where each one ends: Sequence, Delay and Spawnable Groups.  
CPU · [Fireworks sample](fireworks.md) · [Graph and Spawnable Groups](groups.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuOneByOne](images/samples/CpuOneByOne.jpg){: loading="lazy"}

CpuOneByOne
{: .doc-card-title}

Particles that move one after the other: the module One by One.  
CPU · [One after the other](one-by-one.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuDroneShowBreak](images/samples/CpuDroneShowBreak.jpg){: loading="lazy"}

CpuDroneShowBreak
{: .doc-card-title}

Lights that never die fly from shape to shape. They make way for a visitor, and those it hits fall.  
CPU · [Goal](particle-goals.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceSplash](images/samples/ReferenceSplash.jpg){: loading="lazy"}

ReferenceSplash
{: .doc-card-title}

Drops, mist and a ring of waves where something falls into water.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceAura](images/samples/ReferenceAura.jpg){: loading="lazy"}

ReferenceAura
{: .doc-card-title}

A ring at the feet and light that rises around a character.  
CPU
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![ReferenceMagicCircle](images/samples/ReferenceMagicCircle.jpg){: loading="lazy"}

ReferenceMagicCircle
{: .doc-card-title}

A magic circle that lies on the ground: rings that turn, a soft glow under them and rising motes.  
CPU · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SparkPortal](images/samples/SparkPortal.jpg){: loading="lazy"}

SparkPortal
{: .doc-card-title}

A portal made of sparks: a soft ring of fire opens, and another place is seen through it.  
CPU + GPU · [GPU Particle](gpu-particles.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectTornado](images/samples/DirectTornado.jpg){: loading="lazy"}

DirectTornado
{: .doc-card-title}

A tornado without particles: models made by Sweep that turn around each other.  
CPU · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectVine](images/samples/DirectVine.jpg){: loading="lazy"}

DirectVine
{: .doc-card-title}

A vine that grows, and leaves that open behind its tip.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectDomeBurst](images/samples/DirectDomeBurst.jpg){: loading="lazy"}

DirectDomeBurst
{: .doc-card-title}

A dome that rises from the ground and a wave around it: both models are profiles that Revolve turns.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectPetals](images/samples/DirectPetals.jpg){: loading="lazy"}

DirectPetals
{: .doc-card-title}

Flowers on a ball, all of them one model: Merge and Copy to Points.  
No particles · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SolarSystem](images/samples/SolarSystem.jpg){: loading="lazy"}

SolarSystem
{: .doc-card-title}

Planets around a sun, and a moon around a planet: Transforms with a parent.  
No particles · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
</div>

## Points, letters and cloth {#points}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuLogoMorph](images/samples/CpuLogoMorph.jpg){: loading="lazy"}

CpuLogoMorph
{: .doc-card-title}

One picture falls into particles, which form another picture.  
CPU · [Goal](particle-goals.md) · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuTextBurst](images/samples/CpuTextBurst.jpg){: loading="lazy"}

CpuTextBurst
{: .doc-card-title}

Particles gather to a word, which bursts letter by letter.  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuTextReveal](images/samples/CpuTextReveal.jpg){: loading="lazy"}

CpuTextReveal
{: .doc-card-title}

Letters stand up in turn, drift away as dust and come back.  
CPU · [One after the other](one-by-one.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointSetFireworks](images/samples/CpuPointSetFireworks.jpg){: loading="lazy"}

CpuPointSetFireworks
{: .doc-card-title}

Fireworks that open to a star: each rocket's end starts a burst.  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointSetTopology](images/samples/CpuPointSetTopology.jpg){: loading="lazy"}

CpuPointSetTopology
{: .doc-card-title}

A ball and a ring whose points are joined by lines.  
CPU · [Topology Graph](particle-topology.md) · [Overview](topology.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuScanDome](images/samples/CpuScanDome.jpg){: loading="lazy"}

CpuScanDome
{: .doc-card-title}

A dome of points and lines opens around the player, sways and goes.  
CPU · [Topology Graph](particle-topology.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectRubberBand](images/samples/DirectRubberBand.jpg){: loading="lazy"}

DirectRubberBand
{: .doc-card-title}

A band that hangs and swings, without any particle: Constrain Points.  
No particles · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuConstraintRope](images/samples/CpuConstraintRope.jpg){: loading="lazy"}

CpuConstraintRope
{: .doc-card-title}

A rope with a ball at its end that swings: the Constraint Solver.  
CPU · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuConstraintCloth](images/samples/CpuConstraintCloth.jpg){: loading="lazy"}

CpuConstraintCloth
{: .doc-card-title}

A cloth that hangs from its upper edge and waves.  
CPU · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuConstraintClothOnBall](images/samples/CpuConstraintClothOnBall.jpg){: loading="lazy"}

CpuConstraintClothOnBall
{: .doc-card-title}

A cloth that falls on a ball and lies down over it.  
CPU · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointFile](images/samples/CpuPointFile.jpg){: loading="lazy"}

CpuPointFile
{: .doc-card-title}

A shell out of the points of a PLY file.  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuButterflies](images/samples/CpuButterflies.jpg){: loading="lazy"}

CpuButterflies
{: .doc-card-title}

A swarm of butterflies that beat their wings: Vertex Animation.  
CPU · [Vertex Animation](vertex-animation.md)
{: .doc-card-desc}

</div>
</div>

## Fields {#fields}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![FieldExplosion](images/samples/FieldExplosion.jpg){: loading="lazy"}

FieldExplosion
{: .doc-card-title}

Embers are pulled in, then a growing shell throws them out. It also pushes other effects and the game's bodies.  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldNoiseSphere](images/samples/FieldNoiseSphere.jpg){: loading="lazy"}

FieldNoiseSphere
{: .doc-card-title}

Curl Noise that stirs particles inside a ball only.  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldParentExplosion](images/samples/FieldParentExplosion.jpg){: loading="lazy"}

FieldParentExplosion
{: .doc-card-title}

The explosion of the parent sweeps out the dust of its Spawnable Group.  
CPU · [Local Field](local-field.md) · [Quality and LOD](quality-lod.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldParticleVortex](images/samples/FieldParticleVortex.jpg){: loading="lazy"}

FieldParticleVortex
{: .doc-card-title}

A swarm turns, and takes along the dust near it: a Field made of particles.  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldPlasmaBall](images/samples/FieldPlasmaBall.jpg){: loading="lazy"}

FieldPlasmaBall
{: .doc-card-title}

A plasma ball whose lightning reaches for the player's hand.  
CPU · [World Field](fields.md) · [Procedural Resources](procedural-resources.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldActorSwarm](images/samples/FieldActorSwarm.jpg){: loading="lazy"}

FieldActorSwarm
{: .doc-card-title}

Three swarms: one flees from the player, one gathers, one circles.  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldSmokeSwirl](images/samples/FieldSmokeSwirl.jpg){: loading="lazy"}

FieldSmokeSwirl
{: .doc-card-title}

Toon smoke that is drawn into a swirl and blown away: four Fields, summed.  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldVortexPuff](images/samples/FieldVortexPuff.jpg){: loading="lazy"}

FieldVortexPuff
{: .doc-card-title}

A puff of smoke rolls up into a ring that flies on: a Field that simulates air.  
CPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FieldFluidCarry](images/samples/FieldFluidCarry.jpg){: loading="lazy"}

FieldFluidCarry
{: .doc-card-title}

Rising smoke carries CPU particles with it.  
CPU + GPU · [World Field](fields.md) · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuDriftHome](images/samples/CpuDriftHome.jpg){: loading="lazy"}

CpuDriftHome
{: .doc-card-title}

A swarm that is blown apart finds back into its flow.  
CPU · [Goal](particle-goals.md)
{: .doc-card-desc}

</div>
</div>

## Fluids {#fluids}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![FluidFire](images/samples/FluidFire.jpg){: loading="lazy"}

FluidFire
{: .doc-card-title}

Fire out of a Fluid 2D that burns its fuel.  
GPU · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FluidShallowWater](images/samples/FluidShallowWater.jpg){: loading="lazy"}

FluidShallowWater
{: .doc-card-title}

Waves that run around a basin: the Shallow water model.  
GPU · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![FluidSmoke](images/samples/FluidSmoke.jpg){: loading="lazy"}

FluidSmoke
{: .doc-card-title}

Smoke out of a Fluid 2D that curls and leans in a light wind of the World Field.  
GPU · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuFluidVelocity](images/samples/GpuFluidVelocity.jpg){: loading="lazy"}

GpuFluidVelocity
{: .doc-card-title}

A fluid that carries GPU particles.  
GPU · [GPU Particle](gpu-particles.md) · [Fluid](fluid.md)
{: .doc-card-desc}

</div>
</div>

## Many particles on the GPU {#gpu}

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![GpuCurl100k](images/samples/GpuCurl100k.jpg){: loading="lazy"}

GpuCurl100k
{: .doc-card-title}

100,000 particles in Curl Noise.  
GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuCurlTurbulence](images/samples/GpuCurlTurbulence.jpg){: loading="lazy"}

GpuCurlTurbulence
{: .doc-card-title}

Curl Noise whose strength changes from place to place.  
GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuFireworks](images/samples/GpuFireworks.jpg){: loading="lazy"}

GpuFireworks
{: .doc-card-title}

Willow fireworks: rockets on the GPU start the stars themselves, and each star draws a trail.  
GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuRibbonDust](images/samples/GpuRibbonDust.jpg){: loading="lazy"}

GpuRibbonDust
{: .doc-card-title}

Ribbons fly through 70,000 grains of dust, make them glow and take them along.  
CPU + GPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuRibbonSleeve](images/samples/GpuRibbonSleeve.jpg){: loading="lazy"}

GpuRibbonSleeve
{: .doc-card-title}

The same flight with thin ribbons. Each wears a sleeve of glowing dust that it pulls along and that frays behind it.  
CPU + GPU · [World Field](fields.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuPointSetBand](images/samples/GpuPointSetBand.jpg){: loading="lazy"}

GpuPointSetBand
{: .doc-card-title}

Particles that stay on a band while the band moves.  
GPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuDecalLights](images/samples/GpuDecalLights.jpg){: loading="lazy"}

GpuDecalLights
{: .doc-card-title}

Rings of light that run over the ground: a Decal Renderer on GPU particles. In Godot's Mobile renderer a floor of one mesh shows only 8 of the 40 decals.  
GPU · [Decal](decal-renderer.md)
{: .doc-card-desc}

</div>
</div>

## Samples that show one function {#function}

These are plain on purpose: each is there to show how one function works.

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

![CpuRibbonFaceCamera](images/samples/CpuRibbonFaceCamera.jpg){: loading="lazy"}

CpuRibbonFaceCamera
{: .doc-card-title}

One ring drawn as three ribbons that face a target, the camera and the ground.  
CPU · [Ribbon](ribbon-renderer.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DistortionTrailFade](images/samples/DistortionTrailFade.jpg){: loading="lazy"}

DistortionTrailFade
{: .doc-card-title}

Bent air that stays for some frames behind a moving point. The project needs a Render Target slot for it.  
No particles · [Render Target](render-targets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![SoundSignals](images/samples/SoundSignals.jpg){: loading="lazy"}

SoundSignals
{: .doc-card-title}

A fire and sparks that tell the game when to play a sound.  
CPU · [Game I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![BulletHell](images/samples/BulletHell.jpg){: loading="lazy"}

BulletHell
{: .doc-card-title}

Thousands of bullets drawn by one effect. The game sends their places.  
CPU · [Emit without new effects](emit-without-new-effects.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuMeshSurface](images/samples/CpuMeshSurface.jpg){: loading="lazy"}

CpuMeshSurface
{: .doc-card-title}

Particles that are born on the surface of a model.  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointAttributes](images/samples/CpuPointAttributes.jpg){: loading="lazy"}

CpuPointAttributes
{: .doc-card-title}

Particles take their colour and size from the point on which they are born.  
CPU · [Point Set](point-sets.md) · [Overview](attribute.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuPointNormals](images/samples/CpuPointNormals.jpg){: loading="lazy"}

CpuPointNormals
{: .doc-card-title}

Two spheres of the same shape. On one the points have another Normal, so its sparks fly round the axis and not outward.  
CPU · [Point Set](point-sets.md) · [Overview](attribute.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuCurveSweep](images/samples/CpuCurveSweep.jpg){: loading="lazy"}

CpuCurveSweep
{: .doc-card-title}

Particles that are born along a curve, one place after the other.  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectPointSetRings](images/samples/DirectPointSetRings.jpg){: loading="lazy"}

DirectPointSetRings
{: .doc-card-title}

Rings drawn from points, without any particle.  
No particles · [Direct Draw](direct-draw.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![CpuSharedChandelier](images/samples/CpuSharedChandelier.jpg){: loading="lazy"}

CpuSharedChandelier
{: .doc-card-title}

One effect lights the candles of every chandelier in the scene.  
CPU · [Point Set](point-sets.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![DirectSharedChains](images/samples/DirectSharedChains.jpg){: loading="lazy"}

DirectSharedChains
{: .doc-card-title}

One effect hangs the chain of every chandelier in the scene and lets it swing.  
No particles · [Constraint Solver](constraints.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuCollideDebris](images/samples/GpuCollideDebris.jpg){: loading="lazy"}

GpuCollideDebris
{: .doc-card-title}

Debris on the GPU that bounces off a floor and boxes.  
CPU + GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuCameraSnowFollow](images/samples/GpuCameraSnowFollow.jpg){: loading="lazy"}

GpuCameraSnowFollow
{: .doc-card-title}

The snow of CameraSnowFollow on the GPU.  
GPU · [Game I/O](game-io.md)
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

![GpuStandardModules](images/samples/GpuStandardModules.jpg){: loading="lazy"}

GpuStandardModules
{: .doc-card-title}

What the standard modules of GPU particles do, beside the same on the CPU.  
CPU + GPU · [GPU Particle](gpu-particles.md)
{: .doc-card-desc}

</div>
</div>
<!-- samples:end -->

## Next steps

- [Make a fountain](first-fountain.md) and [Make a fire](first-fire.md) build an effect step by step.
- [Particles](particle.md), [Fields](field.md) and [Draw](draw.md) explain the parts that the samples are made of.
