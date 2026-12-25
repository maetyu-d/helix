// Gain automation for boustro. A negative duration freezes a releasing node.
{ |amp, gate=1|
    var seconds = \boustroTime_amp.kr(0);
    var phase = Sweep.ar(T2A.ar(\t_boustroRamp_amp.tr(0)),
        (seconds > 0) / seconds.max(SampleDur.ir)).clip(0, 1);
    var level = Select.ar(seconds.abs > 0, [K2A.ar(amp), amp + ((\boustroTo_amp.kr(0) - amp) * phase)]);
    Gate.ar(level, gate)
}
