module vf.Optimizer.DiffPlanner.SealMatchedRuns;

import std.compat;
import vf.Optimizer.DiffPlanner.MyersDiff;

using namespace std;

namespace VimDiff {

vector<Block> sealMatchedRuns(const FlatText& initial, const FlatText& goal, const Typing& typing,
                              TilingCost& del, TilingCost& move, const Lines& initialLines,
                              const Lines& goalLines) {
  const int N = (int)initial.text.size();
  const int M = (int)goal.text.size();

  struct Run {
    int begin, end, off;
    // Per depth into each edge: retyping that many chars, less moving over
    // them. Run chars are matched, so retyping is read off the goal prefix sums.
    vector<double> leftRetype, rightRetype;
    int coreBegin, coreEnd;
  };
  vector<Run> runs;
  int initialAt = 0, goalAt = 0;
  auto matchedRun = [&](int riEnd, int rjEnd, int slide) {
    const int begin = initialAt, end = riEnd - slide, off = rjEnd - riEnd;
    const int dmax = (end - begin) / 2;
    initialAt = riEnd;
    goalAt = rjEnd;
    if (begin == end) return;
    Run run{begin, end, off, {}, {}, begin, end};
    if (begin > 0 && dmax > 0) {
      run.leftRetype.assign(dmax + 1, 0.0);
      move.sweep(begin, begin + dmax, [&](int ri, double c) { run.leftRetype[ri - begin] = -c; });
      for (int d = 1; d <= dmax; d++) run.leftRetype[d] += typing.ins(begin + off, begin + off + d);
    }
    if (end < N && dmax > 0) {
      run.rightRetype.assign(dmax + 1, 0.0);
      move.sweepTo(end - dmax, end, [&](int ri, double c) { run.rightRetype[end - ri] = -c; });
      for (int d = 1; d <= dmax; d++) run.rightRetype[d] += typing.ins(end + off - d, end + off);
    }
    runs.push_back(std::move(run));
  };
  for (const DiffState& diff : MyersDiff::calculate(initialLines, goalLines)) {
    const int diffInitialBegin = initial.lineStarts[diff.beginPos.line] + diff.beginPos.col;
    const int diffGoalBegin = goalAt + (diffInitialBegin - initialAt);
    // The next run's diagonal also matches this far back, so the same edit can
    // sit that much earlier: the run really ends where the edit could start.
    const int a = diffInitialBegin + (int)diff.deletedText.size();
    const int b = diffGoalBegin + (int)diff.insertedText.size();
    int slide = 0;
    while (slide < diffInitialBegin - initialAt &&
           initial.text[a - 1 - slide] == goal.text[b - 1 - slide])
      slide++;
    matchedRun(diffInitialBegin, diffGoalBegin, slide);
    initialAt += (int)diff.deletedText.size();
    goalAt += (int)diff.insertedText.size();
  }
  matchedRun(N, M, 0);

  // Not monotone in d, so the whole half is scanned.
  const auto margin = [](const vector<double>& retype, double slack) {
    int deepest = 0;
    for (int d = 1; d < (int)retype.size(); d++)
      if (retype[d] <= slack) deepest = d;
    return deepest;
  };

  // Every run starts out sealed whole. A delete next to a run reaches no
  // further than the nearest sealed core on that side, which bounds its margins
  // and its gate. A core that shrinks or fails its gate widens its neighbours'
  // reach, so they are decided again from scratch. Cores only shrink and seals
  // only fail, so this ends.
  const int count = (int)runs.size();
  vector<int> above(count), below(count), recheck(count);
  for (int k = 0; k < count; k++) {
    above[k] = k - 1;
    below[k] = k + 1;
    recheck[k] = k;
  }
  vector<char> sealed(count, true);
  while (!recheck.empty()) {
    const int k = recheck.back();
    recheck.pop_back();
    if (!sealed[k]) continue;
    Run& run = runs[k];
    const int aMin = above[k] < 0 ? 0 : runs[above[k]].coreEnd;
    const int zMax = below[k] == count ? N : runs[below[k]].coreBegin;
    const int coreBegin = run.leftRetype.empty()
        ? run.begin : run.begin + margin(run.leftRetype, del.stopSlack(run.begin, aMin));
    const int coreEnd = run.rightRetype.empty()
        ? run.end : run.end - margin(run.rightRetype, del.startSlack(run.end, zMax));
    // The full entry+<Esc> round trip stays the worst case despite the change
    // merge: the text right of the core may be a pure insertion, which
    // nothing merges with.
    bool keeps = false;
    if (coreBegin < coreEnd) {
      const double slack = del.keepSlack(coreBegin, coreEnd, aMin, zMax).total();
      const auto keepsAtMoveCost = [&](double moveCost) {
        return typing.ins(coreBegin + run.off, coreEnd + run.off) >
               moveCost + REGION_PENALTY + typing.entry + typing.esc + slack;
      };
      // Pricing the move sweeps the whole core, so a free move is tried first.
      keeps = keepsAtMoveCost(0.0) && keepsAtMoveCost(move.query(coreBegin, coreEnd));
    }
    if (keeps && coreBegin == run.coreBegin && coreEnd == run.coreEnd) continue;
    if (keeps) {
      run.coreBegin = coreBegin;
      run.coreEnd = coreEnd;
    } else {
      sealed[k] = false;
      if (above[k] >= 0) below[above[k]] = below[k];
      if (below[k] < count) above[below[k]] = above[k];
    }
    if (above[k] >= 0) recheck.push_back(above[k]);
    if (below[k] < count) recheck.push_back(below[k]);
  }

  vector<Block> blocks;
  Block cur{0, 0, 0, 0};
  for (int k = 0; k < count; k++) {
    if (!sealed[k]) continue;
    const Run& run = runs[k];
    cur.aEnd = run.coreBegin;
    cur.bEnd = run.coreBegin + run.off;
    if (cur.n() > 0 || cur.m() > 0) blocks.push_back(cur);
    cur = Block{run.coreEnd, run.coreEnd, run.coreEnd + run.off, run.coreEnd + run.off};
  }
  cur.aEnd = N;
  cur.bEnd = M;
  if (cur.n() > 0 || cur.m() > 0) blocks.push_back(cur);
  return blocks;
}

}  // namespace VimDiff
