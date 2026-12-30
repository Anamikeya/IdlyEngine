// The MCP bridge's tool table, argument checks and results (Milestone 10, slices 2 and 3).
#include <engine/remote/tools.h>
#include <array>
#include <cmath>
#include <map>
#include <mutex>

namespace engine::remote {

namespace {

// Every tool of plan section 2.3. Slice 2 ran the read tools, slice 3 the rest; all run now.
constexpr std::array tools{
    // ---- Guide (Milestone 14, slice T3): the relay answers it itself, with or without an editor ----
    ToolSpec{"guide", "Guide",
             "How to build a game with this engine: a short answer with an example, for a topic or a word (\"triggers\", \"door\"), a Lua "
             "function (\"engine.raycast\", with its signature) or a tool (\"entity_set\"). Ask before guessing a name. With nothing asked it "
             "lists the topics. Works without an open editor.",
             R"({"type":"object","properties":{)"
             R"("about":{"type":"string","description":"The topic, word, Lua function or tool."})"
             R"(},"additionalProperties":false})",
             false, true},
    // ---- Editor ----
    ToolSpec{"editor_status", "Editor",
             "What the editor has open and is doing: the project, the scene and its file, unsaved changes, the play state "
             "and tick, the number of entities, the selection, the undo history, whether the user is busy in the editor, and "
             "the memory the assets take, with the largest of them.",
             R"({"type":"object","properties":{},"additionalProperties":false})",
             false, true},
    ToolSpec{"log_read", "Editor",
             "The editor's Message Log from a cursor: what the editor reported (errors, warnings, script output and errors, "
             "every MCP change). Pass the returned cursor next time to get only newer lines. Also lists the script errors "
             "since Play began, with their text.",
             R"({"type":"object","properties":{)"
             R"("cursor":{"type":"integer","minimum":0,"description":"The cursor a previous call returned; 0 or none for the oldest kept line."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":500,"description":"At most this many lines (default 100)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"commands_list", "Editor",
             "The editor's commands (File, Edit, Window, Viewport...): id, label, shortcut, whether it can run now, and "
             "whether command_run may run it.",
             R"({"type":"object","properties":{)"
             R"("filter":{"type":"string","description":"Only commands whose id, label or category contains this text (any case)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"command_run", "Editor",
             "Runs one editor command by id, as its menu item would. Refuses quitting, file dialogs, the keymap, the layout and "
             "commands that need typing.",
             R"({"type":"object","properties":{)"
             R"("id":{"type":"string","description":"The command's id from commands_list, such as \"Viewport.FocusSelected\"."})"
             R"(},"required":["id"],"additionalProperties":false})",
             true, true},
    // ---- Scene ----
    ToolSpec{"scene_entities", "Scene",
             "The entities of the scene shown (the running copy in Play), in scene order, a page at a time: id, name, parent "
             "and which components each has. Filter by name and by component.",
             R"({"type":"object","properties":{)"
             R"("filter":{"type":"string","description":"Only entities whose name contains this text (any case)."},)"
             R"("component":{"type":"string","enum":["mesh","camera","light","body","collider","environment","behavior","emitter","animator","attach","ragdoll","script","instances","interact"],"description":"Only entities with this component."},)"
             R"("cursor":{"type":"integer","minimum":0,"description":"Where the page starts: the cursor a previous call returned (default 0)."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":200,"description":"At most this many entities (default and most 200)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"entity_get", "Scene",
             "One entity in full: name, parent, children, where it is in the world, and each component as the Inspector's "
             "text (\"COMPONENT Mesh\" then one \"property value\" a line), which entity_set accepts back. An instance set also gives "
             "its count, its bounds in the world and its instance_revision; instances_get gives its placements. An interactive object's component "
             "(\"COMPONENT Interactive Object\") names its .object file, its key, the states it starts with and its links.",
             R"({"type":"object","properties":{)"
             R"("id":{"type":"integer","minimum":1,"maximum":18446744073709551615,"description":"The entity's id."},)"
             R"("name":{"type":"string","description":"Its name, when it is the only one with that name; give id or name."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"entity_create", "Scene",
             "Creates an entity, one undo step named \"MCP: Create <name>\". Optionally under a parent, at a position, with a "
             "built-in mesh and components given as the Inspector's text. With object it places an .object file instead: the entity, and a child for "
             "each part line of the file, with the model and collider the line names.",
             R"({"type":"object","properties":{)"
             R"("name":{"type":"string","description":"The new entity's name."},)"
             R"("parent":{"type":"integer","minimum":0,"maximum":18446744073709551615,"description":"The parent's id; 0 or none for the root."},)"
             R"("position":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3,"description":"Local position x, y, z in metres. With object: the point in the world it stands on."},)"
             R"("object":{"type":"string","description":"An .object file's path or hex id, to place. Its key is made from the file's name."},)"
             R"("mesh":{"type":"string","enum":["none","cube","sphere","plane"],"description":"A built-in mesh (default cube). Not with object."},)"
             R"("components":{"type":"array","items":{"type":"string"},"description":"Components as entity_get gives them, one text each; each Collider adds a collider, in order. All are checked before the entity is made."})"
             R"(},"required":["name"],"additionalProperties":false})",
             true, true},
    ToolSpec{"entity_set", "Scene",
             "Changes an entity in one undo step: its name, its transform, a component given as the Inspector's text "
             "(only the properties named change; a component it lacks is added), or removes a component. "
             "For an interactive object the answer has problems: what is now wrong with it, and problems_elsewhere: with those linked to it.",
             R"({"type":"object","properties":{)"
             R"("id":{"type":"integer","minimum":1,"maximum":18446744073709551615,"description":"The entity's id."},)"
             R"("name":{"type":"string","description":"A new name."},)"
             R"("position":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3,"description":"Local position x, y, z."},)"
             R"("rotation":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3,"description":"Local rotation as Euler angles in degrees, x, y, z."},)"
             R"("scale":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3,"description":"Local scale x, y, z."},)"
             R"("component":{"type":"string","description":"One component as entity_get gives it: \"COMPONENT <name>\" then \"<property> <value>\" lines, \"BEHAVIOR <type>\" then \"<key> <number>\" lines, or \"SCRIPT <ref>\" then \"<property> <value>\" lines. \"COMPONENT Interactive Object\" takes the lines object <hex id>, key \"name\", state <name> <value> and link <state> \"<key>\" <its state>; - in place of the last value takes a state or a link away."},)"
             R"("remove":{"type":"string","enum":["mesh","camera","light","body","collider","environment","behavior","emitter","animator","attach","ragdoll","script","instances","interact"],"description":"Removes this component."},)"
             R"("index":{"type":"integer","minimum":0,"description":"Which collider a Collider in \"component\" changes (a further Collider block the next one; the count adds one), or which collider or behavior \"remove\" removes, counting from 0 (default 0). A BEHAVIOR text goes to the behavior of its type."})"
             R"(},"required":["id"],"additionalProperties":false})",
             true, true},
    ToolSpec{"entity_delete", "Scene",
             "Deletes entities and their children, one undo step.",
             R"({"type":"object","properties":{)"
             R"("ids":{"type":"array","items":{"type":"integer","maximum":18446744073709551615},"minItems":1,"description":"The entities' ids."})"
             R"(},"required":["ids"],"additionalProperties":false})",
             true, true},
    ToolSpec{"entity_reparent", "Scene",
             "Moves an entity under another (or to the root), keeping where it is in the world. One undo step.",
             R"({"type":"object","properties":{)"
             R"("id":{"type":"integer","minimum":1,"maximum":18446744073709551615,"description":"The entity's id."},)"
             R"("parent":{"type":"integer","minimum":0,"maximum":18446744073709551615,"description":"The new parent's id; 0 for the root."})"
             R"(},"required":["id","parent"],"additionalProperties":false})",
             true, true},
    ToolSpec{"instances_get", "Scene",
             "The placements of an entity's instance set (its mesh drawn many times without an entity each), a page at a time: "
             "index, position, rotation (a quaternion) and scale, relative to the entity. Also the set's instance_revision, "
             "which instances_set needs: while it stands, every index still means the same placement.",
             R"({"type":"object","properties":{)"
             R"("id":{"type":"integer","minimum":1,"maximum":18446744073709551615,"description":"The entity's id."},)"
             R"("cursor":{"type":"integer","minimum":0,"description":"The index the page starts at: the cursor a previous call returned (default 0)."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":1000,"description":"At most this many placements (default 200)."})"
             R"(},"required":["id"],"additionalProperties":false})",
             false, true},
    ToolSpec{"instances_set", "Scene",
             "Changes the placements of an entity's instance set in one undo step: changes some, removes some, then adds some at "
             "the end. Every index is the one instances_get gave; removing moves the later ones down after the call. Refused, "
             "with nothing changed, when instance_revision is no longer the set's: read the set again then. A set is made with "
             "entity_set and the component \"COMPONENT Instance Set\".",
             R"({"type":"object","properties":{)"
             R"("id":{"type":"integer","minimum":1,"maximum":18446744073709551615,"description":"The entity's id."},)"
             R"("instance_revision":{"type":"integer","minimum":1,"description":"The set's instance_revision as instances_get, entity_get or the last instances_set gave it. Needed with \"set\" and \"remove\"."},)"
             R"("set":{"type":"array","minItems":1,"maxItems":65536,"items":{"type":"object","properties":{)"
             R"("index":{"type":"integer","minimum":0,"maximum":65535},)"
             R"("position":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},)"
             R"("rotation":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":4},)"
             R"("scale":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3})"
             R"(},"required":["index"],"additionalProperties":false},"description":"Placements to change, each index once; what is not given stays. rotation is a quaternion x, y, z, w, or Euler angles in degrees x, y, z."},)"
             R"("remove":{"type":"array","minItems":1,"maxItems":65536,"items":{"type":"integer","minimum":0,"maximum":65535},"description":"Indices to remove, each once."},)"
             R"("add":{"type":"array","minItems":1,"maxItems":65536,"items":{"type":"object","properties":{)"
             R"("position":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},)"
             R"("rotation":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":4},)"
             R"("scale":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3})"
             R"(},"required":["position"],"additionalProperties":false},"description":"Placements to add at the end, relative to the entity; no rotation and a scale of 1 unless given."})"
             R"(},"required":["id"],"additionalProperties":false})",
             true, true},
    ToolSpec{"select", "Scene",
             "Selects entities in the editor (an empty list clears the selection). Not an undo step.",
             R"({"type":"object","properties":{)"
             R"("ids":{"type":"array","items":{"type":"integer","maximum":18446744073709551615},"description":"The entities' ids; the first is the primary selection."})"
             R"(},"required":["ids"],"additionalProperties":false})",
             true, true},
    ToolSpec{"undo", "Scene", "Undoes the latest step in the editor's Undo History, whoever made it.",
             R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    ToolSpec{"redo", "Scene", "Redoes the step undone last.", R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    ToolSpec{"scene_open", "Scene",
             "Opens a scene of the project in the editor. Over unsaved changes it needs confirm: true.",
             R"({"type":"object","properties":{)"
             R"("scene":{"type":"string","description":"The scene as the project names it, such as \"Scenes/level.scene\"."},)"
             R"("confirm":{"type":"boolean","description":"Discard unsaved changes."})"
             R"(},"required":["scene"],"additionalProperties":false})",
             true, true},
    ToolSpec{"scene_save", "Scene",
             "Saves the open scene to its file, or to another scene file of the project. Overwriting a file other than the "
             "open scene's needs confirm: true. Writing a file is not an undo step, and it saves the user's unsaved changes too.",
             R"({"type":"object","properties":{)"
             R"("scene":{"type":"string","description":"Save as this scene of the project instead."},)"
             R"("confirm":{"type":"boolean","description":"Overwrite an existing file."})"
             R"(},"additionalProperties":false})",
             true, true},
    // ---- Assets ----
    ToolSpec{"assets_list", "Assets",
             "The project's assets, a page at a time: id, path (relative to Assets/) and type.",
             R"({"type":"object","properties":{)"
             R"("type":{"type":"string","enum":["mesh","texture","material","environment","effect","script","animgraph","object","unknown"],"description":"Only assets of this type."},)"
             R"("filter":{"type":"string","description":"Only assets whose path contains this text (any case)."},)"
             R"("cursor":{"type":"integer","minimum":0,"description":"Where the page starts (default 0)."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":500,"description":"At most this many (default 200)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"asset_info", "Assets",
             "One asset: id, path, type, size, import state and which entities of the scene use it; a material's values, "
             "a script's declared properties, a model's box in metres and its clips with their seconds, and what an .object file holds.",
             R"({"type":"object","properties":{)"
             R"("asset":{"type":"string","description":"Its path relative to Assets/, or its 16-digit hex id."})"
             R"(},"required":["asset"],"additionalProperties":false})",
             false, true},
    ToolSpec{"asset_assign", "Assets",
             "Gives an entity an asset: a model or texture to its mesh, a material, an effect to an emitter, a script, an "
             "animation graph to its Animator, or an .object file, which makes it an interactive object. One undo step.",
             R"({"type":"object","properties":{)"
             R"("entity":{"type":"integer","minimum":1,"maximum":18446744073709551615,"description":"The entity's id."},)"
             R"("asset":{"type":"string","description":"The asset's path or hex id."},)"
             R"("slot":{"type":"integer","minimum":0,"description":"For a material: the model part it is for."})"
             R"(},"required":["entity","asset"],"additionalProperties":false})",
             true, true},
    ToolSpec{"material_create", "Assets",
             "Creates a material file under materials/ and returns its path and id. A new file, not an undo step.",
             R"({"type":"object","properties":{)"
             R"("name":{"type":"string","description":"The file's name, without .material."},)"
             R"("text":{"type":"string","description":"Values as the .material file holds them, one \"key value\" a line."})"
             R"(},"required":["name"],"additionalProperties":false})",
             true, true},
    ToolSpec{"material_set", "Assets",
             "Changes a material's values and saves it, one undo step.",
             R"({"type":"object","properties":{)"
             R"("asset":{"type":"string","description":"The material's path or hex id."},)"
             R"("text":{"type":"string","description":"Values as the .material file holds them, one \"key value\" a line; those named change."})"
             R"(},"required":["asset","text"],"additionalProperties":false})",
             true, true},
    // ---- Scripts ----
    ToolSpec{"script_read", "Scripts", "The text of a Lua script, an animation graph (.animgraph), an object file (.object) or a script test (Tests/<name>.test), as its file holds it.",
             R"({"type":"object","properties":{)"
             R"("asset":{"type":"string","description":"The file's path (such as \"Scripts/door.lua\", \"Animation/Hero.animgraph\", \"objects/chair.object\" or \"Tests/chair.test\") or hex id."})"
             R"(},"required":["asset"],"additionalProperties":false})",
             false, true},
    ToolSpec{"script_check", "Scripts",
             "Compiles Lua text as the script would be, without saving: its errors with lines, or the properties it declares. "
             "findings are the script checker's: misspelled names, wrong arguments and names the project lacks, each with its "
             "line, column and a suggestion; advice, so ok can be true beside them. "
             "An animation graph's text (.animgraph) is read as it would be saved: its error with the line, or its states, "
             "parameters and transitions; with model, the clips it names that the model lacks. So is an object file's (.object): its states, points, places "
             "and actions, each action in a sentence. A script test's (Tests/<name>.test) is read for mistakes, not played. A new Scripts/<name>.lua, "
             "<folder>/<name>.animgraph, <folder>/<name>.object or Tests/<name>.test can be checked before script_write makes it.",
             R"({"type":"object","properties":{)"
             R"("asset":{"type":"string","description":"The file's path or hex id, or the path a new one will have (\"Scripts/Door.lua\", \"Animation/Hero.animgraph\", \"objects/chair.object\", \"Tests/chair.test\")."},)"
             R"("text":{"type":"string","description":"The text to check."},)"
             R"("model":{"type":"string","description":"For a graph or an object file: a model's path or hex id whose clips the clip names in it are checked against."})"
             R"(},"required":["asset","text"],"additionalProperties":false})",
             false, true},
    ToolSpec{"scripts_check", "Scripts",
             "Checks every Lua script of the project as saved: those with an error (they would not run) or findings, as script_check "
             "gives them, and how many are clean.",
             R"({"type":"object","properties":{)"
             R"("limit":{"type":"integer","minimum":1,"maximum":1000,"description":"At most this many findings in all (default 200); the counts are always of the whole project."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"script_write", "Scripts",
             "Checks Lua text, then saves it as the script's file; in Play the running scripts reload it. Its findings (as "
             "script_check gives them) do not stop the save. An animation graph's "
             "text is checked and saved the same way, and the animators using it start it again from the next frame. So is an object file's (.object), which the running game goes by from its next tick, "
             "and a script test's (Tests/<name>.test), which tests_run plays. Overwriting an existing file needs confirm: true (its old text comes back in the result); a new "
             "Scripts/<name>.lua, <folder>/<name>.animgraph, <folder>/<name>.object or Tests/<name>.test is created. Writing a file is not an undo step, but "
             "for changing an .object file that is there.",
             R"({"type":"object","properties":{)"
             R"("asset":{"type":"string","description":"The file's path or hex id."},)"
             R"("text":{"type":"string","description":"The new text."},)"
             R"("confirm":{"type":"boolean","description":"Overwrite the file."})"
             R"(},"required":["asset","text"],"additionalProperties":false})",
             true, true},
    // ---- Play ----
    ToolSpec{"play", "Play", "Starts Play (or resumes it when paused) and starts the game.",
             R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    ToolSpec{"stop", "Play", "Stops Play; the editor scene is as it was before.",
             R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    ToolSpec{"pause", "Play", "Pauses Play.", R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    ToolSpec{"step", "Play", "Runs this many fixed ticks (1/60 s each) and stays paused; a game that is playing is paused first.",
             R"({"type":"object","properties":{)"
             R"("ticks":{"type":"integer","minimum":1,"maximum":300,"description":"How many ticks (default 1)."})"
             R"(},"additionalProperties":false})",
             true, true},
    ToolSpec{"game_input", "Play",
             "Plays the game's input for a number of ticks, then lets go: actions held, actions pressed on the first tick, axes "
             "held at a value, and the mouse's look. Actions and axes are the game's own (Game.project's input lines) and the "
             "fixed ones. The ticks run at once; a game that was playing carries on after them.",
             R"({"type":"object","properties":{)"
             R"("hold":{"type":"array","items":{"type":"string"},"description":"Actions held, such as MoveForward, Fire, Jump, or the game's own."},)"
             R"("press":{"type":"array","items":{"type":"string"},"description":"Actions pressed on the first tick."},)"
             R"("axes":{"type":"object","description":"The game's axes held at a value for every tick, such as {\"move_y\": 0.5, \"look_x\": -0.3}; sticks give -1 to 1."},)"
             R"("look":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2,"description":"How far the mouse moves on the first tick, x and y in device units (the player's look_sensitivity radians each)."},)"
             R"("ticks":{"type":"integer","minimum":1,"maximum":600,"description":"How many ticks (default 1)."})"
             R"(},"additionalProperties":false})",
             true, true},
    ToolSpec{"game_state", "Play",
             "The running game's state as the headless runner writes it (docs/PLAYER.md): the HUD, the player, every named "
             "entity, script instances and their properties, script errors and issues.",
             R"({"type":"object","properties":{},"additionalProperties":false})",
             false, true},
    // ---- Interactive objects (Milestone 14, slice 5b) ----
    ToolSpec{"interactions_list", "Play",
             "The scene's interactive objects, while editing and in Play: each one's key, states, points and places in the world, and its "
             "actions with whether a character can do each now, or why not; what is wrong with them (problems); and the characters: posture, "
             "what they do and hold. While editing it is what a game started now would answer.",
             R"({"type":"object","properties":{)"
             R"("object":{"type":"string","description":"Only this one: its key (\"chair\"), its name if no other has it, or its id (\"31\")."},)"
             R"("near":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3,"description":"A point in the world: the nearest first."},)"
             R"("radius":{"type":"number","minimum":0,"maximum":100000,"description":"With near: only those within so many metres."},)"
             R"("actor":{"type":"string","description":"The character that is asked about: name, key or id. None: the played one."},)"
             R"("cursor":{"type":"integer","minimum":0,"description":"Where the page starts: the cursor a previous call returned (default 0)."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":100,"description":"At most this many objects (default 20)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"interaction_use", "Play",
             "In Play: has a character do an action of an interactive object, as the player's key would, and runs ticks until it is done, stays "
             "(sitting, reading) or fails. A character walks at most 10 m to a thing. Answers with the steps it went through and their ticks, and the states that changed. leave gets the character out "
             "of what it stays in. A script that stops on the way ends the ticks: outcome is stopped, and the action goes on with debug_continue and step.",
             R"({"type":"object","properties":{)"
             R"("object":{"type":"string","description":"Its key (\"chair\"), its name if no other has it, or its id (\"31\")."},)"
             R"("action":{"type":"string","description":"The action's name in the object file (\"sit\")."},)"
             R"("actor":{"type":"string","description":"The character: name, key or id. None: the played one."},)"
             R"("leave":{"type":"boolean","description":"In place of object and action: get out of what the character stays in, or break off what it does."},)"
             R"("ticks":{"type":"integer","minimum":1,"maximum":3600,"description":"Run at most this many ticks of 1/60 s (default 1500); the action then goes on with step."})"
             R"(},"additionalProperties":false})",
             true, true},
    ToolSpec{"interaction_set", "Play",
             "In Play: gives an interactive object's state a value, and with it the states linked to it. Its parts then move as when a character "
             "does it, in the ticks that follow; with at_once they are there at once, whoever is in the way.",
             R"({"type":"object","properties":{)"
             R"("object":{"type":"string","description":"Its key (\"drawer\"), its name if no other has it, or its id (\"31\"). A character with a character file too."},)"
             R"("state":{"type":"string","description":"The state's name in the object file."},)"
             R"("value":{"type":"string","description":"One of the state's values."},)"
             R"("at_once":{"type":"boolean","description":"Without the movement (default false)."})"
             R"(},"required":["object","state","value"],"additionalProperties":false})",
             true, true},
    ToolSpec{"interaction_preview", "Play",
             "While editing: plays an action of an interactive object on a copy of the scene and shows the character at one moment of it, as a picture and in "
             "centimetres: how far the palm is from its grip and how much further the arm would get, the feet over the floor, the hips over the seat, and what "
             "the body goes into. worst has the same over the whole action, to_mend what is out of the ordinary. The way to fit an object to the body; "
             "nothing in the scene changes.",
             R"({"type":"object","properties":{)"
             R"("object":{"type":"string","description":"Its key (\"chair\"), its name if no other has it, or its id (\"31\")."},)"
             R"("action":{"type":"string","description":"The action's name in the object file (\"sit\")."},)"
             R"("tick":{"type":"integer","minimum":0,"maximum":10000,"description":"The moment, in ticks of 1/60 s from the beginning (phases says what is when). None: where it stays, else where the hand touches."},)"
             R"("view":{"type":"string","enum":["side","other_side","front","back","above","editor"],"description":"Where the picture is taken from, by the way the character faces; the nearest free view to it is taken where something is in the way, and from above it goes no higher than a ceiling (default side)."},)"
             R"("picture":{"type":"boolean","description":"false: the numbers alone."},)"
             R"("width":{"type":"integer","minimum":64,"maximum":1024,"description":"The picture's width (default 640)."})"
             R"(},"required":["object","action"],"additionalProperties":false})",
             false, true, true},
    ToolSpec{"script_profile", "Play",
             "What the scripts of the running game cost, or those of the last run after stop: the costliest first, by script (each "
             "with its costliest callback and entity), by callback or by entity. \"own\" leaves out applying scene changes and "
             "loading scripts, which are in \"tick\" with the time nothing explains, so no time counts twice. \"repeats\" is the "
             "same whenever the run is; \"measured\" (time and bytes) is not.",
             R"({"type":"object","properties":{)"
             R"("by":{"type":"string","enum":["script","callback","instance"],"description":"One row a script (default), a script's callback, or an entity."},)"
             R"("sort":{"type":"string","enum":["time","instructions","allocations"],"description":"What the costliest is measured in, own cost only (default time)."},)"
             R"("ticks":{"type":"integer","minimum":1,"maximum":300,"description":"Only the last so many ticks; by script only. None: since Play began."},)"
             R"("script":{"type":"string","description":"Only this script: its path (\"Scripts/Mover.lua\"), hex id or name."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":200,"description":"At most this many rows (default 20)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"tests_run", "Play",
             "Runs the project's script tests (Tests/*.test: a scene, input and what must then be true; docs/SCRIPT_TESTS.md) and says "
             "for each whether it passed, failed or has an error, with the file, line, tick, what was expected and what there was. Each "
             "plays the project's files as saved in a game of its own: the open scene, its undo history and Play are untouched, and "
             "unsaved changes are not tested (the answer says when there are any). The editor stands still meanwhile, so a "
             "call stops after about two seconds: call again with next_cursor for the rest.",
             R"({"type":"object","properties":{)"
             R"("only":{"type":"array","items":{"type":"string"},"minItems":1,"maxItems":200,"description":"Only these test files (\"Tests/goal.test\") and tests by name; all of the project's when not given."},)"
             R"("cursor":{"type":"integer","minimum":0,"description":"Where to go on: the next_cursor of the call before, with the same \"only\" (default 0)."})"
             R"(},"additionalProperties":false})",
             false, true, true},
    // ---- Debugger (Milestone 13) ----
    ToolSpec{"debug_breakpoints", "Debugger",
             "Sets the lines of one script where Play stops, in place of those you set for it before; the user's own breakpoints "
             "stay. The answer says for each the line it will stop at (one without code goes to the next that has some), or why it "
             "cannot, and how often it was reached. With no arguments it only lists them. Can also stop at script errors nothing catches.",
             R"({"type":"object","properties":{)"
             R"("script":{"type":"string","description":"The script or module: its path (\"Scripts/Gate.lua\"), hex id or name (\"/Game/Scripts/Gate\")."},)"
             R"("breakpoints":{"type":"array","maxItems":200,"items":{"type":"object","properties":{)"
             R"("line":{"type":"integer","minimum":1,"maximum":10000000},)"
             R"("condition":{"type":"string"})"
             R"(},"required":["line"],"additionalProperties":false},"description":"All your breakpoints of the script; [] takes them away, and with no script all of yours. condition compares one value with a constant, such as self.hp < 10 or self.target.name == \"Door\"; without one it stops every time."},)"
             R"("break_on_error":{"type":"boolean","description":"Stop where a script error happens that no pcall catches, before its values are gone. Stays until changed; off at first."})"
             R"(},"additionalProperties":false})",
             true, true},
    ToolSpec{"debug_state", "Debugger",
             "Whether a script is stopped: where, why, for which entity and callback, the functions that run (frame 0 is the "
             "one that stopped) and frame 0's values. While the game plays, ask again until it stops.",
             R"({"type":"object","properties":{)"
             R"("cursor":{"type":"integer","minimum":0,"maximum":1000000,"description":"The frame the stack starts at: the cursor a previous call returned (default 0)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"debug_variables", "Debugger",
             "What is in one value of a stopped script, a page at a time: the fields of a table, or with no path what the function "
             "sees (its locals, its variables from outside, the script's globals). Only reads: no code of the script runs.",
             R"({"type":"object","properties":{)"
             R"("path":{"type":"string","description":"The value as a script names it (self.target, list[3]), or a path another answer gave."},)"
             R"("frame":{"type":"integer","minimum":0,"maximum":1000000,"description":"The function, numbered as in debug_state (default 0, the one that stopped)."},)"
             R"("cursor":{"type":"integer","minimum":0,"description":"Where the page starts: the cursor a previous call returned (default 0)."},)"
             R"("limit":{"type":"integer","minimum":1,"maximum":200,"description":"At most this many values (default 100)."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"debug_continue", "Debugger",
             "Goes on with a stopped script. into, over and out stop again at a script's next line, and the answer has the new "
             "place as debug_state gives it, or says that the tick finished, which leaves the game paused; on a paused game they run "
             "the next tick up to its first script line. continue goes on; break stops a running game at the next script line. "
             "After those two ask debug_state.",
             R"({"type":"object","properties":{)"
             R"("how":{"type":"string","enum":["continue","into","over","out","break"],"description":"over does not stop inside functions the line calls; out stops after this function returned."})"
             R"(},"required":["how"],"additionalProperties":false})",
             true, true},
    // ---- View ----
    ToolSpec{"viewport_capture", "View", "The viewport as a PNG image, at most 1024 pixels wide; with ui what is drawn over it too, in Play the game's HUD.",
             R"({"type":"object","properties":{)"
             R"("width":{"type":"integer","minimum":64,"maximum":1024,"description":"The image's width (default the viewport's, at most 1024)."},)"
             R"("ui":{"type":"boolean","description":"With what is drawn over the scene: the HUD, its hints and pages in Play, the editor's marks while editing."})"
             R"(},"additionalProperties":false})",
             false, true},
    ToolSpec{"camera_focus", "View", "Frames entities in the editor's view.",
             R"({"type":"object","properties":{)"
             R"("ids":{"type":"array","items":{"type":"integer","maximum":18446744073709551615},"minItems":1,"description":"The entities to frame."})"
             R"(},"required":["ids"],"additionalProperties":false})",
             true, true},
};

// Each schema read once, on first use.
const Json &schema_of(const ToolSpec &spec) {
    static std::mutex mutex;
    static std::map<std::string_view, Json> schemas;
    const std::scoped_lock lock(mutex);
    auto found = schemas.find(spec.name);
    if (found == schemas.end()) {
        auto parsed = parse_json(spec.input_schema);
        found = schemas.emplace(spec.name, parsed ? std::move(parsed.value()) : Json::object()).first;
    }
    return found->second;
}

bool of_type(const Json &value, std::string_view type) {
    if (type == "string") return value.is_string();
    if (type == "boolean") return value.is_bool();
    if (type == "number") return value.is_number();
    // Unsigned too: entity ids go up to 2^64 - 1 (Milestone 12, fix F3).
    if (type == "integer") return value.as_integer().has_value() || value.as_unsigned().has_value();
    if (type == "array") return value.is_array();
    if (type == "object") return value.is_object();
    if (type == "null") return value.is_null();
    return false;
}

Result<void> check_value(const std::string &where, const Json &value, const Json &schema);

// An object against its schema: no member it does not name, each one it names checked, and all it requires there.
Result<void> check_members(const std::string &where, const Json &value, const Json &schema) {
    const Json &properties = *schema.find("properties");
    for (std::size_t i = 0; i < value.size(); ++i) {
        const Json *property = properties.find(value.key(i));
        if (!property) return fail(ErrorCode::InvalidArgument, where + " has no \"" + value.key(i) + "\"");
        if (auto checked = check_value(where + "." + value.key(i), value[i], *property); !checked) return checked;
    }
    if (const Json *required = schema.find("required"))
        for (const auto &name : required->items())
            if (!value.find(name.as_string())) return fail(ErrorCode::InvalidArgument, where + " needs \"" + name.as_string() + "\"");
    return {};
}

// One value against a property schema: type, enum, minimum and maximum, items, minItems and maxItems, and the members of
// an object whose schema names them.
Result<void> check_value(const std::string &where, const Json &value, const Json &schema) {
    const Json *type = schema.find("type");
    if (type && type->is_string() && !of_type(value, type->as_string()))
        return fail(ErrorCode::InvalidArgument, where + " must be " + (type->as_string() == "integer" || type->as_string() == "array" || type->as_string() == "object" ? "an " : "a ") + type->as_string());
    // A whole number past 2^63 - 1 only where the schema's maximum allows it, as entity ids' does: every other integer
    // argument is read as a signed 64-bit number and would otherwise fall back to its default.
    if (type && type->is_string() && type->as_string() == "integer" && !value.as_integer()) {
        const Json *most = schema.find("maximum");
        const auto most_unsigned = most ? most->as_unsigned() : std::nullopt;
        if (!most_unsigned || *value.as_unsigned() > *most_unsigned)
            return fail(ErrorCode::InvalidArgument, where + " must be at most " + (most ? to_json(*most) : std::string("9223372036854775807")));
    }
    if (const Json *options = schema.find("enum")) {
        bool listed = false;
        std::string names;
        for (const auto &option : options->items()) {
            listed = listed || option == value;
            names += (names.empty() ? "" : ", ") + to_json(option);
        }
        if (!listed) return fail(ErrorCode::InvalidArgument, where + " must be one of " + names);
    }
    if (value.is_number()) {
        if (const Json *least = schema.find("minimum"); least && value.as_number() < least->as_number())
            return fail(ErrorCode::InvalidArgument, where + " must be at least " + to_json(*least));
        if (const Json *most = schema.find("maximum"); most && value.as_number() > most->as_number())
            return fail(ErrorCode::InvalidArgument, where + " must be at most " + to_json(*most));
        if (!std::isfinite(value.as_number())) return fail(ErrorCode::InvalidArgument, where + " must be a finite number");
    }
    if (value.is_array()) {
        if (const Json *least = schema.find("minItems"); least && double(value.size()) < least->as_number())
            return fail(ErrorCode::InvalidArgument, where + " needs at least " + to_json(*least) + " items");
        if (const Json *most = schema.find("maxItems"); most && double(value.size()) > most->as_number())
            return fail(ErrorCode::InvalidArgument, where + " takes at most " + to_json(*most) + " items");
        if (const Json *items = schema.find("items"))
            for (std::size_t i = 0; i < value.size(); ++i)
                if (auto checked = check_value(where + "[" + std::to_string(i) + "]", value[i], *items); !checked) return checked;
    }
    if (value.is_object() && schema.find("properties")) return check_members(where, value, schema);
    return {};
}

} // namespace

std::span<const ToolSpec> tool_table() { return tools; }

const ToolSpec *find_tool(std::string_view name) {
    for (const auto &tool : tools)
        if (tool.name == name) return &tool;
    return nullptr;
}

Json tool_list() {
    Json list = Json::array();
    for (const auto &tool : tools) {
        Json annotations = Json::object({{"readOnlyHint", !tool.changes}, {"openWorldHint", false}});
        // Every scene change is one undo step. Saving a scene or a script writes over a file, which undo does not bring back.
        if (tool.changes) annotations.set("destructiveHint", tool.name == "scene_save" || tool.name == "script_write");
        list.push(Json::object({{"name", tool.name},
                                {"description", tool.ready ? std::string(tool.description) : std::string(tool.description) + " (Not available yet in this build.)"},
                                {"inputSchema", schema_of(tool)},
                                {"annotations", std::move(annotations)}}));
    }
    return Json::object({{"tools", std::move(list)}});
}

Result<void> check_arguments(const ToolSpec &spec, const Json &arguments) {
    if (!arguments.is_null() && !arguments.is_object()) return fail(ErrorCode::InvalidArgument, "The arguments must be a JSON object");
    const Json &schema = schema_of(spec);
    const Json *properties = schema.find("properties");
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto &name = arguments.key(i);
        const Json *property = properties ? properties->find(name) : nullptr;
        if (!property) return fail(ErrorCode::InvalidArgument, std::string(spec.name) + " has no argument \"" + name + "\"");
        if (auto checked = check_value("\"" + name + "\"", arguments[i], *property); !checked) return checked;
    }
    if (const Json *required = schema.find("required"))
        for (const auto &name : required->items())
            if (!arguments.find(name.as_string())) return fail(ErrorCode::InvalidArgument, std::string(spec.name) + " needs the argument \"" + name.as_string() + "\"");
    return {};
}

ToolResult ToolResult::text(std::string text) {
    ToolResult result;
    result.content.push_back({ToolContent::Kind::Text, std::move(text), {}, {}});
    return result;
}

ToolResult ToolResult::error(std::string text) {
    auto result = ToolResult::text(std::move(text));
    result.is_error = true;
    return result;
}

ToolResult ToolResult::json(const Json &value) { return ToolResult::text(remote::to_json(value)); }

Json ToolResult::to_json() const {
    Json items = Json::array();
    for (const auto &c : content) {
        if (c.kind == ToolContent::Kind::Text) items.push(Json::object({{"type", "text"}, {"text", c.text}}));
        else items.push(Json::object({{"type", "image"}, {"data", c.data}, {"mimeType", c.mime_type}}));
    }
    return Json::object({{"content", std::move(items)}, {"isError", is_error}});
}

std::string base64(std::span<const std::uint8_t> bytes) {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3) {
        const unsigned v = unsigned(bytes[i]) << 16 | unsigned(bytes[i + 1]) << 8 | unsigned(bytes[i + 2]);
        out += alphabet[v >> 18];
        out += alphabet[(v >> 12) & 63];
        out += alphabet[(v >> 6) & 63];
        out += alphabet[v & 63];
    }
    if (const auto left = bytes.size() - i; left > 0) {
        const unsigned v = unsigned(bytes[i]) << 16 | (left == 2 ? unsigned(bytes[i + 1]) << 8 : 0u);
        out += alphabet[v >> 18];
        out += alphabet[(v >> 12) & 63];
        out += left == 2 ? alphabet[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

} // namespace engine::remote
