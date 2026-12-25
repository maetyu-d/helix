# Acid definitions

These nine compiled SynthDefs come from the acid set of boustro, a sibling project. `acid.hlx` and `acidjazz.hlx` in the folder above play them. Each `.scd` file here is the source of the `.scsyndef` beside it.

| Definition | Origin |
|---|---|
| `acidOto3091`, `kick_oto309`, `clapOto309`, `snareOto309` | otophilia, adapted by Bruno Ruviaro and Josh Mitchell for SCLOrkSynths |
| `hihatElectro` | Nathan Ho, adapted by Bruno Ruviaro and Josh Mitchell for SCLOrkSynths |
| `fmBass` | Josh Mitchell, after Eli Fieldsteel's FM tutorials, for SCLOrkSynths |
| `sosTom` | Renick Bell, from Gordon Reid's Sound on Sound recipes, adapted by Bruno Ruviaro and Josh Mitchell for SCLOrkSynths |
| `boustroAccent303` | Written for boustro, inspired by Chris Kiefer's [303 emulation](https://sccode.org/1-4Wz) |
| `boustroHotrod309` | Written for boustro, after bernhard's [Hotroded Acid309](https://sccode.org/1-5d8) |

The SCLOrkSynths files keep their original authorship and are under the GPL v3, included here as `LICENSE-SCLOrkSynths`. boustro changed their last line to write a compiled file, and gave `acidOto3091` a hold control so it can time its own release. [Pinned upstream source](https://github.com/SCLOrkHub/SCLOrkSynths/tree/6730c745971aa45c95d9b4cddfb4d5ca342774b3/SynthDefs)

To rebuild `acidOto3091` or `boustroHotrod309` you also need `hold_gate.scd`, and for the second `ramp_level.scd`. The sources load those files from the folder above their own, as they sit in boustro, so move them there or change the paths first.

## Using them from HELIX

- `boustroAccent303` is `persistent`. Bind HELIX's `gate` to its `open` control, because its own `gate` frees the node. A parameter fixed at 1 on `t_hit` restarts the filter on every note.
- `acidOto3091` and `boustroHotrod309` are `gated`, with `length` bound to `i_boustroHold`.
- `acidOto3091` sweeps its filter `filterRange` octaves above the note, 6 by default. On a high note that passes the top of the audio band, and the filter runs away to a deafening, broken sound. Keep it to 3 or less, as both pieces do.
- `sosTom` adds an unshaped click six times as loud as `amp`. `acidjazz.hlx` turns `amp` down and `drumModeAmp` up, so the drum covers it.
- `fmBass` has a detuned `modRatio` of 1.51. A ratio of 2 keeps chords in tune.
- The kick, hat and clap have no frequency control, so they have no `freq` binding.
