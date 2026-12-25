# Acid definitions

These six compiled SynthDefs come from the acid set of boustro, a sibling project. `acid.hlx` in the folder above plays them. Each `.scd` file here is the source of the `.scsyndef` beside it.

| Definition | Origin |
|---|---|
| `acidOto3091`, `kick_oto309`, `clapOto309`, `snareOto309` | otophilia, adapted by Bruno Ruviaro and Josh Mitchell for SCLOrkSynths |
| `hihatElectro` | Nathan Ho, adapted by Bruno Ruviaro and Josh Mitchell for SCLOrkSynths |
| `boustroAccent303` | Written for boustro, inspired by Chris Kiefer's [303 emulation](https://sccode.org/1-4Wz) |

The SCLOrkSynths files keep their original authorship and are under the GPL v3, included here as `LICENSE-SCLOrkSynths`. boustro changed their last line to write a compiled file, and gave `acidOto3091` a hold control so it can time its own release. [Pinned upstream source](https://github.com/SCLOrkHub/SCLOrkSynths/tree/6730c745971aa45c95d9b4cddfb4d5ca342774b3/SynthDefs)

To rebuild `acidOto3091` you also need `hold_gate.scd`. Its source loads that file from the folder above its own, as it sits in boustro, so move it there or change the path first.

## Using them from HELIX

- `boustroAccent303` is `persistent`. Bind HELIX's `gate` to its `open` control, because its own `gate` frees the node. A parameter fixed at 1 on `t_hit` restarts the filter on every note.
- `acidOto3091` is `gated`, with `length` bound to `i_boustroHold`.
- The kick, hat and clap have no frequency control, so they have no `freq` binding.
