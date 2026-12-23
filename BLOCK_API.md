# Block actions API (Code Macro)

Act on a block by its coordinates, without aiming the camera at it. Maximum distance is 4 blocks, measured from the camera position to the centre of the named block. Block coordinates are integers; decimals are floored.

Every action returns `true`, or `false, reason`. Only bad arguments raise a Lua error. A returned `true` means the game was told to do it; the server can still refuse.

| Call | What it does |
| --- | --- |
| `breakBlock(x, y, z [, timeoutMs])` | Breaks the block. Waits until it is gone (default timeout 8000 ms, range 200 to 60000). |
| `placeBlock(x, y, z)` | Places the held block at x,y,z. Picks a solid neighbour as support, preferring the face nearest to you. |
| `placeAgainst(x, y, z, face)` | Right-clicks the given face of the block at x,y,z. The new block appears next to that face. Works on non-solid supports (slabs, fences). |
| `interactBlock(x, y, z [, face])` | Right-clicks a block (door, chest, button, lever). The face defaults to the side facing you. |
| `blockInReach(x, y, z)` | `true/false` plus the distance. |
| `isSolid(x, y, z)` | Whether the block is solid and blocking, or `nil, reason`. |
| `getBlockPos()` | Block under your feet as `x, y, z` (approximate). |
| `setBlockMode(n)` | Interaction mode for placing and interacting: 0 (default), 1 or 2. |
| `blockReady()` | `true`, or `false, reason` when the feature is switched off. |

Faces: 0/"down", 1/"up", 2/"north" (-Z), 3/"south" (+Z), 4/"west" (-X), 5/"east" (+X).

Distance is measured from the camera, so use first person. Freecam moves the camera and changes the result.

```lua
for x = 0, 3 do
  local ok, why = placeBlock(x, 64, 0)
  if not ok then print("place failed:", why) end
  wait(100)
end
breakBlock(2, 64, 0)
interactBlock(1, 65, 0)
```

Status: written from static analysis of libminecraftpe 1.26.70.03_RC2 (build-id c49cfa3e...). NOT yet tested on a device. If it does not work, send `diagnostic.txt`; lines starting with `block` show what happened.
