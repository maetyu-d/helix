# SuperCollider

HELIX sends OSC to a scsynth you have started yourself. It does not start, quit or configure the server, and it has no DSP of its own.

**Status:** automated tests use a fake server and one local UDP socket. Separately, the command line and the editor have both played through a real scsynth 3.14.1 on macOS. See [the live test](#live-test) and [the results](test-report.md#live-scsynth).

## Instrument contract

```text
instrument glass "defs/glass.scsyndef" "glass" gated {
  freq freq
  gate gate
  out out 0
  param amplitude amp 0.0 0.2 16384
  param position pan -1.0 1.0 32768
}
```

The fields are the alias, the compiled file relative to the document, the definition's internal name, and the lifetime: `gated`, `oneshot` or `persistent`.

| Lifetime | Nodes |
|---|---|
| `gated` | One per note. It ends after its release |
| `oneshot` | One per note. It ends by itself |
| `persistent` | One per walker and instrument, kept between notes. See [below](#persistent-instruments) |

| Binding | Sends |
|---|---|
| `freq CONTROL` | Frequency in Hz. Leave it out for an unpitched sound such as a drum. Such an instrument sounds whatever the walker's pitch |
| `gate CONTROL` | 1 at start, 0 at release. Required for `gated` and `persistent`, not allowed for `oneshot` |
| `length CONTROL` | The note's length in seconds, sent with the start. -1 when it is not known. Optional, not allowed for `oneshot`. See [Timing](#timing) |
| `out CONTROL BUS` | A fixed bus number. Optional |
| `param NAME CONTROL MIN MAX DEFAULT` | `MIN + (MAX - MIN) * q / 65535`, where q is 0-65535 |

Your definition must meet these conditions:

- It is a compiled version 2 `.scsyndef` file (`SynthDef(...).writeDefFile`).
- Every mapped control exists under the given name.
- A gated definition frees itself after `gate` becomes 0.
- A persistent definition goes silent when `gate` becomes 0 and does not free itself.
- A one-shot frees itself.

HELIX sends the file's bytes to the server (`/d_recv`), so the server does not need to see your files. A file whose message would exceed 8192 bytes is loaded by its absolute path instead (`/d_load`), because some systems refuse larger datagrams. For such a file the server must be able to read that path.

The path must not contain `*`, `?` or `[`, because the server expands them.

Check files without a server:

```bash
build/release/helix check project.hlx --assets
```

## Playing

Start scsynth on the loopback interface, then:

```bash
build/release/helix run project.hlx --sc 127.0.0.1:57110 --until 3840
```

In the editor use Server > Connect. Opening a document never connects or plays.

Loading a definition **replaces** one with the same name on that server. Use a dedicated test server or unique names.

HELIX creates one private group and frees only that group and its own nodes. It never sends `/quit` or `/clearSched`. Ctrl+C cleans up the same way.

## Timing

Events are sent about 100 ms ahead as timestamped bundles, one per tick. A bundle that misses its time is sent at once with a `LATE` warning giving the delay. Parameter changes are not guaranteed to be sample-accurate. The strip shows the sent and audible ticks separately.

A release is a second message, so it can land a control block away from the exact time. To avoid that, bind `length`. The start then carries the note's length in seconds and the definition can time its own release:

```supercollider
SynthDef(\timed, { |freq = 440, gate = 1, len = -1, amp = 0.1, out = 0|
    var open = Select.kr(len >= 0, [gate, gate * Trig1.kr(1, len.max(0))]);
    Out.ar(out, SinOsc.ar(freq) * EnvGen.kr(Env.asr(0.01, 1, 0.1), open, doneAction: 2) * amp ! 2);
}).writeDefFile;
```

The length is known for `PLAY`. It is -1 for `HOLD`, and for a note that starts again after a pause, so the definition must still obey `gate`. HELIX sends the release message in every case.

## Persistent instruments

A `persistent` instrument has one node for each walker that plays it. The first note creates the node. Later notes send `/n_set` with the new frequency, `gate` 1 and the parameters, so the sound can glide or keep its phase. A release sets `gate` to 0 and leaves the node in place.

- Only one note per walker sounds at a time. A new note takes over the node, and the release of the older note is dropped.
- A node that stays silent for 30 seconds is freed without a warning. The next note makes a new one.
- Pausing frees the nodes with the group, as for other voices.
- `out` is sent only when the node is created.

Pausing returns to the first tick that has not sounded. Resuming starts held voices again, so their envelopes restart. One-shots are not repeated.

## Troubleshooting

| Symptom | Check |
|---|---|
| No `/status.reply` | scsynth is running with UDP on that port of 127.0.0.1 |
| `/notify` refused | The server's login limit (`-l`) is reached. Close other clients |
| Client ID refused | HELIX supports IDs 0-31 with the standard node ID layout |
| The server could not load a file | The file is a valid SynthDef. For a large file, the server process can also read its absolute path |
| Missing control | Names in the bindings match the SynthDef arguments exactly |
| Nodes stay after release | The envelope needs a `doneAction` that frees the synth. A watchdog frees overdue nodes after 30 seconds |
| Silence, no errors | Output bus, `amp` range, and frequency within 1-20000 Hz |
| `LATE` warnings | Other load on the computer, or a very dense tick |

## Live test

This is opt-in because it makes sound. A quiet sine definition and a short project are in `examples/live`.

An automated check plays eight short notes and fails unless every one started, ended by itself and was on time. Start a dedicated scsynth, then give its port:

```bash
HELIX_LIVE_PORT=57110 build/release/tests/helix_tests live
```

Without the variable the check is skipped, so it never makes sound in a normal test run. The summary line of `helix run --sc` also reports `started`, `ended` and `late`.

To use your own definition instead:

1. Start a dedicated scsynth.
2. Write a short project that uses your definition.
3. Run `check --assets`, then `run --sc` as above.
4. Record the server version, the definition and the outcome in [test-report.md](test-report.md).
