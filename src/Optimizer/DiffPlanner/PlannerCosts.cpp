module vf.Optimizer.DiffPlanner.PlannerCosts;

import std.compat;
import vf.Effort.RunningEffort;
import vf.Keyboard.ToKeys.CharToKeys;
import vf.VimCore.CharMask;

using namespace std;

namespace VimDiff {

FlatText::FlatText(const Lines& lines) : text(lines.flatten()) {
  const int N = (int)text.size();
  for (int r = 0; r < N; r++)
    if (r == 0 || text[r - 1] == '\n') lineStarts.push_back(r);
  lineStarts.push_back(N);
}

vector<Before> beforeEachPrefix(const string& text) {
  vector<Before> before(text.size() + 1);
  before[0] = BUFFER_START;
  bool lineBlank = true;
  for (size_t j = 1; j <= text.size(); j++) {
    const char c = text[j - 1];
    if (c == '\n') {
      before[j] = {true, lineBlank, false};
      lineBlank = true;
    } else {
      lineBlank &= VimCore::CharMask::isBlank(c);
      before[j].textOnLine = !lineBlank;
    }
  }
  return before;
}

TilingCost::TilingCost(const BufferDeleteIndex& index, double scale, int mxcnt, Kind kind)
    : index_(&index), mxcnt_(mxcnt), kind_(kind),
      toLineEnd_(TO_LINE_END_KEYS * scale), join_(JOIN_KEYS * scale), lineDown_(MOVE_KEYS[LINE] * scale),
      reach_(index.size() + 1), change_(index.size() + 1) {
  buildChunk<CountClass::EditChar, CountClass::MovementChar>(CHAR, scale);
  buildChunk<CountClass::EditWord, CountClass::MovementWord>(WORD, scale);
  buildChunk<CountClass::EditBigWord, CountClass::MovementBigWord>(BIG_WORD, scale);
  buildChunk<CountClass::EditLine, CountClass::MovementLine>(LINE, scale);
  buildChunk<CountClass::EditParagraph, CountClass::MovementParagraph>(PARAGRAPH, scale);
}

double TilingCost::chainCost(Level level, int units) const {
  if (units <= 0) return 0.0;
  return ((units + mxcnt_ - 1) / mxcnt_) * chunk_[level].cost(min(units, mxcnt_));
}

TilingCost::Cursors TilingCost::cursorsAt(int p) const {
  Cursors cur;
  for (size_t type = 0; type < cur.size(); type++)
    cur[type] = index_->firstLandingAfter(static_cast<LandingType>(type), p);
  return cur;
}

void TilingCost::buildLineCovers() {
  const BufferDeleteIndex& ix = *index_;
  const int lines = ix.lineCount();
  const vector<int>& starts = ix.paragraphLines();
  const int paragraphs = (int)starts.size() - 1;
  const auto chain = [&](int units, const Chunk& chunk, double each) {
    vector<double> cost(units + 1, 0.0);
    for (int n = 1; n <= units; n++) {
      cost[n] = INF;
      for (int k = 1; k <= min(n, mxcnt_); k++)
        cost[n] = min(cost[n], cost[n - k] + each + chunk.cost(k));
    }
    return cost;
  };
  lineChain_ = chain(lines, chunk_[LINE], 0.0);
  linesBelowChain_ = chain(lines, chunk_[LINE], lineDown_);
  paragraphChain_ = chain(paragraphs, chunk_[PARAGRAPH], 0.0);
  longestParagraphFrom_.assign(paragraphs + 1, 0);
  for (int p = paragraphs - 1; p >= 0; p--)
    longestParagraphFrom_[p] = max(longestParagraphFrom_[p + 1], starts[p + 1] - starts[p]);
}

double TilingCost::linesAbove(int c, int aMin) const {
  const int lines = index_->lineOf(c) - index_->lineOf(aMin);
  return max(lineChain_[lines], linesBelowChain_[max(0, lines - 1)]);
}

double TilingCost::linesBelow(int e, bool afterBlankLine, int zMax) const {
  const BufferDeleteIndex& ix = *index_;
  const int lines = zMax == ix.size() ? ix.lineCount() : ix.lineOf(zMax - 1) + 1;
  const int after = firstLineAfter(e);
  if (after > ix.lineOf(e)) return linesBelowChain_[lines - after];
  if (lines <= after) return 0.0;
  const int inner = lines - 1 - after;
  double cost = lineChain_[inner];
  if (afterBlankLine && !ix.blankLine(after)) {
    const int paragraph = ix.paragraphOf(after);
    cost = min(cost, paragraphChain_[ix.paragraphOf(lines - 1) - paragraph] +
                         lineChain_[min(inner, longestParagraphFrom_[paragraph])]);
  }
  return cost + toLineEnd_;
}

int TilingCost::firstLineAfter(int e) const {
  const int line = index_->lineOf(e);
  return e == index_->lineBegin(line) && line > 0 ? line : line + 1;
}

double TilingCost::costliestStop(int c) {
  const int line = index_->lineOf(c), begin = index_->lineBegin(line);
  double costliest = 0.0, wholeLine = 0.0;
  sweepTo(begin, c, [&](int ri, double cost) {
    costliest = max(costliest, cost);
    if (ri == begin) wholeLine = cost;
  });
  return line > 0 ? max(costliest, join_ + wholeLine) : costliest;
}

double TilingCost::costliestStart(int e) {
  const int line = index_->lineOf(e);
  if (firstLineAfter(e) == line) return 0.0;
  double costliest = 0.0;
  sweep(e, index_->lineEnd(line), [&](int, double cost) { costliest = max(costliest, cost); });
  // After the lines below, `gJ` stops at a line start.
  return line + 1 < index_->lineCount() ? costliest + join_ : costliest;
}

double TilingCost::stopSlack(int c, int aMin) {
  if (lineChain_.empty()) buildLineCovers();
  return linesAbove(c, aMin) + costliestStop(c);
}

double TilingCost::startSlack(int e, int zMax) {
  if (lineChain_.empty()) buildLineCovers();
  return linesBelow(e, false, zMax) + costliestStart(e);
}

KeepSlack TilingCost::keepSlack(int c, int e, int aMin, int zMax) {
  if (lineChain_.empty()) buildLineCovers();
  const BufferDeleteIndex& ix = *index_;
  const int top = ix.lineOf(c), after = firstLineAfter(e);
  // `dap` from a blank line takes the blank run with the text under it, so
  // blank lines leading into text are not a paragraph of their own.
  const int keptParagraphs = ix.paragraphOf(after - 1) - ix.paragraphOf(top) + 1 -
                             (ix.blankLine(top) && !ix.blankLine(after - 1));
  const double through = min(lineChain_[after - top], paragraphChain_[keptParagraphs]);
  const int line = ix.lineOf(e);
  const bool afterBlankLine = line >= 2 && e == ix.lineBegin(line) && ix.blankLine(line - 1) &&
                              c < ix.lineBegin(line - 1);
  return {linesAbove(c, aMin), linesBelow(e, afterBlankLine, zMax), through, costliestStop(c),
          costliestStart(e)};
}

double TilingCost::query(int begin, int end, Before before) {
  double cost = 0.0;
  sweep(begin, end, [&](int ri, double c) { if (ri == end) cost = c; }, before);
  return cost;
}

double TilingCost::changeQuery(int begin, int end, Before before) {
  double cost = INF;
  sweep(begin, end, before, [&](int ri) { return ri == begin ? 0.0 : INF; },
        [&](int ri, const Arrival&, const Arrival& change) { if (ri == end) cost = change.cost; });
  return cost;
}

vector<TilingChunk> TilingCost::cover(int begin, int end, Before before) {
  vector<Arrival> arrivals(end - begin + 1);
  sweep(begin, end, before, [&](int ri) { return ri == begin ? 0.0 : INF; },
        [&](int ri, const Arrival& a, const Arrival&) { arrivals[ri - begin] = a; });
  vector<TilingChunk> chunks;
  for (int pos = end; pos > begin;) {
    const Arrival& a = arrivals[pos - begin];
    const double base = a.from == begin ? 0.0 : arrivals[a.from - begin].cost;
    chunks.push_back({a.from, pos, a.kind, a.count, a.cost - base});
    pos = a.from;
  }
  reverse(chunks.begin(), chunks.end());
  return chunks;
}

SpanCommands TilingCost::commandsWithin(int begin, int end, Before before) {
  SpanCommands span{.begin = begin};
  span.first.reserve(end - begin + 1);
  // The cheapest command so far from the current position, per landing. A later
  // one that costs as much can never replace it in a sweep.
  for (int ri = begin; ri <= end; ri++) reach_[ri].from = change_[ri].from = -1;
  Cursors cur = cursorsAt(begin);
  for (int ri = begin; ri < end; ri++) {
    span.first.push_back(span.commands.size());
    advance(cur, ri);
    each(ri, cur, before, end, [&](int q, double cost, ChunkKind, int, bool hasChange) {
      const auto improves = [&](Arrival& best) {
        if (best.from == ri && best.cost <= cost) return false;
        best.from = ri;
        best.cost = cost;
        return true;
      };
      const bool reaches = improves(reach_[q]);
      const bool changes = hasChange && improves(change_[q]);
      if (reaches || changes) span.commands.push_back({cost, q, hasChange});
    });
  }
  span.first.push_back(span.commands.size());
  return span;
}

vector<TilingChunk> TilingCost::commandsFrom(int p, Before before) {
  vector<TilingChunk> commands;
  each(p, cursorsAt(p), before, index_->size(), [&](int q, double cost, ChunkKind kind, int k, bool) {
    commands.push_back({p, q, kind, k, cost});
  });
  return commands;
}

Typing::Typing(const FlatText& goal, const Config& config)
    : PS(goal.text.size() + 1, 0.0),
      entry(getEffort("i", config)), esc(getEffort("<Esc>", config)) {
  for (int rj = 0; rj < (int)goal.text.size(); rj++) {
    const auto keys = CHAR_TO_KEYS.find(goal.text[rj]);
    PS[rj + 1] = PS[rj];
    if (keys != CHAR_TO_KEYS.end()) PS[rj + 1] += RunningEffort(keys->second, config).getEffort();
  }
}

}  // namespace VimDiff
