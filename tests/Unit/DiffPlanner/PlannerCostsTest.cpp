#include <gtest/gtest.h>

import std.compat;
import vf.Effort.RunningEffort;
import vf.Keyboard.Config;
import vf.Optimizer.DiffPlanner.PlannerCosts;
import vf.Types.CountPrefixLimits;
import vf.Types.Lines;

using namespace std;
using namespace VimDiff;

namespace {

struct Costs {
  FlatText text;
  BufferDeleteIndex index;
  TilingCost del, move;

  explicit Costs(const Lines& lines)
      : text(lines), index(BufferNavIndex(lines), text.text),
        del(index, 1.0, CountPrefixLimits::DEFAULT_MAX_PREFIX_COUNT, TilingCost::Kind::Delete),
        move(index, 1.0, CountPrefixLimits::DEFAULT_MAX_PREFIX_COUNT, TilingCost::Kind::Move) {}
  Costs(const Costs&) = delete;
};

// Single-command tilings whose cheapest form is unambiguous under uniform key
// costs: counted alternatives always pay at least one extra digit.
TEST(PlannerCostsTest, MoveTilingsMatchTheirCheapestCommand) {
  Costs c(Lines{"one two three four", "next"});
  EXPECT_DOUBLE_EQ(c.move.query(0, 0), 0.0);
  EXPECT_DOUBLE_EQ(c.move.query(0, 1), MOVE_KEYS[CHAR]);      // l
  EXPECT_DOUBLE_EQ(c.move.query(0, 4), MOVE_KEYS[WORD]);      // w
  EXPECT_DOUBLE_EQ(c.move.query(0, 2), MOVE_KEYS[WORD]);      // e
  EXPECT_DOUBLE_EQ(c.move.query(0, 18), TO_LINE_END_KEYS);    // $ (to the newline)
  EXPECT_DOUBLE_EQ(c.move.query(0, 19), MOVE_KEYS[LINE]);     // j
}

TEST(PlannerCostsTest, DeleteTilingsMatchTheirCheapestCommand) {
  Costs c(Lines{"one two", "three"});
  EXPECT_DOUBLE_EQ(c.del.query(0, 1), DELETE_KEYS[CHAR]);     // x
  EXPECT_DOUBLE_EQ(c.del.query(0, 4), DELETE_KEYS[WORD]);     // dw
  EXPECT_DOUBLE_EQ(c.del.query(0, 3), DELETE_KEYS[WORD]);     // de
  EXPECT_DOUBLE_EQ(c.del.query(0, 7), TO_LINE_END_KEYS);      // D
  EXPECT_DOUBLE_EQ(c.del.query(7, 8), JOIN_KEYS);             // gJ
  EXPECT_DOUBLE_EQ(c.del.query(0, 8, BUFFER_START), DELETE_KEYS[LINE]);  // dd
}

// A linewise delete takes the cursor's whole line, so it is only offered where
// the goal text before the cursor ends a line (or, for dap, a paragraph).
TEST(PlannerCostsTest, LinewiseDeletesNeedNothingBeforeTheCursorOnItsLine) {
  Costs c(Lines{"one two", "three", "", "four"});
  const Before midLine{}, lineStart{true, false, false}, paragraphStart{true, true, false};
  EXPECT_DOUBLE_EQ(c.del.query(0, 8, midLine), TO_LINE_END_KEYS + JOIN_KEYS);  // D gJ
  EXPECT_DOUBLE_EQ(c.del.query(0, 8, lineStart), DELETE_KEYS[LINE]);
  // Two lines and the blank one: 3dd, or dap from a paragraph start.
  const double counted = DELETE_KEYS[LINE] + countPrefixCost<CountClass::EditLine>(3, 1.0);
  EXPECT_DOUBLE_EQ(c.del.query(0, 15, lineStart), counted);
  EXPECT_DOUBLE_EQ(c.del.query(0, 15, paragraphStart), DELETE_KEYS[PARAGRAPH]);
  // The buffer's last line goes linewise only when nothing is left above it.
  const int N = (int)c.text.text.size();
  EXPECT_DOUBLE_EQ(c.del.query(0, 14, BUFFER_START),
                   DELETE_KEYS[LINE] + countPrefixCost<CountClass::EditLine>(2, 1.0));
  EXPECT_GT(c.del.query(8, N, lineStart), c.del.query(8, N, BUFFER_START));
  // From a line break, `j{k}dd` takes the lines below.
  EXPECT_DOUBLE_EQ(c.del.query(7, 13, midLine), MOVE_KEYS[LINE] + DELETE_KEYS[LINE]);
}

// `dap` typed on a blank line takes it and the paragraph under it, so text
// above stays. A blank cursor line would be taken with it.
TEST(PlannerCostsTest, ParagraphsBelowStartOnTheBlankLineUnderText) {
  Costs c(Lines{"aa", "", "bb", "cc", "", "dd"});
  const Before afterText{false, false, false, true}, afterBlanks{};
  const double below = MOVE_KEYS[LINE] + DELETE_KEYS[PARAGRAPH];
  EXPECT_DOUBLE_EQ(c.del.query(2, 9, afterText), below);  // jdap
  EXPECT_GT(c.del.query(2, 9, afterBlanks), below);
  // j2dap runs to the buffer's end.
  int twoParagraphsEnd = -1;
  for (const TilingChunk& chunk : c.del.commandsFrom(2, afterText))
    if (chunk.kind == CHUNK_PARAGRAPHS_BELOW && chunk.count == 2) twoParagraphsEnd = chunk.end;
  EXPECT_EQ(twoParagraphsEnd, 13);
}

// Word deletes follow Vim's words and stay on the cursor's line.
TEST(PlannerCostsTest, WordDeletesFollowVimWords) {
  Costs c(Lines{"foo(bar) baz", "next"});
  EXPECT_DOUBLE_EQ(c.del.query(0, 3), DELETE_KEYS[WORD]);      // dw stops at (
  EXPECT_DOUBLE_EQ(c.del.query(0, 9), DELETE_KEYS[BIG_WORD]);  // dW
  EXPECT_DOUBLE_EQ(c.del.query(0, 8), DELETE_KEYS[BIG_WORD]);  // dE
  EXPECT_DOUBLE_EQ(c.del.query(9, 12), DELETE_KEYS[WORD]);     // dw on a line's last word
  EXPECT_DOUBLE_EQ(c.del.changeQuery(0, 3), DELETE_KEYS[WORD]);              // ce
  EXPECT_GT(c.del.changeQuery(0, 9), DELETE_KEYS[BIG_WORD]);   // cW keeps the blank
  EXPECT_GE(c.del.changeQuery(9, 13), INF);                    // no change form takes a line break
}

TEST(PlannerCostsTest, CountedTilingsPriceTheCountPrefix) {
  Costs c(Lines{"a b c d e f g h"});
  // Six words: `6w` against a chain of single `w`s.
  const double counted = MOVE_KEYS[WORD] + countPrefixCost<CountClass::MovementWord>(6, 1.0);
  EXPECT_DOUBLE_EQ(c.move.query(0, 12), min(counted, 6 * MOVE_KEYS[WORD]));
}

constexpr Before BEFORES[] = {{}, {true, false, false}, {true, true, false}, BUFFER_START,
                                {false, false, false, true}};

// What is before the cursor once `kept` follows `before`.
Before afterKept(Before before, string_view kept) {
  bool lineBlank = !before.textOnLine;
  for (char c : kept) {
    if (c == '\n') {
      before = {true, lineBlank, false};
      lineBlank = true;
    } else {
      lineBlank &= c == ' ' || c == '\t';
      before = {false, false, false, !lineBlank};
    }
  }
  return before;
}

// cover() names the chunks behind query(): they tile the span exactly, their
// costs sum to the query, and a single-command span is one chunk of that kind.
TEST(PlannerCostsTest, CoverTilesTheSpanAndSumsToTheQuery) {
  Costs c(Lines{"one two", "three"});
  const vector<TilingChunk> word = c.del.cover(0, 4);
  ASSERT_EQ(word.size(), 1u);
  EXPECT_EQ(word[0].kind, CHUNK_WORD);
  EXPECT_EQ(word[0].count, 1);
  EXPECT_DOUBLE_EQ(word[0].cost, DELETE_KEYS[WORD]);
  const vector<TilingChunk> toEol = c.del.cover(0, 7);
  ASSERT_EQ(toEol.size(), 1u);
  EXPECT_EQ(toEol[0].kind, CHUNK_LINE_END);

  Costs mixed(Lines::unflatten("aa bb\ncc dd\n\nee ff"));
  const int N = (int)mixed.text.text.size();
  for (TilingCost* cost : {&mixed.del, &mixed.move})
    for (const Before before : BEFORES)
      for (int a = 0; a < N; a++)
        for (int e = a + 1; e <= N; e++) {
          const vector<TilingChunk> chunks = cost->cover(a, e, before);
          ASSERT_FALSE(chunks.empty());
          double sum = 0.0;
          int pos = a;
          for (const TilingChunk& ch : chunks) {
            EXPECT_EQ(ch.begin, pos) << "[" << a << "," << e << ")";
            EXPECT_LT(ch.begin, ch.end);
            EXPECT_GE(ch.count, 1);
            sum += ch.cost;
            pos = ch.end;
          }
          EXPECT_EQ(pos, e);
          EXPECT_NEAR(sum, cost->query(a, e, before), 1e-9) << "[" << a << "," << e << ")";
        }
}

// Sealing relies on this: keeping [c, e) and deleting [a, c) and [e, z) costs
// at most keepSlack(c, e, a, z) more than one delete of [a, z). The delete
// after the kept text sees that text before the cursor.
TEST(PlannerCostsTest, KeepSlackBoundsTheCostOfDeletingAroundKeptText) {
  const vector<string> texts = {
      "one two three four",
      "aa bb\ncc dd\n\nee ff",
      "foo(bar, baz);\n  return x;\n",
      "\n\n\na\na\n.\nb.",  // one `jdap` takes the blank lines and the text
  };
  long long kept = 0, tooSmall = 0;
  double worst = 0.0;
  string worstCase;
  for (const string& raw : texts) {
    Costs costs(Lines::unflatten(raw));
    const string& text = costs.text.text;
    const int N = (int)text.size();
    for (const Before before : BEFORES)
      for (int a = 0; a < N; a++)
        for (int z = a + 1; z <= N; z++) {
          const double whole = costs.del.query(a, z, before);
          for (int c = a; c <= z; c++)
            for (int e = c; e <= z; e++) {
              const Before after = afterKept(before, string_view(text).substr(c, e - c));
              const double split = costs.del.query(a, c, before) + costs.del.query(e, z, after);
              const double shortfall = split - whole - costs.del.keepSlack(c, e, a, z).total();
              kept++;
              if (shortfall <= 1e-9) continue;
              tooSmall++;
              if (shortfall > worst) {
                worst = shortfall;
                worstCase = format("delete [{},{}) keeping [{},{}) in \"{}\"", a, z, c, e, raw);
              }
            }
        }
  }
  EXPECT_EQ(tooSmall, 0) << "of " << kept << "; worst shortfall " << worst << ": " << worstCase;
}

// The most that deleting around kept cores costs over one delete [a, z) that
// retypes them, over every a, z, text before the cursor, and chain of cores
// that pass the seal gate with each other as limits. [0] is for deletes that
// cross at most one core, [1] for two or more.
array<double, 2> worstDeleteAcrossCores(Costs& costs, const Typing& typing) {
  constexpr int CONTEXTS = std::size(BEFORES);
  const string& text = costs.text.text;
  const int N = (int)text.size(), W = N + 1;
  array<vector<double>, CONTEXTS> del;
  array<vector<int>, CONTEXTS> after;  // context once text[c, e) is kept
  vector<double> move(W * W, 0.0);
  for (int c = 0; c < N; c++) costs.move.sweep(c, N, [&](int q, double v) { move[c * W + q] = v; });
  for (int k = 0; k < CONTEXTS; k++) {
    del[k].assign(W * W, 0.0);
    after[k].assign(W * W, 0);
    for (int c = 0; c < N; c++) {
      costs.del.sweep(c, N, [&](int q, double v) { del[k][c * W + q] = v; }, BEFORES[k]);
      for (int e = c + 1; e <= N; e++) {
        const Before before = afterKept(BEFORES[k], string_view(text).substr(c, e - c));
        after[k][c * W + e] = (int)(ranges::find(BEFORES, before) - begin(BEFORES));
      }
    }
  }
  const auto retype = [&](int c, int e) { return typing.ins(c, e) - move[c * W + e]; };

  // The slacks, split by what they depend on: `below` also on whether the kept
  // text ends with a whole blank line.
  const BufferDeleteIndex& ix = costs.index;
  vector<double> above(W * W, 0.0), stopSlack(W * W, 0.0), startSlack(W * W, 0.0);
  array<vector<double>, 2> below{above, above};
  vector<KeepSlack> slack(W * W);
  vector<char> endsBlank(W * W, false);
  for (int c = 0; c < N; c++) {
    for (int a = 0; a <= c; a++) {
      above[c * W + a] = costs.del.keepSlack(c, c + 1, a, N).above;
      stopSlack[c * W + a] = costs.del.stopSlack(c, a);
    }
    for (int e = c + 1; e <= N; e++) {
      slack[c * W + e] = costs.del.keepSlack(c, e, 0, N);
      const int line = ix.lineOf(e);
      endsBlank[c * W + e] = line >= 2 && e == ix.lineBegin(line) && ix.blankLine(line - 1) &&
                             c < ix.lineBegin(line - 1);
    }
  }
  for (int e = 1; e <= N; e++)
    for (int z = e; z <= N; z++) {
      below[0][e * W + z] = costs.del.keepSlack(e - 1, e, 0, z).below;
      below[1][e * W + z] = costs.del.keepSlack(0, e, 0, z).below;
      startSlack[e * W + z] = costs.del.startSlack(e, z);
    }

  array<double, 2> worst{-INF, -INF};
  // best[crossed][k][ep * W + c]: kept up to ep and deleted [ep, c), as the
  // deletes' cost less what keeping has saved on typing.
  array<array<vector<double>, CONTEXTS>, 3> best;
  for (int a = 0; a < N; a++)
    for (int k0 = 0; k0 < CONTEXTS; k0++) {
      for (auto& layer : best)
        for (vector<double>& b : layer) b.assign(W * W, -INF);
      for (int c = a; c <= N; c++) best[0][k0][a * W + c] = del[k0][a * W + c];
      // The delete starts beyond the margin of the run that ends at e.
      for (int e = a + 1; e < N; e++)
        for (int c = e; c <= N; c++)
          if (retype(a, e) > startSlack[e * W + c]) {
            const int k = after[k0][a * W + e];
            double& to = best[0][k][e * W + c];
            to = max(to, del[k][e * W + c] - retype(a, e));
          }
      const auto finish = [&](int crossed, int z, double cost) {
        double& to = worst[crossed == 2];
        to = max(to, cost - del[k0][a * W + z]);
      };
      for (int c = a; c <= N; c++)
        for (int ep = a; ep <= c; ep++)
          for (int crossed = 0; crossed < 3; crossed++)
            for (int k = 0; k < CONTEXTS; k++) {
              const double from = best[crossed][k][ep * W + c];
              if (from == -INF) continue;
              if (ep > a) finish(crossed, c, from);
              // The delete stops beyond the margin of the run that starts at c.
              if (c > a)
                for (int z = c + 1; z <= N; z++)
                  if (retype(c, z) > stopSlack[c * W + ep])
                    finish(crossed, z, from - retype(c, z));
              for (int e = c + 1; e <= N; e++) {
                const double saved = retype(c, e) - REGION_PENALTY - typing.entry - typing.esc;
                if (saved <= 0.0) continue;
                const int k2 = after[k][c * W + e];
                KeepSlack limited = slack[c * W + e];
                limited.above = above[c * W + ep];
                for (int c2 = e; c2 <= N; c2++) {
                  limited.below = below[endsBlank[c * W + e]][e * W + c2];
                  if (saved <= limited.total()) continue;
                  double& to = best[min(crossed + 1, 2)][k2][e * W + c2];
                  to = max(to, from - saved + del[k2][e * W + c2]);
                }
              }
            }
    }
  return worst;
}

// sealMatchedRuns takes each run's neighbours as sealed while deciding it, so
// one delete across several cores is never weighed. This is what makes that
// safe. The slacks alone do not: each credits the crossing delete in full, so
// over two cores they add up to too little.
TEST(PlannerCostsTest, OneDeleteAcrossSealedCoresNeverBeatsKeepingThem) {
  constexpr int CHARS = 30, BUFFERS = 3;
  // Short lines and many paragraphs, so that several cores fit.
  const string alphabets[] = {"a\n", "aaa\n", "a \n", "ab. \n\n"};
  mt19937 rng(1);
  double worstAcrossSeveral = -INF;
  for (const Config& config : {Config::uniform(), Config::qwerty()})
    for (const string& alphabet : alphabets)
      for (int n = 0; n < BUFFERS; n++) {
        string text;
        for (int i = 0; i < CHARS; i++) text += alphabet[rng() % alphabet.size()];
        Costs costs(Lines::unflatten(text));
        const array<double, 2> worst = worstDeleteAcrossCores(costs, Typing(costs.text, config));
        EXPECT_LE(worst[0], 1e-9) << "one core, in:\n" << text;
        EXPECT_LE(worst[1], 1e-9) << "several cores, in:\n" << text;
        worstAcrossSeveral = max(worstAcrossSeveral, worst[1]);
      }
  EXPECT_GT(worstAcrossSeveral, -INF) << "no buffer had two cores, so nothing was checked";
}

// Insert cost is the per-key sum, deliberately without bigram terms.
TEST(PlannerCostsTest, TypingPrefixSumsArePerKeyEffort) {
  Config config = Config::qwerty();
  const string goal = "hello world";
  Typing typing(FlatText(Lines{goal}), config);
  double perKey = 0.0;
  for (char c : goal) perKey += getEffort(string(1, c), config);
  EXPECT_DOUBLE_EQ(typing.ins(0, (int)goal.size()), perKey);
  EXPECT_DOUBLE_EQ(typing.entry, getEffort("i", config));
  EXPECT_DOUBLE_EQ(typing.esc, getEffort("<Esc>", config));
  EXPECT_DOUBLE_EQ(typing.ins(3, 3), 0.0);
}

}  // namespace
