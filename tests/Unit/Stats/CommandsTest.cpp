#include <gtest/gtest.h>

import std.compat;
import vf.Stats.Commands;

using namespace std;

namespace {

Stats::CommandCounts countsOf(initializer_list<string_view> commands) {
  Stats::CommandCounts counts;
  for (const string_view keys : commands) Stats::countKeys(counts, keys, true);
  return counts;
}

Stats::CommandCounts repeated(string_view keys, int times) {
  Stats::CommandCounts counts;
  for (int i = 0; i < times; i++) Stats::countKeys(counts, keys, true);
  return counts;
}

// The sorted texts of the rows `commands`, each used ten times, make.
vector<string> rowTexts(initializer_list<string_view> commands) {
  Stats::CommandCounts user;
  for (const string_view keys : commands) user.merge(repeated(keys, 10));
  vector<string> texts;
  for (const auto& row : Stats::compareCommands(user, {}).never) texts.push_back(row.text);
  ranges::sort(texts);
  return texts;
}

}  // namespace

TEST(StatsCommands, TargetCharactersCollapse) {
  const auto counts = countsOf({"fa", "Fb", "2tc", "re", "f<Space>", "dw", "3w"});
  EXPECT_EQ(counts.commands, (map<string, int>{
                                 {"f_", 2}, {"F_", 1}, {"2t_", 1}, {"r_", 1}, {"dw", 1}, {"3w", 1}}));
}

TEST(StatsCommands, ATargetMayBeAnyNamedCharacter) {
  const auto counts = countsOf({"f<Bar>", "t<Bslash>", "r<lt>"});
  EXPECT_EQ(counts.commands, (map<string, int>{{"f_", 1}, {"t_", 1}, {"r_", 1}}));
}

TEST(StatsCommands, CommandsTheParserDoesNotKnowCountAsThemselves) {
  const auto counts = countsOf({"yiw", "p", "/foo<CR>"});
  EXPECT_EQ(counts.commands, (map<string, int>{{"yiw", 1}, {"p", 1}, {"/foo<CR>", 1}}));
  EXPECT_EQ(counts.typedChars, 0);
}

TEST(StatsCommands, InsertSplitsIntoEntryKeysAndTypedCharacters) {
  const auto counts = countsOf({"ciwab<BS>c<C-w>é<Space>d<Esc>"});
  EXPECT_EQ(counts.commands, (map<string, int>{{"ciw", 1}, {"<BS>", 1}, {"<C-w>", 1}}));
  // a, b, c, é, <Space>, d.
  EXPECT_EQ(counts.typedChars, 6);
}

TEST(StatsCommands, InsertTextCountsOnlyWhenAsked) {
  Stats::CommandCounts counts;
  Stats::countKeys(counts, "ciwab<BS>c<Esc>w", false);
  EXPECT_EQ(counts.commands, (map<string, int>{{"ciw", 1}, {"w", 1}}));
  EXPECT_EQ(counts.typedChars, 0);
}

TEST(StatsCommands, PressedInsertKeysCountLikeInsertText) {
  Stats::CommandCounts counts;
  Stats::countInsertKeys(counts, "ab<BS>c<C-w>é<Space>d");
  EXPECT_EQ(counts.commands, (map<string, int>{{"<BS>", 1}, {"<C-w>", 1}}));
  EXPECT_EQ(counts.typedChars, 6);
}

TEST(StatsCommands, DisplayCollapsesTypedTextAndKeepsEveryKey) {
  // é, <Space> and d are one stretch.
  EXPECT_EQ(Stats::displayKeys("ciwab<BS>c<C-w>é<Space>d<Esc>"), "ciw⟨2⟩⌫⟨1⟩<C-w>⟨3⟩<Esc>");
  EXPECT_EQ(Stats::displayKeys("o<CR><BS>So_we<CR>x<Esc>2j"), "o↵⌫⟨5⟩↵⟨1⟩<Esc>2j");
  EXPECT_EQ(Stats::displayKeys("f<Space>dw"), "f␣dw");
  EXPECT_EQ(Stats::displayKeys("/foo<CR>"), "/foo↵");
  EXPECT_EQ(Stats::displayKeys(""), "");
}

TEST(StatsCommands, ASequenceCountsEachCommand) {
  const auto counts = countsOf({"2jciwfoo<Esc>w"});
  EXPECT_EQ(counts.commands, (map<string, int>{{"2j", 1}, {"ciw", 1}, {"w", 1}}));
  EXPECT_EQ(counts.typedChars, 3);
}

TEST(StatsCommands, RarelyUsedCommandsAreLeftOut) {
  auto user = repeated("w", 5);
  Stats::countKeys(user, "e", true);
  const auto optimizer = repeated("e", 4);
  const auto compared = Stats::compareCommands(user, optimizer);
  // `w|b` 5 + 0 and `e|ge` 1 + 4 both fall short of ten uses.
  EXPECT_TRUE(compared.more.empty());
  EXPECT_TRUE(compared.less.empty());
}

TEST(StatsCommands, RatiosCompareSharesAndOrderByDistance) {
  Stats::CommandCounts user = repeated("w", 10);
  for (int i = 0; i < 10; i++) Stats::countKeys(user, "e", true);
  Stats::CommandCounts optimizer = repeated("e", 20);
  for (int i = 0; i < 10; i++) Stats::countKeys(optimizer, "dd", true);
  const auto compared = Stats::compareCommands(user, optimizer);

  EXPECT_TRUE(compared.more.empty());
  ASSERT_EQ(compared.never.size(), 1u);
  EXPECT_EQ(compared.never[0].text, "w|b");
  EXPECT_EQ(compared.never[0].ratio, numeric_limits<double>::infinity());

  // `e|ge`: half of the user's commands, two thirds of the optimizer's.
  ASSERT_EQ(compared.less.size(), 2u);
  EXPECT_EQ(compared.less[0].text, "dd");
  EXPECT_EQ(compared.less[0].ratio, 0);
  EXPECT_EQ(compared.less[1].text, "e|ge");
  EXPECT_DOUBLE_EQ(compared.less[1].userShare, 0.5);
  EXPECT_DOUBLE_EQ(compared.less[1].optimizerShare, 2.0 / 3);
  EXPECT_DOUBLE_EQ(compared.less[1].ratio, 0.75);
}

TEST(StatsCommands, SharesNearEqualAreNeitherMoreNorLess) {
  const auto compared = Stats::compareCommands(repeated("w", 10), repeated("w", 30));
  EXPECT_TRUE(compared.more.empty());
  EXPECT_TRUE(compared.less.empty());
}

TEST(StatsCommands, ChangeToWordEndSharesARowWithChangeWord) {
  Stats::CommandCounts user = repeated("cefoo<Esc>", 5);
  for (int i = 0; i < 7; i++) Stats::countKeys(user, "cwfoo<Esc>", true);
  for (int i = 0; i < 12; i++) Stats::countKeys(user, "j", true);
  Stats::CommandCounts optimizer = repeated("j", 12);
  const auto compared = Stats::compareCommands(user, optimizer);

  ASSERT_EQ(compared.never.size(), 1u);
  EXPECT_EQ(compared.never[0].text, "cw|cb");
  EXPECT_EQ(compared.never[0].user, 12);
  EXPECT_EQ(compared.never[0].split, "ce 5 · cw 7");
  ASSERT_EQ(compared.less.size(), 1u);
  EXPECT_EQ(compared.less[0].text, "j|k");
  EXPECT_EQ(compared.less[0].split, "");
}

TEST(StatsCommands, ScreenLineMotionsHaveTheirOwnFamilyEvenWhenCrossingToTheNextBufferLine) {
  // With ten usable columns, crossing from byte 12 of "abcdefghijklm" to
  // "01234567890123456789" lands at byte 2 with gj and byte 12 with j.
  EXPECT_FALSE(Stats::movedWithinLine("gj", {0, 12}, {1, 2}));
  Stats::CommandCounts user = repeated("gj", 10);
  for (int i = 0; i < 10; i++) Stats::countWithinLine(user, "gj");
  const auto compared = Stats::compareCommands(user, repeated("j", 10));

  ASSERT_EQ(compared.never.size(), 1u);
  EXPECT_EQ(compared.never[0].text, "gj|gk");
  EXPECT_EQ(compared.never[0].user, 20);
  EXPECT_EQ(compared.never[0].variants, (vector<string>{"gj", "gj (same line)"}));
  EXPECT_EQ(compared.never[0].split, "gj 10 · gj (same line) 10");
  ASSERT_EQ(compared.less.size(), 1u);
  EXPECT_EQ(compared.less[0].text, "j|k");
}

TEST(StatsCommands, SameLineAnnotationDoesNotChangeTheScreenMotionComparison) {
  for (const auto& [observed, best] : {pair{"gj", "gj"}, pair{"3gk", "2gj"}}) {
    Stats::CommandCounts user;
    for (int i = 0; i < 10; ++i) Stats::countWithinLine(user, observed);
    const auto compared = Stats::compareCommands(user, repeated(best, 10));
    EXPECT_TRUE(compared.never.empty());
    EXPECT_TRUE(compared.less.empty());
    EXPECT_TRUE(compared.more.empty());
  }
}

TEST(StatsCommands, CommandsOnlyTheUserUsesOrderByUse) {
  Stats::CommandCounts user = repeated("x", 12);
  for (int i = 0; i < 15; i++) Stats::countKeys(user, "}", true);
  const auto compared = Stats::compareCommands(user, repeated("dd", 10));
  ASSERT_EQ(compared.never.size(), 2u);
  EXPECT_EQ(compared.never[0].text, "{|}");
  EXPECT_EQ(compared.never[1].text, "x|X");
}

TEST(StatsCommands, TwinsShareARowPerCountBucket) {
  EXPECT_EQ(rowTexts({"j", "1k", "2j", "3k", "4j", "6k", "7j", "40k"}),
            (vector<string>{"j|k", "j|k ×2–3", "j|k ×4–6", "j|k ×7+"}));
  EXPECT_EQ(rowTexts({"2dw", "3db", "de", "dge", "2fa", "3Fb", "t_"}),
            (vector<string>{"de|dge", "dw|db ×2–3", "f_|F_ ×2–3", "t_|T_"}));
}

TEST(StatsCommands, AnOperatorCountMultipliesTheCommandCount) {
  EXPECT_EQ(rowTexts({"d3w", "2d3b", "y2j"}), (vector<string>{"dw|db ×2–3", "dw|db ×4–6", "yj|yk ×2–3"}));
  EXPECT_EQ(countsOf({"2d3wx"}).commands, (map<string, int>{{"2d3w", 1}, {"x", 1}}));
}

TEST(StatsCommands, ZeroIsAMotionNotACount) {
  EXPECT_EQ(rowTexts({"0", "d0"}), (vector<string>{"0", "d0"}));
}

TEST(StatsCommands, APositionCountIsNotBucketed) {
  EXPECT_EQ(rowTexts({"G", "gg", "5G", "120gg", "3|", "|", "50%", "%"}),
            (vector<string>{"%", "% (percent)", "gg|G", "gg|G (line number)", "|", "| (column)"}));
}
