// tests/Debug/SealWalkthrough.cpp
//
// Scratch checks on the planner's pricing and the seal bound:
//   Commands   every delete and move the planner prices, replayed in Neovim
//   KeepSlack  keepSlack(c, e) against the exact extra cost of deleting around
//              every kept area of every example buffer
//   KeepSlackLimits  the same bound when deletes reach only from a to z, for
//              every a, z around every kept area of each example's first
//              VIMFY_LIMIT_CHARS characters
//   MarginSlackLimits  stopSlack(c, a) and startSlack(e, z) against the most a
//              delete from a, or up to z, saves by reaching past the edge
//   CoreGroups  one delete across any number of kept cores that lean on each
//              other's seals, against deleting around all of them
//              (VIMFY_GROUP_CHARS, VIMFY_GROUP_BUFFERS; VIMFY_GROUP_STARTS
//              limits where the delete starts, for longer buffers)
//   Example    blocks, gate numbers and plan for one (initial, goal) pair
//   Plans      plan cost, blocks and DP cells for many seeds of every benchmark
//              case, to diff across a change to the seals (VIMFY_PLAN_SEEDS)
//
// Run:
//   VIMFY_SEED_MODE=fixed ./build/tests/vimfy_debug --gtest_filter='SealWalkthrough.*'
// Optional: VIMFY_TRACE_INITIAL / VIMFY_TRACE_GOAL (literal "\n" for newlines),
// VIMFY_SLACK_ONLY (substring of an example name).

#include <gtest/gtest.h>

import std.compat;
import vf.Keyboard.Config;
import vf.Optimizer.DiffPlanner.DiffState;
import vf.Optimizer.DiffPlanner.PlannerCosts;
import vf.Optimizer.DiffPlanner.SealMatchedRuns;
import vf.Optimizer.DiffPlanner.VimDiff;
import vf.Types.Lines;
import vf.VimCore.CharMask;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OptimizerCaseCatalog;

using namespace std;
using namespace VimDiff;

namespace {

const char* DEFAULT_INITIAL =
    "int main() {\\n  int x = 0;\\n  for(int i = 0; i < 10; i++) {\\n    int a = bar(i);\\n"
    "    int b = baz(a);\\n    int c = qux(b);\\n    int d = quux(c);\\n    int e = corge(d);\\n"
    "    x += a + b + c + d + e;\\n  }\\n}";
const char* DEFAULT_GOAL =
    "int main() {\\n  int x = 0;\\n  int n = 10;\\n  for(int i = 0; i < n; i++) {\\n"
    "    int a = bar(i);\\n    int b = baz(a);\\n    int c = qux(b);\\n    int d = quux(c);\\n"
    "    int e = corge(d);\\n    x -= foo(a + b + c + d + e);\\n  }\\n}";

string unescapeNewlines(const string& s) {
  string result;
  for (size_t i = 0; i < s.size(); i++) {
    if (i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'n') {
      result += '\n';
      i++;
    } else {
      result += s[i];
    }
  }
  return result;
}

string shown(string_view s) {
  string flat;
  for (char c : s) flat += c == '\n' ? string("\\n") : string(1, c);
  return flat;
}

struct Costs {
  FlatText text;
  BufferDeleteIndex index;
  TilingCost del, move;

  Costs(const Lines& lines, const CostOptions& o)
      : text(lines), index(BufferNavIndex(lines), text.text),
        del(index, o.moveDeleteScale, o.maxPrefixCount, TilingCost::Kind::Delete),
        move(index, o.moveDeleteScale, o.maxPrefixCount, TilingCost::Kind::Move) {}
  Costs(const Costs&) = delete;
};

const char* DELETE_NAMES[] = {"x", "dw", "dW", "dd", "dap", "D", "de", "dE", "gJ", "dd", "dap"};
const char* MOVE_NAMES[] = {"l", "w", "W", "j", "}", "$", "e", "E", "", ""};

string keys(const TilingChunk& chunk, bool isMove) {
  const string count = chunk.count > 1 ? to_string(chunk.count) : "";
  if (isMove) return count + MOVE_NAMES[chunk.kind];
  return (chunk.kind >= CHUNK_LINES_BELOW ? "j" : "") + count + DELETE_NAMES[chunk.kind];
}

string spelled(TilingCost& del, int begin, int end, Before before) {
  string s;
  if (begin < end)
    for (const TilingChunk& chunk : del.cover(begin, end, before)) {
      if (!s.empty()) s += ' ';
      s += keys(chunk, false);
    }
  return s.empty() ? "(nothing)" : s;
}

// What is before the cursor once `kept` follows `before`.
Before afterKept(Before before, string_view kept) {
  bool lineBlank = !before.textOnLine;
  for (char c : kept) {
    if (c == '\n') {
      before = {true, lineBlank, false};
      lineBlank = true;
    } else {
      lineBlank &= VimCore::CharMask::isBlank(c);
      before = {false, false, false, !lineBlank};
    }
  }
  return before;
}

constexpr int BEFORE_COUNT = 5;
constexpr Before BEFORES[BEFORE_COUNT] = {{}, {true, false, false}, {true, true, false}, BUFFER_START,
                                          {false, false, false, true}};
const char* BEFORE_NAMES[BEFORE_COUNT] = {"after blanks", "line start", "paragraph start",
                                          "buffer start", "mid-line"};

int beforeIndex(Before before) {
  for (int k = 0; k < BEFORE_COUNT; k++)
    if (BEFORES[k] == before) return k;
  return 0;
}

struct SlackExample {
  string name;
  Lines initial;
};

vector<SlackExample> slackExamples() {
  vector<SlackExample> examples = {
      {"deck/aa b cc", Lines::unflatten("aa b cc")},
      {"deck/int main", Lines::unflatten(unescapeNewlines(DEFAULT_INITIAL))},
  };
  for (const CompositionCaseSpec& spec : compositionCaseCatalog())
    for (int seed = 0; seed < DEFAULT_SEED_COUNT; seed++)
      examples.push_back({spec.name + "/" + to_string(seed), buildCompositionSetup(spec, seed).initial});
  return examples;
}

// The most expensive way to delete around the kept [c, e): [a, c) and [e, z) against
// one delete of [a, z), with `before` in front of the cursor.
struct Needed {
  double cost = 0.0;
  double first = 0.0, second = 0.0, whole = 0.0;  // del [a,c), del [e,z), del [a,z)
  KeepSlack bound;
  int c = 0, e = 0, a = 0, z = 0, before = 0, after = 0;

  // shortfall() is exactly the sum of these three.
  double firstOver() const { return first - bound.above - bound.stop; }
  double secondOver() const { return second - bound.below - bound.start; }
  double wholeUnder() const { return min(bound.above + bound.below, bound.through) - whole; }
  double shortfall() const { return cost - bound.total(); }
};

struct ClassStats {
  long long count = 0;
  double sum = 0.0, worst = 0.0;
  Needed example;  // the narrowest delete with a shortfall of at least 1
  string exampleName;
  Lines exampleLines;
};

}  // namespace

// Each command the planner prices, typed in Neovim on the real buffer it
// assumes: the goal text so far, then the initial text from the cursor on.
TEST(SealWalkthrough, Commands) {
  NeovimOracle oracle;
  const CostOptions o{};
  const vector<string> buffers = {
      "one two  three\nfour, five.six\n\n  seven eight \n\nnine\nten eleven",
      "foo(bar, baz);\n  return x;\n}\n\n\nint y;",
      "a\n\n\nb c\n  \nd",
  };
  const vector<string> prefixes = {"", "zz\n\n", "zz\n  \n", "zz\n", "zz", "zz ", "  ", "zz\n  "};
  long long deletes = 0, deleteMismatches = 0, moves = 0, moveMismatches = 0;
  for (const string& raw : buffers) {
    const Lines lines = Lines::unflatten(raw);
    Costs costs(lines, o);
    const BufferDeleteIndex& ix = costs.index;
    const int N = (int)raw.size();
    for (const string& prefix : prefixes) {
      const Before before = beforeEachPrefix(prefix).back();
      for (int p = 0; p < N; p++) {
        const string real = prefix + raw.substr(p);
        const Lines realLines = Lines::unflatten(real);
        const int row = (int)count(prefix.begin(), prefix.end(), '\n');
        const int lineStart = (int)prefix.rfind('\n') + 1;
        const int width = (int)realLines[row].size();
        for (const TilingChunk& cmd : costs.del.commandsFrom(p, before)) {
          const int col = (int)prefix.size() - lineStart;
          const string typed = keys(cmd, false);
          const SimulationResult got = oracle.simulate(realLines, row, min(col, max(width - 1, 0)), typed);
          const string want = prefix + raw.substr(cmd.end);
          deletes++;
          if (got.lines.flatten() != Lines::unflatten(want).flatten()) {
            deleteMismatches++;
            if (deleteMismatches <= 40)
              printf("DELETE %-6s before \"%s\" on \"%s\"\n  planner \"%s\"\n  neovim  \"%s\"\n",
                     typed.c_str(), shown(prefix).c_str(), shown(raw.substr(p)).c_str(),
                     shown(want).c_str(), shown(got.lines.flatten()).c_str());
          }
        }
      }
    }
    for (int p = 0; p < N; p++) {
      const int line = ix.lineOf(p);
      if (p == ix.lineEnd(line) && p > ix.lineBegin(line)) continue;  // not a Normal-mode cursor
      for (const TilingChunk& cmd : costs.move.commandsFrom(p)) {
        const string typed = keys(cmd, true);
        const SimulationResult got = oracle.simulate(lines, line, p - ix.lineBegin(line), typed);
        const int landed = ix.lineBegin(got.row) + got.col;
        const bool appendSide = cmd.kind == CHUNK_WORD_END || cmd.kind == CHUNK_BIG_WORD_END ||
                                cmd.kind == CHUNK_LINE_END;
        const bool ok = landed == cmd.end || (appendSide && landed == cmd.end - 1) ||
                        (cmd.kind == CHUNK_LINE && got.row == ix.lineOf(cmd.end));
        moves++;
        if (!ok) {
          moveMismatches++;
          if (moveMismatches <= 40)
            printf("MOVE %-4s from %d in \"%s\": planner %d, neovim %d\n", typed.c_str(), p,
                   shown(raw).c_str(), cmd.end, landed);
        }
      }
    }
  }
  printf("deletes: %lld replayed, %lld differ from Neovim\n", deletes, deleteMismatches);
  printf("moves:   %lld replayed, %lld differ from Neovim\n", moves, moveMismatches);
  EXPECT_EQ(deleteMismatches, 0);
  EXPECT_EQ(moveMismatches, 0);
}

// For every kept area [c, e): the most that deleting [a, c) and [e, z) costs
// over deleting [a, z), over every a, z and every text before the cursor,
// against keepSlack(c, e). Each too-small case is attributed to the claims the
// bound makes: del [a,c) <= above + stop, del [e,z) <= below + start, and
// del [a,z) >= the `through` credit.
TEST(SealWalkthrough, KeepSlack) {
  const char* only = getenv("VIMFY_SLACK_ONLY");
  const CostOptions o{};
  long long pairs = 0, tooSmall = 0;
  double neededSum = 0.0, boundSum = 0.0;
  array<ClassStats, 8> classes;
  // Second-piece failures by what is before its cursor, whether it runs to the
  // buffer's end, and whether the lines below are covered more cheaply with dap.
  map<tuple<int, bool, bool>, pair<long long, double>> secondKinds;
  map<tuple<int, bool, bool>, pair<long long, double>> firstKinds;
  array<long long, 6> buckets{};
  // Where the bound's spare room sits, over every kept area: per piece, and by size.
  double firstSpare = 0.0, secondSpare = 0.0, creditSpare = 0.0, clampSpare = 0.0;
  double aboveSum = 0.0, belowSum = 0.0, throughSum = 0.0, stopSum = 0.0, startSum = 0.0;
  double firstSum = 0.0, secondSum = 0.0, wholeSum = 0.0;
  array<long long, 7> spareBuckets{};
  const double SPARE_BUCKETS[] = {1.0, 2.0, 5.0, 10.0, 15.0, 20.0};
  const double BUCKETS[] = {0.25, 0.5, 1.0, 2.0, 4.0};
  printf("%-22s %5s %9s %8s %8s %8s %9s\n", "example", "N", "kept", "avgNeed", "avgBound", "small",
         "shortfall");
  for (const SlackExample& example : slackExamples()) {
    if (only && example.name.find(only) == string::npos) continue;
    Costs costs(example.initial, o);
    const string& text = costs.text.text;
    const BufferDeleteIndex& ix = costs.index;
    const int N = (int)text.size(), W = N + 1, L = ix.lineCount();
    vector<double> ddChain(L + 1, 0.0);
    for (int n = 1; n <= L; n++) {
      ddChain[n] = INF;
      for (int k = 1; k <= min(n, o.maxPrefixCount); k++)
        ddChain[n] = min(ddChain[n], ddChain[n - k] + costs.del.chainCost(LINE, k));
    }
    array<vector<double>, BEFORE_COUNT> D;
    for (int k = 0; k < BEFORE_COUNT; k++) {
      D[k].assign((size_t)W * W, 0.0);
      for (int p = 0; p < N; p++)
        costs.del.sweep(p, N, [&](int q, double cost) { D[k][p * W + q] = cost; }, BEFORES[k]);
    }
    long long kept = 0, small = 0;
    double need = 0.0, bound = 0.0, shortfall = 0.0;
    vector<double> G(W);
    vector<int> argA(W);
    vector<Needed> needed(W);
    for (int c = 0; c < N; c++) {
      for (int e = c + 1; e <= N; e++) needed[e] = Needed{.c = c, .e = e};
      for (int k = 0; k < BEFORE_COUNT; k++) {
        const vector<double>& first = D[k];
        for (int z = c + 1; z <= N; z++) {
          G[z] = -INF;
          for (int a = 0; a <= c; a++) {
            const double v = first[a * W + c] - first[a * W + z];
            if (v > G[z]) {
              G[z] = v;
              argA[z] = a;
            }
          }
        }
        for (int e = c + 1; e <= N; e++) {
          const int after = beforeIndex(afterKept(BEFORES[k], string_view(text).substr(c, e - c)));
          const vector<double>& second = D[after];
          for (int z = e; z <= N; z++) {
            const double v = G[z] + second[e * W + z];
            if (v > needed[e].cost) {
              Needed& n = needed[e];
              n.cost = v;
              n.a = argA[z];
              n.z = z;
              n.before = k;
              n.after = after;
              n.first = first[n.a * W + c];
              n.second = second[e * W + z];
              n.whole = first[n.a * W + z];
            }
          }
        }
      }
      for (int e = c + 1; e <= N; e++) {
        Needed& n = needed[e];
        n.bound = costs.del.keepSlack(c, e, 0, N);
        kept++;
        need += n.cost;
        bound += n.bound.total();
        const double shortBy = n.shortfall();
        firstSpare -= n.firstOver();
        secondSpare -= n.secondOver();
        creditSpare += n.whole - n.bound.through;
        clampSpare += max(0.0, n.bound.through - n.bound.above - n.bound.below);
        aboveSum += n.bound.above;
        belowSum += n.bound.below;
        throughSum += n.bound.through;
        stopSum += n.bound.stop;
        startSum += n.bound.start;
        firstSum += n.first;
        secondSum += n.second;
        wholeSum += n.whole;
        int spare = 0;
        while (spare < 6 && -shortBy > SPARE_BUCKETS[spare]) spare++;
        spareBuckets[spare]++;
        if (shortBy <= 1e-9) continue;
        small++;
        shortfall = max(shortfall, shortBy);
        int bucket = 0;
        while (bucket < 5 && shortBy > BUCKETS[bucket]) bucket++;
        buckets[bucket]++;
        const int mask = (n.firstOver() > 1e-9) | (n.secondOver() > 1e-9) << 1 |
                         (n.wholeUnder() > 1e-9) << 2;
        ClassStats& cls = classes[mask];
        cls.count++;
        cls.sum += shortBy;
        cls.worst = max(cls.worst, shortBy);
        const bool better = cls.exampleName.empty() ||
                            ((shortBy >= 1.0) > (cls.example.shortfall() >= 1.0)) ||
                            ((shortBy >= 1.0) == (cls.example.shortfall() >= 1.0) &&
                             n.z - n.a < cls.example.z - cls.example.a);
        if (better) {
          cls.example = n;
          cls.exampleName = example.name;
          cls.exampleLines = example.initial;
        }
        if (n.secondOver() > 1e-9) {
          const int from = ix.lineOf(e) + 1;
          auto& kind = secondKinds[{n.after, n.z == N, n.bound.below < ddChain[max(0, L - from)] - 1e-9}];
          kind.first++;
          kind.second += n.secondOver();
        }
        if (n.firstOver() > 1e-9) {
          auto& kind = firstKinds[{n.before, n.a == 0, n.bound.above < ddChain[ix.lineOf(c)] - 1e-9}];
          kind.first++;
          kind.second += n.firstOver();
        }
      }
    }
    printf("%-22s %5d %9lld %8.2f %8.2f %8lld %9.2f\n", example.name.c_str(), N, kept, need / kept,
           bound / kept, small, shortfall);
    pairs += kept;
    tooSmall += small;
    neededSum += need;
    boundSum += bound;
  }
  printf("total: %lld kept areas, average needed %.2f, average bound %.2f, bound too small for %lld\n",
         pairs, neededSum / pairs, boundSum / pairs, tooSmall);

  printf("\nspare room (bound - needed):  <=1 %lld   <=2 %lld   <=5 %lld   <=10 %lld   <=15 %lld   <=20 %lld   >20 %lld\n",
         spareBuckets[0], spareBuckets[1], spareBuckets[2], spareBuckets[3], spareBuckets[4],
         spareBuckets[5], spareBuckets[6]);
  printf("average terms:   above %.2f  below %.2f  through %.2f  stop %.2f  start %.2f\n",
         aboveSum / pairs, belowSum / pairs, throughSum / pairs, stopSum / pairs, startSum / pairs);
  printf("average pieces:  [a,c) %.2f  [e,z) %.2f  [a,z) %.2f\n", firstSum / pairs,
         secondSum / pairs, wholeSum / pairs);
  printf("average spare:   above+stop over [a,c) %.2f   below+start over [e,z) %.2f   [a,z) over through %.2f   floor at 0 %.2f\n",
         firstSpare / pairs, secondSpare / pairs, creditSpare / pairs, clampSpare / pairs);
  printf("\nshortfall size:  <=0.25 %lld   <=0.5 %lld   <=1 %lld   <=2 %lld   <=4 %lld   >4 %lld\n",
         buckets[0], buckets[1], buckets[2], buckets[3], buckets[4], buckets[5]);

  printf("\nwhich claim fails (a case can fail several):\n");
  printf("  %-44s %9s %9s %7s\n", "", "cases", "avg short", "worst");
  for (int mask = 1; mask < 8; mask++) {
    const ClassStats& cls = classes[mask];
    if (cls.count == 0) continue;
    string label;
    if (mask & 1) label += "[a,c) > above+stop  ";
    if (mask & 2) label += "[e,z) > below+start  ";
    if (mask & 4) label += "[a,z) < through";
    printf("  %-44s %9lld %9.2f %7.2f\n", label.c_str(), cls.count, cls.sum / cls.count, cls.worst);
  }
  if (classes[0].count)
    printf("  %-44s %9lld %9.2f %7.2f\n", "(no single claim fails)", classes[0].count,
           classes[0].sum / classes[0].count, classes[0].worst);

  const auto showKinds = [&](const char* title, const char* edge, const auto& kinds) {
    printf("\n%s\n  %-16s %-14s %-12s %9s %9s\n", title, "before cursor", edge, "cover has dap", "cases",
           "avg over");
    for (const auto& [key, stat] : kinds)
      printf("  %-16s %-14s %-12s %9lld %9.2f\n", BEFORE_NAMES[get<0>(key)], get<1>(key) ? "yes" : "no",
             get<2>(key) ? "yes" : "no", stat.first, stat.second / stat.first);
  };
  showKinds("[e,z) more expensive than below + start, by:", "z at buffer end", secondKinds);
  showKinds("[a,c) more expensive than above + stop, by:", "a at buffer start", firstKinds);

  for (int mask = 0; mask < 8; mask++) {
    const ClassStats& cls = classes[mask];
    if (cls.count == 0) continue;
    const Needed& n = cls.example;
    Costs costs(cls.exampleLines, o);
    const string_view text(costs.text.text);
    const Before before = BEFORES[n.before], after = BEFORES[n.after];
    printf("\n--- example, class %d: %s, short by %.2f\n", mask, cls.exampleName.c_str(), n.shortfall());
    printf("  buffer:\n    \"%s\"\n", shown(text).c_str());
    printf("  needed %.2f = [a,c) %.2f + [e,z) %.2f - [a,z) %.2f\n", n.cost, n.first, n.second, n.whole);
    printf("  bound  %.2f = max(0, above %.2f + below %.2f - through %.2f) + stop %.2f + start %.2f\n",
           n.bound.total(), n.bound.above, n.bound.below, n.bound.through, n.bound.stop, n.bound.start);
    printf("  over:  [a,c) %+.2f   [e,z) %+.2f   through credit %+.2f\n", n.firstOver(), n.secondOver(),
           n.wholeUnder());
    printf("  one delete   [%d,%d) %.2f  %s  (%s)\n", n.a, n.z, n.whole,
           spelled(costs.del, n.a, n.z, before).c_str(), BEFORE_NAMES[n.before]);
    printf("  before kept  [%d,%d) %.2f  %s\n    \"%s\"\n", n.a, n.c, n.first,
           spelled(costs.del, n.a, n.c, before).c_str(), shown(text.substr(n.a, n.c - n.a)).c_str());
    printf("  kept         [%d,%d)\n    \"%s\"\n", n.c, n.e, shown(text.substr(n.c, n.e - n.c)).c_str());
    printf("  after kept   [%d,%d) %.2f  %s  (%s)\n    \"%s\"\n", n.e, n.z, n.second,
           spelled(costs.del, n.e, n.z, after).c_str(), BEFORE_NAMES[n.after],
           shown(text.substr(n.e, n.z - n.e)).c_str());
  }
}

// One kept area [VIMFY_KEPT_BEGIN, VIMFY_KEPT_END) of VIMFY_TRACE_INITIAL: the
// most expensive way to delete around it, against keepSlack.
TEST(SealWalkthrough, KeptArea) {
  const char* initEnv = getenv("VIMFY_TRACE_INITIAL");
  const char* beginEnv = getenv("VIMFY_KEPT_BEGIN");
  const char* endEnv = getenv("VIMFY_KEPT_END");
  ASSERT_TRUE(initEnv && beginEnv && endEnv);
  const Lines lines = Lines::unflatten(unescapeNewlines(initEnv));
  const CostOptions o{};
  Costs costs(lines, o);
  const string_view text(costs.text.text);
  const int N = (int)text.size(), c = atoi(beginEnv), e = atoi(endEnv);
  Needed n{.c = c, .e = e};
  n.cost = -INF;
  for (int k = 0; k < BEFORE_COUNT; k++) {
    const int after = beforeIndex(afterKept(BEFORES[k], text.substr(c, e - c)));
    for (int a = 0; a <= c; a++)
      for (int z = e; z <= N; z++) {
        const double first = costs.del.query(a, c, BEFORES[k]);
        const double second = costs.del.query(e, z, BEFORES[after]);
        const double whole = costs.del.query(a, z, BEFORES[k]);
        if (first + second - whole > n.cost)
          n = Needed{first + second - whole, first, second, whole, {}, c, e, a, z, k, after};
      }
  }
  n.bound = costs.del.keepSlack(c, e, 0, N);
  const Before before = BEFORES[n.before], after = BEFORES[n.after];
  printf("N %d, kept [%d,%d) \"%s\"\n", N, c, e, shown(text.substr(c, e - c)).c_str());
  printf("needed %.2f = [a,c) %.2f + [e,z) %.2f - [a,z) %.2f\n", n.cost, n.first, n.second, n.whole);
  printf("bound  %.2f = max(0, above %.2f + below %.2f - through %.2f) + stop %.2f + start %.2f\n",
         n.bound.total(), n.bound.above, n.bound.below, n.bound.through, n.bound.stop, n.bound.start);
  printf("one delete   [%d,%d) %.2f  %s  (%s)\n", n.a, n.z, n.whole,
         spelled(costs.del, n.a, n.z, before).c_str(), BEFORE_NAMES[n.before]);
  printf("before kept  [%d,%d) %.2f  %s\n", n.a, n.c, n.first, spelled(costs.del, n.a, n.c, before).c_str());
  printf("after kept   [%d,%d) %.2f  %s  (%s)\n", n.e, n.z, n.second,
         spelled(costs.del, n.e, n.z, after).c_str(), BEFORE_NAMES[n.after]);
  for (int k = 0; k < BEFORE_COUNT; k++)
    printf("lines below as one delete, %s: %.2f  %s\n", BEFORE_NAMES[k],
           costs.del.query(min(e + 1, N), N, BEFORES[k]),
           spelled(costs.del, min(e + 1, N), N, BEFORES[k]).c_str());
}

TEST(SealWalkthrough, Example) {
  const char* initEnv = getenv("VIMFY_TRACE_INITIAL");
  const char* goalEnv = getenv("VIMFY_TRACE_GOAL");
  const Lines initialLines = Lines::unflatten(unescapeNewlines(initEnv ? initEnv : DEFAULT_INITIAL));
  const Lines goalLines = Lines::unflatten(unescapeNewlines(goalEnv ? goalEnv : DEFAULT_GOAL));
  const Config config = Config::uniform();
  const CostOptions o{};

  Costs costs(initialLines, o);
  const FlatText goal(goalLines);
  const Typing typing(goal, config);
  const string_view text(costs.text.text);
  const vector<Block> blocks =
      sealMatchedRuns(costs.text, goal, typing, costs.del, costs.move, initialLines, goalLines);
  printf("blocks (%zu):\n", blocks.size());
  for (size_t k = 0; k < blocks.size(); k++) {
    const Block& b = blocks[k];
    printf("  initial [%d,%d) -> goal [%d,%d)\n", b.aBegin, b.aEnd, b.bBegin, b.bEnd);
    if (k + 1 == blocks.size()) break;
    const int c = b.aEnd, e = blocks[k + 1].aBegin, off = b.bEnd - b.aEnd;
    printf("  sealed [%d,%d) \"%s\"\n", c, e, shown(text.substr(c, e - c)).c_str());
    printf("    type %.2f > move %.2f + region %.2f + entry %.2f + esc %.2f + keepSlack %.2f\n",
           typing.ins(c + off, e + off), costs.move.query(c, e), REGION_PENALTY, typing.entry,
           typing.esc, costs.del.keepSlack(c, e, b.aBegin, blocks[k + 1].aEnd).total());
  }

  const CostBreakdown bd = calculateBreakdown(initialLines, goalLines, config, o);
  printf("plan: cost %.4f, %zu region(s)\n", bd.total, bd.regions.size());
  for (const RegionBreakdown& r : bd.regions)
    printf("  (%d,%d) delete \"%s\" insert \"%s\"  move %.2f delete %.2f insert %.2f\n",
           r.diff.beginPos.line, r.diff.beginPos.col, shown(r.diff.deletedText).c_str(),
           shown(r.diff.insertedText).c_str(), r.move, r.del, r.ins);
}

TEST(SealWalkthrough, Plans) {
  const char* seedsEnv = getenv("VIMFY_PLAN_SEEDS");
  const int seeds = seedsEnv ? atoi(seedsEnv) : 40;
  const Config config = Config::uniform();
  long long plans = 0, blocks = 0, dpCells = 0, rawCells = 0, fallbacks = 0;
  double cost = 0.0;
  for (const CompositionCaseSpec& spec : compositionCaseCatalog())
    for (int seed = 0; seed < seeds; seed++) {
      const CompositionSetup setup = buildCompositionSetup(spec, seed);
      const Trace t = trace(setup.initial, setup.goal, config, CostOptions{});
      printf("%-18s %3d blocks %3zu cells %10lld cost %.6f\n", spec.name.c_str(), seed,
             t.blocks.size(), t.dpCells, t.breakdown.total);
      plans++;
      blocks += (long long)t.blocks.size();
      dpCells += t.dpCells;
      rawCells += t.rawCells;
      fallbacks += t.sealedFallback;
      cost += t.breakdown.total;
    }
  printf("total: %lld plans, %lld blocks, %lld dp cells of %lld raw, %lld fallbacks, cost sum %.6f\n",
         plans, blocks, dpCells, rawCells, fallbacks, cost);
}

TEST(SealWalkthrough, KeepSlackLimits) {
  const char* charsEnv = getenv("VIMFY_LIMIT_CHARS");
  const int chars = charsEnv ? atoi(charsEnv) : 200;
  const CostOptions o{};
  long long checked = 0, tooSmall = 0;
  array<long long, BEFORE_COUNT> tooSmallBefore{};
  double neededSum = 0.0, boundSum = 0.0, worst = 0.0;
  string worstCase;
  for (const SlackExample& example : slackExamples()) {
    const string head = example.initial.flatten().substr(0, chars);
    Costs costs(Lines::unflatten(head), o);
    const string& text = costs.text.text;
    const BufferDeleteIndex& ix = costs.index;
    const int N = (int)text.size(), W = N + 1;
    array<vector<double>, BEFORE_COUNT> D;
    for (int k = 0; k < BEFORE_COUNT; k++) {
      D[k].assign((size_t)W * W, 0.0);
      for (int p = 0; p < N; p++)
        costs.del.sweep(p, N, [&](int q, double cost) { D[k][p * W + q] = cost; }, BEFORES[k]);
    }
    // above depends on (c, a); below on (e, z) and on whether a kept blank line ends at e.
    vector<double> above((size_t)W * W, 0.0);
    array<vector<double>, 2> below;
    for (vector<double>& b : below) b.assign((size_t)W * W, 0.0);
    for (int c = 0; c < N; c++)
      for (int a = 0; a <= c; a++) above[c * W + a] = costs.del.keepSlack(c, c + 1, a, N).above;
    for (int e = 1; e <= N; e++)
      for (int z = e; z <= N; z++) {
        below[0][e * W + z] = costs.del.keepSlack(e - 1, e, 0, z).below;
        below[1][e * W + z] = costs.del.keepSlack(0, e, 0, z).below;
      }
    long long small = 0;
    for (int c = 0; c < N; c++)
      for (int e = c + 1; e <= N; e++) {
        const KeepSlack whole = costs.del.keepSlack(c, e, 0, N);
        const int line = ix.lineOf(e);
        const bool afterBlankLine = line >= 2 && e == ix.lineBegin(line) && ix.blankLine(line - 1) &&
                                    c < ix.lineBegin(line - 1);
        const vector<double>& belowE = below[afterBlankLine];
        for (int k = 0; k < BEFORE_COUNT; k++) {
          const int after = beforeIndex(afterKept(BEFORES[k], string_view(text).substr(c, e - c)));
          const vector<double>& first = D[k];
          const vector<double>& second = D[after];
          for (int a = 0; a <= c; a++)
            for (int z = e; z <= N; z++) {
              const double needed = first[a * W + c] + second[e * W + z] - first[a * W + z];
              const double bound =
                  max(0.0, above[c * W + a] + belowE[e * W + z] - whole.through) + whole.stop +
                  whole.start;
              checked++;
              neededSum += needed;
              boundSum += bound;
              if (needed - bound <= 1e-9) continue;
              tooSmall++;
              small++;
              tooSmallBefore[k]++;
              if (needed - bound > worst) {
                worst = needed - bound;
                worstCase = format(
                    "{}: keep [{},{}) delete [{},{}) {}: needed {:.2f} = {:.2f} + {:.2f} - {:.2f}, "
                    "bound {:.2f} = max(0, {:.2f} + {:.2f} - {:.2f}) + {:.2f} + {:.2f}\n  \"{}\"",
                    example.name, c, e, a, z, BEFORE_NAMES[k], needed, first[a * W + c],
                    second[e * W + z], first[a * W + z], bound, above[c * W + a], belowE[e * W + z],
                    whole.through, whole.stop, whole.start, shown(text));
              }
            }
        }
      }
    printf("%-22s N %4d too small %lld\n", example.name.c_str(), N, small);
  }
  printf("total: %lld checked, average needed %.2f, average bound %.2f, too small %lld, worst %.2f\n",
         checked, neededSum / checked, boundSum / checked, tooSmall, worst);
  for (int k = 0; k < BEFORE_COUNT; k++)
    printf("  too small with %s before the cursor: %lld\n", BEFORE_NAMES[k], tooSmallBefore[k]);
  if (tooSmall) printf("worst: %s\n", worstCase.c_str());
}

TEST(SealWalkthrough, MarginSlackLimits) {
  const char* charsEnv = getenv("VIMFY_LIMIT_CHARS");
  const int chars = charsEnv ? atoi(charsEnv) : 300;
  const CostOptions o{};
  long long stops = 0, stopsSmall = 0, starts = 0, startsSmall = 0;
  double stopWorst = 0.0, startWorst = 0.0, stopNeed = 0.0, stopBound = 0.0, startNeed = 0.0,
         startBound = 0.0;
  string stopCase, startCase;
  for (const SlackExample& example : slackExamples()) {
    const string head = example.initial.flatten().substr(0, chars);
    Costs costs(Lines::unflatten(head), o);
    const string& text = costs.text.text;
    const int N = (int)text.size(), W = N + 1;
    array<vector<double>, BEFORE_COUNT> D;
    for (int k = 0; k < BEFORE_COUNT; k++) {
      D[k].assign((size_t)W * W, 0.0);
      for (int p = 0; p < N; p++)
        costs.del.sweep(p, N, [&](int q, double cost) { D[k][p * W + q] = cost; }, BEFORES[k]);
    }
    // A delete [a, c) against the same delete reaching on to z.
    for (int c = 1; c < N; c++)
      for (int a = 0; a <= c; a++) {
        const double bound = costs.del.stopSlack(c, a);
        for (int k = 0; k < BEFORE_COUNT; k++)
          for (int z = c + 1; z <= N; z++) {
            const double needed = D[k][a * W + c] - D[k][a * W + z];
            stops++;
            stopNeed += max(0.0, needed);
            stopBound += bound;
            if (needed - bound <= 1e-9) continue;
            stopsSmall++;
            if (needed - bound > stopWorst) {
              stopWorst = needed - bound;
              stopCase = format("{}: [{},{}) {:.2f} against [{},{}) {:.2f}, {}, bound {:.2f}\n  \"{}\"",
                                example.name, a, c, D[k][a * W + c], a, z, D[k][a * W + z],
                                BEFORE_NAMES[k], bound, shown(text));
            }
          }
      }
    // A delete [e, z) against the same delete starting back at a.
    for (int e = 1; e < N; e++)
      for (int z = e; z <= N; z++) {
        const double bound = costs.del.startSlack(e, z);
        for (int k = 0; k < BEFORE_COUNT; k++)
          for (int a = 0; a < e; a++) {
            const int after = beforeIndex(afterKept(BEFORES[k], string_view(text).substr(a, e - a)));
            const double needed = D[after][e * W + z] - D[k][a * W + z];
            starts++;
            startNeed += max(0.0, needed);
            startBound += bound;
            if (needed - bound <= 1e-9) continue;
            startsSmall++;
            if (needed - bound > startWorst) {
              startWorst = needed - bound;
              startCase = format("{}: [{},{}) {:.2f} against [{},{}) {:.2f}, {}, bound {:.2f}\n  \"{}\"",
                                 example.name, e, z, D[after][e * W + z], a, z, D[k][a * W + z],
                                 BEFORE_NAMES[k], bound, shown(text));
            }
          }
      }
  }
  printf("stop:  %lld checked, average needed %.2f, average bound %.2f, too small %lld, worst %.2f\n",
         stops, stopNeed / stops, stopBound / stops, stopsSmall, stopWorst);
  if (stopsSmall) printf("  %s\n", stopCase.c_str());
  printf("start: %lld checked, average needed %.2f, average bound %.2f, too small %lld, worst %.2f\n",
         starts, startNeed / starts, startBound / starts, startsSmall, startWorst);
  if (startsSmall) printf("  %s\n", startCase.c_str());
}

namespace {

// The worst case over every delete [a, z), every text before it, and every
// chain of cores inside it, where each core's limits are its neighbours in the
// chain. The delete may also start inside a run's right margin side or stop
// inside a run's left one.
struct GroupResult {
  double worst = -INF;
  long long over = 0;
  string example;
};
// By how many whole cores the delete crosses: none, one, two or more.
constexpr int CROSSED = 3;
using GroupResults = array<GroupResult, CROSSED>;

// `gated`: only cores that pass their gate, at what keeping them really saves.
// Otherwise every core, at its slack.
GroupResults worstGroup(Costs& costs, const Typing& typing, bool gated, int starts) {
  const string& text = costs.text.text;
  const BufferDeleteIndex& ix = costs.index;
  const int N = (int)text.size(), W = N + 1;
  array<vector<double>, BEFORE_COUNT> D;
  array<vector<int>, BEFORE_COUNT> after;
  for (int k = 0; k < BEFORE_COUNT; k++) {
    D[k].assign(W * W, 0.0);
    after[k].assign(W * W, 0);
    for (int p = 0; p < N; p++) {
      costs.del.sweep(p, N, [&](int q, double cost) { D[k][p * W + q] = cost; }, BEFORES[k]);
      for (int e = p + 1; e <= N; e++)
        after[k][p * W + e] = beforeIndex(afterKept(BEFORES[k], string_view(text).substr(p, e - p)));
    }
  }
  vector<double> above(W * W, 0.0), stopAt(W * W, 0.0), startAt(W * W, 0.0), move(W * W, 0.0);
  vector<KeepSlack> whole(W * W);
  array<vector<double>, 2> below;
  for (vector<double>& b : below) b.assign(W * W, 0.0);
  for (int c = 0; c < N; c++) {
    costs.move.sweep(c, N, [&](int q, double cost) { move[c * W + q] = cost; });
    for (int a = 0; a <= c; a++) {
      above[c * W + a] = costs.del.keepSlack(c, c + 1, a, N).above;
      stopAt[c * W + a] = costs.del.stopSlack(c, a);
    }
    for (int e = c + 1; e <= N; e++) whole[c * W + e] = costs.del.keepSlack(c, e, 0, N);
  }
  for (int e = 1; e <= N; e++)
    for (int z = e; z <= N; z++) {
      below[0][e * W + z] = costs.del.keepSlack(e - 1, e, 0, z).below;
      below[1][e * W + z] = costs.del.keepSlack(0, e, 0, z).below;
      startAt[e * W + z] = costs.del.startSlack(e, z);
    }

  // best[k][ep * W + c]: kept so far up to ep, deleted [ep, c), text k before
  // the cursor there; the pieces' cost less what keeping has saved.
  struct State {
    double value = -INF;
    int k = -1, ep = -1, c = -1, crossed = 0;  // the state before the last core
  };
  GroupResults results;
  array<array<vector<State>, BEFORE_COUNT>, CROSSED> best;
  for (int a = 0; a < min(starts, N); a++)
    for (int k0 = 0; k0 < BEFORE_COUNT; k0++) {
      for (auto& layer : best)
        for (vector<State>& b : layer) b.assign(W * W, {});
      for (int c = a; c <= N; c++) best[0][k0][a * W + c].value = D[k0][a * W + c];
      // Starting inside a run that ends at e.
      for (int e = a + 1; e < N; e++) {
        const int k = after[k0][a * W + e];
        for (int c = e; c <= N; c++) {
          const double saved = typing.ins(a, e) - move[a * W + e];
          if (gated && saved <= startAt[e * W + c]) continue;
          const double value = D[k][e * W + c] - (gated ? saved : startAt[e * W + c]);
          State& to = best[0][k][e * W + c];
          if (value > to.value) to = {value, k0, a, a, 0};
        }
      }
      auto finish = [&](int m, int k, int ep, int c, int z, double value) {
        GroupResult& result = results[m];
        const double over = value - D[k0][a * W + z];
        if (over > 1e-9) result.over++;
        if (over <= result.worst) return;
        result.worst = over;
        string chain;
        for (int bm = m, bk = k, be = ep, bc = c;;) {
          const State& s = best[bm][bk][be * W + bc];
          chain = format(" delete [{},{}) {:.2f}", be, bc, D[bk][be * W + bc]) + chain;
          if (s.k < 0) break;
          chain = format(" keep [{},{})", s.c, be) + chain;
          if (s.ep == s.c && s.c == a && bm == 0) break;
          bm = s.crossed;
          bk = s.k;
          be = s.ep;
          bc = s.c;
        }
        if (z > c) chain += format(" keep [{},{})", c, z);
        result.example = format("one delete [{},{}) {:.2f} {};{} \"{}\"", a, z, D[k0][a * W + z],
                                BEFORE_NAMES[k0], chain, shown(text));
      };
      for (int c = a; c <= N; c++)
        for (int ep = a; ep <= c; ep++)
          for (int m = 0; m < CROSSED; m++)
            for (int k = 0; k < BEFORE_COUNT; k++) {
              const State from = best[m][k][ep * W + c];
              if (from.value == -INF) continue;
              if (from.k >= 0) finish(m, k, ep, c, c, from.value);
              // Stopping inside the run that starts at c.
              for (int z = c + 1; z <= N && c > a; z++) {
                const double saved = typing.ins(c, z) - move[c * W + z];
                if (gated && saved <= stopAt[c * W + ep]) continue;
                finish(m, k, ep, c, z, from.value - (gated ? saved : stopAt[c * W + ep]));
              }
              for (int e = c + 1; e <= N; e++) {
                const KeepSlack& ks = whole[c * W + e];
                const int line = ix.lineOf(e);
                const bool afterBlankLine = line >= 2 && e == ix.lineBegin(line) &&
                                            ix.blankLine(line - 1) && c < ix.lineBegin(line - 1);
                const double saved = typing.ins(c, e) - move[c * W + e] - REGION_PENALTY -
                                     typing.entry - typing.esc;
                const int k2 = after[k][c * W + e];
                for (int c2 = e; c2 <= N; c2++) {
                  const double slack =
                      max(0.0, above[c * W + ep] + below[afterBlankLine][e * W + c2] - ks.through) +
                      ks.stop + ks.start;
                  if (gated && saved <= slack) continue;
                  const double value = from.value - (gated ? saved : slack) + D[k2][e * W + c2];
                  State& to = best[min(m + 1, CROSSED - 1)][k2][e * W + c2];
                  if (value > to.value) to = {value, k, ep, c, m};
                }
              }
            }
    }
  return results;
}

}  // namespace

TEST(SealWalkthrough, CoreGroups) {
  const char* charsEnv = getenv("VIMFY_GROUP_CHARS");
  const char* buffersEnv = getenv("VIMFY_GROUP_BUFFERS");
  const int chars = charsEnv ? atoi(charsEnv) : 40;
  const int buffers = buffersEnv ? atoi(buffersEnv) : 60;
  // Short lines and many paragraphs fit several multi-line cores in few chars.
  const string alphabets[] = {"a\n", "aaa\n", "aaaaaa\n", "a \n", "ab. \n\n"};
  const char* startsEnv = getenv("VIMFY_GROUP_STARTS");
  const int starts = startsEnv ? atoi(startsEnv) : chars;
  const char* configEnv = getenv("VIMFY_GROUP_CONFIG");
  const Config config =
      configEnv && string(configEnv) == "qwerty" ? Config::qwerty() : Config::uniform();
  const CostOptions o{};
  mt19937 rng(20261231);
  for (const bool gated : {false, true})
    for (const string& alphabet : alphabets) {
      GroupResults worst;
      for (int n = 0; n < buffers; n++) {
        string text;
        for (int i = 0; i < chars; i++) text += alphabet[rng() % alphabet.size()];
        const Lines lines = Lines::unflatten(text);
        Costs costs(lines, o);
        const Typing typing(costs.text, config);
        const GroupResults r = worstGroup(costs, typing, gated, starts);
        for (int m = 0; m < CROSSED; m++) {
          worst[m].over += r[m].over;
          if (r[m].worst <= worst[m].worst) continue;
          worst[m].worst = r[m].worst;
          worst[m].example = r[m].example;
        }
      }
      printf("%s, alphabet \"%s\"\n", gated ? "gate" : "slack only", shown(alphabet).c_str());
      for (int m = 0; m < CROSSED; m++)
        printf("  crossing %d%s cores: %lld over, worst %.2f  %s\n", m, m + 1 == CROSSED ? "+" : "",
               worst[m].over, worst[m].worst, worst[m].example.c_str());
    }
}
