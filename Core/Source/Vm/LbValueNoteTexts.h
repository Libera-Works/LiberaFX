#pragma once
// #581 What an effect tells about a value that it plays on without. The key is the text's name in the editor
// (PlayNote.<key>), which shows it in its own language; the game's log has the English text.
#include "liberafx/engine/Vm/LbValueNotes.h"
#include <cmath>

namespace liberafx::value_notes {
inline constexpr ValueNoteText kLbRate{"Rate",
    "The number of particles per second was below 0 or not a number. The effect plays on with 0."};
inline constexpr ValueNoteText kLbBurst{"Burst",
    "The number of particles of a burst was no whole number from 0 on, or too large. The effect plays on: it is rounded down, 0 "
    "when it was below 0, and never more than there is room for."};
inline constexpr ValueNoteText kLbTotal{"Total",
    "The number of all births so far, wired into Emission, went back or was no whole number. The effect plays on: it is rounded "
    "down, and births count on from the new number."};
inline constexpr ValueNoteText kLbSize{"Size", "The size of a particle was below 0. The effect plays on with 0."};
inline constexpr ValueNoteText kLbLifetime{"Lifetime",
    "The lifetime of a particle was below 0. The effect plays on with 0, so the particle ends at once."};
inline constexpr ValueNoteText kLbAge{"Age", "The age of a particle was below 0. The effect plays on with 0."};
inline constexpr ValueNoteText kLbShape{"Shape",
    "The size of a shape that particles start in was below 0. The effect plays on with 0."};
inline constexpr ValueNoteText kLbNeighbours{"Neighbours",
    "A search for neighbours had a radius of 0 or less, or a limit that is no whole number from 1 on. The effect plays on: the "
    "limit is rounded down, and without a radius or a limit nobody is found."};
inline constexpr ValueNoteText kLbCrowdedField{"CrowdedField",
    "A World Field has too many ribbon segments close to a particle. The effect plays on: that Field does nothing there."};
inline constexpr ValueNoteText kLbStream{"Stream",
    "The Stream of a Point Set node was not from 0 to 1000. The effect plays on with the nearest one."};
inline constexpr ValueNoteText kLbSweep{"Sweep",
    "The time of a sweep along a curve was 0 or less. The effect plays on at the start of the curve."};
inline constexpr ValueNoteText kLbLocation{"Location",
    "A node read a Location that is no place in a Point Set. The effect plays on with 0."};
inline constexpr ValueNoteText kLbPoints{"Points",
    "The points of a Point Set, or the lines between them, were too far away or at no place at all. The effect plays on with the "
    "ones of the step before."};
inline constexpr ValueNoteText kLbLoop{"Loop",
    "The time, length or number of a loop was below 0, the number was no whole number, or the length of an endless loop was 0. The effect plays on: the number is "
    "rounded down, and what was below 0 is 0. A loop without an end whose length is 0, or too near to it to count, stands still "
    "at 0."};
inline constexpr ValueNoteText kLbLifeTime{"GroupLife",
    "The Life Time of a group was below 0 or not a number. The effect plays on with 0, so the group ends at once."};
inline constexpr ValueNoteText kLbDelay{"Delay", "The time of a Delay was below 0 or not a number. The effect plays on with 0."};
inline constexpr ValueNoteText kLbDivide{"Divide", "A node divided by 0. The effect plays on with 0."};
inline constexpr ValueNoteText kLbNotFinite{"NotFinite",
    "The result of a node was too large, or no number at all. The effect plays on, with 0 where the value is used."};
inline constexpr ValueNoteText kLbNotAllowed{"NotAllowed",
    "A node got a number that it has no result for, such as the square root of a number below 0. The effect plays on with 0."};
inline constexpr ValueNoteText kLbWhole{"Whole",
    "A whole number was too large (they go from -2,147,483,648 to 2,147,483,647). The effect plays on with the nearest one."};
inline constexpr ValueNoteText kLbFieldNumber{"FieldNumber",
    "A number of a Field was not in the range that it can have. The effect plays on with the nearest one."};
inline constexpr ValueNoteText kLbRotation{"Rotation",
    "A rotation had only zeros, which is no direction. The effect plays on without that rotation."};
inline constexpr ValueNoteText kLbSeed{"Seed",
    "A Seed, a Sample Index or a limit of whole numbers was no whole number in its range. The effect plays on with the nearest one."};
inline constexpr ValueNoteText kLbEndless{"Endless",
    "Signals start each other without end here, or too many nodes in one step. The effect plays on, but what was left of them "
    "in that step is lost."};

// What a CPU system can give an id. More is dropped and counted where the particles are born (#109).
inline constexpr double kLbMostBirths = 4294967295.0;
// A number of births that an author can wire: rounded down, and 0 when it is below 0 or no number. Whether it was wrong.
inline auto wholeCount(double& count) noexcept -> bool
{
    if (count >= 0 && count <= kLbMostBirths && std::floor(count) == count) return false;
    count = !std::isfinite(count) || count < 0 ? 0.0 : std::floor(count < kLbMostBirths ? count : kLbMostBirths);
    return true;
}
}
