// boustro interpretation of the drifting saw/ladder lead in bernhard's Acid309.
(
var gain = (thisProcess.nowExecutingPath.dirname +/+ "../ramp_level.scd").load;
var holdGate = (thisProcess.nowExecutingPath.dirname +/+ "../hold_gate.scd").load;
SynthDef("boustroHotrod309", { |out=0, freq=110, gate=1, amp=0.08, cutoff=600,
    wander=350, resonance=2.4, drive=2.5, pan=0, attack=0.002, release=0.1|
    var key = holdGate.(gate);
    var sweep = EnvGen.kr(Env.adsr(0.002, 0.38, 0.06, 0.09), A2K.kr(key));
    var center = freq * (2 ** (4 * sweep)) + cutoff + LFNoise1.kr(0.4, wander);
    var tone = MoogFF.ar(Saw.ar(freq), center.clip(40, 15000), resonance);
    var env = EnvGen.ar(Env.asr(attack, 1, release), key, doneAction: 2);
    OffsetOut.ar(out, Pan2.ar(LeakDC.ar((tone * drive).tanh), pan) * env * gain.(amp, key));
}).writeDefFile(thisProcess.nowExecutingPath.dirname);
)
