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

## 2. Inspector Layout & Hierarchy

- **Container class**: Always attach `Classes="editor-inspector"` (`classes.Add("editor-inspector")`) to the inspector root/scroll container so `.editor-inspector` rules from `EditorChrome.axaml` apply uniformly.
- **Property rows**:
  - Use a `Grid` (`ColumnDefinitions = "120,*"` or `"124,*,Auto"`, `ColumnSpacing = 8`–`14`) with `HorizontalAlignment = Stretch` on the editor control—never a horizontal `StackPanel` with arbitrary `MinWidth`, which causes jagged right edges.
  - Label `TextBlock`: `VerticalAlignment = VerticalAlignment.Center`, `TextTrimming = TextTrimming.CharacterEllipsis`.
- **Top-level Name row**: Align its label/input column widths with the parameter table below (`124,*,Auto`, `ColumnSpacing = 14`, input height and lock button of `InputSize.Height`).
- **Sub-parameter / Category indentation**: Indent grouped sub-pins/child parameters slightly (e.g. `Margin = new Thickness(10, 0, 0, 0)`) under their category header (`Renderer`, `Discontinuity`, `If/False`, etc.).
- **Number formatting**: Truncate long floating-point displays on compact node pins with ellipsis (`...`) while keeping full precision in the resizable Inspector.

## 3. Clipping & Small-Window Resilience

- **Never put a rigid `MinHeight` on `*` canvas rows** inside a `Grid` (e.g., `FCurveCanvas` in `CurveEditorView.axaml`): when the dock/window shrinks below `MinHeight`, Avalonia pushes the canvas upward over preceding toolbar/edit rows.
- Always set `ClipToBounds="True"` on custom-drawn canvases and `RowDefinitions="*,Auto"` graph containers so child rendering never bleeds into adjacent bars or headers.
- Add `TextTrimming="CharacterEllipsis"` on catalog/outliner/list labels and `HorizontalScrollBarVisibility="Disabled"` on vertical inspector scrollers.

## 4. Interaction Model Consistency

- **Authoring via Context Menu, Editing via Inspector**:
  - Add items/stages/nodes via **right-click context menu** (on cards and flow background, inserting right below the currently selected item when applicable), and edit their properties in the **right-hand Inspector panel** (`NodePropertiesView`).
  - Specialized workspaces (`GpuWorkspaceView`, `ProceduralWorkspaceView`) should route their inspector/preview UI into the real `Inspector` pane via `ActiveGraphProvider.ActiveGpuInspector` / `ActiveGpuContainerId` when hosted in `MainViewModel`, falling back to a local column only when hosted standalone (e.g. unit tests).
- **Card Styling**:
  - Give flow/overview cards consistent padding (`12,10`–`16`), `SemiBold` title, `EffectMutedForegroundBrush` description/summary, optional state badges, hover/selected feedback (`EffectSelectionBorderBrush`), `↓` flow connectors between ordered stages, and right-click `Move Up` / `Move Down` / `Remove` (plus drag-to-reorder where ordered).
  - Avoid redundant inline delete/open buttons inside cards when selection → Inspector and right-click → Remove already cover them.

- **3D pictures drawn by the editor itself** (model, curve, point preview) project with `Views/Controls/EffectOrbit`, and with nothing of their own: effect space is left-handed, so a projection written by habit shows everything mirrored. They look along +Z (right is on the right, text can be read); only the picture of a model file starts at the front. What is near follows a drag.

## 5. Theme & Localization Compliance

- **Never cache theme brushes in constructors** (`DrawStackView`, `LayerFlowView`, `LocalFieldView`, `GpuWorkspaceView`). Always resolve via `DynamicResource` / `GetResourceObservable(...)` or `ThemeBrush(...)` on render/refresh so Dark/Light/scheme switches update immediately.
- Never hardcode error colors (`OrangeRed`) or magic font sizes (`11`); use theme resources (`EffectErrorBrush`, `EditorCaptionFontSize`, `EditorBodyFontSize`).
- Keep `Editor/Assets/Translations/*.en.json` and `*.ja.json` in sync for every visible label, badge, tooltip, and stage description. A Japanese label is Japanese only, and one English text has one Japanese text (user, 2026-12-24, #426): the words are in `docs/design/terminology.md` §7. The seven domain names (Particle, Attribute, Field, Topology, Constraint, Procedural, Renderer) are English on the Japanese screen too (user, 2026-12-25, #460): this replaces "トポロジー" and "プロシージャルマテリアル" of #426. A renamed label keeps its old Japanese name in `Editor/Assets/Translations/former-words.json`, so that the search still finds it; `--translation-words` checks it, and `Tests/Fixtures/Translations/translation-words.json` lists the words with several meanings.
