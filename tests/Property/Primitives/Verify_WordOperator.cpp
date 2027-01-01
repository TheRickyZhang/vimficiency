// Primitive-level oracle property tests for word operator + motion commands:
// `dw`, `dW`, `de`, `dE`, `db`, `dB`, `dge`, `dgE`, `ce`, `cE`,
// `cb`, `cB`, `cge`, `cgE` and counted `cw`/`cW`.
//
// This is where the recent hot-patch rounds concentrated — blank-prefix
// linewise promotion (db/dB/dge/dgE), trailing-whitespace EOL stops (dw),
// EOF/last-line variants (de/dE), and the change-mode quirks where the
// operator's effect differs from the delete-mode effect.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

constexpr string_view WORDOP_ALPHABET = "abc  ~.,";

auto WordOpLineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             WORDOP_ALPHABET.begin(), WORDOP_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

auto WordOpLinesDomain(int minLines, int maxLines) {
  return fuzztest::VectorOf(WordOpLineDomain(0, 8))
      .WithMinSize(minLines)
      .WithMaxSize(maxLines);
}

struct WordOpSpec {
  vector<string> lines;
  int cursorIndex;
  int commandKind;
};

auto WordOpSpecDomain() {
  return fuzztest::StructOf<WordOpSpec>(
      WordOpLinesDomain(1, 4),
      fuzztest::InRange<int>(0, 200),
      fuzztest::InRange<int>(0, 19));
}

string wordOpCommand(int kind) {
  static constexpr array<string_view, 20> commands = {
      "dw",  "dW",  "de",  "dE",  "db",  "dB",  "dge", "dgE",
      "ce<Esc>", "cex<Esc>", "cE<Esc>", "cEx<Esc>", "cb<Esc>", "cbx<Esc>", "cB<Esc>", "cBx<Esc>",
      "cge<Esc>", "cgex<Esc>", "cgE<Esc>", "cgEx<Esc>",
  };
  return string(commands[clamp(kind, 0, static_cast<int>(commands.size()) - 1)]);
}

class VerifyWordOperator {
 public:
  void WordOperatorMatchesOracle(const WordOpSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex);
    string seq = wordOpCommand(spec.commandKind);

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "word operator primitive");
  }

  void ChangeWordMatchesOracle(const vector<string>& input, int cursorIndex, int count, bool big) {
    const Lines lines(input);
    const CursorPos cursor = lines.cursorFromFlatIndexClamped(cursorIndex);
    const string seq = (count == 1 ? "" : to_string(count)) + (big ? "cWX<Esc>" : "cwX<Esc>");
    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "change word and insert");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyWordOperator, WordOperatorMatchesOracle)
    .WithDomains(WordOpSpecDomain());

FUZZ_TEST_F(VerifyWordOperator, ChangeWordMatchesOracle)
    .WithDomains(WordOpLinesDomain(1, 4), fuzztest::InRange(0, 200),
                 fuzztest::InRange(1, 5), fuzztest::Arbitrary<bool>())
    .WithSeeds({{{".,  a"}, 0, 1, false}, {{"abc c a"}, 0, 2, false},
                {{"a", "", "b  c"}, 0, 2, true}, {{" ", ""}, 0, 2, false}});
