// Primitive-level oracle property tests for counted edits that the
// TransformExplorer actually emits: counted word edits (Ndw/Nde/Ndb/Ndge with
// big-word variants) and counted char delete (Nx) on single-line buffers
// (the explorer constrains these to range.end.line == cursor.line, so
// multi-line word edits aren't emitted), plus counted line delete (Ndd) on
// multi-line buffers. Operator count placement is also exercised through replay.
//
// `{count}{edit}` does NOT mean `{edit}` repeated `count` times — see
// dev/core/counted-edit-semantics.md. The oracle is the only ground truth.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

// Word chars only — punctuation introduces extra word boundaries whose
// counted-motion semantics involve subtle Vim quirks (e.g., `Ndge` from inside
// one word with N exceeding the available prev-word ends has direction-and-
// content-specific FAIL behavior we don't fully model). The TransformExplorer
// only emits counted edits where all `count` motions succeed, so we don't need
// to test the FAIL boundary here.
constexpr string_view COUNTED_ALPHABET = "abc ";

auto CountedLineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             COUNTED_ALPHABET.begin(), COUNTED_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

auto CountedLinesDomain(int minLines, int maxLines) {
  return fuzztest::VectorOf(CountedLineDomain(1, 8))
      .WithMinSize(minLines)
      .WithMaxSize(maxLines);
}

// Single-line counted word/char edits.
struct CountedWordSpec {
  string line;
  int cursorCol;
  int count;
  int commandKind;
};

auto CountedWordSpecDomain() {
  // Long line + cursor anywhere within it. Vim's counted word motions clamp
  // gracefully (mid-iteration `dec_cursor()==-1` returns OK; FAIL only when
  // the FIRST `dec_cursor` of an iteration hits start-of-buffer) so partial
  // counts succeed even at boundaries.
  return fuzztest::StructOf<CountedWordSpec>(
      CountedLineDomain(24, 32),
      fuzztest::InRange<int>(0, 31),
      fuzztest::InRange<int>(2, 5),
      fuzztest::InRange<int>(0, 8));
}

string countedWordCommand(int count, int kind) {
  static constexpr array<string_view, 9> commands = {
      "dw", "dW", "de", "dE",      // forward word
      "db", "dB", "dge", "dgE",    // backward word
      "x",                          // char
  };
  string base(commands[clamp(kind, 0, static_cast<int>(commands.size()) - 1)]);
  return to_string(count) + base;
}

class VerifyCountedWord {
 public:
  void CountedWordEditsMatchOracle(const CountedWordSpec& spec) {
    Lines lines{spec.line};
    CursorPos cursor(0, clamp(spec.cursorCol, 0,
                              max(0, static_cast<int>(spec.line.size()) - 1)));
    string seq = countedWordCommand(spec.count, spec.commandKind);

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "counted word edit primitive");
  }

 private:
  NeovimOracle oracle_{};
};

// Multi-line counted line delete (Ndd) — multiple lines actually involved.
struct CountedLineSpec {
  vector<string> lines;
  int cursorIndex;
  int count;
};

auto CountedLineSpecDomain() {
  return fuzztest::StructOf<CountedLineSpec>(
      CountedLinesDomain(1, 5),
      fuzztest::InRange<int>(0, 200),
      fuzztest::InRange<int>(2, 9));
}

class VerifyCountedLine {
 public:
  void CountedLineEditsMatchOracle(const CountedLineSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex);
    string seq = to_string(spec.count) + "dd";

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "counted line edit primitive");
  }

 private:
  NeovimOracle oracle_{};
};

class VerifyOperatorCounts {
 public:
  void CountPlacementMatchesOracle(char op, const string& operand, int outer, int inner) {
    const string line = "b3 b3 b3 b3 b3 b3 b3 b3 b3 tail";
    const Lines lines(vector<string>(7, line));
    const string motion = operand == "line" ? string(1, op) : operand;
    const CursorPos start(0, motion.starts_with('T') ? lines[0].lastCol() : 0);
    const string count = to_string(outer * inner);
    const string tail = motion + (op == 'c' ? "7x<Esc>l" : "x");
    for (const auto& prefix : {count + op, op + count, to_string(outer) + op + to_string(inner)}) {
      OracleReplay::expectModelMatchesOracle(oracle_, lines, start, prefix + tail);
    }
  }

 private:
  NeovimOracle oracle_;
};

}  // namespace

FUZZ_TEST_F(VerifyCountedWord, CountedWordEditsMatchOracle)
    .WithDomains(CountedWordSpecDomain());

FUZZ_TEST_F(VerifyCountedLine, CountedLineEditsMatchOracle)
    .WithDomains(CountedLineSpecDomain());

FUZZ_TEST_F(VerifyOperatorCounts, CountPlacementMatchesOracle)
    .WithDomains(fuzztest::ElementOf<char>({'d', 'c'}),
                 fuzztest::ElementOf<string>({"Tb", "T3", "f3", "t<Space>", "w", "iw", "$", "line"}),
                 fuzztest::InRange(1, 2), fuzztest::InRange(1, 3))
    .WithSeeds({{'d', "T3", 2, 3}, {'c', "line", 2, 3}, {'c', "iw", 1, 2}});
