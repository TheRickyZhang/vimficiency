// Primitive-level oracle property tests for sentence motions and operators:
// `)`, `(`, `d)`, `d(`, `c)`, `c(`. Driven through the interpreter and compared to Neovim.
// Uses VimCore::findSentenceForOperator (a faithful port of Neovim's findsent
// with raw past-EOL semantics preserved).
//
// Alphabet: letters, spaces, sentence terminators `.`, `!`, `?`. Excludes
// closer chars (`)`, `]`, `"`) — they technically work via the new findsent
// port, but make oracle traces noisy and aren't the highest-signal coverage
// for this test.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

constexpr string_view SENTENCE_ALPHABET = "abc   .!?";

auto SentenceLineDomain(int minLen, int maxLen) {
  return fuzztest::StringOf(fuzztest::ElementOf(vector<char>(
             SENTENCE_ALPHABET.begin(), SENTENCE_ALPHABET.end())))
      .WithMinSize(minLen)
      .WithMaxSize(maxLen);
}

auto SentenceLinesDomain(int minLines, int maxLines) {
  return fuzztest::VectorOf(SentenceLineDomain(0, 10))
      .WithMinSize(minLines)
      .WithMaxSize(maxLines);
}

constexpr array<string_view, 8> COMMANDS = {
    ")", "(", "d)", "d(", "c)<Esc>", "c)x<Esc>", "c(<Esc>", "c(x<Esc>",
};

struct SentenceCaseSpec {
  vector<string> lines;
  int cursorIndex;
  int commandKind;  // index into command table
};

auto SentenceCaseSpecDomain() {
  return fuzztest::StructOf<SentenceCaseSpec>(
      SentenceLinesDomain(1, 5),
      fuzztest::InRange<int>(0, 200),
      fuzztest::InRange<int>(0, static_cast<int>(COMMANDS.size()) - 1));
}

string sentenceCommand(int kind) {
  return string(COMMANDS[kind]);
}

class VerifySentenceCommands {
 public:
  void SentenceCommandsMatchOracle(const SentenceCaseSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex);
    string seq = sentenceCommand(spec.commandKind);

    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq, "sentence command primitive");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifySentenceCommands, SentenceCommandsMatchOracle)
    .WithDomains(SentenceCaseSpecDomain());
