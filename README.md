# Code Macro (Levi Launcher mod)

Write Lua macros in an in-game code editor and run them. Built for Minecraft Bedrock 1.26.70.x (arm64) with Levi Launcher.

## Build from your phone
1. Create a GitHub repo and upload everything in this folder as it is (flat, plus `.github/workflows/build.yml`).
2. Open the Actions tab, run "Build CodeMacro.levipack" (it also runs on every push).
3. Download the `CodeMacro` artifact, unzip it, import `CodeMacro.levipack` in Levi Launcher.
4. Change `MOD_AUTHOR` in `CMakeLists.txt` if you want your own name in the manifest.

## Use
- Mod menu > Code Macro. Set "Code editor key" (empty by default) and the editor width/height (% of screen) right under it. The key opens and closes the editor.
- Everything saves by itself about half a second after you stop typing: new codes, edits, renames, the editor text you were in the middle of, and the settings. Reopening restores the exact editor state.
- Run / Stop are in the editor. Optional keys in the menu: "Emergency stop key", and "Run saved macro key" with "Saved macro to run" (starts a saved macro without opening the editor; press again to stop).
- If the editor does not appear, read `Download/CodeMacro_diagnostic.txt`; it logs every step (class loading, finding the game window, hooks).

## Lua API
Movement: `forward() back() left() right() jump() sneak() sprint()` hold a key (pass `false` to release), `stopMoving()`, `walk("forward", ms)`, `walkTo(x, z, {tolerance=0.6, timeout=60})`
Actions: `attack(on)`, `use(on)`, `click("left"|"right"|"middle")`, `selectSlot(1-9)`, `inventory()`, `drop()`, `key("F", on)`, `tap("F")`, `releaseAll()`
Camera: `look(dx, dy)` (raw mouse units), `turnTo(yaw, pitch, tolerance, timeoutMs)`, `lookAt(x, y, z, tolerance, timeoutMs)`, `getPos()` (eye x, y, z), `getYaw()`, `getPitch()`. Yaw 0 faces +Z and 90 faces -X; pitch -90 is up, +90 is down.
Flow: `wait(ms)`, `waitTicks(n)`, `now()`, `isRunning()`, `stop()`, `print(...)` / `log(...)` (written to the diagnostic file)
Standard Lua `string`, `table`, `math`, `utf8`, `coroutine` and `pcall` work. No `os`, `io`, `require`, `debug`.

```lua
selectSlot(1)
for i = 1, 5 do
  walk("forward", 800)
  click("left")
  wait(200)
end
turnTo(90, 0)
```

## Files
`CodeMacroMod.*` mod lifecycle, menu, hooks. `Actuator.*` key/mouse injection into the game input queue. `ScriptEngine.*` Lua engine and API. `CameraTap.*` camera position/rotation reader. `JavaBridge.*` loads `classes.dex` and talks to Java. `CodeMacroHost.java` finds the game window and shows the editor. `CodeMacroUI.java` / `LuaHighlighter.java` the editor UI. `ScriptStore.java` saves scripts (`<mod data>/scripts/*.lua`) and the draft.

## Not done yet
Detecting mobs, blocks, health, containers and inventory contents is not implemented (the API above is movement, camera and input only). Not verified on a device: the editor window, relative-mouse camera turning, and the yaw/pitch/position values from the camera reader.
