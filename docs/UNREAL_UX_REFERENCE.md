# Unreal Engine Editor UX: What Works and How to Use It in Your Engine

This report covers the **editor UX outside Blueprints**: shortcuts, viewport interaction, panels, workflow loops, and the architecture underneath them. Each section explains **why** the feature works and **how to build it** in a custom engine.

---

## 1. The Core Idea: Why UE's Editor Feels Good

Most of UE's UX quality comes from a few principles applied the same way everywhere:

| Principle | What it means in practice |
|---|---|
| **Consistency** | The same gestures and shortcuts work in every viewport: level, mesh, material preview, and animation. Learn them once and you can use them everywhere. |
| **Everything is a command** | Every action is a named command that can be rebound, searched, and shown in a menu. Shortcuts are just bindings to commands. |
| **Reflection-driven UI** | The Details panel is generated from code metadata. When you add a property, the UI appears automatically. |
| **Everything is undoable** | Every edit is a transaction. Users experiment freely because Ctrl+Z always works. |
| **Search everywhere** | Every panel has a filter box: Outliner, Details, Content Browser, menus, shortcuts, and console. |
| **Fast iteration loop** | You can edit, press Play, eject, tweak, and continue without leaving the editor. |
| **Context over modality** | Right-click menus offer actions for whatever is under the cursor. There are very few blocking modal dialogs. |

> [!IMPORTANT]
> The shortcuts themselves are less important than the **systems** behind them: the command registry, transactions, and reflection. Build those first. The polish is much easier to add afterwards.

---

## 2. Viewport Navigation (The Biggest Contributor to "Feel")

UE supports **three navigation styles at once**, so users coming from games, Maya, or other DCC tools all feel at home.

### 2.1 Fly mode (game-style)
| Input | Action |
|---|---|
| **Hold RMB + WASD** | Fly forward, left, back, right |
| **RMB + Q / E** | Move down / up |
| **RMB + Z / C** | Zoom FOV out / in (temporary) |
| **RMB + Mouse Wheel** | Change camera speed while flying ⭐ |
| **Viewport camera speed widget** | Speed setting from 1 to 8, plus a scalar |

⭐ Changing speed with the wheel while flying is one of the most loved UE features. Users can move between fine detail work and crossing a whole level without opening a menu.

### 2.2 Maya-style (Alt modifiers)
| Input | Action |
|---|---|
| **Alt + LMB** | Orbit around the pivot or selection |
| **Alt + RMB** | Dolly (zoom) |
| **Alt + MMB** | Pan (track) |
| **F** | Frame or focus the selected object |

### 2.3 Default mouse-only
| Input | Action |
|---|---|
| **LMB drag** | Move forward/back and yaw |
| **RMB drag** | Look around |
| **MMB drag** | Pan |
| **LMB + RMB drag** | Move up/down |

### Implementation notes
- Write the camera controller as a **state machine** whose state comes from the held button and modifier, for example `Idle → Flying (RMB) → Orbiting (Alt+LMB)`.
- **Lock and hide the cursor** while RMB is held, and restore it to its original position on release. UE does this, and it matters a lot.
- **Animate** focus (F) with a short ease over about 0.2s rather than snapping. This keeps the user spatially oriented.
- Accelerate movement smoothly and keep speed **per viewport, saved between sessions**.
- Orbit around the **selection center**, or around what is under the cursor if nothing is selected.

---

## 3. Transform and Manipulation Shortcuts

| Shortcut | Action | Why it's good |
|---|---|---|
| **W / E / R** | Translate / Rotate / Scale gizmo | Your left hand stays on the keyboard and your right hand on the mouse |
| **Space** | Cycle gizmo modes | One key does it all |
| **Ctrl + `** | Toggle World/Local space | Fast access to a frequently needed toggle |
| **Alt + drag gizmo** | **Duplicate** and move ⭐ | The fastest way to lay out repeated objects |
| **Shift + drag gizmo** | Camera follows the moved object | Long moves without losing sight of the object |
| **End** | Snap the object to the floor below ⭐ | Placing objects becomes trivial |
| **V (hold)** | Vertex snapping | Precise alignment with no extra UI |
| **Ctrl + D** | Duplicate in place (Ctrl+W in UE4) | |
| **Alt + MMB drag on gizmo** | Temporarily move the pivot | Rotate around any point |
| **G** | Game View (hides editor icons and gizmos) | Preview what the player sees |
| **H / Ctrl+H** | Hide selected / unhide all | Declutter quickly |
| **Ctrl + G** | Group selected | |
| **Delete** | Delete (undoable) | |

### Snapping toolbar (in the viewport's top-right corner)
UE puts **grid snap, rotation snap, and scale snap** as toggle-plus-value widgets directly on the viewport:
- Click the icon to toggle snapping.
- Click the number to pick a value from a list (1, 5, 10, 50, 100…).
- Use `[` and `]` to decrease or increase the grid size.

> [!TIP]
> Put frequently tweaked settings **on the viewport itself**, not in a preferences dialog. A setting that is three clicks away tends not to get used.

### Gizmo UX details people notice
- The **axis highlights on hover** before you click.
- **Plane handles** (the squares between axes) let you move on two axes at once.
- The gizmo **keeps a constant screen size** whatever the zoom level.
- A **delta readout** appears while dragging (for example "X: 120.0").
- Typing a number while dragging, as in Blender, is something UE *lacks*. Adding it would be a step beyond UE.

---

## 4. Navigation and Workflow Shortcuts

| Shortcut | Action |
|---|---|
| **Ctrl + 0–9** | Set a camera bookmark |
| **0–9** | Jump to that bookmark |
| **Alt + G / H / J / K** | Perspective / Front / Top / Side views |
| **Alt + 2 / 3 / 4 …** | View modes (Wireframe, Unlit, Lit, etc.) |
| **F11** | Immersive (fullscreen) viewport |
| **Ctrl + Space** | Toggle the Content Drawer (UE5) ⭐ |
| **Ctrl + B** | Find the selected object's asset in the Content Browser ⭐ |
| **Ctrl + E** | Edit the asset of the selected actor |
| **Ctrl + P** | Quick asset picker (fuzzy search to open) |
| **`** (backtick) | Command console with autocomplete |
| **Ctrl + S / Ctrl + Shift + S** | Save level / Save all |
| **Ctrl + Z / Ctrl + Y** | Undo / Redo, backed by a browsable **Undo History** window |

### Play-In-Editor (PIE): the iteration loop
| Shortcut | Action |
|---|---|
| **Alt + P** | Play in Editor |
| **Alt + S** | Simulate (run physics and logic without possessing the player) |
| **F8** | **Eject** from the player to a free camera, or possess again ⭐ |
| **Shift + F1** | Release mouse capture |
| **Esc** | Stop |
| **Ctrl + Alt + F11** | Live Coding (recompile C++ while running) |

⭐ **Eject (F8)** is very useful for debugging. You can pause gameplay mentally, fly around, select live objects, and inspect their state in the Details panel.

---

## 5. Panel-by-Panel UI/UX Analysis

### 5.1 Details Panel (Property Inspector): the most important panel
Things UE does well:
1. **Automatically generated from reflection.** `UPROPERTY(EditAnywhere, Category="Movement", meta=(ClampMin=0, UIMax=1000))` produces a categorized, clamped slider.
2. **Drag-to-scrub numeric fields.** Click and drag a number to change it, hold Shift for fine control, or click to type.
3. **Reset to default.** A small ↺ arrow appears **only on modified properties**, which also shows what changed at a glance.
4. **"Show Only Modified Properties"** filter.
5. **Search filter** that matches property names *and* category names.
6. **Multi-selection editing.** Shared values show normally and different values show *"Multiple Values"*. Editing applies to all selected objects.
7. **Copy/Paste on any property** through right-click, including whole structs.
8. **Lock icon** that pins the panel to the current object while you select others.
9. **Favorites (★).** Pin properties you use often to the top.
10. **Conditional properties** (`EditCondition`, `EditConditionHides`). Irrelevant properties are greyed out or hidden.
11. **Collapsible categories** whose collapsed state is remembered.
12. **Asset references** shown as a thumbnail with a searchable dropdown, plus a "browse to" (🔍) and "use selected" (←) button.
13. **Rich tooltips** taken from code comments. Hold Ctrl+Alt to get extended docs.
14. **Vector fields** show X/Y/Z color-coded red, green, and blue.

### 5.2 World Outliner (Scene Hierarchy)
- An **eye icon** toggles visibility per object or folder, and a **lock** prevents selection.
- **Folders** organize the scene without affecting gameplay hierarchy.
- **Search plus type filters**, and columns such as Type and Level.
- **Double-click** to focus the viewport, and **F2** to rename.
- Drag onto another object to parent it.
- Selection stays in sync with the viewport both ways.
- The Outliner shows **runtime (PIE) objects** while playing, so you can inspect live state.

### 5.3 Content Browser / Content Drawer
- **Thumbnails** with a **color strip by asset type**, so materials, meshes, and textures are told apart instantly.
- **Drag from browser to viewport** places the asset where the cursor ray hits.
- A **Sources panel** with folder tree, **Collections**, and **Favorites**.
- **Type filters** as toggle chips, plus a text search.
- **Hover tooltips** show metadata such as triangle count, texture size, and disk size.
- Right-click → **Reference Viewer** (dependency graph) and **Size Map**.
- **Safe rename and move.** References are fixed up automatically via redirectors.
- **The Content Drawer (UE5)** is a slide-up overlay toggled with Ctrl+Space. It saves screen space but stays one keystroke away.

### 5.4 Docking and Layout
- **Every panel is a dockable tab**, and tabs can be torn off into floating windows on a second monitor.
- **Layouts can be saved and loaded** (Window → Load Layout).
- **Drawers (UE5).** The Content Browser and Output Log slide in from the bottom and auto-hide.
- **Asset editors open as tabs** in the main window or as separate windows, which is configurable.
- Double-click a tab to maximize it.

### 5.5 Viewport Overlays
- Top-left: view menu, perspective/ortho, view mode, and **show flags** (toggle collision, bounds, nav mesh…).
- Top-right: snapping widgets, camera speed, and maximize/restore.
- **Realtime toggle**, with a warning when it is off.
- **Stats overlays** via the console: `stat fps`, `stat unit`, `stat gpu`.
- **Multiple viewport layouts**, such as 4-up or 1+3.

### 5.6 Feedback and Notifications
- **Toast notifications** (bottom-right) for saves, builds, and compiles, often with **progress bars and Cancel buttons**.
- **Background tasks don't block the editor.** Shader compile runs while you work, with a counter showing what remains.
- **Message Log** with **clickable links** that select the offending actor or asset.
- **Map Check / Data Validation** reports problems with links to fix them.
- **Source control status icons** on assets: checked out, modified, or out of date.

### 5.7 Console
- Opens with **`** and has **autocomplete** for commands and console variables (CVars) with descriptions.
- **History** with ↑/↓.
- CVars let developers expose debug knobs **without building any UI**.

---

## 6. Architecture to Copy (The Hidden UX Layer)

### 6.1 Command System (UE: `FUICommandList` / `FUICommandInfo`)

```mermaid
flowchart LR
    A["Input Event (key chord)"] --> B["Input Router"]
    B --> C{"Active Context Stack<br/>(Viewport > Panel > Global)"}
    C --> D["Command Registry"]
    D --> E["Command: id, label, icon,<br/>tooltip, default chord"]
    E --> F["Handlers: Execute,<br/>CanExecute, IsChecked"]
    D --> G["Menus / Toolbars"]
    D --> H["Command Palette (Ctrl+Shift+P)"]
    D --> I["Shortcut Editor + Import/Export"]
```

Key points:
- **One definition, many surfaces.** The same command appears in menus, toolbars, context menus, and the palette, each showing its current shortcut automatically.
- **Context-scoped bindings.** `F` means "Focus" in the viewport but can mean something else in a graph editor. The router asks the context that has focus first, then falls back to global.
- **`CanExecute` greys out** menu items. **`IsChecked`** drives toggle states, so UI and state never drift apart.
- **User rebinding.** UE has a searchable Keyboard Shortcuts page in Editor Preferences, **conflict detection**, and **import/export** of bindings.

```cpp
// Minimal sketch
struct Command {
    std::string id;            // "Viewport.FocusSelected"
    std::string label;         // "Focus Selected"
    std::string tooltip;
    KeyChord    defaultChord;  // {Key::F, Mod::None}
    std::string context;       // "Viewport"
    std::function<void()> execute;
    std::function<bool()> canExecute = []{ return true; };
    std::function<bool()> isChecked  = nullptr;
};
```

### 6.2 Transaction-based Undo (UE: `FScopedTransaction`)
- Group any user action into **one named transaction**: "Move 3 Actors", "Change Light Intensity".
- **Coalesce drags.** A 2-second gizmo drag becomes *one* undo step, not 120.
- Provide an **Undo History panel** that lists names and lets you jump to any point.
- Snapshot-based (serialize object before/after) is the simplest approach to implement. Command-based (do/undo pairs) uses less memory.

### 6.3 Reflection-driven Inspector
- Register type metadata such as `name, type, offset, category, min/max, tooltip, editCondition`, through macros, a codegen step, or a C++ reflection library (e.g. `refl-cpp`, `rttr`, or `entt::meta`).
- Write **one generic inspector** that walks the metadata, and add custom drawers per type (Vector3, Color, AssetRef).
- The same metadata gives you **serialization, undo diffing, and network replication** at no extra cost.

### 6.4 Selection System
- A central `SelectionSet` with change events. Viewport, Outliner, and Details all subscribe to it.
- This is what keeps all panels in sync with no coupling between them.

---

## 7. What Unreal Does *Badly* (Don't Copy These)

| Problem | Better approach for your engine |
|---|---|
| Slow startup and long shader compiles | Lazy-load assets, compile shaders asynchronously, show placeholders |
| Deep, cluttered menus (Edit/Window/Tools sprawl) | **Command Palette (Ctrl+Shift+P)** with fuzzy search over all commands, the way VS Code does it |
| Hidden features (End-to-floor, Alt-drag duplicate) are hard to discover | Show shortcut hints in tooltips and context menus, and add a "Tip of the day" or cheat-sheet overlay (hold `?`) |
| Can't type values while dragging a gizmo | Blender-style: press `G`, then `X`, then type `5` + Enter |
| Some modal dialogs block the whole editor | Keep everything non-modal, use inline validation |
| Settings spread between Project Settings and Editor Preferences | One searchable settings window with scopes (User / Project) |
| Heavy UI with low information density on small screens | Offer a compact density mode |

---

## 8. Recommended Implementation Roadmap

### Tier 1: Foundation (do these first; everything else depends on them)
1. **Command registry, context-aware input routing, rebindable shortcuts**
2. **Transaction undo/redo** with drag coalescing
3. **Central selection system** with events
4. **Reflection metadata** for components and properties
5. **Docking layout** with saved layouts (if you use Dear ImGui, the *docking* branch gives you this almost for free)

### Tier 2: Core feel
6. **Viewport camera**: RMB+WASD fly, wheel speed, Alt-orbit/pan/dolly, animated **F** focus
7. **Gizmo**: W/E/R/Space, local/world toggle, constant screen size, hover highlight, plane handles
8. **Snapping widgets on the viewport** (grid, rotation, scale) with `[` / `]`
9. **Details panel**: categories, drag-scrub numbers, reset-to-default arrows, search, multi-edit
10. **Outliner**: hierarchy, eye/lock toggles, search, F2 rename, two-way selection sync

### Tier 3: Workflow multipliers
11. **Alt+drag duplicate**, **End = snap to floor**, **V = vertex snap**
12. **Play-in-editor** with **F8 eject** and live object inspection
13. **Asset browser**: thumbnails, type colors, drag-to-viewport, Ctrl+B "find in browser"
14. **Command palette** (Ctrl+Shift+P) and **quick-open** (Ctrl+P)
15. **Console** with autocomplete and CVars

### Tier 4: Polish
16. Camera bookmarks (Ctrl+0–9 / 0–9)
17. Toast notifications with progress, a non-blocking task system
18. Message log with clickable object links
19. Undo History panel, Details favorites, "show only modified"
20. Shortcut cheat-sheet overlay and rich tooltips showing bindings

---

## 9. Quick Reference: Default Keymap to Copy

```text
CAMERA          RMB+WASD fly · RMB+Q/E down/up · RMB+Wheel speed · F focus
                Alt+LMB orbit · Alt+RMB dolly · Alt+MMB pan
                Ctrl+0-9 set bookmark · 0-9 recall · Alt+G/H/J/K persp/front/top/side
TRANSFORM       W move · E rotate · R scale · Space cycle · Ctrl+` world/local
                Alt+drag duplicate · Shift+drag camera follow · End snap to floor · V vertex snap
                [ ] grid size
EDIT            Ctrl+Z/Y undo/redo · Ctrl+D duplicate · Del delete · Ctrl+G group
                H hide · Ctrl+H unhide all · F2 rename · Ctrl+C/V copy/paste
VIEW            G game view · F11 fullscreen viewport · Alt+2/3/4 wire/unlit/lit
NAV / ASSETS    Ctrl+Space content drawer · Ctrl+B find in browser · Ctrl+E edit asset
                Ctrl+P quick open · Ctrl+Shift+P command palette · ` console
PLAY            Alt+P play · Alt+S simulate · F8 eject/possess · Shift+F1 free mouse · Esc stop
FILE            Ctrl+S save · Ctrl+Shift+S save all
```
