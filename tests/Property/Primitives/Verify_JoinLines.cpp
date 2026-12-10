// Compare the two-line join primitive and counted J/gJ replay against Neovim.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;
import vf.VimCore.VimEditUtils;

using namespace std;

namespace {

// Alphabet covers the characters that drive Vim's join behavior in the cases
// our primitive currently models: letters (ordinary content), space (next-line
// indent stripping), closing punctuation (no-space-before rule), sentence
// terminators (joinspaces double-space rule), and tabs (no-space-after-tab
// rule).
//
// NeovimOracle uses an empty 'comments' option to match the interpreter.
constexpr string_view JOIN_ALPHABET = "abcde  )],;.!?\t";

auto JoinLineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             JOIN_ALPHABET.begin(), JOIN_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

auto JoinLinesDomain(int minLines, int maxLines) {
  return fuzztest::VectorOf(JoinLineDomain(0, 10))
      .WithMinSize(minLines)
      .WithMaxSize(maxLines);
}

struct SingleJoinSpec {
  vector<string> lines;
  int cursorIndex;
  bool addSpace;
};

struct MultiJoinSpec {
  vector<string> lines;
  int cursorIndex;
  bool addSpace;
  int joinLineCount;
};

auto SingleJoinSpecDomain() {
  // 2+ lines so a join is well-defined.
  return fuzztest::StructOf<SingleJoinSpec>(
      JoinLinesDomain(2, 5),
      fuzztest::InRange<int>(0, 200),
      fuzztest::Arbitrary<bool>());
}

auto MultiJoinSpecDomain() {
  return fuzztest::StructOf<MultiJoinSpec>(
      JoinLinesDomain(3, 6),
      fuzztest::InRange<int>(0, 200),
      fuzztest::Arbitrary<bool>(),
      fuzztest::InRange<int>(2, 5));
}

CursorPos clampCursorAboveLastLine(const Lines& lines, int flatIndex) {
  CursorPos pos = lines.cursorFromFlatIndexClamped(flatIndex);
  // joinLines requires at least one line below the cursor.
  if (pos.line >= lines.lastLine()) {
    pos = CursorPos(lines.lastLine() - 1,
                    min(pos.col, max(0, static_cast<int>(lines[lines.lastLine() - 1].size()) - 1)));
  }
  return pos;
}

class VerifyJoinLines {
 public:
  void SingleJoinMatchesOracle(const SingleJoinSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = clampCursorAboveLastLine(lines, spec.cursorIndex);

    Lines primitiveLines = lines;
    CursorPos primitivePos = cursor;
    VimCore::joinLineRange(primitiveLines, primitivePos, 2, spec.addSpace);

    string seq = spec.addSpace ? "J" : "gJ";
    SimulationResult nvim =
        oracle_.simulate(lines, cursor.line, cursor.col, seq);

    SCOPED_TRACE(::testing::Message()
                 << "join seq='" << seq << "' from " << cursor
                 << " initial=" << lines);
    EXPECT_EQ(primitiveLines, nvim.lines);
    EXPECT_EQ(primitivePos.line, nvim.row);
    EXPECT_EQ(primitivePos.col, nvim.col);
  }

  void MultiJoinMatchesOracle(const MultiJoinSpec& spec) {
    const Lines lines(spec.lines);
    const CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex % lines.totalPositions());
    const string seq = to_string(spec.joinLineCount) + (spec.addSpace ? "J" : "gJ");
    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq);
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyJoinLines, SingleJoinMatchesOracle)
    .WithDomains(SingleJoinSpecDomain());

FUZZ_TEST_F(VerifyJoinLines, MultiJoinMatchesOracle)
    .WithDomains(MultiJoinSpecDomain())
    .WithSeeds({MultiJoinSpec{{"a", "b", "cd"}, 0, true, 4}, MultiJoinSpec{{"a", "b", "cd"}, 0, false, 4},
                MultiJoinSpec{{"a", "b", "cd"}, 3, true, 2}, MultiJoinSpec{{"a", "b", "cd"}, 3, true, 4},
                MultiJoinSpec{{"a", "b", "cd"}, 3, false, 2}, MultiJoinSpec{{"a", "b", "cd"}, 3, false, 4}});
