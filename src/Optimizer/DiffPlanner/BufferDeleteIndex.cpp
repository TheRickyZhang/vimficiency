module vf.Optimizer.DiffPlanner.BufferDeleteIndex;

import std.compat;
import vf.VimCore.CharMask;

using namespace std;

namespace VimDiff {

BufferDeleteIndex::BufferDeleteIndex(const BufferNavIndex& landings, const string& text) {
  const int N = (int)text.size();
  lineOf_.resize(N + 1);
  lineBegin_.push_back(0);
  bool blank = true;
  for (int p = 0; p <= N; p++) {
    lineOf_[p] = (int)lineBegin_.size() - 1;
    if (p == N || text[p] == '\n') {
      lineEnd_.push_back(p);
      blankLine_.push_back(blank);
      lastCharBlank_.push_back(p == lineBegin_.back() || VimCore::CharMask::isBlank(text[p - 1]));
      if (p < N) lineBegin_.push_back(p + 1);
      blank = true;
    } else if (!VimCore::CharMask::isBlank(text[p])) {
      blank = false;
    }
  }

  paragraphOf_.resize(lineCount());
  for (int line = 0; line < lineCount(); line++) {
    if (line == 0 || (blankLine_[line - 1] && !blankLine_[line])) paragraphLines_.push_back(line);
    paragraphOf_[line] = (int)paragraphLines_.size() - 1;
  }
  paragraphLines_.push_back(lineCount());
  for (size_t p = 0; p + 1 < paragraphLines_.size(); p++) {
    int line = paragraphLines_[p];
    while (line < paragraphLines_[p + 1] && blankLine_[line]) line++;
    while (line < paragraphLines_[p + 1] && !blankLine_[line]) line++;
    paragraphTextEnd_.push_back(line);
  }

  for (size_t type = 0; type < landings_.size(); type++)
    for (const Pos& pos : landings.getPositions(static_cast<LandingType>(type)))
      landings_[type].push_back(lineBegin_[pos.line] + pos.col);
}

}  // namespace VimDiff
