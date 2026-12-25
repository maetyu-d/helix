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

The fields are the alias, the compiled file relative to the document, the definition's internal name, and `gated` or `oneshot`.

| Binding | Sends |
|---|---|
| `freq CONTROL` | Frequency in Hz. Required |
| `gate CONTROL` | 1 at start, 0 at release. Required for `gated`, not allowed for `oneshot` |
| `out CONTROL BUS` | A fixed bus number. Optional |
| `param NAME CONTROL MIN MAX DEFAULT` | `MIN + (MAX - MIN) * q / 65535`, where q is 0-65535 |

Your definition must meet these conditions:

- It is a compiled version 2 `.scsyndef` file (`SynthDef(...).writeDefFile`) that scsynth can read at the same absolute path.
- Every mapped control exists under the given name.
- A gated definition frees itself after `gate` becomes 0.
- A one-shot frees itself.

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

Pausing returns to the first tick that has not sounded. Resuming starts held voices again, so their envelopes restart. One-shots are not repeated.

## Troubleshooting

| Symptom | Check |
|---|---|
| No `/status.reply` | scsynth is running with UDP on that port of 127.0.0.1 |
| `/notify` refused | The server's login limit (`-l`) is reached. Close other clients |
| Client ID refused | HELIX supports IDs 0-31 with the standard node ID layout |
| `/d_load` fails | The server process can read that absolute path |
| Missing control | Names in the bindings match the SynthDef arguments exactly |
| Nodes stay after release | The envelope needs a `doneAction` that frees the synth. A watchdog frees overdue nodes after 30 seconds |
| Silence, no errors | Output bus, `amp` range, and frequency within 1-20000 Hz |
| `LATE` warnings | Other load on the computer, or a very dense tick |

## Live test

This is opt-in because it makes sound. A quiet sine definition and a short project are in `examples/live`. To use your own definition instead:

1. Start a dedicated scsynth.
2. Write a short project that uses your definition.
3. Run `check --assets`, then `run --sc` as above.
4. Record the server version, the definition and the outcome in [test-report.md](test-report.md).
