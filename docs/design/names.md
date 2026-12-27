# Names as numbers (#593)

While an effect runs, nothing needs to compare or copy the text of a name. A name is a **number**: `NameId` in
`Core/include/liberafx/engine/Math/LbNameId.h`, the 64-bit FNV-1a hash of its exact UTF-8 bytes. 0 is "no name". Upper and lower
case are different names. `Editor/Models/Graph/NameId.cs` is the twin for the converter; both tests have the same known answers.

- **The number is not saved.** A package has the texts, and the numbers are calculated when it is loaded. So the hash can change
  without a new format.
- **The text stays** for the log, the errors and the user interface.
- **Two names with one number.** It is very unlikely, but it can happen, and the tests have two real pairs. The Game I/O port names of one
  program must have different numbers: the converter refuses the effect and names both, and Core refuses the program
  (`validGameIoMetadata`, `InvalidBinary`).
- **One calculation.** `hashText`, `hashBytes` and `hashByte` are the only FNV-1a 64 of Core. The key of a draw (`drawKey`), the identity of a program for the
  debugger, the shared particle programs and the digest of the math library use them, with the values that they had before. Not the same: the seeds
  (`seedOfName`, 32 bits, frozen) and the hashes that mix whole words.

Not built yet: numbers that the game can keep for its own calls, and numbers for names that several effects share (Point Sets, targets, tags).
