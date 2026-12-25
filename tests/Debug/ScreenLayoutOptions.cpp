// Which window options move a vertical landing away from the captured layout.
// Buffers are split by whether a line wraps and whether one holds a tab. A cell
// reads wrong/modelled, where modelled counts the buffers the layout supports.
// A declined variant is one capture returns nothing for, modelled here with
// Neovim's row widths to show what the guard prevents. A declined row of zeros
// is a guard broader than the motion needs.
//   ./build/tests/vimfy_debug --gtest_also_run_disabled_tests --gtest_filter='ScreenLayoutOptions.*'

#include <gtest/gtest.h>
#include <cstdio>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.VimCore.Upstream.ScreenMotion;
import vf.tests.Utils.NeovimOracle;

using namespace std;

namespace {

constexpr int COLUMNS = 30;
constexpr int TABSTOP = 4;
constexpr int CASES = 1000;
constexpr string_view RESET =
    "columns=30 wrap nonumber norelativenumber numberwidth=4 signcolumn=no foldcolumn=0 statuscolumn= "
    "nolist listchars=tab:>-,trail:-,nbsp:+ nobreakindent breakindentopt= showbreak= nolinebreak tabstop=4 "
    "vartabstop= conceallevel=0 concealcursor= virtualedit= nodiff norightleft nosmoothscroll cpoptions-=n";
constexpr const char* MARK = "lua vim.api.nvim_buf_set_extmark(0, vim.api.nvim_create_namespace('probe'), 0, 0, ";

struct Variant {
  const char* name;
  const char* options;
  string command = "";
  bool declined = false;
  bool list = false;
  bool fixedTabs = true;
  bool unevenRows = false;
};

enum Shape { SHORT, WRAPPED, TABS, SHAPE_COUNT };
constexpr array<const char*, SHAPE_COUNT> SHAPE_NAMES = {"short", "wrapped", "tabs"};

struct Step {
  string keys;
  char motion;
  int count;
};

struct Case {
  Lines lines;
  Pos start;
  vector<Step> steps;
};

Lines randomLines(mt19937& rng, Shape shape, int width) {
  auto pick = [&](int lo, int hi) { return uniform_int_distribution<int>(lo, hi)(rng); };
  for (;;) {
    Lines lines;
    bool tabs = false;
    const int height = pick(1, 5);
    for (int row = 0; row < height; ++row) {
      string line(pick(0, 3) == 0 ? pick(1, 4) : 0, ' ');
      const int length = pick(0, shape == SHORT ? width : 3 * width);
      while (ssize(line) < length) {
        const int kind = pick(0, 19);
        if (kind < 3) line += ' ';
        else if (kind == 3) line += ",.-;"[pick(0, 3)];
        else if (kind == 4 && shape == TABS) line += '\t';
        else line += static_cast<char>('a' + pick(0, 4));
      }
      if (shape == SHORT) line.resize(min<int>(ssize(line), width));
      tabs |= line.contains('\t');
      lines.push_back(line);
    }
    const bool wrapped = VimCore::ScreenLines(lines, {true, width, width, TABSTOP}).hasWrappedLines();
    if (shape == SHORT && !wrapped) return lines;
    if (shape == WRAPPED && wrapped) return lines;
    if (shape == TABS && tabs) return lines;
  }
}

Case randomCase(mt19937& rng, Shape shape, int width) {
  auto pick = [&](int lo, int hi) { return uniform_int_distribution<int>(lo, hi)(rng); };
  Case c;
  c.lines = randomLines(rng, shape, width);
  c.start.line = pick(0, ssize(c.lines) - 1);
  c.start.col = pick(0, max(0, c.lines[c.start.line].lastCol()));
  if (pick(0, 9) == 0) c.steps.push_back({"$", '$', 1});
  const int length = pick(1, 4);
  for (int i = 0; i < length; ++i) {
    const int kind = pick(0, 9);
    const int count = pick(0, 3) == 0 ? pick(2, 3) : 1;
    const string prefix = count > 1 ? to_string(count) : "";
    if (kind < 3) c.steps.push_back({prefix + "gj", 'J', count});
    else if (kind < 6) c.steps.push_back({prefix + "gk", 'K', count});
    else if (kind == 6) c.steps.push_back({prefix + "j", 'j', count});
    else if (kind == 7) c.steps.push_back({prefix + "k", 'k', count});
    else if (kind == 8) c.steps.push_back({"l", 'l', 1});
    else c.steps.push_back({"h", 'h', 1});
  }
  return c;
}

// :normal drops the rest of the keys after a failed motion.
pair<Pos, string> model(const Case& c, const VimCore::ScreenLines& screen) {
  Pos pos = c.start;
  int desired = screen.cursorDisplayCol(pos);
  string keys;
  for (const Step& step : c.steps) {
    keys += step.keys;
    const int lastLine = ssize(c.lines) - 1;
    const int lastCol = c.lines[pos.line].lastCol();
    switch (step.motion) {
      case '$':
        pos.col = max(0, lastCol);
        desired = TARGETCOL_EOL;
        break;
      case 'l': case 'h': {
        const int col = pos.col + (step.motion == 'l' ? 1 : -1);
        if (col < 0 || col > lastCol) return {pos, keys};
        pos.col = col;
        desired = screen.cursorDisplayCol(pos);
        break;
      }
      case 'j': case 'k': {
        const int line = clamp(pos.line + (step.motion == 'j' ? step.count : -step.count), 0, lastLine);
        if (line == pos.line) return {pos, keys};
        pos.line = line;
        pos.col = screen.byteColAtDisplayCol(line, desired);
        break;
      }
      default: {
        const auto result = screen.motion(pos, desired, step.motion == 'J' ? step.count : -step.count);
        if (!result) return {pos, keys};
        pos = result->pos;
        desired = result->desiredDisplayCol;
        if (!result->completed) return {pos, keys};
      }
    }
  }
  return {pos, keys};
}

string optionsFor(const Variant& v) {
  string options = string(RESET) + " " + v.options + " | call clearmatches()";
  if (!v.command.empty()) options += " | " + v.command;
  return options;
}

// The row widths as Neovim wraps them: g$ ends the first row and gj advances by a continuation row.
ScreenLayout measuredLayout(NeovimOracle& oracle, const Variant& v) {
  ScreenLayout layout{false, COLUMNS, COLUMNS, v.fixedTabs ? TABSTOP : 0, v.list, v.unevenRows};
  if (string_view(v.options).contains("nowrap")) return layout;
  const string gutters = optionsFor(Variant{v.name, v.options});
  const Lines line{string(200, 'x')};
  layout.wrap = true;
  layout.firstWidth = oracle.simulate(line, 0, 0, "g$", gutters).col + 1;
  layout.continuationWidth = oracle.simulate(line, 0, 0, "gj", gutters).col;
  return layout;
}

constexpr const char* CONCEAL_MARKS =
    "lua local ns = vim.api.nvim_create_namespace('probe'); "
    "for row, line in ipairs(vim.api.nvim_buf_get_lines(0, 0, -1, false)) do if #line > 3 then "
    "vim.api.nvim_buf_set_extmark(0, ns, row - 1, 1, {end_col = math.min(7, #line), conceal = ''}) end end";

}  // namespace

TEST(ScreenLayoutOptions, DISABLED_LandingsAgainstNeovim) {
  NeovimOracle oracle;
  const Variant variants[] = {
      {"base", ""},
      {"nowrap", "nowrap"},
      {"number", "number"},
      {"signcolumn=yes", "signcolumn=yes"},
      {"foldcolumn=2", "foldcolumn=2"},
      {"number cpo+=n", "number cpoptions+=n"},
      {"relativenumber cpo+=n", "relativenumber cpoptions+=n"},
      {"signcolumn=yes cpo+=n", "number signcolumn=yes cpoptions+=n"},
      {"smoothscroll", "smoothscroll"},
      {"eol virtual text", "", string(MARK) + "{virt_text = {{'XX'}}, virt_text_pos = 'eol'})"},
      {"overlay virtual text", "", string(MARK) + "{virt_text = {{'XX'}}, virt_text_pos = 'overlay'})"},
      {"virtual lines", "", string(MARK) + "{virt_lines = {{{'XX'}}}})"},
      {"statuscolumn", "number statuscolumn=%l\\ "},
      {"statuscolumn with signs", "number signcolumn=yes statuscolumn=%s%l\\ "},
      {"signcolumn=number cpo+=n", "number signcolumn=number cpoptions+=n"},
      {"diff", "diff"},
      {"rightleft", "rightleft"},
      {"virtualedit=block", "virtualedit=block"},
      {"virtualedit=insert", "virtualedit=insert"},
      {"extmark conceal nowrap", "conceallevel=2 concealcursor=nvic nowrap", CONCEAL_MARKS},
      {"extmark conceal", "conceallevel=2 concealcursor=", CONCEAL_MARKS},
      {"extmark conceal concealcursor=vic", "conceallevel=2 concealcursor=vic", CONCEAL_MARKS},
      {"match conceal", "conceallevel=2 concealcursor=", "call matchadd('Conceal', '[ab ]')"},
      {"concealed lines", "conceallevel=2 concealcursor=",
       string(MARK) + "{end_row = 1, end_col = 0, conceal_lines = ''})"},
      {"linebreak nowrap", "linebreak nowrap"},
      {"breakindent nowrap", "breakindent nowrap"},
      {"showbreak nowrap", "showbreak=>> nowrap"},
      {"together", "number signcolumn=yes statuscolumn=%s%l\\  virtualedit=block diff rightleft conceallevel=2 "
                   "concealcursor=vic",
       CONCEAL_MARKS},
      {"together nowrap", "nowrap linebreak breakindent showbreak=>> number statuscolumn=%l\\  virtualedit=insert "
                          "diff rightleft conceallevel=2 concealcursor=nvic",
       CONCEAL_MARKS},
      {"list", "list", "", false, true},
      {"list with eol in listchars", "list listchars=tab:>-,eol:$", "", false, true},
      {"list with a blank tab listchar", "list listchars=tab:\\ \\ ,trail:-", "", false, true},
      {"list nowrap", "list nowrap", "", false, true},
      {"list number cpo+=n", "list number cpoptions+=n", "", false, true},
      {"list together", "list number signcolumn=yes statuscolumn=%s%l\\  virtualedit=block diff rightleft "
                        "conceallevel=2 concealcursor=vic",
       CONCEAL_MARKS, false, true},
      {"list without a tab listchar", "list listchars=eol:$", "", false, true, false},
      {"vartabstop", "vartabstop=2,6", "", false, false, false},
      {"vartabstop nowrap", "vartabstop=2,6 nowrap", "", false, false, false},
      {"list vartabstop number cpo+=n", "list vartabstop=2,6 number cpoptions+=n", "", false, true, false},
      {"declined: list modelled as nolist", "list", "", true},
      {"declined: no tab listchar, fixed stops", "list listchars=eol:$", "", true, true},
      {"declined: vartabstop, fixed stops", "vartabstop=2,6", "", true},
      {"linebreak", "linebreak", "", false, false, true, true},
      {"breakindent", "breakindent", "", false, false, true, true},
      {"breakindent shift", "breakindent breakindentopt=shift:2", "", false, false, true, true},
      {"showbreak", "showbreak=>>", "", false, false, true, true},
      {"linebreak number cpo+=n", "linebreak number cpoptions+=n", "", false, false, true, true},
      {"all row options with list", "linebreak breakindent showbreak=>> list", "", false, true, true, true},
      {"all row options without fixed tabs", "linebreak breakindent showbreak=>> list listchars=eol:$ "
                                             "vartabstop=2,6", "", false, true, false, true},
      {"declined: linebreak, even rows", "linebreak", "", true},
      {"declined: breakindent, even rows", "breakindent", "", true},
      {"declined: breakindent shift, even rows", "breakindent breakindentopt=shift:2", "", true},
      {"declined: showbreak, even rows", "showbreak=>>", "", true},
      {"declined: extmark conceal concealcursor=n", "conceallevel=2 concealcursor=n", CONCEAL_MARKS, true},
      {"declined: match conceal concealcursor=n", "conceallevel=2 concealcursor=n",
       "call matchadd('Conceal', '[ab ]')", true},
      {"declined: concealed lines concealcursor=n", "conceallevel=2 concealcursor=n",
       string(MARK) + "{end_row = 1, end_col = 0, conceal_lines = ''})", true},
      {"declined: inline text", "", string(MARK) + "{virt_text = {{'XX'}}, virt_text_pos = 'inline'})", true},
      {"declined: closed fold", "foldmethod=manual foldenable", "silent! 1,2fold", true},
      {"declined: virtualedit=onemore", "virtualedit=onemore", "", true},
      {"declined: virtualedit=all", "virtualedit=all", "", true},
      {"declined: statuscolumn cpo+=n", "number statuscolumn=%l\\  cpoptions+=n", "", true},
  };

  printf("%-42s %7s", "variant", "widths");
  for (const char* shape : SHAPE_NAMES) printf(" %12s", shape);
  printf("\n");
  int supportedWrong = 0;
  for (const Variant& v : variants) {
    const string options = optionsFor(v);
    const ScreenLayout layout = measuredLayout(oracle, v);
    printf("%-42s %4d/%2d", v.name, layout.firstWidth, layout.continuationWidth);
    vector<string> examples;
    for (int shape = 0; shape < SHAPE_COUNT; ++shape) {
      mt19937 rng(1234 + shape);
      int wrong = 0, modelled = 0;
      for (int i = 0; i < CASES; ++i) {
        const Case c = randomCase(rng, static_cast<Shape>(shape), layout.firstWidth);
        const VimCore::ScreenLines screen(c.lines, layout);
        if (!screen.supported()) continue;
        ++modelled;
        const auto [expected, keys] = model(c, screen);
        const auto observed = oracle.simulate(c.lines, c.start.line, c.start.col, keys, options);
        if (expected == Pos(observed.row, observed.col)) continue;
        if (wrong++ == 0) {
          ostringstream out;
          out << "  " << SHAPE_NAMES[shape] << ": " << c.lines << " from (" << c.start.line << ","
              << c.start.col << ") " << keys << " model (" << expected.line << "," << expected.col
              << ") neovim (" << observed.row << "," << observed.col << ")";
          examples.push_back(out.str());
        }
      }
      if (!v.declined) supportedWrong += wrong;
      printf(" %8d/%3d", wrong, modelled);
    }
    printf("\n");
    for (const string& example : examples) printf("%s\n", example.c_str());
  }
  EXPECT_EQ(supportedWrong, 0);
}
