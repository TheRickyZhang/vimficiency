export module vf.VimCore.Upstream.ScreenMotion;

import std.compat;
import vf.Types.Lines;
export import vf.Types.NavContext;
import vf.Types.Pos;

namespace VimCore {

struct ScreenLine {
  struct Tab {
    int byte;
    int firstCell;
    int lastCell;
    int cursorCell;
  };
  int bytes;
  int cells;
  std::vector<Tab> tabs;

  static std::optional<ScreenLine> measure(std::string_view line, const ScreenLayout& layout);
  int cursorDisplayCol(int byteCol) const;
  int byteColAtDisplayCol(int desired) const;
};

}  // namespace VimCore

export namespace VimCore {

struct ScreenMotionResult {
  Pos pos;
  int desiredDisplayCol;
  bool completed;
};

bool screenLineSupported(std::string_view line, const ScreenLayout& layout);
std::optional<int> cursorDisplayCol(std::string_view line, int byteCol, const ScreenLayout& layout);

// The desired column follows Neovim's zero-based curswant, including TARGETCOL_EOL.
// A count that runs past the buffer can still move the cursor before it fails.
class ScreenLines {
 public:
  ScreenLines(const Lines& lines, const ScreenLayout& layout);
  inline bool supported() const { return !lines_.empty(); }
  inline bool hasWrappedLines() const { return wrapped_; }
  int cursorDisplayCol(Pos pos) const;
  int byteColAtDisplayCol(int row, int desired) const;
  std::optional<ScreenMotionResult> motion(Pos origin, int desiredDisplayCol, int signedCount) const;

 private:
  ScreenLayout layout_;
  std::vector<ScreenLine> lines_;
  bool wrapped_ = false;
};

}  // namespace VimCore
