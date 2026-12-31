export module vf.Optimizer.DiffPlanner.BufferDeleteIndex;

import std.compat;
export import vf.Optimizer.NavOptimizer.BufferNavIndex;
export import vf.Types.LandingType;

export {

namespace VimDiff {

// BufferNavIndex landings in the planner's flat offsets, with the line table that
// turns a landing into the end of its delete. A word delete is only offered
// inside the cursor's line: across a line break Vim's result depends on the
// text before the cursor.
class BufferDeleteIndex {
public:
  BufferDeleteIndex(const BufferNavIndex& landings, const std::string& text);

  inline int size() const { return (int)lineOf_.size() - 1; }
  inline int lineCount() const { return (int)lineBegin_.size(); }
  inline int lineOf(int p) const { return lineOf_[p]; }
  inline int lineBegin(int line) const { return lineBegin_[line]; }
  // The line break's offset, or size() on the last line.
  inline int lineEnd(int line) const { return lineEnd_[line]; }
  inline bool blankLine(int line) const { return blankLine_[line]; }

  // Lines that start a paragraph, ascending, then lineCount().
  inline const std::vector<int>& paragraphLines() const { return paragraphLines_; }
  // Index into paragraphLines() of the paragraph holding `line`.
  inline int paragraphOf(int line) const { return paragraphOf_[line]; }
  // The line after the paragraph's text: its first trailing blank line, or the
  // next paragraph's first line.
  inline int paragraphTextEnd(int paragraph) const { return paragraphTextEnd_[paragraph]; }

  // Where the motion lands, ascending.
  inline const std::vector<int>& landings(LandingType type) const {
    return landings_[static_cast<size_t>(type)];
  }
  inline int firstLandingAfter(LandingType type, int p) const {
    const std::vector<int>& at = landings(type);
    return (int)(std::upper_bound(at.begin(), at.end(), p) - at.begin());
  }

  // End of `{k}dw`/`{k}dW` from p, where `first` is firstLandingAfter of the
  // word-begin landings; -1 when the delete would leave p's line.
  int nextWordStop(bool big, int p, int first, int k) const;
  // End of `{k}de`/`{k}dE`, with `first` over the word-end landings.
  int wordEndStop(bool big, int p, int first, int k) const;

private:
  std::vector<int> lineOf_, lineBegin_, lineEnd_;
  std::vector<char> blankLine_, lastCharBlank_;
  std::vector<int> paragraphLines_, paragraphOf_, paragraphTextEnd_;
  std::array<std::vector<int>, static_cast<size_t>(LandingType::COUNT)> landings_;
};

}  // namespace VimDiff

}  // export
