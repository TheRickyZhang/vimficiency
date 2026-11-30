// tests/Unit/Misc/ErrorHandlingTest.cpp
//
// Tests for error handling in motion/edit parsing.
//
// Run: ./build/tests/vimfy_unit_tests --gtest_filter="*ErrorHandling*"

#include <gtest/gtest.h>

import std.compat;
import vf.Interpreter.MovementInterpreter;
import vf.Interpreter.SequenceParser;
import vf.Keyboard.ToKeys.SequenceToKeys;
import vf.Keyboard.ToKeys.MovementToKeys;

using namespace std;

TEST(ErrorHandlingTest, ParseMotionsRejectsUnknownMotion) {
  auto result = parseMovements("q");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().kind, MovementParseErrorKind::UnknownMotion);
  EXPECT_EQ(result.error().offset, 0u);
}

TEST(ErrorHandlingTest, ParseMotionsRejectsMalformedSpecialKey) {
  auto result = parseMovements("<C-x");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().kind, MovementParseErrorKind::MalformedSpecialKey);
  EXPECT_EQ(result.error().offset, 0u);
}

TEST(ErrorHandlingTest, ParseMotionsRejectsBareFindCommand) {
  // f/F/t/T with no target char is incomplete; the applier can't execute it.
  EXPECT_FALSE(parseMovements("f").has_value());
  EXPECT_FALSE(parseMovements("lf").has_value());
  EXPECT_FALSE(parseMovements("3t").has_value());
  // A find command with a target stays valid.
  EXPECT_TRUE(parseMovements("fa").has_value());
}

TEST(ErrorHandlingTest, ParseSequenceRejectsUnknownCharacter) {
  // '!' is not a motion, delete, change, count prefix, or insert command.
  auto result = parseSequence("!");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().kind, SequenceParseErrorKind::UnknownCharacter);
  EXPECT_EQ(result.error().offset, 0u);
}

TEST(ErrorHandlingTest, ParseSequenceRejectsMalformedSpecialKeyInCommandMode) {
  // '<C-x' in command-mode slot: unclosed special key, not a known motion.
  auto result = parseSequence("<C-x");
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().kind, SequenceParseErrorKind::MalformedSpecialKey);
  EXPECT_EQ(result.error().offset, 0u);
}

TEST(ErrorHandlingTest, ParseSequenceTolerantOfLiteralAngleInInsertMode) {
  // 'i<hello<Esc>': '<hello' is literal typed text (no closing '>'), so
  // the parser must not error — it's how vim itself treats a bare '<'.
  auto result = parseSequence("i<hello<Esc>");
  ASSERT_TRUE(result.has_value());
}

TEST(ErrorHandlingTest, ParseSequenceKeepsDigitLeadingTypedTextAfterChange) {
  auto result = parseSequence("s3<Esc>");
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 3u);
  EXPECT_EQ((*result)[0].token, "s");
  EXPECT_EQ((*result)[0].kind, TokenKind::Change);
  EXPECT_EQ((*result)[1].token, "3");
  EXPECT_EQ((*result)[1].kind, TokenKind::TypedText);
  EXPECT_EQ((*result)[2].token, "<Esc>");
  EXPECT_EQ((*result)[2].kind, TokenKind::Escape);
}

TEST(ErrorHandlingTest, ParseSequenceKeepsDigitLeadingTypedTextInInsertMode) {
  auto result = parseSequence("i123<Esc>");
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 3u);
  EXPECT_EQ((*result)[0].token, "i");
  EXPECT_EQ((*result)[0].kind, TokenKind::Change);
  EXPECT_EQ((*result)[1].token, "123");
  EXPECT_EQ((*result)[1].kind, TokenKind::TypedText);
  EXPECT_EQ((*result)[2].token, "<Esc>");
  EXPECT_EQ((*result)[2].kind, TokenKind::Escape);
}

TEST(ErrorHandlingTest, ParseSequenceAcceptsCanonicalLiteralLtTargets) {
  auto motion = parseSequence("f<lt>l");
  ASSERT_TRUE(motion.has_value());
  ASSERT_EQ(motion->size(), 2u);
  EXPECT_EQ((*motion)[0].token, "f<lt>");
  EXPECT_EQ((*motion)[1].token, "l");

  auto replace = parseSequence("r<lt>");
  ASSERT_TRUE(replace.has_value());
  ASSERT_EQ(replace->size(), 1u);
  EXPECT_EQ((*replace)[0].token, "r<lt>");
}

// Inside Visual mode an operator takes no motion, `i`/`a` start a text object
// and `o` moves to the other end; modes checked against Neovim.
TEST(ErrorHandlingTest, ParseSequenceTracksVisualMode) {
  using enum TokenKind;
  const vector<pair<string_view, vector<pair<string_view, TokenKind>>>> cases = {
      {"v2jd", {{"v", Visual}, {"2j", Movement}, {"d", Delete}}},
      {"vf;d", {{"v", Visual}, {"f;", Movement}, {"d", Delete}}},
      {"viwcfoo<Esc>", {{"v", Visual}, {"iw", Movement}, {"c", Change}, {"foo", TypedText}, {"<Esc>", Escape}}},
      {"Vjcab<Esc>", {{"V", Visual}, {"j", Movement}, {"c", Change}, {"ab", TypedText}, {"<Esc>", Escape}}},
      {"vapo<Esc>x", {{"v", Visual}, {"ap", Movement}, {"o", Movement}, {"<Esc>", Escape}, {"x", Delete}}},
      {"vjIab<Esc>", {{"v", Visual}, {"j", Movement}, {"I", Change}, {"ab", TypedText}, {"<Esc>", Escape}}},
      {"vVjrx", {{"v", Visual}, {"V", Visual}, {"j", Movement}, {"rx", Delete}}},
      {"vvx", {{"v", Visual}, {"v", Visual}, {"x", Delete}}},
  };
  for (const auto& [seq, expected] : cases) {
    auto result = parseSequence(seq);
    ASSERT_TRUE(result.has_value()) << seq << ": " << formatSequenceParseError(result.error(), seq);
    vector<pair<string_view, TokenKind>> got;
    for (const TaggedToken& token : *result) got.emplace_back(token.token, token.kind);
    EXPECT_EQ(got, expected) << seq;
  }
}

TEST(ErrorHandlingTest, ParseSequenceSplitsCharFindRepeats) {
  auto result = parseSequence("fa2;");
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 2u);
  EXPECT_EQ((*result)[0].token, "fa");
  EXPECT_EQ((*result)[1].token, "2;");
}

TEST(ErrorHandlingTest, ParseMovementsAcceptsCanonicalFindTargets) {
  auto space = parseMovements("f<Space>l");
  ASSERT_TRUE(space.has_value());
  ASSERT_EQ(space->size(), 2u);
  EXPECT_EQ((*space)[0].motion, "f<Space>");
  EXPECT_EQ((*space)[1].motion, "l");

  auto literalLt = parseMovements("f<lt>l");
  ASSERT_TRUE(literalLt.has_value());
  ASSERT_EQ(literalLt->size(), 2u);
  EXPECT_EQ((*literalLt)[0].motion, "f<lt>");
  EXPECT_EQ((*literalLt)[1].motion, "l");
}

TEST(ErrorHandlingTest, ParseMovementsSplitsCharFindRepeats) {
  auto repeated = parseMovements("2fa3;,");
  ASSERT_TRUE(repeated.has_value());
  ASSERT_EQ(repeated->size(), 3u);
  EXPECT_EQ((*repeated)[0].motion, "fa");
  EXPECT_EQ((*repeated)[0].effectiveCount(), 2u);
  EXPECT_EQ((*repeated)[1].motion, ";");
  EXPECT_EQ((*repeated)[1].effectiveCount(), 3u);
  EXPECT_EQ((*repeated)[2].motion, ",");

  auto semicolonTarget = parseMovements("f;;");
  ASSERT_TRUE(semicolonTarget.has_value());
  ASSERT_EQ(semicolonTarget->size(), 2u);
  EXPECT_EQ((*semicolonTarget)[0].motion, "f;");
  EXPECT_EQ((*semicolonTarget)[1].motion, ";");
}


// Test that SequenceToKeys throws for unknown key sequences
// TEST(ErrorHandlingTest, TokenizerThrowsForUnknownSequence) {
//   const auto& tokenizer = globalSequenceToKeys();
//
//   // Emoji or special chars not in the keyboard model should throw
//   EXPECT_THROW(tokenizer.tokenize("\x01"), runtime_error);  // Control char
// }

TEST(ErrorHandlingTest, TokenizerAcceptsValidSequences) {
  const auto& tokenizer = globalSequenceToKeys();

  // Valid alphanumeric keys
  EXPECT_NO_THROW(tokenizer.tokenize("abc"));
  EXPECT_NO_THROW(tokenizer.tokenize("123"));
  EXPECT_NO_THROW(tokenizer.tokenize("wWbBeE"));
  EXPECT_EQ(tokenizer.tokenize("<lt>").size(), CHAR_TO_KEYS.at('<').size());
}
