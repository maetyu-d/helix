# Test report

Revision 0.1.0, 25 December 2026. Apple M1, 8 cores, 16 GB, macOS 26.4, Apple clang 21, CMake 4.3, Qt 6.8.3.

## Results

| Run | Result |
|---|---|
| Release, clean copy, warnings as errors | 12 of 12 CTest suites passed |
| Address and undefined-behaviour sanitisers, headless | 12 of 12 passed |
| Release with editor | 13 of 13 passed |
| Editor cases, address and undefined-behaviour sanitisers | 36 of 36 passed, each in its own process |
| Editor cases, thread sanitiser | 36 of 36 passed, no races reported. The Qt kit itself is not instrumented |
| `cmake --install` with editor | Installed app started with its own Qt, signature valid |
| `cpack`, headless | Archive holds the CLI, docs and examples |

The headless suites contain 156 cases. Every conformance case A01-D01 and T01-T04 has a test. All 101 opcodes execute.

Source, OSC, SynthDef and snapshot decoding get bounded random-input tests with fixed seeds. No coverage-guided fuzzer has been run. The reference traces were recorded by HELIX itself, so they detect changes but do not independently prove correctness.

## SuperCollider coverage

| Coverage | Status |
|---|---|
| Fake server and fake clock: handshake, timeouts, delayed and lost replies, voices, pause, reconnect, cleanup | Automated, passing |
| Real UDP between two local sockets, 60 KiB datagram | Automated, passing |
| Live scsynth, command line | Run by hand on 2026-12-25, passing. See [below](#live-scsynth) |
| Live scsynth, editor | Run by hand on 2026-12-25, passing after two display fixes. See [below](#live-scsynth) |

## Benchmark

256 x 256 grid, 64 walkers, release build, headless (`helix_bench`). One run on the computer above, with other work in progress.

| Measure | Value |
|---|---|
| Compile source | 21 ms |
| Run 832,970 instructions over 723 ticks | 211 ms (254 ns each) |
| Snapshot, 6.5 MB | 226 ms |
| Peak memory of the whole process | 113 MB |

All 64 walkers of this random program end in a fault by tick 723, so it is a load test and not a musical one.

## Feature checklist

| Stage | State |
|---|---|
| 1 Parser, writer, CLI | Done |
| 2 Bytecode, stack, movement, debugger | Done |
| 3 Tuning, colours, regions, logical time | Done |
| 4 Mutable cells and transforms | Done |
| 5 Scheduler, messages, barriers, collisions, snapshots | Done |
| 6 OSC adapter and voice manager | Done. Fake-server suite passes, live command-line test passed separately |
| 7 Editor and document workflow | Done, see limitations |
| 8 Packaging and documentation | Done on macOS with Apple silicon only |

## Known limitations

- The live tests use two simple definitions, one gated and one one-shot.
- The first [GitHub build](https://github.com/maetyu-d/helix/actions/runs/51803400542) passed the headless suites on Ubuntu 24.04 (release and sanitised), macOS 15 and Windows Server 2022. Its Linux editor job stopped at configure, because Ubuntu's Qt 6.4 lacks the packaging option used. That step is now skipped before Qt 6.5, and the [next build](https://github.com/maetyu-d/helix/actions/runs/51803797809) passed all 13 editor-build suites there, without a display.
- The editor on Windows, live scsynth on Windows and Linux, and Intel Macs are untested.
- The editor's Connect dialog has no automated test.
- Editor tests use Qt's offscreen platform. On native macOS launching, drawing, menus, clicks and typing in the instruction field were checked. The completion list, other keys and VoiceOver were not.
- The macOS app has an ad hoc signature and is not notarised, so other Macs will block it at first.
- The app has no icon and is not registered for `.hlx` files.
- A long instruction is shortened in its cell. The Cell panel shows it in full.
- Snapshots are available through the CLI, not the editor.

## Live scsynth

Run by hand on 2026-12-25. It is not part of CTest.

| Item | Value |
|---|---|
| Server | scsynth 3.14.1, macOS, 48 kHz, `-u 57110 -B 127.0.0.1 -R 0 -D 0 -i 0 -o 2` |
| Definition | `helix_live_test`, a gated sine written for this test with the user's approval. Source and compiled file in `examples/live` |
| Command | `build/release/helix run examples/live/live.hlx --sc 127.0.0.1:57110 --until 7680` |

A second OSC client recorded the server's own notifications and read back each synth's controls.

| Check | Outcome |
|---|---|
| Handshake, definition load, private group | Passed |
| Pitch | 220, 330, 247.5 and 220 Hz, as expected |
| Live control | Held note's `amp` went from 0.05 to 0.08 |
| Release | Every synth freed itself after its gate closed |
| Late bundles | 0 |
| Normal finish | HELIX's group and synths gone, the other client's group untouched |
| Ctrl+C during the held note | Same cleanup |

After Ctrl+C the server logged one `/n_set Node not found`. This fits a control change already queued on the server when its synth was freed. It is harmless, and HELIX never sends `/clearSched`.

The user confirmed hearing the notes through the built-in speakers on a repeat run the same day. The sound was not recorded or measured.

### Editor

Run by hand the same day against the same kind of server, with a looping version of the piece. The menus, dialog and cell inspector were driven through macOS accessibility, and the server's notifications were recorded as above.

| Check | Outcome |
|---|---|
| Opening the document | Silent, no connection |
| Server > Connect | Connected, no sound |
| Play | 220 and 330 Hz alternating, as written |
| Changing `FIFTH(1)` to `FIFTH(2)` while playing | Took effect without stopping, pitches as expected |
| Pause and resume | Silent at once, then the rest of the interrupted note |
| Reset, disconnect while playing, close the window while playing | HELIX's group and synths gone each time, the other client's group untouched |

The test found two display faults, both fixed: the strip kept an old synth count while stopped, and the "Connected" message stayed after disconnecting. `editor.server_strip_follows_the_server_while_stopped` covers both, and also a server that stops replying.

### One-shots, load and server loss

`examples/live/wander.hlx` was played twice the same day from the command line through the built-in speakers, with `--until 46080`. Each run started 77 notes, none late, and left no notes or groups of its own behind. The user heard both voices.

`examples/live/round.hlx` was played once the same way, with `--until 49920`: 183 notes, none late, nothing left behind. The user heard the three voices enter one after another.

`examples/live/euclid.hlx` was played once the same way, with `--until 53760`: 285 notes, none late, nothing left behind. The user heard three different rhythms. Changing a `let` line during live sound has not been tried.

`examples/live/dice.hlx` was played twice the same way, with `--until 49920`: 203 notes each time, none late, nothing left behind. The user heard it. It was then played from the editor on the same kind of server, through Connect and Play, and notes were seen starting and ending on the server.

`examples/live/arc.hlx` was played twice the same way, with `--until 46080`: 216 notes each time, none late, nothing left behind. The user heard it.

`examples/live/scale.hlx` was played once the same way, with `--until 48000`: 125 notes, none late, nothing left behind. The user heard it.

`examples/live/hits.hlx` was played once the same way, with `--until 51840`: 311 notes, none late, nothing left behind. The user heard all three voices.

`examples/live/colours.hlx` was played aloud from the editor on scsynth 3.14.1 and heard by the user. Its note counts were not measured in that run.

The opt-in live check (`HELIX_LIVE_PORT=57111 helix_tests live`) passed on scsynth 3.14.1: 8 notes started, 8 ended by themselves, none late. On the same server a definition that ignores `gate` and ends only from the `length` binding also ended all 8 of 8 notes. Both loaded their definitions as bytes. `examples/live/acid.hlx` ran for eight seconds on the same server from the command line: 104 notes started, none late, no server errors. It uses a persistent bass, a lead with a `length` binding and three drums without `freq`. Whether the user heard it is not recorded.

The first version of `examples/live/acidjazz.hlx` was played aloud and the user reported broken, too loud sounds. An offline render of each voice (`scsynth -N`) showed the cause: the lead's filter became unstable and its output went to infinity, and the tom peaked at +2.4 dB. The present version was rendered the same way for 64 bars: no sample was invalid or above full scale, for the mix or for any voice, and the mix stayed about 2 dB below full scale. That version was then played from the editor. A 16-bar calm section was added afterwards and the piece rendered again for 80 bars, two full rounds of both sections: still no invalid sample and none above full scale, with the mix 2.5 dB below it. The version with the calm section was then played from the editor and the user approved it. Two-bar transitions between the sections were added after that and rendered for 80 bars with the same result, the mix 3.2 dB below full scale. The version with the transitions was played from the editor and the user approved it.

`scale.hlx` was heard before the `octaves` fix, so what was heard then had most steps in the wrong octave. It has not been played since.

Under the address sanitiser with four cases running at once, `breakpoints` failed once (it stopped one instruction early) and `timestep_run_and_pause` failed once on an earlier day. Neither failed again: `breakpoints` then passed 22 runs in a row, 14 of them with other cases running beside it. The cause is not known.

Run by hand the same day from the command line, against scsynth playing into a silent virtual device. These projects are not kept in the repository.

| Case | Outcome |
|---|---|
| One-shot definition, 16 notes | Every synth freed itself, none late |
| 100 walkers, 8000 notes in 5 seconds | None late, everything cleaned up. Voices beyond the 128 limit were freed early with a warning each, as designed |
| Server killed during playback | Reported as `TRANSPORT` after about 3 seconds, exit code 5 |
| Fresh server afterwards | Connected and played normally |

`bit`, `rot` and `lfsr` were added. The tap table behind `lfsr` was checked once outside the test suite for every width from 2 to 32: each gives the full cycle. The suite checks widths 2 to 12. `examples/live/nibble.hlx` passes `check --assets` and a 16-bar dry run without warnings; its bass hits fall on the steps of its pattern and move one place each bar. It was then played aloud from the command line on scsynth 3.14.1 and the user approved it. During these checks the editor case `breakpoints` failed twice when the suites ran side by side, both times waiting at `workflow.cpp:451`, and passed every time it ran alone or in a rerun. The cause has not been found.

`examples/live/glasshouse.hlx`, a piece in six sections on the acid set, passes `check --assets` and a 68-bar dry run without warnings. Its note counts per section match its form, and the pad and bell pitches match the chord of every two bars. A 68-bar offline render has no invalid sample and none above full scale, the mix 2.2 dB below it. It was then played from the editor and the user approved it. Writing it showed that a walker which repaints the grid at a bar line is seen by the other walkers only after the notes they start on that same tick, so this piece repaints one tick early. `acidjazz.hlx` had repainted on the bar line, so the first note of each of its bars took the chord of the bar before. It now repaints one tick early too: the bass note that opens the calm section changed from A to F, the root of its chord. An 80-bar render of it is still clean, the mix 2.3 dB below full scale. The corrected version has not been played aloud.

The Topology view was redrawn after the user called it a mess: paths ran through the labels. `topology_labels_clear` checks that the middle of a crossed cell stays clear and that its border carries the arrow. Pictures of `glasshouse.hlx`, `ensemble.hlx` and a scratch piece with a jump and a two-way path were looked at; the skip was looked at in an earlier drawing of the same change. On the final code all 37 editor cases pass one by one and under both sanitisers. `timestep_run_and_pause` failed once beside the sanitiser runs and then in some runs alone. The test read the transport label before the queued update reached it. It now waits for the label, and 30 repeats had no failure.
