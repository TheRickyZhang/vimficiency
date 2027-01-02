// Primitive-level oracle property test for the cleared-shell entry + collapse
// pair in ChangeGoalHandler. The cleared shell is the buffer shape
// `[pre, "", ..., "", suf]`, or the one line `pre + suf`, that `isGoalReached`
// accepts before the typed completion runs. From any cursor position in that
// shell, each of `clearedShellEntries` followed by <Esc> must produce
// `[pre + suf]` with cursor positioned at end-of-pre (col == pre.size() - 1
// after the implicit <Esc> backup, or 0 if pre is empty).

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Optimizer.TransformOptimizer.ChangeGoalHandler;
import vf.Keyboard.KeyedSequence;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

// Pre/suf alphabet: letters + space so we exercise leading-whitespace cases
// (which were what made `I` wrong vs `0i`).
constexpr string_view PRE_SUF_ALPHABET = "abc ";

auto LineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             PRE_SUF_ALPHABET.begin(), PRE_SUF_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

struct ClearedShellSpec {
  string pre;
  string suf;
  int middleCount;        // number of empty middle lines [0..3], -1 for one line
  int cursorLineRaw;      // raw, clamped into [0, totalLines)
  int cursorColRaw;       // raw, clamped into line's bounds
};

auto ClearedShellSpecDomain() {
  return fuzztest::StructOf<ClearedShellSpec>(
      LineDomain(0, 6),
      LineDomain(0, 6),
      fuzztest::InRange<int>(-1, 3),
      fuzztest::InRange<int>(0, 10),
      fuzztest::InRange<int>(0, 10));
}

class VerifyClearedShellEntry {
 public:
  void EntryAndCollapseMatchOracle(const ClearedShellSpec& spec) {
    const int middles = spec.middleCount;
    Lines shell;
    if (middles < 0) {
      shell.push_back(spec.pre + spec.suf);
    } else {
      shell.push_back(spec.pre);
      for (int i = 0; i < middles; i++) shell.push_back("");
      shell.push_back(spec.suf);
    }

    const int totalLines = shell.size();
    int cursorLine = clamp(spec.cursorLineRaw, 0, totalLines - 1);
    int lineLen = static_cast<int>(shell[cursorLine].size());
    int cursorCol = lineLen == 0 ? 0 : clamp(spec.cursorColRaw, 0, lineLen - 1);

    string joined = spec.pre + spec.suf;
    Lines expectedLines{joined};
    // After <Esc> in Normal mode, cursor lands on the last char before
    // where it was in insert mode. End-of-pre in insert mode = col pre.size().
    // <Esc> backs up one position, so col = max(0, pre.size() - 1) when pre
    // is non-empty. When pre is empty (col 0 in insert), <Esc> stays at col 0.
    int expectedCol = spec.pre.empty() ? 0 : static_cast<int>(spec.pre.size()) - 1;
    CursorPos expectedPos(0, expectedCol);

    const CursorPos cursor(cursorLine, cursorCol);
    auto entries = ChangeGoalHandler::clearedShellEntries(shell, cursor, spec.pre.size());
    // In one line, only a cursor beside the insert column can enter directly.
    if (middles >= 0) EXPECT_FALSE(entries.empty());
    const auto anyColumn =
        ChangeGoalHandler::clearedShellEntries(shell, {cursorLine, 0}, spec.pre.size(), false);
    if (middles >= 0) EXPECT_FALSE(anyColumn.empty());
    entries.insert(entries.end(), anyColumn.begin(), anyColumn.end());
    for (KeyedSequence seq : entries) {
      seq += KeyedSequence::Esc;
      string context = "cleared-shell entry '" + seq.seq.str() + "', pre='" + spec.pre +
                       "' suf='" + spec.suf + "' middles=" + to_string(middles) +
                       " cursor=(" + to_string(cursorLine) + "," + to_string(cursorCol) + ")";
      OracleReplay::expectMatchesOracle(
          oracle_, shell, cursor, seq.seq.view(), expectedLines, expectedPos, Mode::Normal, context);
    }
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyClearedShellEntry, EntryAndCollapseMatchOracle)
    .WithDomains(ClearedShellSpecDomain());
