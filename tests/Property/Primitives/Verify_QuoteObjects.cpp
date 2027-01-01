// Primitive-level oracle property tests for quote text objects:
// `a"`, `i"`, `a'`, `i'`, `` a` ``, `` i` `` under the `d` and `c` operators.
//
// Quote text objects have their own logic in Vim's textobject.c (current_quote):
// scan the line for matching quotes, decide which pair contains/surrounds the
// cursor, build the range. Each quote char has its own scan.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

constexpr string_view QUOTE_ALPHABET = "abc \"'`";

auto QuoteLineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             QUOTE_ALPHABET.begin(), QUOTE_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

struct QuoteSpec {
  string line;
  int cursorCol;
  int commandKind;
};

auto QuoteSpecDomain() {
  return fuzztest::StructOf<QuoteSpec>(
      QuoteLineDomain(0, 12),
      fuzztest::InRange<int>(0, 20),
      fuzztest::InRange<int>(0, 11));
}

string quoteCommand(int kind) {
  static constexpr array<string_view, 12> commands = {
      "da\"", "di\"", "da'", "di'", "da`", "di`",
      "ca\"<Esc>", "ci\"<Esc>", "ca'<Esc>", "ci'<Esc>", "ca`<Esc>", "ci`<Esc>",
  };
  return string(commands[clamp(kind, 0, static_cast<int>(commands.size()) - 1)]);
}

class VerifyQuoteObjects {
 public:
  void QuoteObjectsMatchOracle(const QuoteSpec& spec) {
    Lines lines{spec.line};
    CursorPos cursor(0, clamp(spec.cursorCol, 0,
                              max(0, static_cast<int>(spec.line.size()) - 1)));
    string seq = quoteCommand(spec.commandKind);

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "quote text object primitive");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyQuoteObjects, QuoteObjectsMatchOracle)
    .WithDomains(QuoteSpecDomain());
