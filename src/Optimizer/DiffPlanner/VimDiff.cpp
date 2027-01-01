module vf.Optimizer.DiffPlanner.VimDiff;

import std.compat;
import vf.Optimizer.DiffPlanner.PlannerCosts;
import vf.Optimizer.DiffPlanner.SealMatchedRuns;

using namespace std;

namespace VimDiff {
namespace {

// Column-major (i contiguous) 2D storage in one allocation, matching the
// `for j { for i }` sweep order of the DP.
template<class T>
class Grid {
public:
  Grid(int rows, int cols) : rows_(rows), cells_((size_t)rows * cols) {}
  T& operator[](int i, int j) { return cells_[(size_t)j * rows_ + i]; }
  const T& operator[](int i, int j) const { return cells_[(size_t)j * rows_ + i]; }

private:
  int rows_;
  vector<T> cells_;
};

// ---- Stage 2: transition costs ---------------------------------------------

struct BlockCosts {
  int lead = 0, trail = 0;       // matched diagonal length at the block's start / end
  vector<vector<double>> move;   // [pi][len]: from pi across len matched chars
  vector<vector<double>> cross;  // [t][i]: from the previous block's (n-t, m-t) to (i,i)
  vector<double> typed, enter;  // per goal char
};

vector<BlockCosts> calculateTransitionCosts(const FlatText& initial, const FlatText& goal,
                                            const Typing& typing, const vector<Block>& blocks,
                                            TilingCost& move) {
  auto matches = [&](int ra, int rb) { return initial.text[ra] == goal.text[rb]; };

  vector<BlockCosts> all(blocks.size());
  for (int k = 0; k < (int)blocks.size(); k++) {
    const Block& b = blocks[k];
    BlockCosts& c = all[k];
    const int n = b.n(), m = b.m();
    while (c.lead < min(n, m) && matches(b.aBegin + c.lead, b.bBegin + c.lead)) c.lead++;
    while (c.trail < min(n, m) && matches(b.aEnd - 1 - c.trail, b.bEnd - 1 - c.trail)) c.trail++;

    // A move only crosses matched chars, so row pi ends at its longest matched run.
    vector<int> run(n + 1, 0), longest(n, 0);
    for (int j = m - 1; j >= 0; j--)
      for (int i = 0; i < n; i++) {
        run[i] = matches(b.aBegin + i, b.bBegin + j) ? run[i + 1] + 1 : 0;
        longest[i] = max(longest[i], run[i]);
      }
    c.move.resize(n);
    for (int pi = 0; pi < n; pi++) {
      c.move[pi].resize(longest[pi] + 1);
      move.sweep(b.aBegin + pi, b.aBegin + pi + longest[pi],
                 [&](int ri, double cost) { c.move[pi][ri - b.aBegin - pi] = cost; });
    }

    if (k > 0) {
      const Block& prev = blocks[k - 1];
      const int trail = all[k - 1].trail;
      c.cross.assign(trail + 1, vector<double>(c.lead + 1, 0.0));
      for (int t = 0; t <= trail; t++)
        move.sweep(prev.aEnd - t, b.aBegin + c.lead, [&](int ri, double cost) {
          if (ri >= b.aBegin) c.cross[t][ri - b.aBegin] = cost;
        });
    }

    c.typed.resize(m);
    c.enter.resize(m);
    for (int j = 0; j < m; j++) {
      c.typed[j] = typing.ins(b.bBegin + j, b.bBegin + j + 1);
      c.enter[j] = typing.entry + c.typed[j];
    }
  }
  return all;
}

// ---- Stage 3: the DP -------------------------------------------------------

// out[i, j]: normal mode, initial [0,i) consumed, goal [0,j) produced; in[i, j]:
// insert mode. Steps are the three families documented on `Step` in VimDiff.cppm.
struct Cand {
  double cost = INF;
  uint16_t pi = 0, pj = 0;  // predecessor cell; in the previous block for CROSS
  uint16_t moves = 0;       // MOVE/CROSS steps on the path
  Step step = LEADING;

  bool open() const { return step == DELETE || step == EXIT; }  // region in progress
};
static_assert(sizeof(Cand) == 16);

struct Tables {
  Grid<Cand> out, in;
  Tables(int n, int m) : out(n + 1, m + 1), in(n + 1, m + 1) {}
};

// Exact cost ties go to the plan with fewer regions.
bool better(double cost, int moves, const Cand& than) {
  return cost < than.cost || (cost == than.cost && moves < than.moves);
}

void relax(Cand& cell, double cost, int moves, Step step, int pi, int pj) {
  if (better(cost, moves, cell)) cell = {cost, (uint16_t)pi, (uint16_t)pj, (uint16_t)moves, step};
}

// One sweep down column j pushes every delete command from each out[pi, j]:
// a chain lands in out[i, j] and, when its last command has a `c` form, as a
// CHANGE in in[i, j+1]. `deletes` are those open after column j's goal text.
void relaxDeletes(Tables& t, const Block& b, const BlockCosts& costs, TilingCost& del,
                  const SpanCommands& deletes, int j) {
  del.sweep(
      deletes, [&](int ri) { return t.out[ri - b.aBegin, j].cost; },
      [&](int ri, const Arrival& a, const Arrival& change) {
        const int i = ri - b.aBegin;
        if (a.cost < INF) {
          const int pi = a.seed - b.aBegin;
          relax(t.out[i, j], a.cost, t.out[pi, j].moves, DELETE, pi, j);
        }
        if (j < b.m() && change.cost < INF) {
          const int pi = change.seed - b.aBegin;
          relax(t.in[i, j + 1], change.cost + costs.typed[j], t.out[pi, j].moves, CHANGE, pi, j);
        }
      });
}

vector<Tables> solveVimDiff(const vector<Block>& blocks, const vector<BlockCosts>& costs,
                            const FlatText& initial, const FlatText& goal, const Typing& typing,
                            TilingCost& del, const vector<Before>& before) {
  auto matches = [&](int ra, int rb) { return initial.text[ra] == goal.text[rb]; };
  vector<Tables> tables;
  for (int k = 0; k < (int)blocks.size(); k++) {
    const Block& b = blocks[k];
    const BlockCosts& c = costs[k];
    Tables t(b.n(), b.m());
    vector<pair<Before, SpanCommands>> deletesAfter;  // a handful of distinct keys
    const auto deletesFor = [&](Before key) -> const SpanCommands& {
      const auto known = ranges::find(deletesAfter, key, &pair<Before, SpanCommands>::first);
      if (known != deletesAfter.end()) return known->second;
      return deletesAfter.emplace_back(key, del.commandsWithin(b.aBegin, b.aEnd, key)).second;
    };
    for (int j = 0; j <= b.m(); j++) {
      for (int i = 0; i <= b.n(); i++) {
        Cand& in = t.in[i, j];
        Cand& out = t.out[i, j];
        if (j > 0) {
          const int pj = j - 1;
          relax(in, t.in[i, pj].cost + c.typed[pj], t.in[i, pj].moves, TYPE, i, pj);
          relax(in, t.out[i, pj].cost + c.enter[pj], t.out[i, pj].moves, ENTER, i, pj);
        }
        if (i == j && i <= c.lead) {
          if (k == 0) {
            relax(out, REGION_PENALTY, 0, LEADING, 0, 0);
          } else {
            const Tables& pt = tables[k - 1];
            const Block& pb = blocks[k - 1];
            for (int tr = 0; tr < (int)c.cross.size(); tr++) {
              const int pi = pb.n() - tr, pj = pb.m() - tr;
              const Cand& from = pt.out[pi, pj];
              relax(out, from.cost + c.cross[tr][i] + REGION_PENALTY, from.moves + 1, CROSS, pi, pj);
            }
          }
        }
        for (int pi = i - 1, pj = j - 1; pi >= 0 && pj >= 0 && matches(b.aBegin + pi, b.bBegin + pj);
             pi--, pj--) {
          const Cand& from = t.out[pi, pj];
          relax(out, from.cost + c.move[pi][i - pi] + REGION_PENALTY, from.moves + 1, MOVE, pi, pj);
        }
        relax(out, in.cost + typing.esc, in.moves, EXIT, i, j);
      }
      relaxDeletes(t, b, c, del, deletesFor(before[b.bBegin + j]), j);
    }
    tables.push_back(std::move(t));
  }
  return tables;
}

// ---- Stage 4: the plan -----------------------------------------------------

// One delete chain: initial [begin, end) removed once the goal holds [0, at).
struct DeleteSpan {
  int begin, end, at;
  bool change;  // its last command is the `c` form
};

struct Region {  // raw spans: initial [aBegin,aEnd) -> goal [bBegin,bEnd)
  int aBegin, aEnd, bBegin, bEnd;
  int entries = 0, exits = 0;  // entry keys and <Esc>s paid
  vector<DeleteSpan> deletes;
};

struct RawPlan {
  vector<Region> regions;
  double cost = 0.0;
};

struct Planned {
  FlatText initial, goal;
  Typing typing;
  BufferDeleteIndex index;
  TilingCost del, move;  // point at `index`
  vector<Before> before;  // per goal prefix
  vector<Block> blocks;
  vector<BlockCosts> costs;  // empty for the sealed fallback
  vector<Tables> tables;     // empty for the sealed fallback
  int endI = 0, endJ = 0;    // optimum cell in the last block
  bool sealedFallback = false;
  RawPlan plan;

  Planned(const Lines& initialLines, const Lines& goalLines, const Config& config,
          const CostOptions& o)
      : initial(initialLines), goal(goalLines), typing(goal, config),
        index(BufferNavIndex(initialLines), initial.text),
        del(index, o.moveDeleteScale, o.maxPrefixCount, TilingCost::Kind::Delete),
        move(index, o.moveDeleteScale, o.maxPrefixCount, TilingCost::Kind::Move),
        before(beforeEachPrefix(goal.text)) {}
  Planned(const Planned&) = delete;
};

// Typed effort plus each <Esc>, plus each entry key a deletion's change form
// did not absorb.
double insertCost(const Typing& typing, const Region& r) {
  return r.entries * typing.entry + r.exits * typing.esc + typing.ins(r.bBegin, r.bEnd);
}

double deleteCost(Planned& p, const Region& r) {
  double cost = 0.0;
  for (const DeleteSpan& d : r.deletes)
    cost += d.change ? p.del.changeQuery(d.begin, d.end, p.before[d.at])
                     : p.del.query(d.begin, d.end, p.before[d.at]);
  return cost;
}

bool predecessorIsIn(const Cand& c) { return c.step == TYPE || c.step == EXIT; }

const Cand& predecessor(const Tables& t, const Cand& c) {
  return predecessorIsIn(c) ? t.in[c.pi, c.pj] : t.out[c.pi, c.pj];
}

// A region spans from its first delete/type step to the next move (or the end).
// `visit(k, i, j, inTable)` sees every cell on the path, optimum first.
template<class Visit>
vector<Region> walk(const vector<Tables>& tables, const vector<Block>& blocks, int k, int i,
                    int j, Visit&& visit) {
  vector<Region> regions;
  const Cand* c = &tables[k].out[i, j];
  visit(k, i, j, false);
  int a = blocks[k].aBegin + i, b = blocks[k].bBegin + j;  // where `c` sits
  Region open{0, a, 0, b};
  while (c->step != LEADING) {
    const int pk = c->step == CROSS ? k - 1 : k;
    const Cand& pred = predecessor(tables[pk], *c);
    visit(pk, c->pi, c->pj, predecessorIsIn(*c));
    const int pa = blocks[pk].aBegin + c->pi, pb = blocks[pk].bBegin + c->pj;
    if (c->step == DELETE || c->step == CHANGE)
      open.deletes.push_back({pa, a, pb, c->step == CHANGE});
    open.entries += c->step == ENTER;
    open.exits += c->step == EXIT;
    if (c->step == MOVE || c->step == CROSS) {
      if (pred.open()) open = Region{0, pa, 0, pb};
    } else if ((c->step == DELETE || c->step == CHANGE || c->step == ENTER) && !pred.open()) {
      open.aBegin = pa;
      open.bBegin = pb;
      regions.push_back(open);
      open = Region{0, pa, 0, pb};
    }
    c = &pred;
    k = pk;
    a = pa;
    b = pb;
  }
  reverse(regions.begin(), regions.end());
  return regions;
}

// One region per block. Always a valid plan — blocks are exactly the spans
// between sealed identical runs — but never weighed against merging or
// splitting them, so it is only the over-budget fallback.
void sealedPartition(Planned& p) {
  p.sealedFallback = true;
  int prevEnd = -1;
  for (const Block& b : p.blocks) {
    Region r{b.aBegin, b.aEnd, b.bBegin, b.bEnd};
    const Before before = p.before[b.bBegin];
    r.exits = b.m() > 0;
    const bool change =
        b.n() > 0 && b.m() > 0 &&
        p.del.changeQuery(b.aBegin, b.aEnd, before) <=
            p.del.query(b.aBegin, b.aEnd, before) + p.typing.entry;
    r.entries = b.m() > 0 && !change;
    if (b.n() > 0) r.deletes.push_back({b.aBegin, b.aEnd, b.bBegin, change});
    p.plan.cost += deleteCost(p, r) + insertCost(p.typing, r) + REGION_PENALTY;
    if (prevEnd >= 0) p.plan.cost += p.move.query(prevEnd, r.aBegin);
    prevEnd = r.aEnd;
    p.plan.regions.push_back(r);
  }
}

// The optimum ends anywhere on the last block's trailing matched diagonal.
void dpPlan(Planned& p) {
  p.costs = calculateTransitionCosts(p.initial, p.goal, p.typing, p.blocks, p.move);
  p.tables = solveVimDiff(p.blocks, p.costs, p.initial, p.goal, p.typing, p.del, p.before);
  const int last = (int)p.blocks.size() - 1;
  const Block& b = p.blocks[last];
  const Tables& t = p.tables[last];
  int bestT = 0;
  for (int tr = 1; tr <= p.costs.back().trail; tr++) {
    const Cand& c = t.out[b.n() - tr, b.m() - tr];
    if (better(c.cost, c.moves, t.out[b.n() - bestT, b.m() - bestT])) bestT = tr;
  }
  p.endI = b.n() - bestT;
  p.endJ = b.m() - bestT;
  p.plan = {walk(p.tables, p.blocks, last, p.endI, p.endJ, [](int, int, int, bool) {}),
            t.out[p.endI, p.endJ].cost};
}

void plan(Planned& p, const Lines& initialLines, const Lines& goalLines,
          const CostOptions& options) {
  if (p.initial.text == p.goal.text) return;
  p.blocks = sealMatchedRuns(p.initial, p.goal, p.typing, p.del, p.move, initialLines, goalLines);
  long long cells = 0;
  bool tooWide = false;  // Cand::pi/pj
  for (const Block& b : p.blocks) {
    cells += (long long)(b.n() + 1) * (b.m() + 1);
    tooWide |= b.n() > numeric_limits<uint16_t>::max() || b.m() > numeric_limits<uint16_t>::max();
  }
  if (tooWide || cells > options.maxPlannerCells) sealedPartition(p);
  else dpPlan(p);
}

DiffState diffFromRegion(const Lines& initialLines, const Planned& p, const Region& r) {
  string deletedText = p.initial.text.substr(r.aBegin, r.aEnd - r.aBegin);
  string insertedText = p.goal.text.substr(r.bBegin, r.bEnd - r.bBegin);
  CursorPos begin = DiffText::flatIndexToPosition(r.aBegin, p.initial.text);
  CursorPos end = DiffText::advancePositionByText(begin, deletedText);
  return DiffState(begin, end, std::move(deletedText), std::move(insertedText),
                   TransformBoundary(initialLines, begin, end));
}

CostBreakdown breakdownOf(Planned& p, const Lines& initialLines) {
  CostBreakdown bd;
  int prevEnd = -1;
  for (const Region& r : p.plan.regions) {
    const double del = deleteCost(p, r);
    const double ins = insertCost(p.typing, r);
    const double mv = prevEnd < 0 ? 0.0 : p.move.query(prevEnd, r.aBegin);
    prevEnd = r.aEnd;
    bd.total += del + ins + mv + REGION_PENALTY;
    bd.regions.push_back(RegionBreakdown{diffFromRegion(initialLines, p, r), del, ins, mv});
  }
  return bd;
}

TraceCell traceCell(const Cand& c) { return {c.cost, c.step, c.pi, c.pj}; }

}  // namespace

Plan calculate(
    const Lines& initialLines,
    const Lines& goalLines,
    const Config& config,
    CostOptions options) {
  Planned p(initialLines, goalLines, config, options);
  plan(p, initialLines, goalLines, options);
  Plan result;
  result.cost = p.plan.cost;
  for (const Region& r : p.plan.regions) result.diffs.push_back(diffFromRegion(initialLines, p, r));
  return result;
}

CostBreakdown calculateBreakdown(
    const Lines& initialLines,
    const Lines& goalLines,
    const Config& config,
    CostOptions options) {
  Planned p(initialLines, goalLines, config, options);
  plan(p, initialLines, goalLines, options);
  return breakdownOf(p, initialLines);
}

Trace trace(
    const Lines& initialLines,
    const Lines& goalLines,
    const Config& config,
    CostOptions options) {
  Planned p(initialLines, goalLines, config, options);
  plan(p, initialLines, goalLines, options);
  Trace t;
  t.sealedFallback = p.sealedFallback;
  t.rawCells = (long long)(p.initial.text.size() + 1) * (p.goal.text.size() + 1);
  for (int k = 0; k < (int)p.blocks.size(); k++) {
    const Block& b = p.blocks[k];
    TraceBlock tb{b};
    const int n = b.n(), m = b.m();
    t.dpCells += (long long)(n + 1) * (m + 1);
    if (!p.sealedFallback) {
      tb.lead = p.costs[k].lead;
      tb.trail = p.costs[k].trail;
      tb.out.reserve((n + 1) * (m + 1));
      tb.in.reserve((n + 1) * (m + 1));
      for (int i = 0; i <= n; i++)
        for (int j = 0; j <= m; j++) {
          tb.out.push_back(traceCell(p.tables[k].out[i, j]));
          tb.in.push_back(traceCell(p.tables[k].in[i, j]));
        }
    }
    t.blocks.push_back(std::move(tb));
  }
  if (!p.sealedFallback && !p.blocks.empty()) {
    walk(p.tables, p.blocks, (int)p.blocks.size() - 1, p.endI, p.endJ,
         [&](int k, int i, int j, bool inTable) { t.path.push_back({k, i, j, inTable}); });
    reverse(t.path.begin(), t.path.end());
  }
  t.breakdown = breakdownOf(p, initialLines);
  return t;
}

}  // namespace VimDiff
