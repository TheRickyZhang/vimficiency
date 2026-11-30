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

inline std::string_view parseInfixCountedWordObject(std::string_view sv, std::size_t& i, int& count) {
  if (i + 1 >= sv.size() || (sv[i] != 'd' && sv[i] != 'c') ||
      sv[i + 1] < '1' || sv[i + 1] > '9') return {};
  std::size_t object = i + 1;
  int innerCount = parseCount(sv, object);
  if (object + 1 >= sv.size()) return {};
  for (std::string_view command : {"daw", "diw", "daW", "diW", "caw", "ciw", "caW", "ciW"}) {
    if (sv[i] == command[0] && sv.substr(object, 2) == command.substr(1)) {
      count = innerCount;
      i = object + 2;
      return command;
    }
  }
  return {};
}

}  // export
