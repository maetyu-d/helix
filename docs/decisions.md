# Decisions

Choices made where the specification was silent or allowed several readings.

## Language

- `a` is an alias of `area`. Bare `visits` means region visits, and is tracked only if some operand uses it.
- `BR` direction pairs use fixed operand slots 1-64. The pairs equal to `_` and `|` normalise to those glyphs.
- The writer keeps comments and declaration order, and drops blank lines.
- `//` starts a comment even inside braces.
- `origin` coordinates go up to 1000000. A byte order mark is an error.
- FLOOD takes hue modulo 12 and lightness modulo 3.
- DILATE copies whole cells.
- Copying from outside a wall gives a grey dot and a `BOUNDS` warning.
- `beat`, `rand`, `min`, `max`, `abs`, `seq`, `pick`, `euclid`, `chance`, `every`, `clamp`, `ramp`, `bounce`, `fifths`, `octaves`, `wrap`, `fold`, `bit`, `rot`, `lfsr`, the `let` line, with or without arguments, and opcode 100, `IF`, are additions to the specified expressions. They are purely additive: existing sources, opcode IDs, snapshots and traces are unchanged, and the header stays `helix 0.1`. An older build rejects a source that uses them with `UNKNOWN_NAME`.
- `let` refers only to earlier `let` lines, so it cannot loop. The editor sends a changed `let` to a running session as edits of the cells that use it, with the names written out. A grid exported after that shows them written out too.
- `rand` takes the generator word modulo N, like `SHUFFLE`. `abs` of the most negative number wraps to itself.

## Runtime

- A forked child copies `s` and `n`, counting the finished FORK.
- A start outside 1-20000 Hz still counts in `n` and is logged as `suppressed`.
- JOIN judges "already ended" at the start of the round.
- DISTANCE uses round-start positions for both walkers.
- Killing one's own unborn child cancels the birth.
- MUTATE skips white and black cells with a warning.
- An overflowing inbox faults the receiver. The 128-walker limit stops the session.
- Limits reached during a commit are checked once the commit is complete.
- Finished walkers are kept for inspection, then pruned beyond 1024-2048 entries.
- An edit is pending work at its tick, so it can wake a finished or deadlocked session.
- One-shot disposal is one `stop-oneshots` event per walker.

## Server

- Client IDs must be 0-31.
- Two files declaring the same definition name are rejected.
- Asset paths containing `*`, `?` or `[` are rejected because scsynth expands them.
- Resume waits until 10 ms after the last scheduled time. Every open gated voice restarts, one-shots never do.
- Definitions are sent as bytes with `/d_recv`. Above 8192 bytes the message goes by path with `/d_load`, because macOS can refuse loopback datagrams over 9216 bytes.
- `octaves(STEP,MODE)` first returned the octave of unfolded fifths, which put most steps in the wrong octave because pitch folds fifths. It now returns the whole octaves of the step. Pieces written with the old values sound different.
- The `freq` binding is optional, for unpitched definitions. The spec required it.
- The `length` binding and the `persistent` lifetime are additions to the spec. The release message is still sent when a length was given. A note's length is not stored in snapshots or traces, so their formats are unchanged.
- A persistent node that has been silent for the watchdog time is freed quietly.
- HELIX still never starts a server. The opt-in live check uses one the user started.
- If a group ID is taken, HELIX tries up to 8 more, 65536 apart. After a reconnect it frees only its own old group.

## Editor

- Stepping is silent. Only Run sends sound.
- Return in a cell field commits the cell and returns to the grid. It does not step. With Command or Ctrl it goes on to the next cell. A rejected instruction stays in the field.
- The transport buttons never take keyboard focus, so grid keys keep working after a click.
- Piece settings and the walker dialog edit source lines, keep comments, and change nothing unless the result compiles.
- The grid follows the window size until someone zooms. `0` returns to that.
- Views label chromatic cells as `hue.lightness`, so colour is never the only cue.
- The editor uses Qt's Fusion style with one light palette on every platform, so it looks the same everywhere.
- A cell shows its instruction name above its arguments. Every cell uses the same two type sizes. Arguments that cannot fit end in an ellipsis; the Cell panel has the full text.
- A walker is an outline round its cell plus a badge with its ID and a heading arrow. The selected walker has the heavy outline and the filled badge. An ended walker has a dashed outline.
- Outside Topology the selected walker's last three cells carry fading outlines. Topology draws the recorded paths of every walker instead.
- Topology shows instruction names without arguments or colour tags. An arrow on the border between two cells means a walker crossed there; the middle of a cell stays clear for its name. Each move is drawn once, the selected walker's heavier. An arrow against a bar left or entered across the edge of the grid, an arrow against a ring is a jump, and a curve is a skip. Cells no walker has reached are lighter in weight and tone.
- Direction instructions are drawn as arrows. Their spelling in the source and the Cell panel does not change.
- A grid smaller than the view is centred, with a soft shadow and its row and column numbers round it. The numbers of the selection are bold and blue.
- The transport buttons carry drawn icons beside their labels. The status strip starts with a mark whose shape follows the transport: a triangle while playing, a diamond at a breakpoint, deadlock or limit, a hollow square otherwise.
- Alt-drag on the grid paints with the colour last chosen in the palette, one undo step per cell. Without a colour chosen it says so and paints nothing.
- The palette is drawn as rounded swatches. The chosen one has a dark outline and bold label.
- A cell that holds a walker badge shows one line fewer of arguments, so the badge never covers the instruction name.
- Hovering over a cell shows its full instruction, what it does, its position, colour and value, and any walker on it.
- File, Open example lists the pieces that come with HELIX. It looks inside the app bundle, beside the program, in `share/helix/examples`, then in the source tree it was built from.
- A right-click on the grid offers the cell actions from the Edit and Transport menus. It moves the cursor to the cell under the pointer unless that cell is already selected.
- Dropping one `.hlx` file on the window opens it, after the usual unsaved-changes question.
- A walker's badge shows its declared name when the cell has room, otherwise its number. Forked walkers always show a number.
- File, Open recent lists the last 8 pieces opened or saved. The list is a text file in the user's settings folder, or in `HELIX_CONFIG_DIR` if that is set.
- The Source tab numbers its lines. A line with an error has its number on red and the line tinted.
- A document that has never compiled cannot run, even if an earlier one could.
- The `AGL` framework that Qt 6.8 lists is left out of the link. Current macOS SDKs cannot link it and nothing here uses it.
