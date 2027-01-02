export module vf.Optimizer.DiffPlanner.PlannerCosts;

import std.compat;
export import vf.Keyboard.Config;
export import vf.Optimizer.DiffPlanner.BufferDeleteIndex;
export import vf.Optimizer.GlobalRuntimeOptions;
export import vf.Types.Lines;

export {

// The planner's flat coordinate system and the two cost oracles it measures
// with: counted-command tilings of initial spans (TilingCost) and per-key insert
// effort over goal prefixes (Typing). Internal to the VimDiff planner; see
// dev/optimizer/diff-generation.md § Tiled command-cost oracle.


namespace VimDiff {

constexpr double INF = std::numeric_limits<double>::max() / 4.0;

// Line u is [lineStarts[u], lineStarts[u+1]); the list ends with N.
struct FlatText {
  std::string text;
  std::vector<int> lineStarts;

  explicit FlatText(const Lines& lines);
};

enum Level { CHAR, WORD, BIG_WORD, LINE, PARAGRAPH, LEVEL_COUNT };
constexpr double MOVE_KEYS[LEVEL_COUNT] = {1, 1, 2, 1, 2};    // l, w/e, W/E, j, }
constexpr double DELETE_KEYS[LEVEL_COUNT] = {1, 2, 3, 2, 3};  // x, dw/de, dW/dE, dd, dap
constexpr double TO_LINE_END_KEYS = 2.0;                      // D, $
constexpr double JOIN_KEYS = 3.0;                             // gJ
// Mental cost of each region.
constexpr double REGION_PENALTY = 1.0;

template<CountClass C>
double countPrefixCost(int k, double scale) {
  if (k <= 1) return 0.0;
  return (int)std::to_string(k).size() * scale + runtimeCountPenalty<C>({k, k});
}

// The command one tiling chunk stands for. The first five alias Level.
// The two linewise deletes that leave text before the cursor start from a line
// break. CHUNK_LINES_BELOW is `j{k}dd`, the lines under the cursor's line.
// CHUNK_PARAGRAPHS_BELOW is `j{k}dap` onto a blank line: `dap` there takes the
// blank lines and the paragraph under them, k times.
enum ChunkKind : int8_t { CHUNK_CHAR, CHUNK_WORD, CHUNK_BIG_WORD, CHUNK_LINE, CHUNK_PARAGRAPH,
                          CHUNK_LINE_END, CHUNK_WORD_END, CHUNK_BIG_WORD_END, CHUNK_JOIN,
                          CHUNK_LINES_BELOW, CHUNK_PARAGRAPHS_BELOW };

// What the real buffer holds before the cursor: the goal text produced so far.
// It decides which deletes reach only forward.
struct Before {
  bool lineStart = false;       // nothing on the cursor's line: dd
  bool paragraphStart = false;  // and the line above is blank or absent: dap
  bool bufferStart = false;     // nothing at all: a linewise delete may take the last line
  bool textOnLine = false;      // non-blank text on the cursor's line: j{k}dap

  bool operator==(const Before&) const = default;
};
inline constexpr Before BUFFER_START{true, true, true};

// Entry j describes text[0, j).
std::vector<Before> beforeEachPrefix(const std::string& text);

// The terms of TilingCost::keepSlack.
struct KeepSlack {
  double above = 0.0, below = 0.0;  // most that a delete on each side pays for whole lines
  double through = 0.0;             // cheapest dd or dap chain over the kept lines
  double stop = 0.0, start = 0.0;   // most expensive delete in the partial line at each end

  inline double total() const { return std::max(0.0, above + below - through) + stop + start; }
};

// Cheapest tiling reaching position `at`, the raw position it started from, and
// the last chunk that got it there (`from` < 0 for a bare seed).
struct Arrival {
  double cost = INF;
  int seed = -1;
  int at = -1;
  int from = -1;
  ChunkKind kind = CHUNK_CHAR;
  int8_t count = 0;
};

struct TilingChunk {
  int begin, end;
  ChunkKind kind;
  int count;
  double cost;
};

// Every command that starts in a span and ends by its end, for sweeping that
// span many times. Commands that can never win are left out.
struct SpanCommands {
  struct Command {
    double cost;
    int end;
    bool hasChange;
  };
  int begin = 0;
  std::vector<size_t> first;  // position begin + i starts commands [first[i], first[i+1])
  std::vector<Command> commands;
};

// Cheapest chain of counted commands over raw initial spans. Each command has
// Vim's own reach from the cursor, so a position pushes every command it can
// start to that command's one end.
class TilingCost {
public:
  enum class Kind { Delete, Move };

  TilingCost(const BufferDeleteIndex& index, double scale, int mxcnt, Kind kind);

  double chainCost(Level level, int units) const;
  // Delete only. Bound on the extra cost of deleting on both sides of the kept
  // [c, e) instead of through it: lines above + lines below - the cheapest
  // delete of the kept lines, floored at 0, plus the partial line at each end.
  // No delete starts before aMin or ends after zMax: the sealed text nearest
  // on each side, or the buffer's ends.
  KeepSlack keepSlack(int c, int e, int aMin, int zMax);
  // Its two sides: the most that ending a delete at c, or starting one at e,
  // costs over crossing it.
  double stopSlack(int c, int aMin);
  double startSlack(int e, int zMax);
  double query(int begin, int end, Before before = {});
  // The cheapest tiling whose last command has a `c` form; INF without one.
  double changeQuery(int begin, int end, Before before = {});
  // The chunks of the cheapest tiling of [begin, end), in order.
  std::vector<TilingChunk> cover(int begin, int end, Before before = {});
  SpanCommands commandsWithin(int begin, int end, Before before);
  // Every single command that starts at p.
  std::vector<TilingChunk> commandsFrom(int p, Before before = {});

  // Cheapest tiling from `begin` to every ri in (begin, end]: sink(ri, cost).
  template<class Sink>
  void sweep(int begin, int end, Sink&& sink, Before before = {}) {
    sweep(
        begin, end, before, [&](int ri) { return ri == begin ? 0.0 : INF; },
        [&](int ri, const Arrival& a, const Arrival&) { sink(ri, a.cost); });
  }

  // Cheapest tiling of [ri, end) for every ri in [begin, end): sink(ri, cost).
  template<class Sink>
  void sweepTo(int begin, int end, Sink&& sink, Before before = {}) {
    reach_[end].cost = 0.0;
    for (int ri = end - 1; ri >= begin; ri--) {
      double best = INF;
      each(ri, cursorsAt(ri), before, end, [&](int q, double add, ChunkKind, int, bool) {
        best = std::min(best, add + reach_[q].cost);
      });
      reach_[ri].cost = best;
      sink(ri, best);
    }
  }

  // Multi-source: `seed(ri)` is the cost of a tiling starting at ri (INF for
  // none). sink(ri, arrival, change) reports the cheapest arrival at each ri in
  // (begin, end], excluding ri's own seed; `change` is the cheapest whose last
  // command has a `c` form ending at the same place.
  template<class Seed, class Sink>
  void sweep(int begin, int end, Before before, Seed&& seed, Sink&& sink) {
    if (begin >= end) return;
    Cursors cur = cursorsAt(begin);
    sweepSpan(begin, end, seed, sink, [&](int ri, auto&& push) {
      advance(cur, ri);
      each(ri, cur, before, end, push);
    });
  }

  // The same over precomputed commands, which arrive without a kind or count.
  template<class Seed, class Sink>
  void sweep(const SpanCommands& span, Seed&& seed, Sink&& sink) {
    const int end = span.begin + (int)span.first.size() - 1;
    if (span.begin >= end) return;
    sweepSpan(span.begin, end, seed, sink, [&](int ri, auto&& push) {
      const int i = ri - span.begin;
      for (size_t c = span.first[i]; c < span.first[i + 1]; c++) {
        const SpanCommands::Command& command = span.commands[c];
        push(command.end, command.cost, CHUNK_CHAR, 0, command.hasChange);
      }
    });
  }

private:
  struct Chunk {
    double base = 0.0;
    std::vector<double> pen;
    inline double cost(int k) const { return base + pen[k]; }
  };
  // Per LandingType, the index of the first landing after the cursor.
  using Cursors = std::array<int, static_cast<size_t>(LandingType::COUNT)>;

  Cursors cursorsAt(int p) const;
  // Moves cursors at an earlier position on to p.
  inline void advance(Cursors& cur, int p) const {
    for (size_t type = 0; type < cur.size(); type++) {
      const std::vector<int>& at = index_->landings(static_cast<LandingType>(type));
      while (cur[type] < (int)at.size() && at[cur[type]] <= p) cur[type]++;
    }
  }

  // commandsAt(ri, push) pushes each command that starts at ri.
  template<class Seed, class Sink, class CommandsAt>
  void sweepSpan(int begin, int end, Seed& seed, Sink& sink, CommandsAt&& commandsAt) {
    for (int ri = begin; ri <= end; ri++) reach_[ri] = change_[ri] = Arrival{.at = ri};
    for (int ri = begin; ri <= end; ri++) {
      if (ri > begin) sink(ri, reach_[ri], change_[ri]);
      Arrival base = reach_[ri];
      const double own = seed(ri);
      if (own < base.cost) base = Arrival{.cost = own, .seed = ri, .at = ri};
      if (base.cost >= INF || ri == end) continue;
      commandsAt(ri, [&](int q, double add, ChunkKind kind, int k, bool hasChange) {
        const Arrival next{base.cost + add, base.seed, q, ri, kind, (int8_t)k};
        if (next.cost < reach_[q].cost) reach_[q] = next;
        if (hasChange && next.cost < change_[q].cost) change_[q] = next;
      });
    }
  }
  void buildLineCovers();
  // The most a delete pays for whole lines next to kept text, wherever it
  // starts or stops. `through` credits the cheapest of dd and dap; these two
  // price what stays legal beside text: a `dd` chain from a line start, a
  // `j{k}dd` chain from mid-line. Below a line start one line is emptied with
  // `D`: the buffer's last, or the one the delete stops at the end of. `dap`
  // counts only after a kept blank line.
  double linesAbove(int c, int aMin) const;
  double linesBelow(int e, bool afterBlankLine, int zMax) const;
  // The first line a delete starting at e takes whole.
  int firstLineAfter(int e) const;
  // The most expensive delete that ends at c, starting on its line or at the
  // line break above; and the most expensive that starts at e, ending on its line.
  double costliestStop(int c);
  double costliestStart(int e);

  template<CountClass Del, CountClass Mov>
  void buildChunk(Level level, double scale) {
    Chunk& c = chunk_[level];
    c.base = (kind_ == Kind::Delete ? DELETE_KEYS[level] : MOVE_KEYS[level]) * scale;
    c.pen.assign(mxcnt_ + 1, 0.0);
    for (int k = 2; k <= mxcnt_; k++)
      c.pen[k] = kind_ == Kind::Delete ? countPrefixCost<Del>(k, scale)
                                       : countPrefixCost<Mov>(k, scale);
  }

  // fn(end, cost, kind, count, hasChange) for each command from ri ending by `limit`.
  template<class Fn>
  void each(int ri, const Cursors& cur, Before before, int limit, Fn&& fn) const {
    if (kind_ == Kind::Delete) eachDelete(ri, cur, before, limit, fn);
    else eachMove(ri, cur, limit, fn);
  }

  template<class Fn>
  void eachDelete(int ri, const Cursors& cur, Before before, int limit, Fn&& fn) const {
    const BufferDeleteIndex& ix = *index_;
    const int line = ix.lineOf(ri), lineEnd = ix.lineEnd(line), lines = ix.lineCount();
    for (int k = 1; k <= mxcnt_ && ri + k <= std::min(lineEnd, limit); k++)
      fn(ri + k, chunk_[CHAR].cost(k), CHUNK_CHAR, k, true);
    if (ri < lineEnd) {
      for (const bool big : {false, true}) {
        const Chunk& chunk = chunk_[big ? BIG_WORD : WORD];
        // `w` and `e` counts stay inside the cursor's line.
        const LandingType begin = big ? LandingType::BigWordBegin : LandingType::WordBegin;
        const std::vector<int>& begins = ix.landings(begin);
        int next = cur[static_cast<size_t>(begin)], k = 1;
        for (; k <= mxcnt_ && next < (int)begins.size() && begins[next] < lineEnd &&
               begins[next] <= limit;
             k++, next++)
          fn(begins[next], chunk.cost(k), big ? CHUNK_BIG_WORD : CHUNK_WORD, k, false);
        // The last word of a line: the delete stops at the line break.
        if (k <= mxcnt_ && lineEnd <= limit && !ix.lastCharBlank(line))
          fn(lineEnd, chunk.cost(k), big ? CHUNK_BIG_WORD : CHUNK_WORD, k, false);

        const LandingType end = big ? LandingType::BigWordEnd : LandingType::WordEnd;
        const std::vector<int>& ends = ix.landings(end);
        next = cur[static_cast<size_t>(end)];
        for (k = 1; k <= mxcnt_ && next < (int)ends.size() && ends[next] < lineEnd &&
                    ends[next] < limit;
             k++, next++)
          fn(ends[next] + 1, chunk.cost(k), big ? CHUNK_BIG_WORD_END : CHUNK_WORD_END, k, true);
      }
      if (lineEnd <= limit) fn(lineEnd, toLineEnd_, CHUNK_LINE_END, 1, true);
    } else if (ri < ix.size()) {
      if (ri + 1 <= limit) fn(ri + 1, join_, CHUNK_JOIN, 1, false);
      for (int k = 1; k <= mxcnt_ && line + k < lines; k++) {
        const int q = ix.lineEnd(line + k);
        if (q > limit) break;
        fn(q, lineDown_ + chunk_[LINE].cost(k), CHUNK_LINES_BELOW, k, false);
      }
      // On a blank cursor line `dap` below would take that line too.
      if (before.textOnLine && line + 1 < lines && ix.blankLine(line + 1)) {
        const int paragraphs = (int)ix.paragraphLines().size() - 1;
        const int paragraph = ix.paragraphOf(line + 1);
        for (int k = 1; k <= mxcnt_ && paragraph + k < paragraphs; k++) {
          const int q = ix.lineEnd(ix.paragraphTextEnd(paragraph + k) - 1);
          if (q > limit) break;
          fn(q, lineDown_ + chunk_[PARAGRAPH].cost(k), CHUNK_PARAGRAPHS_BELOW, k, false);
        }
      }
    }
    if (before.lineStart) {
      for (int k = 1; k <= mxcnt_; k++) {
        const int below = line + k;
        if (below > lines || (below == lines && !before.bufferStart)) break;
        const int q = below < lines ? ix.lineBegin(below) : ix.size();
        if (q > limit) break;
        if (q > ri) fn(q, chunk_[LINE].cost(k), CHUNK_LINE, k, false);
      }
    }
    if (before.paragraphStart && ri == ix.lineBegin(line) && !ix.blankLine(line)) {
      const std::vector<int>& starts = ix.paragraphLines();
      const int paragraph = ix.paragraphOf(line);
      for (int k = 1; k <= mxcnt_ && paragraph + k < (int)starts.size(); k++) {
        const int below = starts[paragraph + k];
        if (below == lines && !before.bufferStart) break;
        const int q = below < lines ? ix.lineBegin(below) : ix.size();
        if (q > limit) break;
        fn(q, chunk_[PARAGRAPH].cost(k), CHUNK_PARAGRAPH, k, false);
      }
    }
  }

  // The cursor lands as Vim's does. `e`, `E` and `$` also reach the position
  // after their landing (`a`), and `j` the line's start (a linewise command).
  template<class Fn>
  void eachMove(int ri, const Cursors& cur, int limit, Fn&& fn) const {
    const BufferDeleteIndex& ix = *index_;
    const int line = ix.lineOf(ri), lineEnd = ix.lineEnd(line);
    for (int k = 1; k <= mxcnt_ && ri + k < lineEnd && ri + k <= limit; k++)
      fn(ri + k, chunk_[CHAR].cost(k), CHUNK_CHAR, k, false);
    const auto landings = [&](LandingType type, Level level, ChunkKind kind, bool append) {
      const std::vector<int>& at = ix.landings(type);
      int next = cur[static_cast<size_t>(type)];
      for (int k = 1; k <= mxcnt_ && next < (int)at.size() && at[next] <= limit; k++, next++) {
        fn(at[next], chunk_[level].cost(k), kind, k, false);
        if (append && at[next] < limit) fn(at[next] + 1, chunk_[level].cost(k), kind, k, false);
      }
    };
    landings(LandingType::WordBegin, WORD, CHUNK_WORD, false);
    landings(LandingType::WordEnd, WORD, CHUNK_WORD_END, true);
    landings(LandingType::BigWordBegin, BIG_WORD, CHUNK_BIG_WORD, false);
    landings(LandingType::BigWordEnd, BIG_WORD, CHUNK_BIG_WORD_END, true);
    landings(LandingType::Paragraph, PARAGRAPH, CHUNK_PARAGRAPH, false);
    const int col = ri - ix.lineBegin(line);
    for (int k = 1; k <= mxcnt_ && line + k < ix.lineCount(); k++) {
      const int begin = ix.lineBegin(line + k);
      if (begin > limit) break;
      fn(begin, chunk_[LINE].cost(k), CHUNK_LINE, k, false);
      const int q = begin + std::min(col, std::max(ix.lineEnd(line + k) - begin - 1, 0));
      if (q > begin && q <= limit) fn(q, chunk_[LINE].cost(k), CHUNK_LINE, k, false);
    }
    if (ri < lineEnd) {
      if (lineEnd - 1 > ri && lineEnd - 1 <= limit)
        fn(lineEnd - 1, toLineEnd_, CHUNK_LINE_END, 1, false);
      if (lineEnd <= limit) fn(lineEnd, toLineEnd_, CHUNK_LINE_END, 1, false);
    }
  }

  const BufferDeleteIndex* index_;
  int mxcnt_;  // CostOptions::maxPrefixCount
  Kind kind_;
  std::array<Chunk, LEVEL_COUNT> chunk_;
  double toLineEnd_, join_, lineDown_;
  std::vector<Arrival> reach_, change_;  // sweep scratch
  // Slack tables: the cheapest dd chain over n lines, `j{k}dd` chain over n
  // lines and dap chain over n paragraphs.
  std::vector<double> lineChain_, linesBelowChain_, paragraphChain_;
  std::vector<int> longestParagraphFrom_;
};

// Typing raw goal [begin,end) costs PS[end] - PS[begin]: per-key effort summed,
// no bigram terms, so the planner's insert side is as coarse as its delete side.
struct Typing {
  std::vector<double> PS;
  double entry, esc;  // the `i` and `<Esc>` keystrokes

  Typing(const FlatText& goal, const Config& config);

  inline double ins(int begin, int end) const { return PS[end] - PS[begin]; }
};

}  // namespace VimDiff

}  // export
