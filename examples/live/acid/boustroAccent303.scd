// Persistent acid bass inspired by Chris Kiefer (https://sccode.org/1-4Wz).
// open controls the step VCA. gate is reserved for releasing the persistent node.
SynthDef("boustroAccent303", { |out=0, freq=55, gate=1, t_hit=1,
    t_accent=0, open=1, slide=0, cutoff=420, sweep=2500, decay=0.16,
    rq=0.22, shape=0.25, pan=0, boustroTo_cutoff=420, boustroTime_cutoff=0, t_boustroRamp_cutoff=0|
    var amp = \amp.ar(0.1);
    var pitch = LagUD.kr(freq, slide, slide * (0.09/0.39)).clip(20, 12000);
    var hitEnv = Decay2.kr(t_hit, 0.003, decay);
    var memory = Decay2.kr(t_accent, 0.015, 0.32).clip(0, 1.6);
    var vco = XFade2.ar(Saw.ar(pitch * LFNoise1.kr(0.4).range(0.998, 1.002)),
        Pulse.ar(pitch, 0.48), shape * 2 - 1);
    var phase = Sweep.ar(T2A.ar(t_boustroRamp_cutoff), (boustroTime_cutoff > 0) / boustroTime_cutoff.max(SampleDur.ir)).clip(0, 1);
    var base = Select.ar(boustroTime_cutoff.abs > 0,
        [K2A.ar(cutoff), cutoff + ((boustroTo_cutoff - cutoff) * phase)]);
    var hz = (base + (sweep * (hitEnv + (0.55 * memory)))).clip(30, 16000);
    var filter = RLPF.ar(vco, hz, (rq / (1 + memory)).clip(0.08, 1));
    var level = EnvGen.kr(Env.asr(0.004, 1, 0.06), gate, doneAction: 2);
    var amplitude = 0.3 + (hitEnv * 0.7) + (memory * 0.15);
    OffsetOut.ar(out, Pan2.ar(LeakDC.ar((filter * 1.8).tanh), pan,
        level * Lag.kr(open, 0.001) * amplitude) * amp);
}).writeDefFile(thisProcess.nowExecutingPath.dirname);
