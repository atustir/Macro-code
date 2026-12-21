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
Camera: `look(dx, dy)` (raw mouse units), `turnTo(yaw, pitch, opts)`, `lookAt(x, y, z, opts)`, `getPos()` (eye x, y, z), `getYaw()`, `getPitch()`. Yaw 0 faces +Z and 90 faces -X; pitch -90 is up, +90 is down.
- Rotation is instant by default: with no delay (or `delay = 0`) the camera jumps to the target in one frame; the call returns after about 2 frames once the new angle is confirmed. `opts` is a table `{delay = ms, tolerance = deg, timeout = ms}`; give `delay = 400` to turn smoothly over 400 ms. `setTurnDelay(ms)` sets the default for the rest of the macro. The old form `turnTo(yaw, pitch, tolerance, timeoutMs)` still works.
- Pixel input (coordinates are screen pixels in the game view, the same numbers the grid overlay shows): `clickAt(x, y[, "left"|"right"|"middle"])`, `holdAt(x, y, ms[, button])`, `pressAt(x, y[, button])`, `moveTo(x, y)`, `releasePointer()`, `dragTo(x1, y1, x2, y2[, ms[, button]])`, `screenSize()` (width, height or nil), `setPointer("auto"|"touch"|"mouse")`. Auto uses the mouse once a real mouse event was seen, otherwise touch.
- Inventory: `moveItem(x1, y1, x2, y2[, pause])` (click the item, click the target slot), `shiftClickAt(x, y)` (needs mouse mode). Open the inventory first (`inventory()`), read slot pixels with the grid, then click them.
- Chat: `chat("text")` presses the chat key, types the text and presses Enter; `command("tp 0 70 0")` does the same with a leading `/`. `typeText("abc")` types into whatever is open. `setChatKey("T")` changes the chat key for the macro (default comes from the menu). Plain English keyboard characters only.
Flow: `wait(ms)`, `waitTicks(n)`, `now()`, `isRunning()`, `stop()`, `print(...)` / `log(...)` (written to the diagnostic file)
Standard Lua `string`, `table`, `math`, `utf8`, `coroutine` and `pcall` work. No `os`, `io`, `require`, `debug`.

```lua
inventory()
wait(400)
moveItem(520, 610, 700, 900)
inventory()
command("gamemode creative")
turnTo(90, 0)
```

```lua
selectSlot(1)
for i = 1, 5 do
  walk("forward", 800)
  click("left")
  wait(200)
end
turnTo(90, 0)
```

## Pixel grid and input lock
- Mod menu: "Pixel grid key" (or the "Pixel grid" switch) shows a full-screen grid. Tap or hover anywhere and the top shows `X 189  Y 175`; the ring marks every `clickAt`/`holdAt` spot the macro uses. "Grid color" (#RRGGBB), "Grid spacing" and "Grid opacity" are in the menu; the X button at the top right closes the grid.
- While the code editor or the grid is open the game ignores the real keyboard, mouse and touch (no walking, no camera, no attacking), the mouse pointer is released from the game, and everything works like the inventory or chat screen. Macros keep running with the editor open. The editor key itself still works while locked.

## Files
`CodeMacroMod.*` mod lifecycle, menu, hooks. `Actuator.*` key/mouse injection into the game input queue. `ScriptEngine.*` Lua engine and API. `CameraTap.*` camera position/rotation reader. `JavaBridge.*` loads `classes.dex` and talks to Java. `CodeMacroHost.java` finds the game window and shows the editor. `CodeMacroUI.java` / `LuaHighlighter.java` the editor UI. `ScriptStore.java` saves scripts (`<mod data>/scripts/*.lua`) and the draft.

## Not done yet
Detecting mobs, blocks, health, containers and inventory contents is not implemented (the API above is movement, camera and input only). Not verified on a device (tested only on the Linux host with a simulated game): chat typing (needs the normal keyboard mode, not the on-screen keyboard), pixel clicks, the input lock, the grid colour setting format, and how fast the game accepts large look jumps. If the camera does not reach the target in one go, the call corrects itself up to 8 times. Send `Download/CodeMacro_diagnostic.txt` after the first test.
