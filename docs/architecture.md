# Architecture

```text
source text -> parser -> Program (immutable) -> Machine -> events -> Player -> Client -> UDP
                                                   |                   ^
                                                   +-> trace, snapshot |  one worker thread in the editor
```

| Path | Contents |
|---|---|
| `src/lang` | Scanner, parser, expression compiler, canonical writer |
| `src/grid` | Shared-page grid, region cache, rectangle transforms |
| `src/time` | Fixed-point tuning, tick and time conversion |
| `src/vm` | Scheduler, instruction execution, traces, snapshots |
| `src/sc` | OSC, SynthDef metadata, UDP, server session, real-time player |
| `apps/cli`, `apps/editor` | Front ends |

`helix_core` has no Qt, sockets or clocks. `helix_sc` adds sockets and a clock interface that tests replace. Only the editor uses Qt.

## Scheduling

The machine is a single-threaded discrete-event simulator. Work is ordered by tick, round, walker ID, then local sequence.

1. Pick the earliest tick with work. Emit due releases in voice order, then apply queued edits.
2. Resolve collisions between walkers that share a cell.
3. Run each awake walker in ID order until it sleeps, blocks or ends. It reads the round-start grid through its own overlay, and its effects go to a private buffer.
4. Commit buffers in ID order: cells, kills, births, messages, waiters.
5. Repeat at the same tick while anything became runnable, then publish the tick's events together.

A fault discards that walker's buffer. A limit failure discards the whole open tick. Stepping suspends this same loop, so stepped and continuous runs give the same trace.

## Ownership

- `Program` is immutable and shared. It owns the source, operand tuples and original grid.
- `MachineState` is a plain value. Copying it is cheap because grid pages are shared until written. Snapshots serialise it in a versioned little-endian format, together with the source.
- Each voice belongs to one walker. Forked children own none.
- `Player` owns the machine, the server session and the checkpoints used by pause.
- `Client` owns one socket, one private group and the map from logical voices to node IDs. It ignores nodes it did not create. After a reconnect it avoids IDs from the lost session.

## Editor threads

The worker thread owns the `Player`. The UI posts tasks to it and receives two things back:

- the latest state, where newer replaces older, at most about 60 times a second
- path steps and log lines, which accumulate until the UI takes them

The source text is the document's only model. A grid edit replaces that cell's text, so comments survive and undo covers both. While the text has errors the last good program stays available.

A change to cells alone becomes a set of live edits at the next unsent tick. Any other change waits for a reset.
