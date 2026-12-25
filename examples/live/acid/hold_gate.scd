// boustro supplies the written hold at node creation. Other clients can use gate alone.
{ |gate|
    var seconds = \i_boustroHold.ir(-1);
    var held = Trig1.ar(Impulse.ar(0), seconds.max(SampleDur.ir));
    var open = Select.ar(seconds >= 0, [DC.ar(1), held]);
    // Select the new gate immediately. K2A alone slews into the next sample.
    Select.ar(gate > 0, [K2A.ar(gate.min(0)), open])
}
