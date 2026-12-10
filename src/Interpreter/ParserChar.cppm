export module vf.Interpreter.ParserChar;

import std.compat;

export {

// Parser inputs can be arbitrary bytes at FFI/fuzz boundaries. Avoid
// std::isdigit: it is undefined for negative signed char values, and Vim
// count prefixes are ASCII-only.
inline bool isAsciiDigit(char c) {
  return c >= '0' && c <= '9';
}

// Parse a count prefix (digits, not starting with 0)
// Returns the count (0 if no count) and advances i past the digits
inline int parseCount(std::string_view sv, std::size_t& i) {
  if (i >= sv.size() || !isAsciiDigit(sv[i]) || sv[i] == '0') {
    return 0;
  }
  constexpr int INT_MAX_VALUE = std::numeric_limits<int>::max();
  int cnt = 0;
  while (i < sv.size() && isAsciiDigit(sv[i])) {
    int digit = sv[i] - '0';
    if (cnt > (INT_MAX_VALUE - digit) / 10) {
      cnt = INT_MAX_VALUE;
    } else {
      cnt = cnt * 10 + digit;
    }
    i++;
  }
  return cnt;
}

inline int operatorCount(int outer, int inner) {
  if (!inner) return outer;
  const auto product = std::int64_t(std::max(1, outer)) * inner;
  return static_cast<int>(std::min<std::int64_t>(product, std::numeric_limits<int>::max()));
}

}  // export
