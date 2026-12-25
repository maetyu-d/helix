# HELIX 0.1 language

A program is a grid of cells. Walkers move across it, execute one cell at a time and turn position and colour into pitch in stacked fifths.

## File

UTF-8 text, LF or CRLF, up to 16 MiB. Keywords are case-sensitive. Blank lines and `//` comments are ignored outside quoted strings.

```text
helix 0.1
size 12 1
walker A 0 0 E RELATIVE
grid {
  WAIT(1) . . . . . . . . . . .
}
```

`size` and `grid` are required, as is at least one walker. The grid needs exactly the declared rows and columns.

| Declaration | Meaning | Default |
|---|---|---|
| `size W H` | 1-1024 each | required |
| `origin X Y` | Cell where F and O are zero | `0 0` |
| `root HZ` | 1-20000 | `440` |
| `bpm N` | 1-999, up to three fractional digits | `120` |
| `ppqn N` | Ticks per quarter note, 1-15360 | `960` |
| `seed N` | Unsigned 32-bit | `1` |
| `boundary wrap` or `wall` | Edge behaviour | `wrap` |
| `collision NAME` | `PASS BOUNCE SWAP CROSS FUSE SPLIT MUTATE` | `PASS` |
| `barrier NAME N` | `SYNC` group of 1-128 walkers | |
| `walker NAME X Y DIR MODE [INSTRUMENT]` | IDs start at 1 in declaration order | |
| `let NAME EXPR` or `let NAME(A,B) EXPR` | Name for an expression, with or without arguments, see [below](#names-for-expressions) | |
| `instrument ...` | See [supercollider.md](supercollider.md) | |

Directions are `E SE S SW W NW N NE`, numbered 0-7 clockwise. x grows east and y grows south.

## Cells

A cell holds an instruction, a colour and a signed 32-bit value. Cells are separated by spaces or tabs.

- `+` is a grey cell with value 0.
- `[3.1,-7].` is a dot with hue 3, lightness 1 and value -7.
- `[grey,5]WAIT(1)`, `[white].` and `[black].` name the other colours. White and black cells hold only a dot with value 0.

Hues are 0-11, lightness is 0-2. A black cell is an obstacle. Parenthesised arguments may contain spaces but not line breaks.

`helix fmt` writes the canonical form. It keeps comments and declaration order, and drops blank lines.

## Execution

A walker executes its cell, moves one step in its heading, then processes the colour it lands on. `PLAY`, `WAIT` and `REST` act at the old cell, move, then sleep at the new one. At an obstacle it tries the headings clockwise and keeps the first that is open. If all eight are blocked it parks until the grid changes.

Walkers awake at the same tick run in rounds. Within a round each sees the grid as it was when the round began, plus its own writes. Writes then land in ascending walker ID, so the highest ID wins a contested cell. Children, messages and resumed walkers take effect in the next round of the same tick.

### Pitch

`F` counts fifths and `O` counts octaves from the root. Hz is `root * 2^(O + frac(F * log2(3/2)))`, so a horizontal step is a pure fifth folded into one octave and a vertical step is an octave. Twelve fifths do not return to the start: the 23.46 cent comma stays unless `TEMPER` removes it.

| Mode | F and O |
|---|---|
| `ABSOLUTE` | Cell position relative to the origin, plus offsets |
| `RELATIVE` | Offsets only, updated by every step |
| `FREE` | Offsets only, steps change nothing |

`DRIFT(1)` is the initial state: crossing a wrapped edge keeps counting. `DRIFT(0)` uses the real coordinate difference at the edge instead.

### Colour

Entering a chromatic cell from another chromatic colour causes a transition. White keeps the previous colour and grey clears it. The hue change H runs 0-11, lightness change is taken modulo 3.

| Lightness change | Effect |
|---|---|
| 0 | Add H fifths, folded to -5..6 |
| 1 | Push raw H |
| 2 | Pop M, add folded H times M fifths |

`examples/live/colours.hlx` is a piece whose notes come only from colour.

In the editor, clicking a swatch paints the selection. Holding Alt (Option on a Mac) and dragging over the grid paints with the last colour used.

Regions are four-connected areas of one colour, measured without wrapping. Region visits count entries by the walker that asks.

### Expressions

Arguments and `{expr}` cells use 32-bit wrapping integers with C precedence: `?:`, `|| && | ^ &`, equality, comparison, shifts, `+ - * / %`, unary `+ - ! ~`. Decimal and `0x` literals. Division by zero gives 0 and a `DIV_ZERO` warning. At most 64 levels deep and 256 operations.

| Name | Value |
|---|---|
| `beat` | Ticks in one quarter note (`ppqn`), so `beat/2` is half a beat |
| `t n s` | Tick, PLAY and HOLD starts so far, instructions completed |
| `x y W H k d` | Column, row, width, height, walker ID, direction |
| `f o` | Effective fifth and octave |
| `h b v` | Hue and lightness (-1 if achromatic), stored value |
| `r0` to `r15` | Registers |
| `a` or `area`, `width height edge cx cy visits` | Properties of the connected same-colour region |
| `cell(X,Y) hue(X,Y) light(X,Y) op(X,Y) visits(X,Y)` | Value, hue, lightness, opcode ID, own landing count |
| `min(A,B) max(A,B) abs(A)` | Smaller, larger, value without its sign |
| `rand(N)` | Random whole number from 0 to N-1. 0 if N is below 1 |
| `seq(I,A,B,...)` | Value number I of the list, counting from 0 and starting again at the end |
| `pick(A,B,...)` | One value of the list at random |
| `euclid(K,N,I)` | 1 when step I of a rhythm has a hit, otherwise 0. K hits are spread evenly over N steps, the first on step 0 |
| `chance(P)` | 1 about P times in 100, otherwise 0. Each use is a new draw, also when P is 0 or 100 |
| `every(N,I)` | 1 when I is a multiple of N, otherwise 0. 0 if N is below 1 |
| `clamp(V,LOW,HIGH)` | V kept between LOW and HIGH. HIGH wins if LOW is above it |
| `ramp(I,N,FROM,TO)` | FROM on step 0, TO on step N-1, evenly spaced between, then again from FROM. FROM if N is below 2 |
| `bounce(I,N)` | Counts 0 up to N-1 and back down to 0, without repeating either end. 0 if N is below 2 |
| `fifths(STEP,MODE)` `octaves(STEP,MODE)` | The fifths and octaves that reach a step of a seven-note scale from its first note. Steps count from 0 and may be negative or above 6. Because pitch folds fifths into one octave, `octaves` is the whole octaves in STEP: 0 for steps 0-6, 1 for 7-13, -1 for -7 to -1 |
| `wrap(V,LOW,HIGH)` | V carried round from HIGH back to LOW, both included. LOW if HIGH is below it |
| `fold(V,LOW,HIGH)` | V turned back at LOW and HIGH, so it runs up and down between them. LOW if HIGH is not above it |
| `bit(V,I)` | 1 when bit I of V is set, otherwise 0. Bit 0 is the lowest. 0 if I is outside 0 to 31 |
| `rot(V,BY,WIDTH)` | The low WIDTH bits of V turned left by BY places, or right if BY is negative. Bits above WIDTH are dropped. WIDTH is kept between 1 and 32 |
| `lfsr(V,WIDTH)` | The next value of a shift register WIDTH bits wide. Starting anywhere, it visits every value of that width except 0 once and then repeats: 15 steps for width 4, 255 for width 8. 0 counts as 1. WIDTH is kept between 2 and 32 |

`seq(n,0,2,4)` steps on with every note. Every value in a list is worked out, even those not chosen.

`examples/live/nibble.hlx` makes its tunes and rhythm from `bit`, `rot` and `lfsr` alone.

`ROOT FIFTH(fifths(i,m)) OCT(octaves(i,m))` plays step `i` of a scale. Mode 0 is major, 1 dorian, 2 phrygian, 3 lydian, 4 mixolydian, 5 minor and 6 locrian. The scale is built from pure fifths unless the piece tempers it.

`rand` and `pick` draw from the walker's own generator, the one `?` and `SHUFFLE` use, so a piece repeats exactly for the same `seed`. A branch that is not taken draws nothing. Breakpoint conditions never draw.

### Names for expressions

```text
let tune seq(n,0,2,1,3)
let length n%4==0?beat:beat/2
```

A `let` line gives an expression a name for use in cells, breakpoint conditions and later `let` lines, as in `FIFTH(tune)`. It is worked out afresh at each use, by the walker that uses it, so it is a shorthand and not a stored value. A name cannot reuse a built-in name, and at most 256 are allowed. Each use counts its full length towards the 256 operations of the expression around it.

A name can take up to 8 arguments, written with no spaces in the brackets:

```text
let step t/(beat/4)
let hit(count,of) euclid(count,of,step)
...
IF(hit(3,8)) PLAY(beat/4)
```

Each use writes its arguments into the expression, so `hit(3,8)` means `euclid(3,8,t/(beat/4))`. An argument that appears twice is worked out twice, which matters for `rand`, `pick` and `chance`. An argument name cannot reuse a built-in name or an earlier `let` name, and a `let` line cannot use itself.

In the editor, a changed `let` line reaches a playing piece without a reset: every cell that uses the name is edited at the next free tick.

### Conditions

`IF(expr)` runs the next cell when the value is not zero and skips it when it is, still moving over it. For one thing or the other, use two:

```text
let hit euclid(3,8,t/beat)
...
IF(hit) PLAY(beat) IF(!hit) REST(beat)
```

After a `PLAY` the second `IF` already sees the next beat, so it rests there or lets the row start again.

## Opcodes

Generated from `include/helix/opcodes.def`, which the parser and debugger also use. IDs are frozen. `i` installs only opcodes without operands.

| ID | Spelling | Action |
|---|---|---|
| 0 | `.` | No operation |
| 1 | `>` | Set direction east |
| 2 | `↘` | Set direction south-east |
| 3 | `v` | Set direction south |
| 4 | `↙` | Set direction south-west |
| 5 | `<` | Set direction west |
| 6 | `↖` | Set direction north-west |
| 7 | `^` | Set direction north |
| 8 | `↗` | Set direction north-east |
| 9 | `@` | Terminate, no movement |
| 10 | `0` | Push 0 |
| 11 | `1` | Push 1 |
| 12 | `2` | Push 2 |
| 13 | `3` | Push 3 |
| 14 | `4` | Push 4 |
| 15 | `5` | Push 5 |
| 16 | `6` | Push 6 |
| 17 | `7` | Push 7 |
| 18 | `8` | Push 8 |
| 19 | `9` | Push 9 |
| 20 | `!` | Logical negation of pop |
| 21 | `#` | Two unit moves, skip the intermediate opcode |
| 22 | `$` | Drop top |
| 23 | `%` | Pop right then left, push remainder |
| 24 | `&` | Pop right then left, push bitwise AND |
| 25 | `*` | Pop right then left, push product |
| 26 | `+` | Pop right then left, push sum |
| 27 | `-` | Pop right then left, push difference |
| 28 | `/` | Reflect heading (dx,dy) to (-dy,-dx) |
| 29 | `:` | Duplicate top |
| 30 | `=` | Pop right then left, push equality |
| 31 | `?` | Heading becomes next random word modulo 8 |
| 32 | `ANCHOR` | Save effective F,O and orientation |
| 33 | `BR(dir, dir)` | Pop, zero takes the first heading, otherwise the second |
| 34 | `BROADCAST(expr)` | Send one word to every other surviving round-start walker |
| 35 | `COMMA` | Push trunc(F/12) |
| 36 | `COPY(expr, expr, expr, expr, expr, expr)` | Copy rectangle x,y,w,h to X,Y |
| 37 | `D` | Pop right then left, push quotient |
| 38 | `DILATE(expr, expr, expr, expr)` | One simultaneous four-neighbour dilation |
| 39 | `DISTANCE(expr)` | Push other.F-self.F then other.O-self.O |
| 40 | `DRIFT(expr)` | Nonzero enables unwrapped motion |
| 41 | `ERODE(expr, expr, expr, expr)` | One simultaneous four-neighbour erosion |
| 42 | `{expr}` | Push the result of a braced expression |
| 43 | `FIFTH(expr)` | Add orientation*q fifths |
| 44 | `FLOOD(expr, expr, expr, expr)` | Recolour the component at x,y to Hue,B |
| 45 | `FORK(dir)` | Clone this walker in a literal direction |
| 46 | `G` | Pop right then left, push greater-than |
| 47 | `HOLD` | Start a gated voice until RELEASE |
| 48 | `INST(instrument)` | Select a declared instrument |
| 49 | `INTERLEAVE(expr, expr, expr, expr, expr, expr, expr)` | Interleave two rectangles into the first location |
| 50 | `INV` | Negate orientation |
| 51 | `INVERT(expr, expr, expr, expr)` | Map chromatic cells to (11-hue,2-lightness) |
| 52 | `J` | Pop y then x, land directly |
| 53 | `JOIN(expr)` | Resume after the target walker ends |
| 54 | `KILL(expr)` | Terminate a walker at commit |
| 55 | `L` | Turn 90 degrees anticlockwise |
| 56 | `MERGE(expr)` | Fuse a walker into the caller at commit |
| 57 | `MIRRORX(expr, expr, expr, expr)` | Reverse columns |
| 58 | `MIRRORY(expr, expr, expr, expr)` | Reverse rows |
| 59 | `MOVE(expr, expr, expr, expr, expr, expr)` | Move rectangle x,y,w,h to X,Y |
| 60 | `O` | Pop right then left, push bitwise OR |
| 61 | `OCT(expr)` | Add q octaves |
| 62 | `PLAY(expr?)` | Start a voice and advance dt, default PPQN |
| 63 | `R` | Turn 90 degrees clockwise |
| 64 | `RECV` | Pop inbox front onto stack or block |
| 65 | `RELEASE` | Release all held voices of this walker |
| 66 | `REST(expr)` | Advance dt without triggering |
| 67 | `RETURN` | Restore the anchor |
| 68 | `ROLLX(expr, expr, expr, expr, expr)` | Cyclic right shift by q |
| 69 | `ROLLY(expr, expr, expr, expr, expr)` | Cyclic down shift by q |
| 70 | `ROOT` | Set effective F,O to zero |
| 71 | `ROTATE(expr, expr, expr, expr, expr)` | Clockwise q quarter turns |
| 72 | `S` | Exchange top two |
| 73 | `SEND(param, expr)` | Adjust active held voices of the selected instrument |
| 74 | `SET(param, expr)` | Store a clamped control value in the current bank |
| 75 | `SHUFFLE(expr, expr, expr, expr)` | Row-major Fisher-Yates |
| 76 | `SPAWN(expr, expr, dir)` | Create a fresh walker at X,Y |
| 77 | `STORE(expr, expr)` | Write a register |
| 78 | `SYNC(barrier)` | Wait at a declared barrier |
| 79 | `TEMPER` | Remove whole commas from F |
| 80 | `TILE(expr, expr, expr, expr, expr, expr, expr, expr)` | Fill X,Y,W2,H2 with the source tile |
| 81 | `TRACE(expr)` | Emit a debug record |
| 82 | `TRANSPOSE(expr, expr, expr, expr)` | Map (i,j) to (j,i) |
| 83 | `U` | Reverse heading |
| 84 | `WAIT(expr)` | Advance dt without triggering |
| 85 | `X` | Pop right then left, push bitwise XOR |
| 86 | `XOR(expr, expr, expr, expr, expr, expr)` | XOR source values into X,Y |
| 87 | `\` | Reflect heading (dx,dy) to (dy,dx) |
| 88 | `_` | Pop, zero east, otherwise west |
| 89 | `c` | sx sy dx dy: copy a complete cell |
| 90 | `e` | x y: replace with a grey dot |
| 91 | `g` | x y: push the stored value |
| 92 | `h` | x y hue: set hue modulo 12 |
| 93 | `i` | x y opcode: install an operand-free opcode |
| 94 | `l` | x y lightness: set lightness modulo 3 |
| 95 | `m` | sx sy dx dy: move a complete cell |
| 96 | `p` | x y value: replace the value |
| 97 | `w` | sx sy dx dy: swap complete cells |
| 98 | `\|` | Pop, zero south, otherwise north |
| 99 | `~` | Bitwise complement of pop |
| 100 | `IF(expr)` | Skip the next cell when the value is zero |

`STOP` is accepted for `@`, and the arrows `→ ↓ ← ↑` for `> v < ^`. Rectangle calls start with x, y, w, h.

## Limits

Per tick: 4096 instructions per walker, 1024 rounds, 4194304 bulk cell visits, 8192 events, 128 walkers. Exceeding any of them stops the session and discards the open tick, so a loop needs a `WAIT`, `REST` or `PLAY`. Stacks and inboxes hold 1024 words, and overflowing either faults its owner.
