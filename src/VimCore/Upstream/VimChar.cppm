export module vf.VimCore.Upstream.VimChar;

import std.compat;

namespace VimChar {

int nextCluster(std::string_view line, int col);
int clusterHead(std::string_view line, int col);
int multibyteWordClass(std::string_view line, int col);

constexpr int latin1WordClass(int c) {
  if (c == 0 || c == ' ' || c == '\t' || c == 0xa0) return 0;
  // Default 'iskeyword' is @,48-57,_,192-255. '@' also includes U+00B5.
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == 0xb5 || c >= 0xc0 ? 2 : 1;
}

// Columns are byte offsets. EOL is a boundary at line.size().
export inline int next(std::string_view line, int col) {
  if (col < 0) return 0;
  if (col >= static_cast<int>(line.size())) return static_cast<int>(line.size());
  if (static_cast<unsigned char>(line[col]) < 0x80 &&
      (col + 1 == static_cast<int>(line.size()) || static_cast<unsigned char>(line[col + 1]) < 0x80))
    return col + 1;
  return nextCluster(line, col);
}

export inline int head(std::string_view line, int col) {
  if (col <= 0) return 0;
  if (col >= static_cast<int>(line.size())) return static_cast<int>(line.size());
  if (static_cast<unsigned char>(line[col]) < 0x80) return col;
  return clusterHead(line, col);
}

export inline int previous(std::string_view line, int col) {
  if (col <= 0 || line.empty()) return 0;
  return head(line, std::min(col, static_cast<int>(line.size())) - 1);
}

// At a character head, return the class used by Vim's small-word motions.
export inline int wordClass(std::string_view line, int col) {
  if (col < 0 || col >= static_cast<int>(line.size())) return 0;
  const unsigned char c = static_cast<unsigned char>(line[col]);
  if (c >= 0x80) return multibyteWordClass(line, col);
  return latin1WordClass(c);
}

}  // namespace VimChar
