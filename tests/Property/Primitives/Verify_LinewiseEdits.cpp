// Primitive-level oracle property tests for linewise edits: `dd`/`cc`/`S`,
// counted `{n}dd` / `{n}cc`.
//
// `dd` deletes N lines linewise; `cc`/`S` change them with autoindent. Counted
// semantics matter: `2dd` deletes 2 contiguous lines as one operation, not
// `dd` twice (the cursor relocates between sequential dds). The kept indent
// disappears on an immediate `<Esc>`, so `cc`/`S` run with and without typing.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

constexpr string_view LINE_ALPHABET = "abc  .";

auto LineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             LINE_ALPHABET.begin(), LINE_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

auto LinesDomain(int minLines, int maxLines) {
  return fuzztest::VectorOf(LineDomain(0, 6))
      .WithMinSize(minLines)
      .WithMaxSize(maxLines);
}

constexpr array<string_view, 9> COMMANDS = {
    "dd", "dj", "dk", "cc<Esc>", "ccx<Esc>", "S<Esc>", "S<CR>x<Esc>", "cj<Esc>", "ck<Esc>",
};

struct LinewiseSpec {
  vector<string> lines;
  int cursorIndex;
  int commandKind;
  int count;  // 0 = no count, 1..5 explicit
};

auto LinewiseSpecDomain() {
  return fuzztest::StructOf<LinewiseSpec>(
      LinesDomain(1, 5),
      fuzztest::InRange<int>(0, 100),
      fuzztest::InRange<int>(0, static_cast<int>(COMMANDS.size()) - 1),
      fuzztest::InRange<int>(0, 5));
}

string linewiseCommand(int kind, int count) {
  string countStr = (count < 2) ? "" : to_string(count);
  return countStr + string(COMMANDS[kind]);
}

class VerifyLinewiseEdits {
 public:
  void LinewiseEditsMatchOracle(const LinewiseSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex);
    string seq = linewiseCommand(spec.commandKind, spec.count);

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "linewise edit primitive");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyLinewiseEdits, LinewiseEditsMatchOracle)
    .WithDomains(LinewiseSpecDomain());
