// typst watch deck/deck.typ deck/deck.pdf
#import "theme.typ": *

// Drops the optional code-screenshot slides (The DP in Code, Composition in Code).
#let HIDE_SLIDES = true

#show: deck.with(title: "Vimficiency", author: "Ricky Zhang")

#title-slide(
  [Vimficiency],
  subtitle: [The best plugin for improving your Vim efficiency],
  note: [Ricky Zhang \ github.com/TheRickyZhang/Vimficiency],
)

#toc()

#group[Motivation]

#slide([Motivation For Vimficiency])[
  #block(height: 1fr, grid(columns: (1fr, auto), rows: 100%, column-gutter: 1cm)[
    - When learning the Vim language, I found it very difficult to improve my usage
    - New grammar takes deliberate effort: you must first discover that a motion exists, then integrate it into daily use
    - Habits plateau: once you are fast at what you know, nothing pushes you to look for better
    - How can we master Vim efficiently?
  ][
    #image("images/vim-cheat-sheet.png", height: 100%)
  ])
]

#slide([Learning Environment])[
  - Existing educational tools for Vim are static
    - Reading material (vimtutor, _Practical Vim_) covers fixed topics, where synthesis is left to the reader
    - VimNinja and VimGolf have real but limited examples of efficient solutions
  - What we want is a general tool that works dynamically in our real-time use of Vim
  - Whatever the interface, the core is finding an optimal sequence that matches the end result of your buffer interactions: a search problem
]

#group[Algorithm]

#slide([Algorithmic Idea])[
  - Goal: the minimal-effort Vim sequence from one buffer state to another
  - Effort is a function of the keys the user presses
  - Find a shortest path in a graph where buffer states are nodes and Vim commands are weighted, directed edges
  - The search space is too large to exhaust, so we need a heuristic search; A\* is a reasonable start
  #v(1fr)
  #path-graph(
    state(("int x;", "aa b cc"), (0, 0)),
    edge("j", cost: 1),
    state(("int x;", "aa b cc"), (1, 0)),
    edge("w", cost: 1),
    state(("int x;", "aa b cc"), (1, 3)),
    edge("e", cost: 1),
    state(("int x;", "aa b cc"), (1, 6)),
  )
  #v(1fr)
]


#slide([Edits Are Difficult])[
  - Movement is relatively simple, but edits (changing the contents of the buffer) need a lot more consideration
  - Edit distance to the goal buffer is too expensive to recompute at every step, and arbitrary edits make the state space intractable
  - Instead, we resolve an edit by deleting a run of text then typing its replacement, so we first plan which runs to delete, type, and move over
  #v(1fr)
  #let stage(head, body, note: none, fill: white) = box(width: 100%, height: 3.6cm, fill: fill, stroke: 1pt + soft, radius: 8pt, inset: 12pt, align(center + horizon, {
    set par(leading: 0.5em)
    stack(
      spacing: 10pt,
      text(size: 18pt, weight: "semibold", head),
      text(size: 15pt, body),
      if note != none { text(size: 12pt, fill: soft, note) },
    )
  }))
  #grid(
    columns: (6cm, 1fr, 6cm, 1fr, 6cm, 1fr, auto),
    column-gutter: 4pt,
    align: horizon + center,
    stage([session], [initial → goal buffer, \ user sequence]),
    edge(""),
    stage([partition], [find optimal diffs \ with coarse calculation], fill: rule-color),
    edge(""),
    stage([search], [full shortest path \ search over moves \ / edits / combines], fill: rule-color),
    edge(""),
    stack(spacing: 8pt, text(size: 18pt, weight: "semibold")[results], raw("cwxx…")),
  )
  #v(1fr)
]

#group[Partition]

// Costs on the seal slides are the planner's own.
#let del(t) = (t, rgb("#a12d2d"))
#let ins(t) = (t, rgb("#2c7040"))

#slide([Partitioning the Session])[
  - We can split a large change into alternating movements and edits, called a partition
  - The best partition isn't always the one that changes the least
  - Keeping more text means more edits and mode switches, when a clearer motion boundary might make retyping more worth it
  #v(1fr)
  #let code(..pieces) = marked-buffer(size: 18pt, row: 19pt, (pieces.pos(),))
  #let change(from, to) = grid(columns: 3, column-gutter: 10pt, align: horizon, code(from), sym.arrow.r, code(to))
  #let head(body) = text(size: 15pt, fill: soft, body)
  #let comment(body) = grid.cell(align: top, inset: (top: 9pt), text(size: 15pt, body))
  #grid(
    columns: (auto, 1fr, 1fr),
    inset: (x, y) => (left: if x == 0 { 0pt } else { 16pt }, y: 5pt),
    align: horizon,
    stroke: (x, y) => if y > 0 { (top: 1pt + rule-color) },
    head[change], change("aa bb cc", "xx bb zz"), change("function", "blunder"),
    head[keep the match],
    code(del("aa"), ins("xx"), " bb ", del("cc"), ins("zz")),
    code(del("f"), ins("bl"), "un", del("ction"), ins("der")),
    head[retype it],
    code(del("aa bb cc"), ins("xx bb zz")),
    code(del("function"), ins("blunder")),
    [],
    comment[We decide whether to include bb in the change, or not.],
    comment[Here, aa = f, bb = un, cc = ction \ Both share un, but most people would prefer to delete the entire word],
  )
  #v(1fr)
]

// Greedy is MyersDiff.
// A merge threshold of 3 or less fixes the first example; none from 1 to 30 fixes the second.
#slide([Why Not Greedy?])[
  - My initial idea was to minimize edit distance, similar to Myers algorithm, with some heuristics
  - For instance, try merging edits that were 4 or less characters apart
  #v(1fr)
  #let code(..pieces) = marked-buffer(size: 20pt, row: 24pt, (pieces.pos(),))
  #cols(
    gutter: 1cm,
    card(stack(
      spacing: 14pt,
      text(weight: "semibold")[Greedy],
      code("solve(", del("int l, int "), ins("l, "), "r)"),
      code("if (", del("lef"), ins("righ"), "t && ", del("righ"), ins("lef"), "t)"),
    )),
    card(stack(
      spacing: 14pt,
      text(weight: "semibold")[Better],
      code("solve(", del("int "), "l, ", del("int "), "r)"),
      code("if (", del("left && "), "right", ins(" && left"), ")"),
    )),
  )
  #v(1fr)
  #align(center)[
    Greedy ignores word boundaries, so it produces unintuitive solutions

    Ultimately, we need to account for Vim boundaries that shape our costs
  ]
  #v(1fr)
]

#slide([A DP Partition])[
  - We can use a DP to estimate the best partition while being Vim-aware
  - Define insert$[i][j]$ and normal$[i][j]$ as the minimum cost with $i$ initial char consumed and $j$ goal chars produced in insert mode and normal mode, respectively. Then we have the following transitions:
    #set list(spacing: 0.8em)
    #let mode(m) = box(width: 2.2cm, m)
    #let step(name, from, to, idx) = [#box(width: 14.5cm, name)#mode(from)$(i, j) ->$ #mode(to)#idx]
    - #step([Move over $k$ matching characters], [normal], [normal], $(i + k, j + k)$)
    - #step([Delete $k$ characters], [normal], [normal], $(i + k, j)$)
    - #step([Change $k$ characters (and type one)], [normal], [insert], $(i + k, j + 1)$)
    - #step([Enter insert mode (and type one)], [normal], [insert], $(i, j + 1)$)
    - #step([Type one character], [insert], [insert], $(i, j + 1)$)
    - #step([Leave insert mode], [insert], [normal], $(i, j)$)
  - We type a character for change and enter to avoid cycles with insert and normal on the same indexes.
]

#slide([Limiting the Transitions])[
  #let keys(..names) = names.pos().map(n => raw(n)).join(h(9pt))
  #let head(body) = text(size: 15pt, fill: soft, body)
  #let scopes = grid(
    columns: (auto, auto, auto),
    inset: (x, y) => (left: if x == 0 { 0pt } else { 16pt }, y: 8pt),
    align: left + horizon,
    stroke: (x, y) => if y > 0 { (top: 1pt + rule-color) },
    [], head[move], head[delete],
    [character], keys("l"), keys("x"),
    [word], keys("w", "e"), keys("dw", "de"),
    [WORD], keys("W", "E"), keys("dW", "dE"),
    [line], keys("j", "$"), keys("dd", "D", "gJ"),
    [paragraph], keys("}"), keys("dap"),
  )
  // Cost of {k}dw for k = 1 to 16. The penalties are COUNT_LADDER_32NDS.
  #let penalties = (0, 13, 24, 33, 41, 48, 55, 61, 67, 72, 77, 82, 86, 90, 93, 96).map(p => p / 32)
  #let costs = {
    let (unit, step, most) = (10.5pt, 16pt, 8)
    let (width, height) = (16 * step + 6pt, most * unit)
    let tick(body) = text(size: 12pt, fill: soft, body)
    // Beside the last bar, level with the middle of its part in that color.
    let part(y, color, body) = place(dy: height - y * unit - 16pt, box(height: 32pt, align(horizon, grid(
      columns: 2, column-gutter: 5pt, align: horizon,
      rect(width: 9pt, height: 9pt, fill: color), text(size: 13pt, par(leading: 0.35em, body)),
    ))))
    grid(
      columns: (44pt, width, 66pt),
      column-gutter: 5pt,
      row-gutter: (7pt, 4pt, 4pt),
      align: center,
      [],
      text(size: 15pt)[Cost of #raw("{count}dw")],
      [],
      box(width: 100%, height: height, {
        for y in range(0, most + 1, step: 2) {
          place(top + right, dy: height - y * unit - 7pt, box(height: 14pt, align(horizon, tick(str(y)))))
        }
        place(left + horizon, tick[cost])
      }),
      box(width: width, height: height, {
        for y in range(2, most + 1, step: 2) {
          place(dy: height - y * unit, line(length: 100%, stroke: 0.75pt + rule-color))
        }
        for (i, penalty) in penalties.enumerate() {
          let keys = 2 + if i == 0 { 0 } else { str(i + 1).len() }
          let bar(from, size, color) = place(dx: i * step + 6pt, dy: height - (from + size) * unit, rect(width: 10pt, height: size * unit, fill: color))
          bar(0, keys, soft)
          if penalty > 0 { bar(keys + 0.1, penalty - 0.1, accent) }
        }
        place(line(end: (0pt, height), stroke: 1.2pt + ink))
        place(dy: height, line(length: 100%, stroke: 1.2pt + ink))
      }),
      align(left, box(width: 100%, height: height, {
        part(5.5, accent)[count \ penalty]
        part(2, soft)[keys]
      })),
      [],
      pad(x: 3pt, grid(columns: (step,) * 16, align: center, ..range(1, 17).map(k => text(size: 10.5pt, fill: soft, str(k))))),
      [],
      [],
      tick[count],
      [],
    )
  }
  // Where each motion lands on this line.
  #let line-text = "int m = (l+r) / 2;".clusters()
  #let landings = (
    ("w", (0, 4, 6, 8, 9, 10, 11, 12, 14, 16, 17)),
    ("e", (2, 4, 6, 8, 9, 10, 11, 12, 14, 16, 17)),
    ("W", (0, 4, 6, 8, 14, 16)),
    ("E", (2, 4, 6, 12, 14, 17)),
  )
  #let w = 18pt
  #let index = grid(
    columns: (26pt,) + (w,) * line-text.len(),
    align: center + horizon,
    inset: (y: 5pt),
    stroke: (x, y) => if y > 0 { (top: 1pt + rule-color) },
    [], ..line-text.map(c => text(size: 16pt, raw(c))),
    ..landings.map(((motion, at)) => (
      text(size: 16pt, raw(motion)),
      ..range(line-text.len()).map(p => if p in at { circle(radius: 4pt, fill: soft) }),
    )).flatten(),
  )
  #set text(size: 18pt)
  #grid(
    columns: (1fr, 1.15fr),
    column-gutter: 1.2cm,
    [
      - Only consider a few primitive commands, and cap counts at 16
      - dd and dap can delete what is before the cursor, so we restrict them to only apply at the start. This is easier with push DP
      #v(14pt)
      #align(center, scopes)
    ],
    [
      - Cost is keys pressed plus a count penalty
      #align(center, costs)
      #v(8pt)
      - A buffer index precomputes where each movement and delete lands, so counts are looked up efficiently
      #align(center, index)
    ],
  )
]

// The planner's own path through this line of first_true -> last_true.
// 311 out of one (i, j): 146 moves, 113 deletes, 49 changes, enter, type and exit.
#slide([DP Runtime])[
  - Let $n$ be size of initial buffer and $m$ be size of goal buffer
  - We have a finite number of transitions (at most 311). So our runtime is $O(311 n m)$
  #v(1fr)
  #let initial = "int m = (l+r) / 2;".clusters()
  #let goal = "int m = l + (r-l) / 2;".clusters()
  #let (w, h) = (24pt, 14pt)
  #let delete = del("").at(1)
  #let type = ins("").at(1)
  #let move = rgb("#2b62b5")
  // Runs between grid corners (i, j): i initial characters consumed, j goal characters produced.
  #let dots = (array: (0.1pt, 5pt))
  // Dotted runs are other paths the DP explores.
  #let run(from, to, color, taken: true, shift: (0pt, 0pt)) = {
    let at((i, j)) = (j * w + shift.at(0), i * h + shift.at(1))
    let (thickness, dash) = if taken { (3.5pt, "solid") } else { (2.6pt, dots) }
    place(line(start: at(from), end: at(to), stroke: (paint: color, thickness: thickness, dash: dash, cap: "round")))
  }
  // Axis characters, with [from, to) in the color of the step that covers them.
  #let axis(chars, from, to, color) = chars.enumerate().map(((k, c)) => {
    let changed = from <= k and k < to
    text(size: 13pt, fill: if changed { color } else { ink }, weight: if changed { "bold" } else { "regular" }, raw(c))
  })
  // The command that produces a run, or the text it types.
  #let tag(i, j, color, keys, size: 14pt) = place(dx: j * w, dy: i * h, box(fill: white, outset: (x: 1.5pt, y: 0.5pt), text(size: size, fill: color, weight: "bold", raw(keys))))
  #let whole(before, changed, after, color) = text(size: 16pt, raw(before) + text(fill: color, weight: "bold", raw(changed)) + raw(after))
  #let graph = grid(
    columns: (22pt, auto),
    row-gutter: (10pt, 4pt),
    [], align(center)[#whole("int m = ", "(l+r", ") / 2;", delete) ~→~ #whole("int m = ", "l + (r-l", ") / 2;", type)],
    [], grid(columns: (w,) * goal.len(), align: center, ..axis(goal, 8, 16, type)),
    grid(rows: (h,) * initial.len(), columns: (22pt,), align: center + horizon, ..axis(initial, 8, 12, delete)),
    box(width: goal.len() * w, height: initial.len() * h, {
      for (i, a) in initial.enumerate() {
        for (j, b) in goal.enumerate() {
          place(dx: j * w, dy: i * h, rect(width: w, height: h, stroke: 0.75pt + rule-color, fill: if a == b { rule-color } else { white }))
        }
      }
      let other = run.with(taken: false)
      // Keep l, + and r, with an edit around each.
      other((8, 8), (9, 8), delete, shift: (5pt, 0pt))
      other((9, 8), (10, 9), move)
      other((10, 9), (10, 10), type)
      other((10, 10), (11, 11), move)
      other((11, 11), (11, 13), type)
      other((11, 13), (12, 14), move)
      other((12, 14), (12, 16), type, shift: (0pt, -5pt))
      tag(8.05, 8.4, delete, "x")
      tag(8.95, 8.8, move, "l")
      tag(10.2, 9.2, type, "␣")
      tag(9.95, 10.8, move, "l")
      tag(9.85, 11.75, type, "␣(")
      tag(10.95, 13.8, move, "l")
      tag(10.55, 14.7, type, "-l")
      // Delete and retype the rest of the line.
      other((12, 8), (18, 8), delete)
      other((18, 8), (18, 22), type)
      tag(14.4, 7.3, delete, "D")
      tag(16.7, 10.4, type, "l + (r-l) / 2;")
      run((0, 0), (8, 8), move)
      run((8, 8), (12, 8), delete)
      run((12, 8), (12, 16), type)
      run((12, 16), (18, 22), move)
      tag(2.9, 4.4, move, "3w")
      tag(9.4, 7, delete, "4x")
      tag(12.25, 10.2, type, "l + (r-l")
      tag(13.9, 19.2, move, "$")
    }),
  )
  #let mark(color, thickness: 3.5pt, dash: "solid") = line(length: 26pt, stroke: (paint: color, thickness: thickness, dash: dash, cap: "round"))
  #let legend = grid(
    columns: 2,
    column-gutter: 9pt,
    // Colors, then line styles and cells.
    row-gutter: (10pt, 10pt, 24pt, 10pt, 10pt),
    align: (center + horizon, left + horizon),
    ..(
      (mark(move), [move]),
      (mark(delete), [delete]),
      (mark(type), [type]),
      (mark(ink), [best path]),
      (mark(ink, thickness: 2.6pt, dash: dots), [other paths \ explored]),
      (rect(width: 22pt, height: h, fill: rule-color), [matching \ character]),
    ).map(((mark, body)) => (mark, text(size: 15pt, par(leading: 0.4em, body)))).flatten(),
  )
  #align(center, grid(columns: 2, column-gutter: 20pt, align: horizon, graph, legend))
  #v(1fr)
]

#if not HIDE_SLIDES { slide([The DP in Code], outlined: false)[
  #block(width: 100%, height: 1fr, align(center, box(radius: 6pt, clip: true, image("images/DP-solve.png", height: 100%))))
] }

// The seal slides turn first_true into last_true: 117 to 164 of the initial buffer is
// the only sealed part.

#slide([Sealing Matching Text])[
  - Long stretches of matching text are rarely worth inspecting for changes, and we need to limit the size of $n m$.
  - If we can prove that it's never better to retype the entire region, we can "seal" it
  #v(1fr)
  #let code = marked-buffer.with(size: 13.5pt, row: 17.5pt)
  #let nl = ("\\n", none, rgb("#8f9aa6"))
  #let program(type, name, mid, negate, minus) = (
    ("template<typename ", ..type, ">"),
    ("int ", ..name, "st_true(int l, int r, ", ..type, " f) {"),
    ("  while(l < r) {",),
    ("    int m = ", ..mid, ") / 2;"),
    ("    if(", ..negate, "f(m)) {"),
    ("      r = m;",),
    ("    } else {",),
    ("      l = m+1;",),
    ("    }",),
    ("  }",),
    ("  return l", ..minus, ";"),
    ("}",),
  )
  #let caption(body) = text(size: 13pt, fill: soft, body)
  #let buffer(name, body) = stack(spacing: 6pt, caption(name), body)
  #let arrow = box(width: 26pt, height: 9pt, {
    place(horizon, line(length: 100% - 6pt, stroke: 1.5pt + soft))
    place(right + horizon, polygon(fill: soft, (0pt, 0pt), (9pt, 4.5pt), (0pt, 9pt)))
  })
  #let equals = text(size: 26pt, fill: soft, sym.eq)
  // Matches and changes alternate, one per line; only the long match takes two.
  #let diff = code((
    ("template<typename ",),
    (del("T"), ins("F")),
    (">", nl, "int "),
    (del("fir"), ins("la")),
    ("st_true(int l, int r, ",),
    (del("T"), ins("F")),
    (" f) {", nl, "  while(l < r) {", nl, "    int m = "),
    (del("(l+r"), ins("l + (r-l")),
    (") / 2;", nl, "    if("),
    (ins("!"),),
    ("f(m)) {", nl, "      r = m;", nl, "    } else {", nl),
    ("      l = m+1;", nl, "    }", nl, "  }", nl, "  return l"),
    (ins("-1"),),
    (";", nl, "}"),
  ))
  #grid(
    columns: (auto, 1fr, auto, 1fr, auto),
    row-gutter: 12pt,
    align: (x, y) => if calc.odd(x) { center + horizon } else { left + top },
    buffer([initial buffer], code(program((del("T"),), (del("fir"),), (del("(l+r"),), (), ()))),
    arrow,
    buffer([goal buffer], code(program((ins("F"),), (ins("la"),), (ins("l + (r-l"),), (ins("!"),), (ins("-1"),)))),
    equals,
    grid.cell(rowspan: 2, buffer([character diff, flattened], diff)),
    // Placed, so it does not widen the buffers' columns.
    grid.cell(colspan: 3, place(center, text(size: 15pt)[Myers returns as being useful for finding candidate matching runs])),
  )
  #v(1fr)
]

#slide([The Seal Gate])[
  - Seal a match if the penalty of doing the move is always less than cost of typing
  #v(1fr)
  #let term(fill, body, reason, price) = (
    body,
    grid.cell(fill: fill, box(height: 5pt)),
    grid.cell(align: top + left, inset: (y: 8pt), text(size: 17pt, reason)),
    grid.cell(align: top + left, stroke: (top: 1pt + rule-color), inset: (top: 12pt), text(size: 16pt, weight: "semibold", price)),
  )
  #let op(body) = (body, [], [], [])
  #let equation = (
    term(rgb("#44709c"), [type(match)],
      [Always paid when we fold: the match is deleted, then retyped],
      [cost of each character]),
    op[>],
    term(rgb("#44709c"), [move(match)],
      [If we don't fold, we must move over the match],
      [cheapest counted motions, like 5j l]),
    op[+],
    term(rule-color, [new edit],
      [Folding makes one less edit],
      [cost(i) + cost(\<Esc>) \ + region penalty = 3]),
    op[+],
    term(accent, [extra deletes(match)],
      [Folding can delete it all at once: one 7dd, instead of 3dd and another 3dd],
      [above + below − through]),
  )
  #grid(
    columns: (1fr, auto, 1fr, auto, 1fr, auto, 1.25fr),
    column-gutter: 12pt,
    row-gutter: 6pt,
    align: center + horizon,
    ..range(4).map(r => equation.map(t => t.at(r))).flatten(),
  )
  #v(1.4fr)
]

// The planner's own costs for whole matches, with nothing else sealed.
#slide([Applying the Seal Gate])[
  - We don't know what gets deleted around the match, so assume the worst
  #v(1fr)
  #let row = 15pt
  #let (gutter, inset, pitch) = (28pt, 7pt, 59pt)
  #let match = rgb("#44709c")
  #let above = rgb("#b06a24")
  #let below = rgb("#4c7d50")
  #let through = rgb("#7f8891")
  #let lines = (
    "template<typename T>",
    "int first_true(int l, int r, T f) {",
    "  while(l < r) {",
    "    int m = (l+r) / 2;",
    "    if(f(m)) {",
    "      r = m;",
    "    } else {",
    "      l = m+1;",
    "    }",
    "  }",
    "  return l;",
    "}",
  )
  // One match, from one (row, column) up to another, with its inequality below.
  // `match-end` and `above-end` are where those two lines stop.
  #let gate(from, to, match-end, above-end, below-row, compare, verdict, terms) = context {
    let code(body) = text(size: 14pt, fill: paper, raw(body))
    let char = measure(code("m")).width
    let right = gutter + 42 * char + inset
    let bottom = lines.len() * row + 2 * inset
    let x(col) = gutter + col * char
    let y(r) = inset + r * row
    let band(r, begin, end, color) = if begin != end {
      let begin = if begin == 0 { x(0) - 4pt } else { x(begin) }
      let end = if end == none { right } else { x(end) }
      place(dx: begin, dy: y(r), rect(width: end - begin, height: row + 0.3pt, fill: color))
    }
    let term(k) = x(0) + 16pt + k * pitch
    let lane = bottom + 11pt
    let names = bottom + 23pt
    let connect(color, thickness: 2.2pt, ..points) = place(curve(
      stroke: (paint: color, thickness: thickness, join: "round"),
      curve.move(points.at(0)), ..points.pos().slice(1).map(p => curve.line(p)),
    ))
    // From a term up into its region, with a dark edge where it passes over another one.
    let rise(k, color, (r, col)) = {
      let at = if col == none { term(k) } else { x(col) }
      connect(panel, thickness: 5.5pt, (at, bottom), (at, y(r)))
      connect(color, (term(k), names), (term(k), lane), (at, lane), (at, y(r)))
      place(dx: at - 4pt, dy: y(r) - 4pt, circle(radius: 4pt, fill: paper, stroke: 2pt + color))
    }
    let centered(at, dy, body) = place(dx: at - 60pt, dy: dy, box(width: 120pt, height: 20pt, align(center + horizon, body)))
    box(width: 100%, height: names + 108pt, {
      place(rect(width: right, height: bottom, fill: panel, radius: 6pt))
      for r in range(lines.len()) {
        let (begin, end) = (
          if r < from.at(0) { none } else if r == from.at(0) { from.at(1) } else { 0 },
          if r > to.at(0) { 0 } else if r == to.at(0) { to.at(1) } else { none },
        )
        if begin == none { band(r, 0, none, above) } else if end == 0 { band(r, 0, none, below) } else {
          band(r, 0, begin, above)
          band(r, begin, end, match)
          if end != none { band(r, end, none, below) }
        }
      }
      let bar = 8pt
      place(dx: bar - 3pt, dy: y(from.at(0)), rect(width: 6pt, height: (to.at(0) - from.at(0) + 1) * row, fill: through))
      for (r, l) in lines.enumerate() {
        place(dx: x(0), dy: y(r), box(height: row, align(horizon, code(l))))
      }
      connect(match, (term(0), names), (term(0), lane), (term(1), lane))
      rise(1, match, match-end)
      rise(3, above, above-end)
      rise(4, below, (below-row, none))
      let under = names + 76pt
      connect(through, (term(5), names + 56pt), (term(5), under), (bar, under), (bar, y(to.at(0) + 1)))
      let names-row = (([type], match), ([move], match), ([new edit], ink), ([above], above), ([below], below), ([through], through))
      for (k, ((name, color), (cost, keys))) in names-row.zip(terms).enumerate() {
        centered(term(k), names, text(size: 14.5pt, weight: "semibold", fill: color, name))
        centered(term(k), names + 18pt, text(size: 16.5pt, cost))
        place(dx: term(k) - 40pt, dy: names + 40pt, box(width: 80pt, align(center, text(size: 14pt, fill: soft, par(leading: 0.35em, keys)))))
      }
      for (k, op) in (compare, [+], [+], [+], [−]).enumerate() {
        centered(term(k) + pitch / 2, names + 18pt, text(size: 16.5pt, op))
      }
      place(dy: names + 84pt, box(width: term(5) + 20pt, height: 22pt, align(center + horizon, text(size: 19pt, verdict))))
    })
  }
  #grid(
    columns: (1fr, 1fr),
    column-gutter: 16pt,
    gate((4, 7), (10, 10), (9.5, none), (3, none), 11, [>], [69 > 22.25, #strong[so we can seal it]], (
      ([69], [chars]),
      ([4.5], `6j e`),
      ([3], `i <Esc>`),
      ([10.75], [`j3dd` \ `gJ de x`]),
      ([7], [`x jdd` \ `gJ`]),
      ([3], `dap`),
    )),
    gate((1, 7), (1, 29), (1.5, 28.5), (0.5, 37.5), 6.5, [<], [22 < 27.16, #strong[so we can't seal it]], (
      ([22], [chars]),
      ([3.91], `8w`),
      ([3], `i <Esc>`),
      ([8.72], [`dd` \ `gJ 7x`]),
      ([13.53], [`5x j10dd` \ `gJ`]),
      ([2], `dd`),
    )),
  )
  #v(1fr)
]

// Top: a rename from the repository's history, with the planner's costs for both starts.
// Bottom: the planner's own passes over the example, in order.
#slide([Building Up the Seals])[
  #let sealed = rgb("#44709c")
  #let above = rgb("#b06a24")
  #let below = rgb("#4c7d50")
  #let char = 1.1pt
  // Matches as [begin, end) in the initial buffer. The sixth is the one that stays sealed.
  #let matches = ((0, 18), (19, 25), (28, 50), (51, 86), (90, 104), (104, 173), (173, 176))
  #let strip(standing, reach, core) = box(width: 176 * char, height: 14pt, {
    let part(begin, end, color) = place(dx: begin * char, rect(width: (end - begin) * char, height: 100%, fill: color, stroke: (x: 0.6pt + paper)))
    part(0, 176, rule-color)
    for k in standing { part(..matches.at(k), sealed) }
    if reach != none {
      part(reach.at(0), core.at(0), above)
      part(core.at(1), reach.at(1), below)
    }
    part(..core, sealed)
  })
  #let head(body) = text(size: 14pt, fill: soft, body)
  #let key(color, body) = box(baseline: 1pt, rect(width: 10pt, height: 10pt, fill: color)) + h(4pt) + body
  #let chain = stack(
    spacing: 9pt,
    text(size: 15pt, grid(
      columns: 3,
      column-gutter: 12pt,
      row-gutter: 5pt,
      align: (left + horizon, center + horizon, left + horizon),
      head[match that fails], head[the buffer], head[seal inequality],
      [none yet], strip((0, 1, 2, 3, 4, 6), none, (104, 173)), [],
      raw("; ⏎ }"), strip((0, 1, 2, 3, 4), (104, 176), (111, 164)), [53 > 19],
      raw(") / 2; ⏎ if("), strip((0, 1, 2, 3), (86, 176), (116, 164)), [48 > 23.22],
      raw("f) { ⏎ … int m ="), strip((0, 1, 2), (50, 176), (117, 164)), [47 > 24.81],
      raw("st_true(int l, …"), strip((0, 1), (25, 176), (117, 164)), [47 > 24.81],
      raw("> ⏎ int"), strip((0,), (18, 176), (117, 164)), [47 > 25.09],
      raw("template<typename"), strip((), (0, 176), (117, 164)), [47 > 25.09],
    )),
    text(size: 14pt)[#key(sealed)[sealed] #h(8pt) #key(above)[above] #h(8pt) #key(below)[below] #h(8pt) #key(rule-color)[open or changed]],
  )
  #let s(t) = (t, sealed)
  #let start(name, cells, inequalities, lines) = (
    grid.cell(colspan: 2, text(size: 15pt, weight: "semibold", name)),
    marked-buffer(size: 11.5pt, row: 15pt, lines),
    text(size: 14pt)[#cells DP cells \ #inequalities],
  )
  #let rename = grid(
    columns: 2,
    column-gutter: 12pt,
    row-gutter: 5pt,
    align: horizon,
    ..start([Start sealed], [*1,862*], [21 > 10.78 \ 29 > 24.25], (
      ("  EXPECT_EQ(", del("session"), ".sta", s("te().cursor.col, 0);")),
      ("  EXPECT_TRUE(", del("session"), ".state()", s(".acceptedSeq.empty());")),
      (s("  EXPE"), "CT_TRUE(", del("session"), ".canRedo());"),
    )),
    ..start([Start unsealed], [*15,480*], [18 < 20.19 \ 24 < 25.5], (
      ("  EXPECT_EQ(", del("session"), ".state().cursor.col, 0);"),
      ("  EXPECT_TRUE(", del("session"), ".state().acceptedSeq.empty());"),
      ("  EXPECT_TRUE(", del("session"), ".canRedo());"),
    )),
  )
  #set text(size: 18pt)
  #grid(
    columns: (1fr, auto),
    column-gutter: 28pt,
    row-gutter: 14pt,
    align: horizon,
    [
      - Deletes stop at the nearest seal, so seals help each other pass. There can be multiple stable states
      - So start with every match sealed, and resolve conflicts as they arise
    ],
    rename,
    grid.hline(stroke: 1pt + rule-color),
    grid.cell(inset: (top: 12pt))[
      - When a match fails, deletes reach further, so we check its neighbors again
      - Worst case: $O(n)$ checks
    ],
    grid.cell(inset: (top: 12pt), chain),
  )
  #v(1fr)
]

// The planner picks the second option, with this line's end sealed.
// The planner picks the second option, with this line's end sealed.
#slide([Leaving Margins Open])[
  - We never delete an entire sealed match, but part of either end can still pay off
  - The DP picks all diffs, so open margins never hurt, they just add computation
  #v(1fr)
  #let sealed = rgb("#44709c")
  #let open = rgb("#a9c3da")
  #let code(..pieces) = marked-buffer(size: 16pt, row: 20pt, (pieces.pos(),))
  #let head(body) = text(size: 15pt, fill: soft, body)
  #text(size: 17pt, grid(
    columns: (auto, auto, auto, 1fr),
    column-gutter: 26pt,
    row-gutter: 10pt,
    align: horizon,
    [Delete only what differs],
    code("int ", del("heigh"), ins("coun"), ("t = lim", open, ink), ("it - offset;", sealed)),
    raw("5s coun"), [3.28 + 4 = 7.28],
    [Retype the #raw("t") too],
    code("int ", del("height"), ins("count"), (" = lim", open, ink), ("it - offset;", sealed)),
    raw("cw count"), [*2 + 5 = 7*],
    [], grid.cell(colspan: 3, {
      let key(color, body) = box(baseline: 1pt, rect(width: 10pt, height: 10pt, fill: color)) + h(5pt) + body
      text(size: 15pt)[#key(open)[open margin] #h(12pt) #key(sealed)[sealed: 12 > 11]]
    }),
  ))
  #v(1fr)
  // One point per character: the blocks the DP still solves, and the core it crosses in one move.
  #let cells = scale(75%, reflow: true, box(width: 182pt, height: 176pt, {
    place(rect(width: 100%, height: 100%, fill: white, stroke: 1pt + rule-color))
    place(rect(width: 121pt, height: 117pt, fill: open))
    place(rect(width: 108pt, height: 104pt, fill: rule-color))
    place(dx: 168pt, dy: 164pt, rect(width: 14pt, height: 12pt, fill: open))
    place(dx: 177pt, dy: 173pt, rect(width: 5pt, height: 3pt, fill: rule-color))
    place(line(start: (121pt, 117pt), end: (168pt, 164pt), stroke: 3pt + sealed))
  }))
  #grid(
    columns: (1fr, auto),
    column-gutter: 30pt,
    align: horizon,
    {
      text(size: 17pt)[A margin stays open while retyping it, instead of moving over it, costs no more than a better delete could save:]
      v(4pt)
      text(size: 17pt, grid(
        columns: 6,
        column-gutter: 9pt,
        row-gutter: 11pt,
        align: (left + horizon,) + (center + horizon,) * 5,
        [], [type(margin)], [−], [move(margin)], [$<=$], [extra deletes(margin)],
        head[first 13 chars], [13], [−], [4.28], [$<=$], [10.75],
        head[last 9 chars], [9], [−], [2], [$<=$], [7],
      ))
      v(2pt)
      head[Margins of our #raw("f(m)) {") … #raw("return l") match]
    },
    align(center, stack(
      spacing: 8pt,
      cells,
      text(size: 15pt)[32,032 → 14,325 DP cells],
      text(size: 14pt, fill: soft)[open margins add 3,078],
    )),
  )
  #v(1fr)
]

#group[Search]

// Nodes and sequences are the movement search's own, on the binary search example with uniform key costs.
#slide([Graph Search])[
  #v(1fr)
  #let head(body) = text(size: 14pt, fill: soft, body)
  #let keys(..commands) = text(size: 15pt, commands.pos().map(c => box(raw(c))).join(h(6pt)))
  #let table-of(columns, ..cells) = text(size: 15pt, grid(
    columns: columns,
    inset: (x, y) => (left: if x == 0 { 0pt } else { 12pt }, y: 7pt),
    align: left + horizon,
    stroke: (x, y) => if y > 0 { (top: 1pt + rule-color) },
    ..cells,
  ))
  #let nodes(n) = text(weight: "semibold", fill: accent)[#n nodes]
  #grid(
    columns: (1fr, 445pt),
    column-gutter: 28pt,
    row-gutter: 20pt,
    align: horizon,
    [
      - Now that the diffs are fixed, we can afford to try many more commands
      - A node is just the cursor and how many edits are done
    ],
    table-of(
      (auto, auto, 1fr),
      [], head[Partition], head[Search adds],
      [moves], keys("l", "w", "e", "W", "E", "j", "}", "$"), keys("h", "b", "ge", "k", "0", "^", "f", ";", "(", "{", "gg", "G", "<C-d>", "…"),
      [edits], keys("x", "dw", "de", "dW", "dE", "dd", "D", "gJ", "dap"), keys("db", "d0", "diw", "daw", "d}", "ci\"", "r", ".", "…"),
      [cost], [keys + count penalty], [effort on your keyboard],
    ),
    grid.hline(stroke: 1pt + rule-color),
    grid.cell(inset: (top: 18pt))[
      - Trying everything is still too slow, so we use A\*
      - Its first answer may not be the cheapest, so we keep searching
    ],
    grid.cell(inset: (top: 18pt), table-of(
      (1.2fr, 1fr, 1fr),
      head[move], head[Dijkstra], head[A\*, first answer],
      [#raw("T") on line 1 \ to #raw("m") on line 5], [#nodes[915] \ #raw("b4j") #h(4pt) 4.03], [#nodes[12] \ #raw("b4j") #h(4pt) 4.03],
      [#raw("f") on line 2 \ to #raw("m") on line 6], [#nodes[1,203] \ #raw("5jB") #h(4pt) 4.28], [#nodes[111] \ #raw("jWjjj") #h(4pt) 5.00],
    )),
  )
  #v(1.3fr)
]

// The code is from Config::qwerty() and Config::colemakDh().
#slide([Defining Effort])[
  #set list(spacing: 0.75em)
  #let main(body) = text(size: 20pt, fill: ink, body)
  - "Efficient" varies by person and keyboard layout, so every cost is configurable
  - I define effort as the physical work of typing plus the mental work of planning
    - #main[*Keys:* score physical keys, not characters, so \$ is Shift + 4]
    - #main[*Coordination:* avoid reusing a finger; prefer rolls and alternating hands]
    - #main[*Planning:* counted motions pay a penalty, since you have to count ahead]
  #v(1fr)
  #let costs(..keys) = block(width: 100%, fill: panel, radius: 6pt, inset: (x: 12pt, y: 9pt), {
    set text(size: 12pt, fill: paper)
    set par(leading: 0.5em)
    raw(keys.pos().map(((key, finger, cost)) => "set_key(Key::Key_" + key + ", Hand::Left, Finger::" + finger + ", " + cost + ");").join("\n"))
  })
  // Both screenshots at one scale, cropped to start at (x, y) pixels.
  #let px = 0.272pt
  #let layout-of(path, (width, height), (x, y), ..keys) = stack(
    spacing: 7pt,
    block(width: 100%, height: 502 * px, fill: rgb("#1e1d26"), radius: 6pt, clip: true, place(top + left, dx: 10pt - x * px, dy: -y * px, image(path, width: width * px, height: height * px))),
    costs(..keys),
  )
  #cols(
    gutter: 16pt,
    layout-of("images/layout_qwerty.png", (1222, 558), (28, 54),
      ("Q", "Lp", "2.4"), ("W", "Lr", "1.8"), ("E", "Lm", "1.4"), ("R", "Li", "1.4"), ("T", "Li", "1.8")),
    layout-of("images/layout_colemak_dh.png", (1438, 612), (14, 47),
      ("Q", "Lp", "2.2"), ("W", "Lr", "1.7"), ("F", "Lm", "1.3"), ("P", "Li", "1.3"), ("B", "Li", "1.6")),
  )
]

// Efforts are QWERTY key costs without bigram weights.
#slide([Combining Effort])[
  - Search frequently combines sequences, so each join has to be cheap
  - If we only score bigrams, each join adds just one new pair: an $O(1)$ monoid
  #v(1fr)
  #let key(body) = box(fill: rule-color, radius: 3pt, inset: (x: 5pt), outset: (y: 4pt), text(size: 13pt, raw(body)))
  #let hot(body) = text(fill: accent, weight: "bold", body)
  #let op(body) = text(size: 30pt, fill: soft, body)
  #let card(name, keys: (), first, last, effort, extra: []) = box(width: 100%, fill: white, stroke: 1pt + soft, radius: 8pt, inset: (x: 14pt, y: 12pt), {
    set text(size: 20pt)
    let label(body) = text(size: 15pt, fill: soft, body)
    grid(
      columns: (74pt, 1fr),
      rows: (44pt, 34pt, 34pt, 34pt, 30pt),
      align: left + horizon,
      grid.cell(colspan: 2, align: center + horizon, {
        text(size: 24pt, weight: "semibold", raw(name))
        if keys.len() > 0 { h(12pt) + keys.map(key).join(h(4pt)) }
      }),
      label[first key], first,
      label[last key], last,
      label[effort], effort,
      [], extra,
    )
  })
  #grid(
    columns: (178pt, 1fr, 178pt, 1fr, 332pt),
    align: center + horizon,
    card("j}", keys: ("j", "Shift", "]"), raw("j"), hot(raw("]")), [4.7]),
    op[+],
    card("daw", keys: ("d", "a", "w"), hot(raw("d")), raw("w"), [4.1]),
    op[=],
    card("j}daw", raw("j"), raw("w"), [4.7 + 4.1], extra: [\+ #raw("bigramAdjustment(")#hot(raw("]"))#raw(", ")#hot(raw("d"))#raw(")")]),
  )
  #v(1.2fr)
]

#let search-program = (
  "template<typename T>",
  "int first_true(int l, int r, T f) {",
  "  while(l < r) {",
  "    int m = (l+r) / 2;",
  "    if(f(m)) {",
  "      r = m;",
  "    } else {",
  "      l = m+1;",
  "    }",
  "  }",
  "  return l;",
  "}",
)
#let tried = rgb("#44709c")
#let skipped = rgb("#6b7178")

// Landings are NavExplorer's. Regular: from the l of int l, without pruning; the motions drawn are a
// selection. The other two: from column 0 to the r. Counted leaves out 4W 7w 8e (on the target) and
// 4l to 16l (short of it).
#slide([Navigation Search])[
  #v(1fr)
  #let light-blue = rgb("#8fb6dc")
  #let light-accent = rgb("#e0a050")
  #let light-grey = rgb("#9aa1a9")
  #let pad-x = 14pt
  #let mark-cell(x, y, w, h, color) = place(dx: x, dy: y, rect(width: w, height: h, radius: 2pt, fill: color))
  #let label-at(x, y, color, body, size: 16pt) = place(dx: x - 40pt, dy: y - 10pt, box(width: 80pt, height: 20pt, align(center + horizon, box(fill: panel, inset: (x: 2pt), text(size: size, fill: color, raw(body))))))
  // A curved jump from one point to another, bending through ctrl.
  #let jump(from, start: none, ctrl, to, color) = {
    let (dx, dy) = ((to.at(0) - ctrl.at(0)).pt(), (to.at(1) - ctrl.at(1)).pt())
    let len = calc.sqrt(dx * dx + dy * dy)
    let (ux, uy) = (dx / len, dy / len)
    let base = (to.at(0) - ux * 7pt, to.at(1) - uy * 7pt)
    place(curve(stroke: 1.8pt + color, curve.move(from), if start == none { curve.quad(ctrl, base) } else { curve.cubic(start, ctrl, base) }))
    place(polygon(fill: color, to, (base.at(0) - uy * 4pt, base.at(1) + ux * 4pt), (base.at(0) + uy * 4pt, base.at(1) - ux * 4pt)))
  }

  #let line = search-program.at(1)
  #let target = 26
  #let size = 29pt
  #let regular = context {
    let size = 22pt
    let char = measure(text(size: size, raw("m"))).width
    let x(c) = pad-x + (c + 0.5) * char
    // Rows 0 to 2 of the program, the fold, then its last row.
    let y(r) = (6pt, 47pt, 88pt, 110pt, 132pt).at(r)
    let code(body, fill: paper) = box(height: 22pt, align(horizon, text(size: size, fill: fill, raw(body))))
    box(width: 100%, height: y(4) + 28pt, fill: panel, radius: 6pt, {
      for (r, c) in ((0, 0), (0, 19), (1, 0), (1, 22), (1, 34), (2, 15), (4, 0)) { mark-cell(pad-x + c * char, y(r), char, 22pt, tried) }
      mark-cell(pad-x + 19 * char, y(1), char, 22pt, paper)
      for (r, line) in search-program.slice(0, 3).enumerate() { place(dx: pad-x, dy: y(r), code(line)) }
      place(dx: pad-x + 2 * char, dy: y(3), code("⋮", fill: light-grey))
      place(dx: pad-x, dy: y(4), code(search-program.last()))
      place(dx: pad-x + 19 * char, dy: y(1), code("l", fill: ink))
      let (up, down) = (y(1) - 1pt, y(1) + 23pt)
      let (above, below) = (y(0) + 23pt, y(2) - 1pt)
      let hop(from, ctrl, to, label, key) = { jump(from, ctrl, to, light-blue); label-at(..label, light-blue, key, size: 13pt) }
      hop((x(19), up), (x(19), up - 5pt), (x(19), above), (x(18.3), up - 9pt), "k")
      hop((x(19) + 4pt, up), (x(20.7), up - 30pt), (x(22), up), (x(20.7), up - 15pt), "W")
      hop((x(19) - 6pt, up), (x(10), up - 16pt), (x(0) + 3pt, above), (x(9.7), up - 12pt), "{")
      hop((x(19) - 6pt, down), (x(9.5), down + 20pt), (x(0), down), (x(9.5), down + 10pt), "0")
      hop((x(19) + 4pt, down), (x(26.5), down + 20pt), (x(34), down), (x(26.5), down + 10pt), "$")
      hop((x(19), down), (x(17.5), down + 9pt), (x(15) + 3pt, below), (x(18.3), down + 11pt), "j")
      let end = y(4) + 11pt
      jump((x(19) + 2pt, down), start: (x(20), end), (x(13), end), (x(0.5) + 2pt, end), light-blue)
      label-at(x(14.8), end - 7pt, light-blue, "}", size: 13pt)
    })
  }
  // cells holds the highlighted columns; arrows draws the jumps, given each column's center.
  #let strip(cells, above, below, arrows) = context {
    let char = measure(text(size: size, raw("m"))).width
    let x(c) = pad-x + (c + 0.5) * char
    box(width: 100%, height: above + 28pt + below, fill: panel, radius: 6pt, {
      for c in cells { mark-cell(pad-x + c * char, above, char, 28pt, tried) }
      mark-cell(pad-x + target * char, above, char, 28pt, accent)
      mark-cell(pad-x, above, char, 28pt, paper)
      place(dx: pad-x, dy: above, box(height: 28pt, align(horizon, text(size: size, fill: paper, raw(line)))))
      place(dx: pad-x, dy: above, box(height: 28pt, align(horizon, text(size: size, fill: ink, raw(line.at(0))))))
      arrows(x)
    })
  }
  #let kind(name, body) = stack(spacing: 8pt, text(size: 18pt, weight: "semibold", fill: accent, name), text(size: 15pt, body))
  #grid(
    columns: (1fr, 490pt),
    column-gutter: 24pt,
    row-gutter: 9pt,
    align: horizon,
    kind[Regular][
      - Directly compute the new position
      - Push it to the priority queue
    ],
    regular,
    // One cell beside both strips, so the longer text grows up into the row above instead of stretching them.
    grid.cell(rowspan: 2, place(bottom, stack(
      spacing: 15pt,
      kind[f/F and ;][
        - From any line, aim within 3 columns of the target's column
        - Rescan the line to get the semicolon count
      ],
      kind[Counted][
        - Find the closest counts to the left and right of the target using the buffer index
        - Covers #text(size: 17pt, raw("w b e ge W B E gE { }"))
      ],
    ))),
    strip((6, 11), 47pt, 14pt, x => {
      let y = 46pt
      for (a, b, key, color) in ((0, 6, "fr", light-blue), (6, 11, ";", light-blue), (11, target, ";", light-accent)) {
        jump((x(a) + 2pt, y), ((x(a) + x(b)) / 2, y - 40pt), (x(b) - 2pt, y), color)
        label-at((x(a) + x(b)) / 2, y - 21pt, color, key)
      }
    }),
    strip((24, 27), 53pt, 16pt, x => {
      for c in (2, 17, 20) { mark-cell(x(c) - 6pt, 78pt, 12pt, 2pt, tried) }
      let y = 52pt
      for (c, shift, bend, key) in ((24, 3pt, 18pt, "4E"), (27, -3pt, 43pt, "5E")) {
        jump((x(0) + shift, y), start: (x(0) + shift, y - bend), (x(c), y - bend), (x(c), y), light-blue)
        label-at(x(c / 2), y - bend * 0.75, light-blue, key, size: 15pt)
      }
    }),
  )
  #v(1fr)
]

// 1,640 recorded journal moves to another line, uniform key costs, first answer. Work is the geometric
// mean of nodes explored over the nodes of the same move's search at weight 0, pruned alike. Each point
// along a curve is one distanceWeight (0.35 to 3; linear 0.1 to 2); the stars are the default.
#slide([Choosing a Heuristic])[
  #show list: set text(size: 17pt)
  #v(1fr)
  #let (W, H) = (308pt, 168pt)
  #let (max-nodes, max-cost) = (15, 10)
  #let x(s) = W * s / max-nodes
  #let y(c) = H * (1 - c / max-cost)
  #let tick(body) = text(size: 12pt, fill: soft, body)
  #let (light, dark) = (rgb("#dba663"), rgb("#4a2900"))
  #let curve-of(color, pts, dash: none) = place(curve(
    stroke: (paint: color, thickness: 2.2pt, dash: dash),
    curve.move((x(pts.at(0).at(0)), y(pts.at(0).at(1)))),
    ..pts.slice(1).map(q => curve.line((x(q.at(0)), y(q.at(1))))),
  ))
  #let star = box(width: 12pt, height: 12pt, polygon(fill: ink, stroke: 0.8pt + paper, ..range(10).map(i => {
    let r = if calc.even(i) { 6.5pt } else { 2.8pt }
    (6pt + r * calc.sin(i * 36deg), 6pt - r * calc.cos(i * 36deg))
  })))
  #let star-at(s, c) = place(dx: x(s) - 6pt, dy: y(c) - 6pt, star)
  #let sample(color, dash, body) = box(baseline: -3pt, line(length: 22pt, stroke: (paint: color, thickness: 2.2pt, dash: dash))) + h(5pt) + body
  // Dotted for moves of 1-5 lines, solid for 6 or more.
  #let pair(color, near, far) = { curve-of(color, near, dash: "dotted"); curve-of(color, far) }
  #let sqrt-curves = pair(accent, ((2.58, 15.94), (2.8, 10.53), (2.93, 9.18), (3.32, 5), (3.57, 4.45), (3.78, 4.03), (4.48, 2.91), (5.26, 2.13), (5.57, 1.94), (5.95, 1.35), (6.37, 1.08), (6.86, 0.92), (7.38, 0.91), (8.71, 0.69), (10.84, 0.43), (14.87, 0.13), (25.28, 0.04)), ((1.47, 18.24), (1.55, 13.5), (1.62, 11.6), (1.79, 8.42), (1.89, 7.57), (2.08, 5.77), (2.51, 4.44), (3.13, 2.72), (3.4, 2.54), (3.71, 2.07), (4.3, 1.64), (4.81, 1.17), (5.85, 0.94), (6.67, 0.83), (8.54, 0.44), (12.27, 0.26), (22.15, 0.06)))
  #let chart(title, key, curves) = stack(
    spacing: 7pt,
    text(size: 15pt, weight: "semibold", title),
    text(size: 12pt, key),
    pad(left: 52pt, top: 12pt, box(width: W, height: H + 38pt, {
      place(dx: -54pt, box(height: H, align(horizon, rotate(-90deg, reflow: true, tick[extra cost of the answer]))))
      for c in (0, 5, 10) {
        place(dy: y(c), line(length: W, stroke: 0.7pt + rule-color))
        place(dx: -36pt, dy: y(c) - 7pt, box(width: 30pt, align(right, tick[#c%])))
      }
      for s in (0, 5, 10, 15) { place(dx: x(s) - 20pt, dy: H + 5pt, box(width: 40pt, align(center, tick[#s%]))) }
      place(dy: H + 22pt, box(width: W, align(center, tick[nodes explored, as % of the full search])))
      place(box(width: W, height: H + 2pt, clip: true, curves))
      star-at(5.95, 1.35)
      star-at(3.71, 2.07)
      place(dx: W - 122pt, block(fill: paper, inset: 4pt, text(size: 12pt, grid(
        columns: (22pt, auto),
        column-gutter: 5pt,
        row-gutter: 7pt,
        align: (center + horizon, left + horizon),
        line(length: 22pt, stroke: (paint: ink, thickness: 2.2pt, dash: "dotted")), [1–5 lines away],
        line(length: 22pt, stroke: 2.2pt + ink), [6+ lines away],
        box(width: 12pt, height: 0.7em, place(center + horizon, dy: 0.5pt, star)), [#text(style: "italic")[w] = 0.9],
      ))))
    })),
  )
  - Row and column distance are natural metrics to use. Adding a function of them worked best
  #v(1fr)
  #grid(
    columns: (1fr, 1fr),
    column-gutter: 20pt,
    chart(
      [Heuristic shape],
      [#sample(skipped, none)[linear] #h(12pt) #sample(accent, none)[√] #h(12pt) #sample(tried, none)[log₂]],
      {
        pair(skipped, ((2.74, 15.86), (2.82, 14.62), (3.35, 10.27), (3.78, 8.66), (4.8, 7.11), (5.99, 6.12), (7.25, 4.92), (8.1, 4.42), (10.42, 3.74), (11.65, 2.79), (13.11, 2.51), (14.85, 2.06), (16.55, 1.81), (19.07, 1.34), (21.21, 1.11)), ((1.52, 16.4), (1.59, 14.13), (1.7, 12.29), (1.89, 10.21), (2.25, 7.75), (2.73, 5.2), (4.02, 3.42), (5.13, 2.87), (7.32, 2.06), (9.11, 1.85), (12.41, 1.57), (14.99, 1.2), (17.95, 0.95), (23.35, 0.58), (29.12, 0.42)))
        pair(tried, ((2.54, 15.36), (2.75, 10.36), (2.87, 9.2), (3.09, 5.88), (3.24, 5.04), (3.61, 3.04), (3.95, 2.17), (4.88, 1.51), (5.57, 1.07), (5.98, 0.89), (6.61, 0.67), (7.26, 0.26), (7.96, 0.22), (8.89, 0.09), (12.16, 0.07), (15.91, 0.02), (27.28, 0.02)), ((1.46, 18.96), (1.52, 14.13), (1.59, 12), (1.67, 10.19), (1.71, 9.65), (1.86, 7.69), (2.02, 6.03), (2.36, 4.63), (3.01, 3.49), (3.27, 2.8), (3.54, 2.21), (3.93, 1.9), (4.5, 1.54), (5.26, 0.81), (7.66, 0.42), (10.64, 0.25), (20.87, 0.03)))
        sqrt-curves
      },
    ),
    chart(
      [Column weight, with √],
      [#sample(light, none)[1/4] #h(12pt) #sample(accent, none)[1/2] #h(12pt) #sample(dark, none)[3/4]],
      {
        pair(light, ((2.76, 13.16), (2.96, 11.46), (3.37, 7.48), (3.75, 5.64), (4.3, 3.67), (4.77, 2.03), (5.19, 1.61), (5.79, 1.31), (6.98, 0.64), (8.37, 0.48), (9.96, 0.14), (11.92, 0.09), (15.17, 0.06), (18.7, 0.04), (24.61, 0.02)), ((1.5, 17.94), (1.56, 14.59), (1.68, 12.26), (1.77, 10.45), (1.91, 8.89), (2.04, 7.13), (2.2, 6.4), (2.49, 5), (3.05, 3.65), (3.91, 2.07), (4.98, 1.57), (6.53, 0.68), (8.71, 0.48), (11.69, 0.29), (16.59, 0.15)))
        pair(dark, ((2.71, 13.02), (2.76, 11.66), (2.95, 8.17), (3.23, 7.25), (3.35, 6.62), (3.9, 4.93), (4.31, 4.27), (4.59, 4.04), (4.97, 3.56), (5.13, 2.97), (5.46, 2.64), (5.82, 2.25), (6.79, 1.79), (7.85, 1.16), (10.35, 0.85), (17.73, 0.17)), ((1.53, 13.68), (1.56, 12.19), (1.69, 9.16), (1.82, 8.26), (1.96, 6.88), (2.34, 5.52), (2.87, 3.73), (3.08, 3.22), (3.33, 2.81), (3.71, 2.34), (4.15, 1.65), (4.95, 1.44), (5.6, 1.2), (6.86, 0.77), (9.74, 0.44), (18.83, 0.15)))
        sqrt-curves
      },
    ),
  )
  #v(1fr)
  - We choose $h = 0.9 (sqrt("lines") + 1/2 sqrt("cols"_"wrap"))$: a good balance of nodes explored and quality
  - #grid(
      columns: 2,
      align: top,
      {
        // Drawn by hand: underbrace's own brace is heavier and taller.
        let brace(w) = curve(
          stroke: 0.6pt + soft,
          curve.move((0pt, 0pt)),
          curve.quad((0pt, 2pt), (3pt, 2pt)),
          curve.line((w / 2 - 3pt, 2pt)),
          curve.quad((w / 2, 2pt), (w / 2, 4pt)),
          curve.quad((w / 2, 2pt), (w / 2 + 3pt, 2pt)),
          curve.line((w - 3pt, 2pt)),
          curve.quad((w, 2pt), (w, 0pt)),
        )
        let labeled(term, label) = context {
          let under = stack(spacing: 2.5pt, brace(measure(term).width), text(size: 15pt, fill: soft, font: "Noto Sans", label))
          $limits(#box(height: 0.75em, term))_#pad(top: 4pt, align(center, under))$
        }
        $"cols"_"wrap" = min lr(\(, size: #1em) #labeled($|g - c|$, "straight"), #labeled($c + (L_g - g)$, "wrap left"), #labeled($(L_c - c) + g$, "wrap right") lr(\), size: #1em)$
      },
      [, since we can wrap columns by changing lines],
    )
  #v(1fr)
]

// Every start's answer from TransformOptimizer with uniform key costs: 21 nodes for all four.
// "No moving" leaves out the h/j/k/l steps that bring the cursor back from protected text.
#slide([Edit Search])[
  - The partition already kept the text worth keeping, so the rest must all go
  - No typing early: clear all of the old text, then type the new text once
  - No moving inside the edit: solve every start, and choose where to land later
  #v(1fr)
  #let head(body) = text(size: 14pt, fill: soft, body)
  #let left-over(text, col) = state((text,), (0, col))
  #let step(command, span: 1) = grid.cell(colspan: span, edge(command))
  #grid(
    columns: (56pt, 1fr, 48pt, 1fr, 33pt, 1fr, 52pt, 150pt, 88pt),
    column-gutter: 8pt,
    row-gutter: 20pt,
    align: horizon + center,
    head[start], [], [], [], [], [], head[cleared], [], head[goal],
    left-over("(l+r", 0), step("4s", span: 5),
    grid.cell(rowspan: 4, box(width: 34pt, height: 188pt, fill: panel, radius: 6pt)),
    grid.cell(rowspan: 4, edge("l + (r-l<Esc>")), grid.cell(rowspan: 4, state(("l + (r-l",), (0, 7))),
    left-over("(l+r", 1), step("X"), left-over("l+r", 0), step("de"), left-over("r", 0), step("s"),
    left-over("(l+r", 2), step("x"), left-over("(lr", 2), step("dB"), left-over("r", 0), step("s"),
    left-over("(l+r", 3), step("dB", span: 3), left-over("r", 0), step("s"),
  )
  #v(1fr)
]

#slide([From Delete to Change])[
  #show list: set text(size: 17pt)
  - Idea: turn the last delete into a change, so we don't need an extra key to enter Insert
  - But, there are lots of edge cases to be wary of!
  #v(8pt)
  #set text(size: 18pt)
  // Typst shrinks raw text to 0.8em; this undoes it.
  #show raw: set text(size: 1.25em)
  #let none-here = text(fill: soft)[none]
  // Sits on the same baseline as cells that also hold plain text.
  #let line(command) = command + sym.zws
  #let when(condition) = text(fill: soft, condition)
  #table(
    columns: (0.55fr, 0.75fr, 1.9fr, 2fr),
    inset: (x: 10pt, y: 6.5pt),
    align: top + left,
    stroke: (_, y) => if 0 < y { (top: 0.7pt + rule-color) },
    ..([delete], [change], [edge case], [options (keep the cheapest)]).map(h => text(fill: soft, h)),
    line(`x`), line(`s`), [], line(`s`),
    line(`X`), none-here, [no change form], [`hs`, `Xi`, `i<BS>`],
    line(`dw`), line(`cw`), [does not delete trailing spaces], [`dwi`, `cw<Del>`],
    line(`dd`), line(`cc`), [does not delete leading spaces], grid(
      columns: 2,
      column-gutter: 14pt,
      row-gutter: 11pt,
      when[line stays], line(`cc`),
      when[join above], [`cc<BS>`, `ddA`],
      when[join below], [`cc<Del>`, `ddI`],
      when[drop the indent], [`0C`, `ddO`],
    ),
    line(`.`), text(fill: soft)[original's], [repeats the original delete], [`.i`, or original's change],
  )
  #v(1fr)
]

// DRAFT. Both paths replay in Neovim; the one starting with w is among the optimizer's cheapest.
#slide([Composition States])[
  - Edits happen in a fixed order, so the number done tells us the whole buffer
  - Paths with the same cursor and count merge, keeping the cheapest
  - We leave out the last edit for now, so . can't repeat across edits
  #v(1fr)
  #context {
    let size = 34pt
    let code(body, fill: paper) = text(size: size, fill: fill, raw(body))
    let char = measure(code("m")).width
    let (left, height) = (130pt, 38pt)
    let rows = (52pt, 148pt, 244pt)
    let x(c) = left + 12pt + (c + 0.5) * char
    let strip(r, body, cells) = {
      place(dy: rows.at(r), box(width: left - 14pt, height: height, align(right + horizon, text(size: 16pt, fill: soft)[#r #if r == 1 [edit] else [edits] done])))
      place(dx: left, dy: rows.at(r), box(width: 24pt + body.len() * char, height: height, fill: panel, radius: 6pt))
      place(dx: left + 12pt, dy: rows.at(r), box(height: height, align(horizon, code(body))))
      for c in cells {
        place(dx: x(c) - char / 2, dy: rows.at(r) + 3pt, rect(width: char, height: height - 6pt, radius: 2pt, fill: accent))
        place(dx: x(c) - char / 2, dy: rows.at(r), box(height: height, align(horizon, code(body.at(c)))))
      }
    }
    let head(x, y) = place(polygon(fill: soft, (x - 4pt, y - 7pt), (x + 4pt, y - 7pt), (x, y)))
    let move(r, a, b, bend, key) = {
      let y = rows.at(r) - 1pt
      place(curve(stroke: 1.4pt + soft, curve.move((x(a), y)), curve.cubic((x(a), y - bend), (x(b), y - bend), (x(b), y - 6pt))))
      head(x(b), y)
      place(dx: (x(a) + x(b)) / 2 - 30pt, dy: y - bend * 0.75 - 18pt, box(width: 60pt, align(center, text(size: 20pt, raw(key)))))
    }
    let edit(r, a, b, shift, key, side) = {
      let (top, bottom) = (rows.at(r) + height + 1pt, rows.at(r + 1) - 1pt)
      place(line(start: (x(a), top), end: (x(b) + shift, bottom - 6pt), stroke: 1.4pt + accent))
      place(polygon(fill: accent, (x(b) + shift - 4pt, bottom - 7pt), (x(b) + shift + 4pt, bottom - 7pt), (x(b) + shift, bottom)))
      let w = 130pt
      place(
        dx: if side == "left" { calc.min(x(a), x(b)) - w - 10pt } else { calc.max(x(a), x(b)) + 12pt },
        dy: top + 16pt,
        box(width: w, align(if side == "left" { right } else { std.left }, text(size: 20pt, fill: accent, raw(key)))),
      )
    }
    box(width: 100%, height: rows.last() + height, {
      strip(0, "int cc = some_long_name + dd;", (0, 4, 5))
      strip(1, "int zy = some_long_name + dd;", (5, 26))
      strip(2, "int zy = some_long_name + wx;", (27,))
      move(0, 0, 4, 8pt, "w")
      move(0, 0, 5, 40pt, "ee")
      edit(0, 4, 5, -5pt, "ce zy<Esc>", "left")
      edit(0, 5, 5, 5pt, "ciw zy<Esc>", "right")
      move(1, 5, 26, 30pt, "$b")
      edit(1, 26, 27, 0pt, "ce wx<Esc>", "left")
    })
  }
  #v(1fr)
]

// DRAFT. Totals are the search's own heuristic along its answer wcezy<Esc>$bcewx<Esc>, uniform key costs: each
// edit's median is 5, and distance is 1/2 sqrt(columns). Nodes are the 1,804 recorded edits that got an answer,
// composition search only, to the first answer, with and without the median costs.
#slide([Composition Heuristic])[
  - By effort alone, finishing an edit looks worse than never starting it
  - So we add an estimate of what is left, which keeps every total near the real cost
  #v(1fr)
  #let (spent, near, edits) = (rgb("#7f8891"), tried, accent)
  #let unit = 27pt
  #let key(color, body) = box(baseline: 1pt, rect(width: 11pt, height: 11pt, radius: 2pt, fill: color)) + h(5pt) + body
  #let bar(..parts) = stack(dir: ltr, ..parts.pos().filter(p => p.at(0) > 0).map(((n, color)) => rect(
    width: n * unit, height: 25pt, fill: color, inset: 0pt,
    if n >= 1 { align(center + horizon, text(size: 13pt, fill: white, str(n))) },
  )))
  #grid(
    columns: (auto, 1fr),
    column-gutter: 34pt,
    align: (left + horizon, left + horizon),
    stack(
      spacing: 14pt,
      pad(left: 104pt, text(size: 14pt, key(spent)[keys so far] + h(16pt) + key(near)[distance] + h(16pt) + key(edits)[edits left])),
      box({
        grid(
          columns: (92pt, auto, auto),
          column-gutter: (12pt, 8pt),
          row-gutter: 9pt,
          align: (right + horizon, left + horizon, left + horizon),
          ..(
            ([start], ((0, spent), (1, near), (10, edits)), "11"),
            (raw("w"), ((1, spent), (0, near), (10, edits)), "11"),
            (raw("ce zy<Esc>"), ((6, spent), (1.4, near), (5, edits)), "12.4"),
            (raw("$b"), ((8, spent), (0, near), (5, edits)), "13"),
            (raw("ce wx<Esc>"), ((13, spent),), "13"),
          ).map(((step, parts, total)) => (text(size: 17pt, step), bar(..parts), text(size: 15pt, weight: "semibold", total))).flatten(),
        )
      }),
    ),
    stack(
      spacing: 12pt,
      text(size: 15pt)[The real cost is 13. Totals start lower because moves between later edits aren't counted],
      line(length: 100%, stroke: 1pt + rule-color),
      text(size: 14pt, fill: soft)[Nodes explored without "edits left"],
      text(size: 15pt, grid(
        columns: (1fr, auto),
        row-gutter: 8pt,
        [1 edit], [same],
        [2 edits], [1.1×],
        [3–4 edits], text(weight: "semibold", fill: accent)[1.4×],
      )),
    ),
  )
  #v(1fr)
  #{
    let brace(w, color) = curve(
      stroke: 0.8pt + color,
      curve.move((0pt, 0pt)),
      curve.quad((0pt, 2pt), (3pt, 2pt)),
      curve.line((w / 2 - 3pt, 2pt)),
      curve.quad((w / 2, 2pt), (w / 2, 4pt)),
      curve.quad((w / 2, 2pt), (w / 2 + 3pt, 2pt)),
      curve.line((w - 3pt, 2pt)),
      curve.quad((w, 2pt), (w, 0pt)),
    )
    let labeled(term, color, label) = context {
      let under = stack(spacing: 2.5pt, brace(measure(term).width, color), text(size: 15pt, fill: color, font: "Noto Sans", label))
      $limits(#term)_#pad(top: 4pt, align(center, under))$
    }
    [- $h = #labeled($sqrt("lines") + 1/2 sqrt("cols"_"wrap")$, near, "distance to the next edit") + #labeled($sum_"edits left" "median"("edit cost")$, edits, "edits left")$]
  }
  - The median is over the edit's starts, since we haven't chosen where to land yet
  #v(0.5fr)
]

#slide([Composing Moves and Edits])[
  - Each step moves to the next planned edit, then performs it
  - We search over landing positions, since they change how cheap the best edit is
  - Text objects like ci\" combine the move and the edit

  #v(1.5fr)

  #let pill(body, fill: white) = box(fill: fill, stroke: 1pt + soft, radius: 6pt, inset: (x: 14pt, y: 10pt), text(size: 16pt, body))
  #grid(
    columns: (auto, 1fr, auto, 1fr, auto, 1fr, auto, 1fr, auto, 1fr, auto),
    column-gutter: 4pt,
    align: horizon,
    pill[start], edge(""),
    pill[move], edge(""),
    pill(fill: rule-color)[edit 1], edge(""),
    pill[move], edge(""),
    pill(fill: rule-color)[edit 2], edge(""),
    pill[goal],
  )
  #v(1fr)
  #let landing(label, ..items) = grid(
    columns: (7cm, 1fr),
    align: horizon,
    text(size: 16pt, label),
    path-graph(..items),
  )
  #landing(
    [Land on the first "c"],
    state(("aa b \"cc\"",), (0, 1)),
    edge("fc"),
    state(("aa b \"cc\"",), (0, 6)),
    edge("cw zz<Esc>"),
    state(("aa b \"zz\"",), (0, 7)),
  )
  #v(0.2cm)
  #landing(
    [Land on the last "c"],
    state(("aa b \"cc\"",), (0, 1)),
    edge("$h"),
    state(("aa b \"cc\"",), (0, 7)),
    edge("ciw zz<Esc>"),
    state(("aa b \"zz\"",), (0, 7)),
  )
  #v(0.2cm)
  #landing(
    [Combined move + edit],
    state(("aa b \"cc\"",), (0, 1)),
    edge("ci\" zz<Esc>"),
    state(("aa b \"zz\"",), (0, 7)),
  )
  #v(1fr)
]

// DRAFT. Results are Neovim's.
#slide([Joining Lines])[
  - The deleted text starts past the last character, where the cursor can't stand
  - But J and gJ ignore the column, so we can #text(fill: tried, weight: "semibold")[land anywhere on the line]
  - J leaves one space and gJ changes nothing else, so we try both
  #v(1fr)
  #let size = 24pt
  // `parts` are (text, fill) runs, one array per line.
  #let code(..lines) = box(fill: panel, radius: 6pt, inset: (x: 14pt, y: 11pt), stack(
    spacing: 8pt,
    ..lines.pos().map(parts => box(height: 24pt, align(horizon, parts.map(((body, color)) => box(
      fill: color, outset: (y: 4pt), text(size: size, fill: paper, raw(body)),
    )).join()))),
  ))
  #let head(body) = text(size: 16pt, fill: soft, body)
  #let verdict(ok) = text(size: 15pt, weight: "semibold", fill: if ok { rgb("#4c7d50") } else { mark }, if ok [goal] else [wrong spacing])
  #let result(ok, ..parts) = stack(spacing: 8pt, code(parts.pos()), verdict(ok))
  #grid(
    columns: (1fr, 1fr, 1fr),
    column-gutter: 14pt,
    row-gutter: (12pt, 26pt),
    align: horizon,
    head[before, #text(fill: mark)[text to delete] in red], text(size: 24pt, raw("J")), text(size: 24pt, raw("gJ")),
    code((("if (x)", tried), (" ", mark)), (("  ", mark), ("return y;", none))),
    result(true, ("if (x) return y;", none)),
    result(false, ("if (x)", none), ("  ", mark), ("return y;", none)),
    code((("foo(", tried), (" ", mark)), (("bar)", none),)),
    result(false, ("foo(", none), (" ", mark), ("bar)", none)),
    result(true, ("foo(bar)", none)),
  )
  #v(1.2fr)
]

// DRAFT. Landing columns are from CompositionStrategies::enumerateInsertions.
#slide([Pure Insertions])[
  - Nothing is deleted, so there are no starts to solve, only ways into Insert mode
  - Each one works from its own #text(fill: tried, weight: "semibold")[landing spots]
  - A, I, o and O work from the whole line, which often saves the move
  #v(1fr)
  // `range` is the (line, first column, end column) the command works from.
  #let strip(command, lines, range) = context {
    let code(body) = text(size: 26pt, fill: paper, raw(body))
    let char = measure(code("m")).width
    let (row, first, end) = range
    grid(
      columns: (20pt, auto),
      column-gutter: 8pt,
      align: horizon,
      text(size: 22pt, raw(command)),
      box(width: 24pt + 9 * char, height: 12pt + 30pt * lines.len(), fill: panel, radius: 6pt, {
        place(dx: 12pt + first * char, dy: 8pt + 30pt * row, rect(width: (end - first) * char, height: 26pt, radius: 2pt, fill: tried))
        for (r, line) in lines.enumerate() { place(dx: 12pt, dy: 6pt + 30pt * r, box(height: 30pt, align(horizon, code(line)))) }
      }),
    )
  }
  #let kind(name, ..strips) = stack(spacing: 14pt, text(size: 18pt, weight: "semibold", fill: accent, name), ..strips)
  #grid(
    columns: (1fr, 1fr, 1fr),
    column-gutter: 16pt,
    align: top,
    kind([Add ; at the end], strip("A", ("  foo(x)",), (0, 0, 8)), strip("a", ("  foo(x)",), (0, 7, 8))),
    kind([Add ! at the start], strip("I", ("  foo(x)",), (0, 0, 8)), strip("i", ("  foo(x)",), (0, 2, 3)), strip("a", ("  foo(x)",), (0, 1, 2))),
    kind([Add a line between], strip("o", ("foo();", "baz();"), (0, 0, 6)), strip("O", ("foo();", "baz();"), (1, 0, 6))),
  )
  #v(1.2fr)
]

#if not HIDE_SLIDES { slide([Composition in Code], outlined: false)[
  #block(width: 100%, height: 1fr, align(center, box(radius: 6pt, clip: true, image("images/Composition-steps.png", height: 100%))))
] }

#group[Usage]

#slide([Using Vimficiency])[
  #grid(
    columns: (1fr, 10cm),
    column-gutter: 1.2cm,
    [
      - A session is an initial buffer, a goal buffer, and the keys you typed between them
      - When it ends, the optimizer compares your effort with the cheapest sequences it found
      - Review your sequence against the optimal ones in play view or explore view
    ],
    {
      let cell(name, how) = box(width: 100%, height: 2.5cm, fill: white, stroke: 1pt + rule-color, radius: 8pt, inset: 6pt, align(center + horizon, stack(
        spacing: 8pt,
        text(size: 18pt, weight: "semibold", name),
        text(size: 13pt, fill: soft, how),
      )))
      set text(size: 14pt)
      grid(
        columns: (auto, 1fr, 1fr),
        column-gutter: 8pt,
        row-gutter: 8pt,
        align: center + horizon,
        [], grid.cell(colspan: 2, inset: (bottom: 6pt), text(size: 18pt, weight: "semibold")[Session types]),
        [], text(fill: soft)[manual end], text(fill: soft)[auto end (idle)],
        text(fill: soft)[manual \ start], cell[Mark][start a \ … finish a], cell[Watch][watch a],
        text(fill: soft)[auto \ start], cell[Recall][recall 5 \ recall 3s], cell[Suggest][fires while \ you edit],
      )
    },
  )
  #v(0.4cm)
  #block(width: 100%, height: 1fr, grid(
    columns: (1fr, auto, 1fr),
    rows: 100%,
    column-gutter: 1cm,
    align: horizon,
    align(right, text(size: 44pt, weight: "semibold", fill: rgb("#1f3a5f"))[Demo!]),
    box(radius: 6pt, clip: true, image("images/demo.png", height: 100%)),
  ))
]

#group[Code Trace]

#walkthrough([Command-line entry], (path: "images/cmdline_entry.png", underline: (0.378, 0.476, 0.795)), notes: (
  note(0, 0.53, 0.081)[Program usage begins at commands like "Vimfy start a" and "Vimfy finish a"],
  note(0, 0.51, 0.512)[We take in the command and branch to corresponding subcommand logic],
))

#walkthrough([Starting a session], ((path: "images/start_entrypoint.png", underline: (0.634, 0.777, 0.71)), "images/start_manual_session.png"), notes: (
  note(0, 0.67, 0.465)[Start does no optimizing: it snapshots the buffer and cursor, then registers a named listener],
  note(0, 0.67, 0.465)[The listener subscribes to atom_stream, a pub-sub stream of every command typed],
  note(1, 0.42, 0.56)[Aliases point to unique session ids, so starting a again cleanly replaces the old session and drops its subscription],
))

#walkthrough([Finishing a session], ((path: "images/finish_entrypoint.png", underline: (0.051, 0.247, 0.86)), (path: "images/finish_active.png", underline: (0.276, 0.530, 0.437))), notes: (
  note(0, 0.65, 0.458)[Finish does the same alias lookup, then does all of the computation],
  note(1, 0.655, 0.466)[The session manager will then transfer the result to a finished state, where it is stored for future analysis],
))

#walkthrough([Computing the result], (path: "images/compute_result_for_active.png", underline: (0.222, 0.297, 0.595)), notes: (
  note(0, 0.614, 0.29)[Only the search region is sent, not the whole buffer],
  note(0, 0.42, 0.455)[Timer measures the full FFI round trip: Lua → C++ translation, the search itself, then translation back to Lua],
), below: {
  set text(size: 16pt)
  stack(
    spacing: 12pt,
    text(weight: "semibold", fill: accent)[Why analyze is C++],
    list(
      spacing: 10pt,
      [Search and Vim simulation are CPU-bound, so they live in C++; Lua only talks to Neovim and stores sessions],
      [The core is a shared library, loaded once into Neovim's process through LuaJIT's FFI],
      [Same address space, so analyze is a direct function call with no IPC],
    ),
  )
})


// Widths are native pixel ratios, so all three screenshots share one text scale.
#walkthrough([Crossing into C++: Lua side], (
  (path: "images/analyze.png", underline: (0.338, 0.438, 0.635)),
  (path: "images/protobuf_declaration.png", width: 1528 / 1982, arrow: (0.241, 0.64)),
  (path: "images/protobuf_encode.png", width: 1048 / 1982),
), notes: (
  note(0, 0.928, 0.676)[call encodes the request, calls the export with a pointer and a length, then decodes the reply],
  note(1, 0.66, 0.4)[The schema is compiled into the library and loaded from it, so Lua and C++ cannot drift],
  note(2, 0.69, 0.78)[encode checks the field names, then serializes the Lua table to protobuf bytes],
))

#walkthrough([Crossing into C++: C++ side], (path: "images/vf_analyze.png", underline: (0.182, 0.308, 0.785)), notes: (
  note(0, 0.169, 0.056)[C linkage, so LuaJIT can find the symbol by name],
  note(0, 0.32, 0.197)[Write to this static string, which Lua will copy from. Overwrites on next calls are safe because Lua is single-threaded],
  note(0, 0.672, 0.291)[Catches every exception, since unwinding into LuaJIT is undefined behaviour],
  note(0, 0.947, 0.477)[Failures return std::unexpected, which is serialized into the response's error field in place of the result],
))

#walkthrough([NavOptimizer: entry], (
  "images/runAnalyze.png",
  (path: "images/navoptimizer_optimize_pt1.png", arrow: (0.157, 0.93)),
), continues: true, notes: (
  note(0, 0.565, 0.758, dy: -1.5cm)[Use NavOptimizer for unchanged lines (otherwise use heavier CompositionOptimizer)],
  note(1, 0.505, 0.307)[Provide boundary information as our sliced subset may limit the scope of some motions],
  note(1, 0.548, 0.398)[Precomputes landing positions, so counted motions are calculated efficiently],
  note(1, 0.928, 0.942)[Stop searching if exceeding some effort],
))

#walkthrough([NavOptimizer: search state], "images/navoptimizer_optimize_pt2.png", continues: true, notes: (
  note(0, 0.78, 0.071)[Handles exploration logic for what motions to search],
  note(0, 0.51, 0.174)[#text(size: 12.5pt)[$f(S) = w_e dot "effort" + w_d dot (sqrt("dist"_r) + sqrt("dist"_c))$]],
  note(0, 0.262, 0.448)[Use a priority queue and cost map as the core A\* algorithm],
  note(0, 0.44, 0.688)[May have multiple results and multiple ending positions to consider],
))

#walkthrough([NavOptimizer: A\* loop], "images/navoptimizer_optimize_pt3_search.png", continues: true, notes: (
  note(0, 0.432, 0.211)[Basic structure: check if we're at the goal, otherwise get next states from NavStateSpace and push to priority queue],
  note(0, 0.88, 0.66)[Each callback prices one kind of motion (static, counted, f-motion) and queues it],
  note(0, 0.412, 0.82)[Directional pruning means to disregard movements that go away from the goal],
))

#slide([Back up the stack], {
  let frames = (
    "NavOptimizer::optimize, returning results sorted by cost",
    "runAnalyze",
    "guardedRequest",
    "vf_analyze",
    "core.call",
    "M.analyze",
    "compute_result_for_active",
    ("finish_active", "stores result, calls vim.notify"),
    "M.finish",
    "subcommands.finish.run",
    "cmdline_entry",
  )
  set text(size: 17pt)
  stack(
    spacing: 10pt,
    ..frames.enumerate().map(((i, frame)) => {
      let (f, side) = if type(frame) == array { frame } else { (frame, none) }
      let name = text(fill: if i == 0 { ink } else { soft }, if i == 0 { f } else { "↙ " + f })
      let row = pad(left: (frames.len() - 1 - i) * 1.6em, {
        name
        if side != none { h(1.2cm); text(size: 14pt, fill: accent, side) }
      })
      if f != "core.call" { return (row,) }
      // FFI boundary: frames above are C++, frames from here down are Lua.
      let label(body) = text(size: 12pt, fill: soft, body)
      (grid(columns: (1fr, auto), column-gutter: 8pt, align: horizon, line(length: 100%, stroke: (paint: soft, thickness: 1pt, dash: "dotted")), stack(spacing: 4pt, label[C++ ↑], label[Lua ↓])), row)
    }).flatten(),
  )
})

#group[Wrap-up]

#slide([Beyond This Talk])[
  #let column(head, body) = stack(spacing: 14pt, text(weight: "semibold", fill: accent, head), body)
  #grid(
    columns: (1.15fr, 1fr),
    column-gutter: 1cm,
    column([Also in Vimficiency])[
      - Explore: step-by-step suggestions
      - Effort model tunable to your keyboard
      - Save, reload, and share sessions
      - Async searching
      - Correctness via Neovim oracle + fuzzing
      - Website with user guide, live demos, and benchmarks
    ],
    column([Roadmap & Open Problems])[
      - Search, visual mode, macros
      - Multi-buffer jumps (gd, gr)
      - Richer insert-mode editing
      - Performance optimization
      - Tracking long-term statistics
      - Identifying patterned weaknesses
      - Porting to other editors
    ],
  )
  #v(1fr)
  #align(center, text(size: 22pt)[Questions?])
  #v(0.4cm)
]
