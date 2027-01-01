// Compare Interpreter word-object edits and failed selections with Neovim.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

constexpr string_view WORD_ALPHABET = "abc  .,;_";

auto WordLineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             WORD_ALPHABET.begin(), WORD_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

auto WordLinesDomain(int minLines, int maxLines) {
  return fuzztest::VectorOf(WordLineDomain(0, 8))
      .WithMinSize(minLines)
      .WithMaxSize(maxLines);
}

struct TextObjectSpec {
  vector<string> lines;
  int cursorIndex;
  int commandKind;
  int count;
};

auto TextObjectSpecDomain() {
  return fuzztest::StructOf<TextObjectSpec>(
      WordLinesDomain(1, 4),
      fuzztest::InRange<int>(0, 200),
      fuzztest::InRange<int>(0, 7),
      fuzztest::InRange<int>(1, 5));
}

string textObjectCommand(int kind) {
  static constexpr array<string_view, 8> commands = {
      "daw", "diw", "daW", "diW",
      "caw<Esc>", "ciw<Esc>", "caW<Esc>", "ciW<Esc>",
  };
  return string(commands[clamp(kind, 0, static_cast<int>(commands.size()) - 1)]);
}

class VerifyWordTextObjects {
 public:
  void WordTextObjectsMatchOracle(const TextObjectSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex);
    string seq = textObjectCommand(spec.commandKind);
    if (spec.count > 1) seq = to_string(spec.count) + seq;

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "word text object primitive");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyWordTextObjects, WordTextObjectsMatchOracle)
    .WithDomains(TextObjectSpecDomain())
    .WithSeeds({{TextObjectSpec{{"abc  a.b"}, 5, 0, 3}},
                {TextObjectSpec{{"abc", "", "bac"}, 1, 4, 2}},
                {TextObjectSpec{{"a", ""}, 0, 2, 5}},
                {TextObjectSpec{{"a  b, c"}, 2, 5, 3}},
                {TextObjectSpec{{"", "", "c"}, 0, 7, 2}},
                {TextObjectSpec{{" ", "", "", ""}, 0, 7, 2}}});
