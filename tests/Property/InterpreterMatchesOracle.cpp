// Property: generated Vim input sequences must leave our interpreter in the
// same buffer/cursor/mode state as Neovim. Focused generators cover movement,
// char-find repeat state, edits, and small mixed normal-mode sequences.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>
#include <cassert>

import std.compat;
import vf.Interpreter.MovementInterpreter;
import vf.tests.Property.PropertyDomains;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.InterpreterModelReplay;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

int clampedIndex(int value, int size) {
  return std::clamp(value, 0, size - 1);
}

struct MovementTokenSpec {
  string motion;
  int count;
  char target;
};

struct MovementSequenceSpec {
  vector<string> lines;
  int cursorIndex;
  vector<MovementTokenSpec> tokens;
};

struct CharFindRepeatSpec {
  string line;
  int cursorIndex;
  char command;
  char target;
  vector<int> repeatCounts;  // Positive for ';', negative for ','.
  bool composeTarget = false;
};

struct EditCommandSpec {
  int kind;
  int cursorIndex;
  char replacement;
};

struct ParagraphSentenceChangeSpec {
  int kind;
  string firstLine;
  string secondLine;
  string payload;
  int cursorIndex;
};

struct MixedTokenSpec {
  int choice;
  char replacement;
};

struct MixedNormalSequenceSpec {
  string line;
  int cursorIndex;
  vector<MixedTokenSpec> tokens;
};

auto FindTargetDomain() {
  return fuzztest::ElementOf(vector<char>{
      'a', 'b', 'c', 'd', 'e', 'f', ' ', '.', ','});
}

auto InsertPayloadDomain(int maxLen) {
  return fuzztest::StringOf(fuzztest::LowerChar())
      .WithMinSize(1)
      .WithMaxSize(maxLen);
}

string optionalCount(int count) {
  return count < 2 ? "" : to_string(count);
}

vector<string> movementTokens(const vector<MovementTokenSpec>& specs) {
  vector<string> tokens;
  for (const auto& [motion, count, target] : specs) {
    string token = motion == "0" || motion == "^" ? motion : optionalCount(count) + motion;
    if (motion == "f" || motion == "F" || motion == "t" || motion == "T") token += target;
    tokens.push_back(std::move(token));
  }
  return tokens;
}

auto MovementTokenSpecDomain() {
  return fuzztest::StructOf<MovementTokenSpec>(
      fuzztest::ElementOf<string>({"h", "l", "j", "k", "$", "gg", "G", "w", "W", "b",
                                   "B", "e", "E", "ge", "gE", "0", "^",
                                   "f", "F", "t", "T", ";", ","}),
      fuzztest::InRange<int>(0, 6),
      FindTargetDomain());
}

auto MovementSequenceSpecDomain() {
  return fuzztest::StructOf<MovementSequenceSpec>(
      PropertyDomains::LineVecDomain(1, 8, 0, 100),
      fuzztest::InRange<int>(0, 800),
      fuzztest::VectorOf(MovementTokenSpecDomain())
          .WithMinSize(1)
          .WithMaxSize(12));
}

auto CharFindRepeatSpecDomain() {
  return fuzztest::StructOf<CharFindRepeatSpec>(
      fuzztest::OneOf(PropertyDomains::LineTextDomain(2, 24),
                      fuzztest::StringOf(fuzztest::ElementOf<char>({'a', 'b'}))
                          .WithMinSize(2).WithMaxSize(24)),
      fuzztest::InRange<int>(0, 23),
      fuzztest::ElementOf<char>({'f', 'F', 't', 'T'}),
      FindTargetDomain(),
      fuzztest::VectorOf(fuzztest::OneOf(fuzztest::InRange(-4, -1), fuzztest::InRange(1, 4)))
          .WithMaxSize(4),
      fuzztest::Arbitrary<bool>());
}

auto EditCommandSpecDomain() {
  return fuzztest::StructOf<EditCommandSpec>(
      fuzztest::InRange<int>(0, 8),
      fuzztest::InRange<int>(0, 5),
      fuzztest::LowerChar());
}

auto ParagraphSentenceChangeSpecDomain() {
  return fuzztest::StructOf<ParagraphSentenceChangeSpec>(
      fuzztest::InRange<int>(0, 4),
      PropertyDomains::LineTextDomain(0, 6),
      PropertyDomains::LineTextDomain(0, 6),
      InsertPayloadDomain(5),
      fuzztest::InRange<int>(0, 8));
}

auto MixedTokenSpecDomain() {
  return fuzztest::StructOf<MixedTokenSpec>(
      fuzztest::InRange<int>(0, 7),
      fuzztest::LowerChar());
}

auto MixedNormalSequenceSpecDomain() {
  return fuzztest::StructOf<MixedNormalSequenceSpec>(
      PropertyDomains::LineTextDomain(1, 24),
      fuzztest::InRange<int>(0, 23),
      fuzztest::VectorOf(MixedTokenSpecDomain())
          .WithMinSize(3)
          .WithMaxSize(10));
}

class InterpreterMatchesOracle {
 public:
  void MovementSequences(const MovementSequenceSpec& spec) {
    Lines lines(spec.lines);
    CursorPos cursor = lines.cursorFromFlatIndexClamped(spec.cursorIndex % lines.totalPositions());
    expectMovementModelMatchesOracle(lines, cursor, movementTokens(spec.tokens));
  }

  void CharFindRepeatState(const CharFindRepeatSpec& spec) {
    const int start = spec.cursorIndex % spec.line.size();
    string line;
    int startCol = 0;
    for (int i = 0; i < ssize(spec.line); ++i) {
      if (i == start) startCol = static_cast<int>(line.size());
      line += spec.line[i];
      if (spec.composeTarget && spec.line[i] == spec.target) line += "\u0301";
    }

    vector<string> tokens{string{spec.command, spec.target}};
    for (int count : spec.repeatCounts) {
      tokens.push_back(optionalCount(abs(count)) + (count > 0 ? ";" : ","));
    }
    expectMovementModelMatchesOracle(Lines{line}, {0, startCol}, tokens);
  }

  void EditCommands(const EditCommandSpec& spec) {
    auto test = editCommandCase(spec);
    expectSequenceModelMatchesOracle(test.initial, test.cursor, test.seq);
  }

  void ParagraphSentenceChangeOperators(
      const ParagraphSentenceChangeSpec& spec) {
    auto test = paragraphSentenceChangeCase(spec);
    expectSequenceModelMatchesOracle(test.initial, test.cursor, test.seq);
  }

  void MixedNormalModeSequences(const MixedNormalSequenceSpec& spec) {
    Lines lines{spec.line};
    CursorPos cursor =
        lines.cursorFromFlatIndexClamped(spec.cursorIndex);
    Lines initial = lines;
    CursorPos initialCursor = cursor;
    string seq;

    for (const auto& tokenSpec : spec.tokens) {
      string token = safeNormalToken(lines, cursor, tokenSpec);
      seq += token;
      applySequenceToken(lines, cursor, token);
    }

    auto [expectedLines, expectedCursor, expectedMode] =
        applyUserSequence(initial, initialCursor, seq);
    EXPECT_EQ(expectedLines, lines);
    EXPECT_EQ(expectedCursor, cursor);
    EXPECT_EQ(expectedMode, Mode::Normal);

    OracleReplay::expectMatchesOracle(
        oracle_, initial, initialCursor, seq,
        expectedLines, expectedCursor, expectedMode);
  }

 private:
  struct EditCommandCase {
    Lines initial;
    CursorPos cursor;
    string seq;
  };

  NeovimOracle oracle_{};

  EditCommandCase editCommandCase(const EditCommandSpec& spec) {
    switch (clampedIndex(spec.kind, 9)) {
      case 0:
        return {Lines{"abcdef"}, CursorPos(0, cursorCol(spec, 6)), "x"};
      case 1:
        return {Lines{"abcdef"}, CursorPos(0, 1 + cursorCol(spec, 5)), "X"};
      case 2:
        return {Lines{"abcdef"}, CursorPos(0, cursorCol(spec, 6)),
                string("r") + spec.replacement};
      case 3:
        return {Lines{"abcdef"}, CursorPos(0, cursorCol(spec, 6)), "~"};
      case 4:
        return {Lines{"aaa bbb ccc"}, CursorPos(0, 0), "dw"};
      case 5:
        return {Lines{"aaa bbb ccc"}, CursorPos(0, 0), "de"};
      case 6:
        return {Lines{"aaa bbb ccc"}, CursorPos(0, 4), "db"};
      case 7:
        return {Lines{"aaa", "bbb", "ccc"}, CursorPos(1, 0), "dd"};
      default:
        return {Lines{"aaa", "bbb", "ccc"}, CursorPos(0, 0), "J"};
    }
  }

  int cursorCol(const EditCommandSpec& spec, int lineSize) {
    return clampedIndex(spec.cursorIndex, lineSize);
  }

  EditCommandCase paragraphSentenceChangeCase(
      const ParagraphSentenceChangeSpec& spec) {
    string payload = spec.payload;
    switch (clampedIndex(spec.kind, 5)) {
      case 0:
        return {
            Lines{spec.firstLine, spec.secondLine},
            CursorPos(spec.cursorIndex % 2, 0),
            "c}" + payload + "<Esc>"};
      case 1:
        return {
            Lines{spec.firstLine, "", spec.secondLine},
            CursorPos(0, lineCol(spec.firstLine, spec.cursorIndex)),
            "c}" + payload + "<Esc>"};
      case 2:
        return {
            Lines{spec.firstLine, "", spec.secondLine},
            CursorPos(2, 0),
            "c{" + payload + "<Esc>"};
      case 3:
        return {
            Lines{"ab. cd", "ef."},
            CursorPos(0, clampedIndex(spec.cursorIndex, 6)),
            "c)" + payload + "<Esc>"};
      default:
        return {
            Lines{"ab.", "cd ef."},
            CursorPos(1, clampedIndex(spec.cursorIndex, 6)),
            "c(" + payload + "<Esc>"};
    }
  }

  int lineCol(const string& line, int rawCol) {
    return clampedIndex(rawCol, static_cast<int>(Line(line).effectiveSize()));
  }

  string safeNormalToken(
      const Lines& lines, CursorPos cursor, const MixedTokenSpec& spec) {
    vector<string> choices = {"0", "$", "~", string("r") + spec.replacement};
    const string& line = lines[cursor.line];
    if (cursor.col > 0) {
      choices.push_back("h");
      choices.push_back("X");
    }
    if (cursor.col + 1 < static_cast<int>(line.size())) {
      choices.push_back("l");
    }
    if (line.size() > 1 && cursor.col < static_cast<int>(line.size())) {
      choices.push_back("x");
    }
    return choices[
        clampedIndex(spec.choice, static_cast<int>(choices.size()))];
  }

  void applySequenceToken(Lines& lines, CursorPos& cursor, const string& token) {
    auto [nextLines, nextCursor, mode] =
        applyUserSequence(lines, cursor, token);
    assert(mode == Mode::Normal);
    lines = std::move(nextLines);
    cursor = nextCursor;
  }

  void expectMovementModelMatchesOracle(
      const Lines& lines, CursorPos cursor, const vector<string>& tokens) {
    string seq;
    for (const string& token : tokens) seq += token;
    const CursorPos expectedCursor = simulateMovements(cursor, seq, lines);
    SCOPED_TRACE(::testing::Message()
                 << "seq='" << seq << "' from " << cursor
                 << "\ninitial=" << lines);
    SimulationResult nvim =
        oracle_.simulateTokens(lines, cursor.line, cursor.col, tokens);

    EXPECT_EQ(nvim.lines, lines);
    EXPECT_EQ(nvim.row, expectedCursor.line);
    EXPECT_EQ(nvim.col, expectedCursor.col);
    EXPECT_EQ(nvim.mode, Mode::Normal);
  }

  void expectSequenceModelMatchesOracle(
      const Lines& lines, CursorPos cursor, const string& seq) {
    OracleReplay::expectModelMatchesOracle(oracle_, lines, cursor, seq);
  }
};

}  // namespace

FUZZ_TEST_F(InterpreterMatchesOracle, MovementSequences)
    .WithDomains(MovementSequenceSpecDomain())
    .WithSeeds({MovementSequenceSpec{{"abababa"}, 0,
                                     {{"t", 1, 'b'}, {"$", 1, 'a'}, {",", 2, 'a'}}},
                MovementSequenceSpec{{"abc"}, 0, {{"f", 1, 'd'}, {"$", 1, 'a'}}},
                MovementSequenceSpec{{"abc"}, 1, {{";", 1, 'a'}, {",", 1, 'a'}}}});

FUZZ_TEST_F(InterpreterMatchesOracle, CharFindRepeatState)
    .WithDomains(CharFindRepeatSpecDomain())
    .WithSeeds({CharFindRepeatSpec{"ababab", 0, 't', 'b', {1}},
                CharFindRepeatSpec{"ababab", 0, 't', 'b', {2}},
                CharFindRepeatSpec{"ababab", 0, 't', 'b', {3}},
                CharFindRepeatSpec{"bababa", 5, 'T', 'b', {1}},
                CharFindRepeatSpec{"bababa", 5, 'T', 'b', {2}},
                CharFindRepeatSpec{"bababa", 5, 'T', 'b', {3}},
                CharFindRepeatSpec{"ba", 1, 'T', 'b', {}, true},
                CharFindRepeatSpec{"bababa", 5, 'T', 'b', {2, -1}, true}});

FUZZ_TEST_F(InterpreterMatchesOracle, EditCommands)
    .WithDomains(EditCommandSpecDomain());

FUZZ_TEST_F(InterpreterMatchesOracle, ParagraphSentenceChangeOperators)
    .WithDomains(ParagraphSentenceChangeSpecDomain());

FUZZ_TEST_F(InterpreterMatchesOracle, MixedNormalModeSequences)
    .WithDomains(MixedNormalSequenceSpecDomain());
