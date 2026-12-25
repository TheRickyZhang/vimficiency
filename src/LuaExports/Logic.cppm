export module vf.LuaExports.Logic;

import std.compat;
import vf.LuaExports.Common;
import vf.LuaExports.Payload;
import vf.Optimizer.Analyze;
import vf.Optimizer.OptimizerParamOverrides;
import vf.Types.Lines;
import vf.Types.NavContext;

export namespace VF::LuaExports::logic {

Expected<OptimizerParamOverrides> parseOverrides(std::string_view text);

template <typename Request>
Expected<IndentOptions> decodeIndentOptions(const Request& request) {
  if (!request.has_indent()) return IndentOptions{.shiftwidth = VimOptions::shiftwidth()};
  const auto& in = request.indent();
  if (in.tabstop() < 1 || in.tabstop() > 9999 || in.shiftwidth() < 0)
    return unexpectedError("Invalid buffer indentation widths");
  return IndentOptions{in.autoindent(), in.expandtab(), in.copyindent(), in.tabstop(), in.shiftwidth()};
}

template <typename Message>
void encodeIndentOptions(Message& out, const IndentOptions& options) {
  out.set_autoindent(options.autoindent);
  out.set_expandtab(options.expandtab);
  out.set_copyindent(options.copyindent);
  out.set_tabstop(options.tabstop);
  out.set_shiftwidth(options.shiftwidth);
}

template <typename Request>
Expected<ScreenLayout> decodeScreen(const Request& r) {
  if (!r.has_screen()) return ScreenLayout{};
  const auto& s = r.screen();
  if (s.first_width() <= 0 || s.continuation_width() < s.first_width() ||
      s.tabstop() < 0 || s.tabstop() > 9999 || s.checked_radius() < 0) {
    return unexpectedError("Invalid screen layout");
  }
  return ScreenLayout{.wrap = s.wrap(), .firstWidth = s.first_width(),
                      .continuationWidth = s.continuation_width(), .tabstop = s.tabstop(),
                      .list = s.list(), .unevenRows = s.uneven_rows()};
}

template <typename Message>
void encodeScreen(Message& out, const ScreenLayout& s) {
  out.set_wrap(s.wrap);
  out.set_first_width(s.firstWidth);
  out.set_continuation_width(s.continuationWidth);
  out.set_tabstop(s.tabstop);
  out.set_list(s.list);
  out.set_uneven_rows(s.unevenRows);
}

template <typename Request>
Expected<SessionEnds> decodeSessionEnds(const Request& r) {
  if (r.window_height() < 0 || r.scroll_amount() < 0)
    return unexpectedError("window_height and scroll_amount must be non-negative");
  auto indent = decodeIndentOptions(r);
  if (!indent) return std::unexpected(indent.error());
  auto screen = decodeScreen(r);
  if (!screen) return std::unexpected(screen.error());
  return SessionEnds{
      .startRow = r.start_row(), .startCol = r.start_col(),
      .endRow = r.end_row(), .endCol = r.end_col(),
      .windowHeight = r.window_height(), .scrollAmount = r.scroll_amount(), .indent = *indent,
      .screen = *screen, .screenCheckedRadius = r.screen().checked_radius(),
      .startCurswant = r.has_start_curswant() ? std::optional(r.start_curswant()) : std::nullopt,
  };
}

// Owning decode of a search request, so the value outlives the request bytes
// on an async worker. Analyze and Explore carry the same nested search message.
template <typename Request>
Expected<SearchInputs> decodeSearchRequest(const Request& request) {
  if (request.deadline_ms() < 0) return unexpectedError("deadline_ms must be non-negative");
  const auto& r = request.search();
  auto initialLines = payload::linesFrom(r.initial_lines());
  if (!initialLines) return std::unexpected(initialLines.error());
  auto goalLines = payload::linesFrom(r.goal_lines());
  if (!goalLines) return std::unexpected(goalLines.error());
  auto overrides = parseOverrides(r.optimizer_overrides());
  if (!overrides) return std::unexpected(overrides.error());

  auto ends = decodeSessionEnds(r);
  if (!ends) return std::unexpected(ends.error());
  SearchSlice slice;
  slice.initialLines = std::move(*initialLines);
  slice.goalLines = std::move(*goalLines);
  slice.ends = *ends;
  slice.hasLinesAbove = r.has_lines_above();
  slice.hasLinesBelow = r.has_lines_below();
  slice.userSeq = r.user_seq();
  slice.userTyped = r.user_typed();
  return searchInputs(std::move(slice), std::move(*overrides));
}

struct KeyEvent {
  std::string mode;
  std::string keyTyped;
};

std::string buildKeySequence(std::span<const KeyEvent> events);

// Keys in notation that Neovim read as typed (`fed` false), or that a plugin
// fed as if typed (`fed` true).
struct KeyInput {
  std::string keys;
  bool fed;
  // Insert text: pressed in an insert without ending it.
  bool insert;
};

struct TypedKeys {
  std::string typed;
  // Of `typed`, the insert text.
  std::string typedInsert;
};

// The keys pressed for one CmdAtom, from what Neovim read as typed, in order.
// A plugin that feeds keys as typed (which-key re-feeding what it read with
// getchar()) makes Neovim read them again; those reads are not presses.
TypedKeys typedKeys(std::span<const KeyInput> inputs);
int manualEvictReason(
    int startRow,
    int cursorRow,
    int64_t lastKeyTimeNs,
    bool hasLastKey,
    int64_t nowNs,
    int maxSearchLines,
    int manualIdleTimeoutSeconds);

}  // namespace VF::LuaExports::logic
