# Installing the engine plugin from the editor (#365)

**File → Install into an Engine Project…** puts the plugin into a project of Unreal, Unity or Godot, or updates it. Code: `Editor/Services/EnginePlugins`,
`Editor/Views/Windows/InstallPluginWindow.cs`. Test: `--engine-plugins` (made-up projects, no engine).

## By hand, before this

| Step | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| 1 | close the project in Unreal | close the project in Unity | close the project in Godot |
| 2 | find the release of the editor's version, and the file for the project's Unreal version | the same, one file | the same, one file |
| 3 | unpack it, and delete the old `Plugins/LiberaRuntimeForUnreal` | unpack it over the old package, keep the `.meta` files that Unity made, delete what the new version does not have | unpack it over the old folder, keep the `.uid` files that Godot made, delete what the new version does not have |
| 4 | copy `LiberaRuntimeForUnreal` to `Plugins` | copy `works.libera.liberafx` to `Packages` | copy `liberafx` to `addons` |
| 5 | open the project; without the prebuilt file, compile | open the project | open the project; the first time, turn the plugin on in Project Settings |
| From the sources | run `Install-LiberaRuntimeForUnreal.py --link` | build two libraries, copy `Plugins/Unity` without its tests, and put each library with its `.meta` into its folder | build two libraries with `godot-cpp`, and copy 30 named files and folders |

## The same for the three engines

1. The user chooses the folder of the project. The editor sees which engine it is, which version of it, and what is installed.
2. The plugin comes from one of these places:
   - **An editor of a release** downloads the file of its own version from the release page, after the click, and compares it with the checksum that the page gives. A file that
     the user has downloaded works too.
   - **An editor built from source** uses its own checkout: a link for Unreal, which compiles the sources anyway; a copy for Unity and Godot, because their folders in the
     checkout hold tests and C++ sources too, and the libraries are built elsewhere. `Tools/Packaging/copy-ready.json` says what belongs into the copy; the packaging of a release reads the same file.
3. The window lists each file that is new, replaced or removed. Nothing is written before **Install** or **Update**.
4. At the end it says what must be opened or turned on in the engine.

## What is never done

- **No file of the user is replaced without the question.** `.libera-install-manifest.json` in the plugin folder has the hash of each file that was installed. A file that is not any more as it
  was written is the user's. In a folder without this list (copied by hand) each file that differs is. They are marked, and replaced only after a tick; then they move to
  `.libera-plugin-backup-<time>` in the project. Files that no installation wrote, as those that the engine makes, stay.
- **Nothing is written while the project is open.** Unity holds `Temp/UnityLockfile` and Unreal its log file; Godot has the name of the project in the title of its window. This is seen on Windows only, so the window
  always asks to close the project first.
- **Nothing is written through a link**, and nothing outside of the plugin folder except the backup. Godot's setting that turns the plugin on is the user's file, so the window says it instead.
- When the folder changes between the list and the click, it stops before the first file. When it is stopped halfway, the next time completes it.

`Plugins/Unreal/Install-LiberaRuntimeForUnreal.py` stays for the command line and for the source package, which has no editor. Both write the same list, so one can update what the other installed.

## Decided

- The editor does not contain the plugins: the prebuilt Unreal plugin has 320 MB for each Unreal version, more than the editor itself.
- Not done: finding projects by itself, several projects at once, building the native libraries for Unity and Godot from the sources (the window shows the two commands), an MCP tool.
