#let ink = rgb("#1b1f24")
#let soft = rgb("#4d555e")
#let paper = rgb("#f6f3ec")
#let panel = rgb("#161a1f")
#let accent = rgb("#a85d00")
#let mark = rgb("#d6372e")
#let rule-color = rgb("#ddd6c8")

// Level 2 headings are slide titles; they feed the PDF outline and `toc`.
#let deck(title: "", author: "", body) = {
  set document(title: title, author: author)
  set page(
    paper: "presentation-16-9",
    margin: (x: 1.3cm, top: 0.9cm, bottom: 1.1cm),
    fill: paper,
    footer: context {
      set text(size: 11pt, fill: soft)
      h(1fr)
      counter(page).display()
    },
  )
  set text(font: "Noto Sans", size: 20pt, fill: ink)
  set par(leading: 0.7em)
  set list(marker: (text(fill: accent)[–], text(fill: soft)[•]), spacing: 0.9em)
  show list: it => {
    show list: set text(size: 0.85em, fill: soft)
    show list: set list(indent: 0.6em)
    it
  }
  show heading: set text(weight: "semibold")
  show heading: set block(above: 0pt, below: 0pt)
  show heading.where(level: 1): set text(size: 40pt)
  show heading.where(level: 2): set text(size: 24pt)
  show raw: set text(font: "JetBrainsMono NF", size: 0.9em)
  show raw.where(block: true): it => block(
    width: 100%,
    fill: panel,
    inset: 14pt,
    radius: 6pt,
    text(fill: paper, it),
  )
  body
}

#let title-slide(title, subtitle: none, note: none) = page(footer: none, {
  v(1fr)
  text(size: 48pt, weight: "semibold", title)
  if subtitle != none {
    v(0.4em)
    text(size: 24pt, fill: soft, subtitle)
  }
  if note != none {
    v(1.2em)
    text(size: 18pt, fill: soft, note)
  }
  v(1fr)
})

#let group-name = state("group", none)

// Starts a group of slides: labels each following slide and heads its column in `toc`.
#let group(name) = {
  group-name.update(name)
  [#metadata(name) <group>]
}

// `outlined: false` keeps the slide out of `toc` and the PDF outline.
#let slide(title, outlined: true, body) = {
  pagebreak(weak: true)
  block(below: 12pt, stack(
    spacing: 8pt,
    grid(
      columns: (1fr, auto),
      align: bottom,
      heading(level: 2, outlined: outlined, title),
      context {
        let g = group-name.get()
        if g != none { text(size: 14pt, weight: "semibold", fill: accent, g) }
      },
    ),
    line(length: 100%, stroke: 1pt + rule-color),
  ))
  body
}

#let toc(title: [Contents]) = slide(title, context {
  let groups = ()
  for it in query(selector(<group>).or(heading.where(level: 2, outlined: true))) {
    if it.func() == metadata {
      groups.push((name: it.value, slides: ()))
    } else if groups.len() > 0 {
      groups.at(-1).slides.push(it)
    }
  }
  let entry(g) = stack(
    spacing: 7pt,
    text(size: 15pt, weight: "semibold", fill: accent, g.name),
    {
      set text(size: 12.5pt)
      grid(
        columns: (1fr, 1.4em),
        column-gutter: 1em,
        align: (left, right),
        row-gutter: 0.4em,
        ..g.slides.map(h => (
          link(h.location(), h.body),
          text(fill: soft, str(counter(page).at(h.location()).first())),
        )).flatten(),
      )
    },
  )
  // Two columns: leading groups fill the left until it holds about half the slides.
  let half = groups.map(g => g.slides.len()).sum() / 2
  let (left, right, n) = ((), (), 0)
  for g in groups {
    if n + g.slides.len() / 2 <= half { left.push(g) } else { right.push(g) }
    n += g.slides.len()
  }
  grid(
    columns: (1fr, 1fr),
    column-gutter: 2cm,
    ..(left, right).map(col => stack(spacing: 8pt, ..col.map(entry))),
  )
})

#let statement(body) = page(footer: none, align(horizon, {
  show heading: set text(size: 40pt)
  heading(level: 2, body)
}))

#let cols(..children, gutter: 1.2cm) = grid(
  columns: children.pos().map(_ => 1fr),
  gutter: gutter,
  ..children.pos(),
)

#let card(body) = block(
  width: 100%,
  fill: white,
  stroke: 0.75pt + rule-color,
  inset: 16pt,
  radius: 8pt,
  body,
)

// Buffer with the cursor cell at (line, col) highlighted; `label` sits under the node.
#let state(lines, cursor, label: none) = stack(
  dir: ttb,
  spacing: 8pt,
  box(fill: panel, inset: (x: 12pt, y: 10pt), radius: 6pt, {
    set text(fill: paper, size: 18pt)
    let (cursor-line, col) = cursor
    stack(dir: ttb, spacing: 10pt, ..lines.enumerate().map(((i, line)) => if i == cursor-line {
      raw(line.slice(0, col))
      box(fill: accent, outset: (y: 4pt), raw(line.at(col)))
      raw(line.slice(col + 1))
    } else {
      raw(line)
    }))
  }),
  if label != none { align(center, text(size: 12pt, fill: soft, label)) },
)

// Buffer whose lines are lists of pieces: plain text, or (text, fill, color) for a marked span.
#let marked-buffer(lines, size: 12pt, row: 17pt) = box(fill: panel, inset: (x: 12pt, y: 8pt), radius: 6pt, {
  set text(fill: paper, size: size)
  stack(dir: ttb, ..lines.map(pieces => box(height: row, align(horizon, pieces.map(p => if type(p) == str { raw(p) } else {
    box(fill: p.at(1), outset: (y: (row - size) / 2 + 0.5pt), text(fill: p.at(2, default: paper), raw(p.at(0))))
  }).join()))))
})

#let edge(command, cost: none) = box(width: 100%, {
  place(center + horizon, dy: -16pt, text(size: 18pt, raw(command.replace(" ", "\u{a0}"))))
  place(horizon, line(length: 100%, stroke: 1.2pt + soft))
  place(right + horizon, polygon(fill: soft, (0pt, 0pt), (9pt, 4.5pt), (0pt, 9pt)))
  if cost != none { place(center + horizon, dy: 14pt, text(size: 12pt, fill: soft)[cost #cost]) }
})

// Alternating `state`, `edge`, `state`, ...
#let path-graph(..items) = grid(
  columns: items.pos().enumerate().map(((i, _)) => if calc.even(i) { auto } else { 1fr }),
  column-gutter: 8pt,
  align: horizon,
  ..items.pos(),
)

#let stat(value, label) = card({
  text(size: 36pt, weight: "semibold", value)
  linebreak()
  text(size: 14pt, fill: soft, label)
})

// A callout for `walkthrough`, joined by a dotted line to (x, y) in image `img` (fractions of its size).
// The anchor should sit just past the end of a code line, so the line runs right through empty space.
// `dy` shifts the note text off its anchor's level.
#let note(img, x, y, dy: 0pt, body) = (img: img, at: (x, y), dy: dy, body: body)

// Walkthrough slide: screenshots on the left, notes on the right, each placed level with its anchor.
// `img` is one entry or a list, stacked top-aligned at a shared width that fits the slide. An entry
// is a path or (path: .., underline: (x0, x1, y)), marking the call the next screenshot dives into
// in image fractions. `width` narrows an entry to a fraction of the shared width; `arrow: (x, y)` draws a
// down arrow into it, starting at that fraction of the screenshot above. `continues` draws a down arrow: the next screenshot is the code right below.
// `below` goes under the screenshots; it takes no space from them, so use it only when they're short.
#let walkthrough(title, img, notes: (), side-width: 8.5cm, col-gap: 1.4cm, gutter: 0.6cm, continues: false, below: none) = slide(title, block(width: 100%, height: 1fr, layout(size => {
  let imgs = (if type(img) == array { img } else { (img,) }).map(e => if type(e) == str { (path: e) } else { e })
  let arrow-h = if continues { 1cm } else { 0pt }
  let aspect(e) = measure(image(e.path, height: 1cm)).width / 1cm
  let frac(e) = e.at("width", default: 1)
  let gap-above(e) = if "arrow" in e { 1cm } else { gutter }
  let inv-aspect = imgs.map(e => frac(e) / aspect(e)).sum()
  let gaps = imgs.slice(1).map(gap-above).sum(default: 0pt)
  let w = calc.min(size.width - side-width - col-gap, (size.height - arrow-h - gaps) / inv-aspect)
  let iw(e) = w * frac(e)
  let ys = ()
  let y = 0pt
  for (i, e) in imgs.enumerate() {
    if i > 0 { y += gap-above(e) }
    ys.push(y)
    y += iw(e) / aspect(e)
  }
  y += gutter

  let (head, half, t) = (12pt, 9pt, 1.5pt)
  let down-arrow(shaft) = polygon(
    fill: mark,
    (half - t, 0pt), (half + t, 0pt), (half + t, shaft), (2 * half, shaft),
    (half, shaft + head), (0pt, shaft), (half - t, shaft),
  )
  for (i, e) in imgs.enumerate() {
    let y0 = ys.at(i)
    place(dy: y0, box(radius: 6pt, clip: true, {
      image(e.path, width: iw(e))
      if "underline" in e {
        let (x0, x1, y) = e.underline
        place(top + left, dx: iw(e) * x0, dy: iw(e) / aspect(e) * y, line(length: iw(e) * (x1 - x0), stroke: w * 0.005 + mark))
      }
    }))
    if "arrow" in e {
      let (ax, ay) = e.arrow
      let prev = imgs.at(i - 1)
      let top = ys.at(i - 1) + iw(prev) / aspect(prev) * ay
      place(dx: w * ax - half, dy: top, down-arrow(y0 - head - top))
    }
  }
  if below != none { place(dy: y, box(width: w, below)) }
  if continues {
    place(dy: y - gutter, box(width: w, height: arrow-h, align(center + horizon, down-arrow(14pt))))
  }

  // Notes sit level with their anchors, pushed apart where they would overlap.
  let nx = size.width - side-width
  let (lead, gap) = (10pt, 0.8cm)
  let items = notes.map(n => {
    let a = if n.img == none { none } else {
      let e = imgs.at(n.img)
      (iw(e) * n.at.at(0), ys.at(n.img) + iw(e) / aspect(e) * n.at.at(1))
    }
    let body = block(width: side-width, text(size: 15pt, n.body))
    (a: a, body: body, h: measure(body).height, want: if a == none { 0pt } else { a.at(1) - lead + n.dy })
  }).sorted(key: it => it.want)
  let tops = ()
  let floor = 0pt
  for it in items {
    let t = calc.max(it.want, floor)
    tops.push(t)
    floor = t + it.h + gap
  }
  let ceil = size.height
  for i in range(items.len() - 1, -1, step: -1) {
    let t = calc.min(tops.at(i), ceil - items.at(i).h)
    tops.at(i) = t
    ceil = t - gap
  }
  for (it, t) in items.zip(tops) {
    if it.a != none {
      let (ax, ay) = it.a
      place(curve(
        stroke: (paint: accent, thickness: 1.5pt, dash: "dotted"),
        curve.move((ax + 4pt, ay)),
        curve.line((w + 0.3cm, ay)),
        curve.line((nx - 0.3cm, t + lead)),
      ))
      place(dx: ax - 3pt, dy: ay - 3pt, circle(radius: 3pt, fill: accent))
    }
    place(dx: nx, dy: t, it.body)
  }
})))
