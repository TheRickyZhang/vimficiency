#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.VimCore.Upstream.ScreenMotion;
import vf.tests.Utils.NeovimOracle;

TEST(ScreenMotion, HardWrappedRowsMatchNeovim) {
  NeovimOracle oracle;
  const Lines lines{"01234567890123456789012345", "a\tb", "", "012345678901", "\tX\tY"};
  struct Case {
    Pos start;
    bool endOfLine;
    std::vector<int> counts;
  };
  const Case cases[] = {
      {{0, 9}, false, {-1, 1, 2, -2}},
      {{0, 5}, false, {2, 1, 1, -2, -1}},
      {{0, 0}, true, {-1, 1, 3, -3, -9}},
      {{1, 1}, false, {-1, 1, 2, 1, -3}},
      {{3, 0}, false, {1, 1, 5, -9}},
  };
  for (bool wrap : {false, true}) {
    for (bool numberGutter : {false, true}) {
      const ScreenLayout layout{wrap, numberGutter ? 8 : 12, 12, 8};
      const VimCore::ScreenLines screen(lines, layout);
      ASSERT_TRUE(screen.supported());
      std::string options = "columns=12 nonumber norelativenumber signcolumn=no foldcolumn=0 "
                            "nolist nobreakindent showbreak= nolinebreak tabstop=8";
      options += wrap ? " wrap" : " nowrap";
      options += numberGutter ? " number numberwidth=4 cpoptions+=n" : " cpoptions-=n";
      for (const auto& test : cases) {
        Pos pos = test.start;
        int desired = screen.cursorDisplayCol(pos);
        std::string seq;
        if (test.endOfLine) {
          seq = "$";
          pos.col = lines[pos.line].lastCol();
          desired = TARGETCOL_EOL;
        }
        for (int count : test.counts) {
          seq += std::to_string(std::abs(count)) + (count > 0 ? "gj" : "gk");
          SCOPED_TRACE(options + " " + seq);
          const auto result = screen.motion(pos, desired, count);
          ASSERT_TRUE(result);
          const auto observed = oracle.simulate(lines, test.start.line, test.start.col, seq, options);
          EXPECT_EQ(result->pos.line, observed.row);
          EXPECT_EQ(result->pos.col, observed.col);
          if (test.endOfLine) EXPECT_EQ(result->desiredDisplayCol, TARGETCOL_EOL);
          if (!result->completed) break;  // :normal stops feeding keys on a failed motion.
          pos = result->pos;
          desired = result->desiredDisplayCol;
        }
      }
    }
  }
}

TEST(ScreenMotion, UnequalGuttersPreserveNegativeDesiredColumn) {
  const Lines lines{"01234567890123456789"};
  const VimCore::ScreenLines screen(lines, {true, 8, 12, 8});
  ASSERT_TRUE(screen.hasWrappedLines());
  auto up = screen.motion({0, 9}, 9, -1);
  ASSERT_TRUE(up);
  EXPECT_EQ(up->pos.col, 0);
  EXPECT_EQ(up->desiredDisplayCol, -3);
  auto down = screen.motion(up->pos, up->desiredDisplayCol, 1);
  ASSERT_TRUE(down);
  EXPECT_EQ(down->pos.col, 9);
}

TEST(ScreenMotion, TabLandingsAtAndPastTheScreenRowMidpointMatchNeovim) {
  NeovimOracle oracle;
  const std::string row(12, 'x');
  const std::string options = "columns=12 wrap nonumber norelativenumber signcolumn=no foldcolumn=0 "
                              "nolist nobreakindent showbreak= nolinebreak tabstop=12";
  for (const Lines& lines : {Lines{row, "aa\tz"}, Lines{row + "aa\tz"}}) {
    const VimCore::ScreenLines screen(lines, {true, 12, 12, 12});
    for (const int col : {6, 7}) {
      SCOPED_TRACE(::testing::Message() << "lines=" << lines << " col=" << col);
      const Pos origin(0, col);
      const auto result = screen.motion(origin, screen.cursorDisplayCol(origin), 1);
      ASSERT_TRUE(result);
      const auto observed = oracle.simulate(lines, 0, col, "gj", options);
      EXPECT_EQ(result->pos, Pos(observed.row, observed.col));
    }
  }
}

TEST(ScreenMotion, CountsAtBufferEndsAndRepresentability) {
  const Lines lines{"ab", "cd"};
  for (bool wrap : {false, true}) {
    const VimCore::ScreenLines screen(lines, {wrap, 12, 12, 8});
    EXPECT_FALSE(screen.hasWrappedLines());
    auto end = screen.motion({0, 1}, 1, std::numeric_limits<int>::max());
    ASSERT_TRUE(end);
    EXPECT_EQ(end->pos, Pos(1, 1));
    EXPECT_EQ(end->completed, !wrap);
    auto start = screen.motion(end->pos, end->desiredDisplayCol, std::numeric_limits<int>::min());
    ASSERT_TRUE(start);
    EXPECT_EQ(start->pos, Pos(0, 1));
    EXPECT_EQ(start->completed, !wrap);
  }
  EXPECT_FALSE(VimCore::ScreenLines(lines, {}).supported());
  EXPECT_FALSE(VimCore::ScreenLines(Lines{"é"}, {true, 12, 12, 8}).supported());
  EXPECT_FALSE(VimCore::ScreenLines(Lines{"\t\t"}, {true, 12, 12, TARGETCOL_EOL}).supported());
  EXPECT_FALSE(VimCore::screenLineSupported("x\r", {true, 12, 12, 8}));
}

TEST(ScreenMotion, TabsWithoutFixedStopsAreUnsupported) {
  const ScreenLayout unfixedTabs{true, 12, 12, 0};
  EXPECT_TRUE(unfixedTabs.known());
  EXPECT_TRUE(VimCore::screenLineSupported("ab", unfixedTabs));
  EXPECT_FALSE(VimCore::screenLineSupported("a\tb", unfixedTabs));
  EXPECT_TRUE(VimCore::ScreenLines(Lines{"ab", "cd"}, unfixedTabs).supported());
  EXPECT_FALSE(VimCore::ScreenLines(Lines{"ab", "c\td"}, unfixedTabs).supported());
}

TEST(ScreenMotion, UnevenRowsSupportOnlyLinesThatFitOneRow) {
  const std::string wide(13, 'x');
  const ScreenLayout uneven{true, 12, 12, 8, false, true};
  EXPECT_TRUE(VimCore::screenLineSupported(std::string(12, 'x'), uneven));
  EXPECT_TRUE(VimCore::screenLineSupported("a\tbcd", uneven));
  EXPECT_FALSE(VimCore::screenLineSupported(wide, uneven));
  EXPECT_FALSE(VimCore::screenLineSupported("abcde\t\tx", uneven));
  EXPECT_TRUE(VimCore::screenLineSupported(wide, {true, 12, 12, 8}));
}

TEST(ScreenMotion, OneRowLinesIgnoreLinebreakBreakindentAndShowbreakLikeNeovim) {
  NeovimOracle oracle;
  const Lines lines{"  aa bb, cc", "dd-ee ff", "  gg hh ii"};
  const VimCore::ScreenLines screen(lines, {true, 12, 12, 8, false, true});
  ASSERT_TRUE(screen.supported());
  for (const char* option : {"linebreak", "breakindent", "showbreak=>>", "linebreak breakindent showbreak=>>"}) {
    SCOPED_TRACE(option);
    const std::string options = std::string("columns=12 wrap nonumber norelativenumber signcolumn=no foldcolumn=0 "
                                            "nolist nobreakindent showbreak= nolinebreak tabstop=8 ") + option;
    const Pos origin(0, 9);
    const auto down = screen.motion(origin, screen.cursorDisplayCol(origin), 2);
    ASSERT_TRUE(down);
    const auto observed = oracle.simulate(lines, 0, 9, "2gj", options);
    EXPECT_EQ(down->pos, Pos(observed.row, observed.col));
  }
}

TEST(ScreenMotion, ListRestsTheCursorOnATabsFirstCellLikeNeovim) {
  NeovimOracle oracle;
  const Lines lines{"a\tbc", "0123456789", "x\ty"};
  const std::string options = "columns=12 wrap nonumber norelativenumber signcolumn=no foldcolumn=0 "
                              "nobreakindent showbreak= nolinebreak tabstop=8 listchars=tab:>-";
  for (bool list : {false, true}) {
    const VimCore::ScreenLines screen(lines, {true, 12, 12, 8, list});
    for (const int count : {1, 2}) {
      SCOPED_TRACE(::testing::Message() << "list=" << list << " count=" << count);
      const Pos tab(0, 1);
      const auto result = screen.motion(tab, screen.cursorDisplayCol(tab), count);
      ASSERT_TRUE(result);
      const auto observed = oracle.simulate(
          lines, 0, 1, std::to_string(count) + "gj", options + (list ? " list" : " nolist"));
      EXPECT_EQ(result->pos, Pos(observed.row, observed.col));
    }
  }
}
