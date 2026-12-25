# HELIX

A two-dimensional language for music in stacked perfect fifths. Walkers cross a grid of instructions, and their position and the colours beneath them set the pitch. HELIX runs silently on its own, or plays through a SuperCollider server that you start.

## Build

You need CMake 3.25, Ninja and a C++20 compiler. Configuring never downloads anything.

Tested on macOS 26.4 with Apple silicon and Apple clang 21. The command-line tool also builds and passes its tests on Ubuntu 24.04 and Windows Server 2022, and the editor on Ubuntu 24.04 with Qt 6.4. The editor on Windows, live sound on either, and Intel Macs have not been tried.

```bash
cmake --preset release
```
```bash
cmake --build --preset release
```
```bash
ctest --preset release
```

For the editor, give the path of a Qt 6 kit (tested with 6.8.3):

```bash
cmake --preset editor -DCMAKE_PREFIX_PATH="$HOME/Qt/6.8.3"
```
```bash
cmake --build --preset editor
```
```bash
ctest --preset editor
```
```bash
open build/editor/apps/editor/helix_editor.app
```

## Command line

```bash
build/release/helix check examples/stack.hlx
```
```bash
build/release/helix fmt examples/stack.hlx
```
```bash
build/release/helix trace examples/stack.hlx --max-steps 100 --jsonl
```
```bash
build/release/helix run examples/stack.hlx --dry-run --until 960
```

`--until` is exclusive. Exit codes: 0 success, 2 usage, 3 compile, 4 runtime, 5 transport, 6 file.

To hear something you need a running scsynth and a compiled SynthDef. `examples/live` has a small one, and `wander.hlx`, `round.hlx`, `euclid.hlx`, `dice.hlx`, `arc.hlx`, `scale.hlx`, `nibble.hlx`, `glasshouse.hlx`, `hits.hlx` and `colours.hlx` there are pieces to play with it. `acid.hlx` and `acidjazz.hlx` play definitions from boustro's acid set, kept with their sources and licence in `examples/live/acid`. The editor lists them under File, Open example. See [docs/supercollider.md](docs/supercollider.md).

## Editor keys

| Key | Action |
|---|---|
| Space | Run or pause |
| Return, Shift+Return | Step one instruction, complete the timestamp |
| R | Reset |
| Arrows | Pan |
| Cmd+arrows, Shift+arrows | Move the cell cursor, extend the selection |
| F2, Delete | Edit the cell, clear cells |
| W | Add, change or remove the walker that starts at the cursor |
| Cmd+I | Piece settings: tempo, root, seed, grid size, edges |
| Q, E | Rotate the selection |
| F9 | Toggle a breakpoint |
| Tab, F6 | Next view, return to the grid |
| = and - | Zoom |
| H, N | Hide panels, new document |

Use Ctrl in place of Cmd outside macOS. Every action is also in a menu.

## Documentation

- [Language and opcodes](docs/language.md)
- [SuperCollider](docs/supercollider.md)
- [Architecture](docs/architecture.md)
- [Decisions](docs/decisions.md)
- [Test report, feature checklist and known limitations](docs/test-report.md)
