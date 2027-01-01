---
name: liberafx-editor-ui
description: Enforce consistent sizing, layout, inspector routing, context-menu authoring, and theme-aware styling across all LIBERA FX Avalonia editor UI views and panels.
---

# LIBERA FX Editor UI Guidelines

Apply these rules whenever creating or modifying any Avalonia view, control, inspector, or flow editor in `Editor/Views/` and `Editor/ViewModels/`.

## 1. Control Heights & Alignment

Match `Editor/Views/EditorChrome.axaml` across both XAML and C# code-behind views:

- **Inputs (`TextBox`, `ComboBox`, `NumericUpDown`)**:
  - The height is one shared value, `InputSize.Height` (`Editor/Models/Appearance/InputSize.Height.cs`; in XAML `{DynamicResource EditorInputHeight}`), and the padding another, `{DynamicResource EditorInputPadding}`, which puts the digits in the middle for the font of the settings. Never write the number. It is a `MinHeight`, never a `Height`: a larger font makes the box grow. `EditorChrome.axaml` already gives both to every `TextBox`, `ComboBox`, `NumericUpDown` and `CheckBox` (#598; test `--input-height`).
  - A number that may have a fraction takes its text from `NumberText.Show`: it always has a point (`1.0`). A whole number has none.
  - Use `NumericUpDown { ShowButtonSpinner = false }` when compact horizontal width is needed (e.g., preview time scrubbers), or replace with a compact `TextBox` when spinner buttons add unnecessary height/width.
  - Set `TextControlThemeMinWidth = 0.0` (already in `EditorChrome.axaml` / `ParameterEditorHost`) when placing multiple compact numeric fields side-by-side (e.g., `Vector2`/`Vector3`/`Vector4`) so inputs do not clip at narrow widths.
- **Buttons**:
  - Standard action buttons: `Classes.Add("editor-action")`; the class gives the height of an input. No padding above and below: it makes the button taller than the box beside it.
  - Toolbar/header icon buttons (`IconButton`): uniform `24x24`, or `InputSize.Height` beside an input (`Width`, `Height`, `MinWidth`, `MinHeight`, `Padding = new Thickness(0)`). Never mix different heights in the same header or toolbar row.
  - Use `VerticalAlignment = VerticalAlignment.Center` on every control in horizontal rows so checkboxes, buttons, and inputs share the same vertical center.

- **After a change of the height of a card, of the pins or of the layout**: `python Tools/Relayout-Samples.py` places the bundled modules and samples again; values and wires stay, and a second run writes nothing.
- **Colours**: the editor's own schemes are LiberaFX - Smoky Quartz (default), Amethyst and Moonstone (`Editor/Assets/ColorSchemes/`, names in `ThemeSettingsService`). `"controls"` in a scheme gives the inputs, buttons, graph ground and row line, and what is active, on or selected (title bar with its line, checked fill, selected row); a scheme without one of them has the look of the theme. The bright accent is for the frame of the selected card, the focus, the selected tab and the slider, never for a large area. Text has 4.5 : 1, the border of an input 3 : 1 against the panel, a card and its own ground (test `--color-schemes`). Never a fixed blue: the accent is `SystemAccentColor`; only pins, axes and data have colours of their own.

## 2. Inspector Layout & Hierarchy

- **Container class**: Always attach `Classes="editor-inspector"` (`classes.Add("editor-inspector")`) to the inspector root/scroll container so `.editor-inspector` rules from `EditorChrome.axaml` apply uniformly.
- **Property rows**:
  - Use `ParameterRow` (`Editor/Views/Controls/ParameterRow.cs`): name, input, buttons, and a quiet line below. One value is one row at every width. No label above its input, no wrapped name (#599; test `--parameter-rows`).
  - The name is cut with an ellipsis, and its tooltip has it whole. A type or a range is not part of a name: it is the `"hint"` beside `"name"` in the node JSON, with the key `<displayNameKey>.Hint`, and shows in the tooltip and to a screen reader. A unit stays in the name.
  - The parts of a vector or a range come from `NumberCell.Parts`: always one row, equally wide. When the room gets narrow, first the name column gives way, then the boxes together. `NumberCell` shows a number that does not fit with an ellipsis; the tooltip and the focused box have it whole.
  - Buttons that belong to a row are `InputSize.Height` square without gaps, and `IconButton.GlyphScale` puts the drawn lines in the middle. A button that says nothing now has the class `quiet` (seen on hover, focus, the selected row, or while `on`) or `absent` (seen only while `on`). It keeps its place.
- **Explanations** (user, 2026-12-31): a detailed description of a card, panel or field is a tooltip, not a text that always stands there. Warnings stay visible. Buttons must look like buttons: never a grey button on a surface of the same grey. The F-Curve window is the model for how tight heights and margins are (#628).
- **Bars** (#628): a bar of tools is `Border.editor-bar.tight` (`Editor/Views/EditorBars.axaml`): 28 high, its tools 24 high and at least 30 wide, a disabled tool faint without a tile, a tab 28 high. An explanation goes to the title with `Explained(text)` or to a row with `ExplainedRow(text)` (tooltip and text for a screen reader); the hint of an empty screen stays visible. Numbers of a scale come from `ScaleText`. `--editor-spacing [folder]` checks it and takes the pictures.
- **Lists**: `EditorChrome.axaml` gives every `ListBoxItem`, `ComboBoxItem`, `TreeViewItem` and menu entry one quiet padding and `EditorRowHeight` (`InputSize.RowHeight`); set no margin or padding per window (tiles say their own). A search result is a `SearchRow`: one line with mark, name, detail and kind. The name has all the width it needs and is cut in its middle, so that its end stays; the detail takes what is left and goes first; no two rows of one result look the same. All of it is in the tooltip, and `SearchRow.Describe` gives a screen reader all of it (#599; test `--list-rows`).
- **Smallest width**: `DockFactory.LeastInspectorWidth` (docked and floating) is measured for a four-part row with four buttons; `LeastDocumentWidth` keeps the graph. Raise the first when a row gets another button.
- **Top-level Name row**: Align its label/input column widths with the parameter table below (`NodeNameRow` gets the same label width, `ColumnSpacing = 8`, input height and lock button of `InputSize.Height`).
- **Sub-parameter / Category indentation**: Indent grouped sub-pins/child parameters slightly (e.g. `Margin = new Thickness(10, 0, 0, 0)`) under their category header (`Renderer`, `Discontinuity`, `If/False`, etc.).
- **Number formatting**: Truncate long floating-point displays on compact node pins with ellipsis (`...`) while keeping full precision in the resizable Inspector.

## 3. Clipping & Small-Window Resilience

- **Never put a rigid `MinHeight` on `*` canvas rows** inside a `Grid` (e.g., `FCurveCanvas` in `CurveEditorView.axaml`): when the dock/window shrinks below `MinHeight`, Avalonia pushes the canvas upward over preceding toolbar/edit rows.
- Always set `ClipToBounds="True"` on custom-drawn canvases and `RowDefinitions="*,Auto"` graph containers so child rendering never bleeds into adjacent bars or headers.
- Add `TextTrimming="CharacterEllipsis"` on catalog/outliner/list labels and `HorizontalScrollBarVisibility="Disabled"` on vertical inspector scrollers.

## 4. Interaction Model Consistency

- **Authoring via Context Menu, Editing via Inspector**:
  - Add items/stages/nodes via **right-click context menu** (on cards and flow background, inserting right below the currently selected item when applicable), and edit their properties in the **right-hand Inspector panel** (`NodePropertiesView`).
  - Specialized workspaces (`FluidWorkspaceView`, `ProceduralWorkspaceView`) should route their inspector/preview UI into the real `Inspector` pane via `ActiveGraphProvider.ActiveGpuInspector` / `ActiveGpuContainerId` when hosted in `MainViewModel`, falling back to a local column only when hosted standalone (e.g. unit tests).
- **Card Styling**:
  - Give flow/overview cards consistent padding (`12,10`–`16`), `SemiBold` title, `EffectMutedForegroundBrush` description/summary, optional state badges, hover/selected feedback (`EffectSelectionBorderBrush`), `↓` flow connectors between ordered stages, and right-click `Move Up` / `Move Down` / `Remove` (plus drag-to-reorder where ordered).
  - Avoid redundant inline delete/open buttons inside cards when selection → Inspector and right-click → Remove already cover them.

- **Areas that draw time or a curve themselves** (user, 2027-01-01): the control derives from `Views/Controls/EditorCanvas` (colours of the scheme, font and sizes of the editor; no `new Typeface`, no fixed colour) and stands in a
  `Border.editor-canvas`, which has the border, the round corners and the clip of the other areas. Its ruler and its column of names lie on `EffectSurfaceBrush`. Strong colour is for what is chosen and for the playhead (`CurveSelected`); a bar is quiet, with the same
  border as the frame (`TextControlBorderBrush`; `EffectBorderBrush` is not seen on the dark schemes). Docked: margin 8,4. A time axis leaves `Room` at both ends, so that a key at time 0 is whole.
  A Signal is a diamond in `GraphSignal`, a key of a curve is round in `CurveKey`.
- **3D pictures drawn by the editor itself** (model, curve, point preview) project with `Views/Controls/EffectOrbit`, and with nothing of their own: effect space is left-handed, so a projection written by habit shows everything mirrored. They look along +Z (right is on the right, text can be read); only the picture of a model file starts at the front. What is near follows a drag.

## 5. Theme & Localization Compliance

- **Never cache theme brushes in constructors** (`DrawStackView`, `LayerFlowView`, `LocalFieldView`, `FluidWorkspaceView`). Always resolve via `DynamicResource` / `GetResourceObservable(...)` or `ThemeBrush(...)` on render/refresh so Dark/Light/scheme switches update immediately.
- Never hardcode error colors (`OrangeRed`) or magic font sizes (`11`); use theme resources (`EffectErrorBrush`, `EditorCaptionFontSize`, `EditorBodyFontSize`).
- A text that code hands to the user comes from those files too: `LocalizationService.Shared.Get(key, args…)`, or `HostTexts.Get(key, english, args…)` in code that the command line shares. That includes the description of a step in the history. `Tools/Test-UntranslatedTexts.py` refuses an English sentence in such a place; its few exceptions carry a reason.
- Keep `Editor/Assets/Translations/*.en.json` and `*.ja.json` in sync for every visible label, badge, tooltip, and stage description. A Japanese label is Japanese only, and one English text has one Japanese text (user, 2026-12-24, #426): the words are in `docs/design/terminology.md` §7. The seven domain names (Particle, Attribute, Field, Topology, Constraint, Procedural, Renderer) are English on the Japanese screen too (user, 2026-12-25, #460): this replaces "トポロジー" and "プロシージャルマテリアル" of #426. A renamed label keeps its old Japanese name in `Editor/Assets/Translations/former-words.json`, so that the search still finds it; `--translation-words` checks it, and `Tests/Fixtures/Translations/translation-words.json` lists the words with several meanings.
