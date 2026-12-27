# Code mods

A code mod changes how the game works without touching the EBOOT. It is a normal mod with a `Code` folder:

```
mods/My mod/
  mod.txt
  Code/
    main.lua      scripts
    patches.txt   instruction and data patches
    main.o        C compiled for the PSP
```

Use one of the three files or all of them. Working mods are in [examples](examples): copy one into `mods/` to try it. To share your mod, pack it from **F1 > Mods**, or add its `Code` folder in the mod creator.

## Rules

- Addresses are those of the US version (ULUS10537), and they never change between port versions.
- Hooks go on the **first address of a function**. If you give another one, the log tells you where that function starts.
- An address from `0x08A814A0` to `0x08AEFB6F` belongs to an overlay, so its name is needed too: `7_7`, `11_B`, `13_D`, `17_11` (main menu), `21_15` (options), `24_18` (free battle), `32_20` (battle selection), `48_30` (training), `56_38` (multiplayer), `65_41` or `13933_366D`.
- If several mods hook the same function, they all run. The mod nearest the top of the list has the last word.
- In rooms and LAN, everyone needs the same code mods as the host. Ranked does not allow them.
- In multiplayer, change the game only from hooks on its functions. `frame` does not run at the same moment on every PC.
- The port's own features (HUD styles, menus, cameras) are not game code, so they can't be hooked.

## Testing

Add `TTT_DEBUG=1` to `launcher.cfg`. Then **Ctrl+R** loads your changes without closing the game (not in network battles), and scripts start again from zero. Messages go to `launcher.log`, in lines that start with `code:`.

A Lua hook that fails, or that runs for more than 2 seconds, turns off by itself and the log shows the file and line. C has no such protection: an endless loop freezes the game.

## Lua (`main.lua`)

```lua
-- J1 recovers all his life when he transforms
after(0x0890FBD0, function(c, f)
  local action = mem.u32(f + 0x984)
  if mem.u32(f) == 0 and action >= 0xFA and action <= 0xFE then
    mem.u32(f + 0x1A34, mem.u32(f + 0x1A38))
  end
end)
```

**Hooks** (only while `main.lua` loads). For an overlay, add its name as the third argument.

| Function | What it does |
|---|---|
| `before(addr, fn)` | Runs `fn` before the function. It can change the arguments: `c.a0 = 5` |
| `after(addr, fn)` | Runs `fn` after it. The result is in `c.v0` (or `c.f0`). Return a value to change it |
| `replace(addr, fn)` | Runs `fn` instead of it. `c:orig()` calls the original and returns `v0, f0` |
| `frame(fn)` | Runs `fn` once per frame, also in menus |

`fn` receives `c` (the registers: `c.a0`, `c.v0`, `c.s0`, `c.f12`...) and the four arguments `a0` to `a3` as they were on entry. `c` is only valid while the hook runs.

**Memory.** With one argument they read, with two they write.

| Function | Type |
|---|---|
| `mem.u8`, `mem.u16`, `mem.u32` | Unsigned |
| `mem.s8`, `mem.s16`, `mem.s32` | Signed |
| `mem.f32` | Float |
| `mem.str(addr)` | Text, read only |
| `mem.bytes(addr, n)` / `mem.bytes(addr, string)` | Raw bytes |

**Others**

| Function | What it does |
|---|---|
| `call(addr, ...)` | Calls a game function. Integers go in `a0`-`a3`, `t0`-`t3`, and floats (`1.0`) in `f12`-`f19`. Returns `v0, f0` |
| `alloc(n)` | Memory for your mod, up to 8 MB in total |
| `game.fighter(i)` | Address of fighter 0 to 3 in battle, or `nil` |
| `game.mode()`, `game.fps()` | Battle mode number, and 30 or 60 |
| `log(...)` | Writes to `launcher.log` |
| `require("name")` | Loads `Code/name.lua` |
| `sym("name")` | Address of a function or variable of your `main.o` |

This is Lua 5.4 with `string`, `table`, `math` and `utf8`. Scripts have no access to files, the network or the system.

## Patches (`patches.txt`)

```
# Metamoru fusion lasts 10 s instead of 60
0x089819AC 34040708 > 3404012C

# only at 30 fps
0x08947944 3C063DD6 > 3C063D80 @30

[17_11]
# the lines below belong to this overlay
```

- Each line is `ADDRESS OLD > NEW`, in hex. Several consecutive words are fine: `ADDRESS OLD OLD > NEW NEW`.
- `OLD` must match the game. If one line is wrong, the whole mod is not loaded and the log says which line.
- The port changes some instructions at 60 fps. When the two versions differ, the log shows the other value: add a second line with `@30` or `@60`.
- Data patches work the same way. Overlay data is written just after the overlay loads.

## C (`main.o`)

Install the [PSP toolchain](https://pspdev.github.io), put [tttcode.h](tttcode.h) next to your file and compile a single object:

```
psp-gcc -O2 -G0 -c main.c -o main.o
```

If you have several `.c` files, join them with `psp-ld -r a.o b.o -o main.o`.

The names do the work:

| Name | Meaning |
|---|---|
| `before_0890FBD0`, `after_0890FBD0`, `replace_0890FBD0` | Hooks on that function. For an overlay: `before_08A81DC0_17_11` |
| `orig_0890FBD0` | What your `replace_` covers |
| `frame` | Runs once per frame |
| `anything_0890FBD0` | Declared `extern`: the game's function or data at that address |

- `before_` and `after_` receive the arguments of the function, but can't change them. `after_` also gets the result as a fifth argument.
- To change arguments or the result, use `replace_`.
- There is no C library. `tttcode.h` lists everything available.
- C runs in an interpreter, so it is slower than the game's own code.

## Known addresses

Offsets inside a fighter (`game.fighter(i)`):

| Offset | Content |
|---|---|
| `+0x0`, `+0x4` | Fighter number, team |
| `+0xC` | 1 if on the field |
| `+0x984` | Current action |
| `+0x1690` | 1 if controlled by the CPU |
| `+0x1720` | Ticks left of a Metamoru fusion |
| `+0x1A34`, `+0x1A38` | Life, maximum life |
| `+0x1A40`, `+0x1A44` | Ki, maximum ki |

`0x0890FBD0(fighter)` applies a new form. The current action says which one: `0xFA` to `0xFE` transformation, `0xFF` Metamoru, `0x100` Potara, `0x101` defusion.
