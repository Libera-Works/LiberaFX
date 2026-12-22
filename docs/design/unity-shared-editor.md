# Unity verifications that share an editor

Most Unity verifications are short, and each one started its own editor: about 6 s for a check of 1 to 3 s. The ones that only need Edit mode now
share an editor, up to 8 at a time. This note says what that may hide, and how it does not.

## Which ones

An entry of `Plugins/Unity/Editor/Tests/verifications.json` with `"group": true`. It must

- do all its work inside its method. Play mode, `EditorApplication.update`, `delayCall` and `SessionState` need the editor's loop or a new domain.
- end with `LiberaVerification.End(code)` as its last act, never with `EditorApplication.Exit`. Started alone, `End` is that exit. In a group it writes the
  code down, and the first code counts. An entry with `"quit": true` ends by returning.
- not be `freshProject`, `after`, `driver` or `timed`.

`Tools/Test-UnityGroups.py` (suite `docs-links`) checks this in the sources.

## One editor

`run-unity-verifications.py` starts `LiberaVerification.RunGroup` with a file that lists the members in order. For each member the editor sets its variables,
opens an empty scene, runs the method, and writes one line with the result. Statics, loaded assets and native state stay as the last one left them,
so that a leak can make a later member red.

Settings of the whole editor are looked at after each member: `Time.captureDeltaTime` and the other times, the frame rate, vertical sync, the render
pipeline, the quality tier and the switches of the CPU sprites. One that is not as before makes that member itself red ("left Time.captureDeltaTime at 0.0167 (it
was 0)") and is put back. So a verification that plays in fixed steps through `Time.captureDeltaTime` has to reset it.

- Each member has its own result, its own time limit, its own images, its part of the editor's log (`logs/<Class.Method>.log`) and the text files it wrote.
- The whole log is `logs/_group-<n>.log`, the order `logs/_group-<n>.order.json`.
- The order and the groups change with every run. The output prints them with the seed: `--group-seed N` gives them again.

## A red group

One red member, a crash, a hang or a bad end of the editor makes the group red. Then each member runs again alone:

| In the group | Alone | Result |
|---|---|---|
| red | red | a plain failure, with the log of the run alone |
| red | green | FAIL, "depends on state: red in one editor after A, B, green alone" |
| green | red | FAIL, "depends on state: red alone, green in one editor after A, B" |
| not reached (the editor ended before) | green or red | what the run alone says |

"Depends on state" is a real fault, in the test or in the package: something is left behind, or needed, that nobody states. A test that fails now and then
can get the same text; the rerun tells them apart.

The failure is named with the way to run it again: `A>B>C` is C after A and B in one editor, `>C` is C in its own. `--methods "A>B>C"` and
`Select-Tests --tests "unity:A>B>C"` take such names. The local CI uses them for its unchanged rerun and for the search, so a leak is not
mistaken for a failure that comes and goes.

## Each one alone

`--each-alone`, or `LIBERAFX_UNITY_GROUPS=off` for a whole `Select-Tests` run, starts an editor for each. The final run before `main` uses it: a
verification that is green only thanks to its neighbours is found there at the latest.
