// Quiet gated sine used by the opt-in live test. Compile with:
//   sclang helix_live_test.scd
(
SynthDef(\helix_live_test, { |out = 0, freq = 440, gate = 1, amp = 0.05, pan = 0|
    var env = EnvGen.kr(Env.asr(0.01, 1, 0.15), gate, doneAction: 2);
    Out.ar(out, Pan2.ar(SinOsc.ar(freq) * env * Lag.kr(amp, 0.02), pan));
}).writeDefFile(thisProcess.nowExecutingPath.dirname);
0.exit;
)
