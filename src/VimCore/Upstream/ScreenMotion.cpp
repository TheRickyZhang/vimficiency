// Adapted from Neovim's nv_screengo and the nowrap branch of nv_g_cmd.
// https://github.com/vim/vim/blob/v9.1.0000/src/normal.c#L2183
// https://github.com/neovim/neovim/blob/7fea6d0e7c2e5929733a5bcc7b478fd8544a873b/src/nvim/normal.c#L2464-L2603
// https://github.com/neovim/neovim/blob/7fea6d0e7c2e5929733a5bcc7b478fd8544a873b/src/nvim/normal.c#L5502-L5532
module;
#include <cassert>

module vf.VimCore.Upstream.ScreenMotion;

import std.compat;
import vf.Types.CursorPos;

namespace VimCore {
namespace {

bool printableAscii(char c) {
  return c >= ' ' && c <= '~';
}

// The number column can occupy the first screen row but leave the continuation
// rows wider. The padded width ends at the right edge of the final screen row.
std::int64_t paddedWidth(int lineWidth, const ScreenLayout& layout) {
  std::int64_t overflow = std::max(0, lineWidth - layout.firstWidth);
  std::int64_t rows = (overflow + layout.continuationWidth - 1) / layout.continuationWidth;
  return layout.firstWidth + rows * layout.continuationWidth;
}

std::int64_t nextTab(std::int64_t cell, int tabstop) {
  return cell + tabstop - cell % tabstop;
}

}  // namespace

bool screenLineSupported(std::string_view line, const ScreenLayout& layout) {
  return ScreenLine::measure(line, layout).has_value();
}

std::optional<ScreenLine> ScreenLine::measure(std::string_view line, const ScreenLayout& layout) {
  if (line.size() >= TARGETCOL_EOL ||
      !std::ranges::all_of(line, [](char c) { return printableAscii(c) || c == '\t'; })) return std::nullopt;
  const int bytes = static_cast<int>(line.size());
  ScreenLine result{bytes, bytes, {}};
  for (auto tab = line.find('\t'); tab != line.npos; tab = line.find('\t', tab + 1)) {
    if (layout.tabstop <= 0) return std::nullopt;
    const int byte = static_cast<int>(tab);
    const int firstCell = result.cells - (bytes - byte);
    const std::int64_t after = nextTab(firstCell, layout.tabstop);
    const auto width = after + (bytes - byte - 1);
    if (width >= TARGETCOL_EOL) return std::nullopt;
    const int lastCell = static_cast<int>(after - 1);
    result.tabs.push_back({byte, firstCell, lastCell, layout.list ? firstCell : lastCell});
    result.cells = static_cast<int>(width);
  }
  if (layout.unevenRows && result.cells > layout.firstWidth) return std::nullopt;
  return result;
}

int ScreenLine::cursorDisplayCol(int byteCol) const {
  assert(byteCol >= 0 && byteCol <= bytes);
  if (tabs.empty()) return byteCol;
  const auto tab = std::ranges::lower_bound(tabs, byteCol, {}, &Tab::byte);
  if (tab == tabs.end()) return cells - (bytes - byteCol);
  if (tab->byte == byteCol) return tab->cursorCell;
  return tab->firstCell - (tab->byte - byteCol);
}

int ScreenLine::byteColAtDisplayCol(int desired) const {
  if (desired <= 0) return 0;
  if (desired >= cells) return std::max(0, bytes - 1);
  if (tabs.empty()) return desired;
  const auto tab = std::ranges::lower_bound(tabs, desired, {}, &Tab::lastCell);
  if (tab == tabs.end()) return bytes - (cells - desired);
  if (desired >= tab->firstCell) return tab->byte;
  return tab->byte - (tab->firstCell - desired);
}

std::optional<int> cursorDisplayCol(std::string_view line, int byteCol, const ScreenLayout& layout) {
  if (byteCol < 0 || static_cast<std::size_t>(byteCol) > line.size()) return std::nullopt;
  auto measured = ScreenLine::measure(line, layout);
  if (!measured) return std::nullopt;
  return measured->cursorDisplayCol(byteCol);
}

ScreenLines::ScreenLines(const Lines& lines, const ScreenLayout& layout) : layout_(layout) {
  if (!layout.known() || lines.size() > TARGETCOL_EOL) return;
  lines_.reserve(lines.size());
  for (const auto& line : lines) {
    auto measured = ScreenLine::measure(line, layout);
    if (!measured) {
      lines_.clear();
      wrapped_ = false;
      return;
    }
    if (layout.wrap && measured->cells > layout.firstWidth) wrapped_ = true;
    lines_.push_back(std::move(*measured));
  }
}

int ScreenLines::cursorDisplayCol(Pos pos) const {
  assert(pos.line >= 0 && static_cast<std::size_t>(pos.line) < lines_.size());
  return lines_[pos.line].cursorDisplayCol(pos.col);
}

int ScreenLines::byteColAtDisplayCol(int row, int desired) const {
  assert(row >= 0 && static_cast<std::size_t>(row) < lines_.size());
  return lines_[row].byteColAtDisplayCol(desired);
}

std::optional<ScreenMotionResult> ScreenLines::motion(Pos origin, int desiredDisplayCol, int signedCount) const {
  if (origin.line < 0 || static_cast<std::size_t>(origin.line) >= lines_.size() ||
      origin.col < 0 || origin.col > lines_[origin.line].bytes) return std::nullopt;
  ScreenMotionResult result{origin, desiredDisplayCol, true};
  if (signedCount == 0) return result;
  const int lastLine = static_cast<int>(lines_.size()) - 1;
  if (!layout_.wrap) {
    auto dest = std::clamp<std::int64_t>(static_cast<std::int64_t>(origin.line) + signedCount, 0, lastLine);
    result.completed = dest != origin.line;
    if (result.completed) {
      result.pos.line = static_cast<int>(dest);
      result.pos.col = byteColAtDisplayCol(result.pos.line, desiredDisplayCol);
    }
    return result;
  }

  const std::int64_t width1 = layout_.firstWidth;
  const std::int64_t width2 = layout_.continuationWidth;
  auto width = paddedWidth(lines_[origin.line].cells, layout_);
  std::int64_t want = desiredDisplayCol;
  if (desiredDisplayCol == TARGETCOL_EOL) {
    want = paddedWidth(cursorDisplayCol(origin) + 1, layout_) - 1;
  } else {
    want = std::min(want, width - 1);
  }

  const bool down = signedCount > 0;
  auto remaining = std::abs(static_cast<std::int64_t>(signedCount));
  while (remaining > 0) {
    // A counted gj/gk resolves tabs and clamps the byte column only once, after
    // all steps. Within one buffer line the intervening wants differ by width2.
    const auto within = down ? std::max<std::int64_t>(0, (width - 1 - want) / width2)
                             : (want < width1 ? 0 : (want - width1) / width2 + 1);
    const auto steps = std::min(remaining, within);
    want += (down ? steps : -steps) * width2;
    remaining -= steps;
    if (remaining == 0) break;

    if (down ? result.pos.line == lastLine : result.pos.line == 0) {
      result.completed = false;
      break;
    }
    result.pos.line += down ? 1 : -1;
    width = paddedWidth(lines_[result.pos.line].cells, layout_);
    if (down) {
      want %= width2;
      if (want >= width1) want -= width2;
    } else {
      want += width - width1;
    }
    --remaining;
  }

  if (want >= TARGETCOL_EOL || want < std::numeric_limits<int>::min()) return std::nullopt;
  const int finalWant = static_cast<int>(want);
  result.pos.col = byteColAtDisplayCol(result.pos.line, finalWant);
  if (result.pos.col > 0 && cursorDisplayCol(result.pos) > want) {
    // A cursor sits on the last cell of a split tab. Neovim backs up one byte
    // when the requested cell is in the right half of the screen row.
    const bool rightHalf = want < width1 ? want > width1 / 2 : (want - width1) % width2 > width2 / 2;
    if (rightHalf) --result.pos.col;
  }
  result.desiredDisplayCol = desiredDisplayCol == TARGETCOL_EOL ? TARGETCOL_EOL : finalWant;
  return result;
}

}  // namespace VimCore
