module vf.Interpreter.CommandParser;

import std.compat;
import vf.Interpreter.ParserChar;
import vf.Types.KeyNotation;
import vf.Keyboard.ToKeys.MovementToKeys;

using namespace std;

namespace {

// Text objects (inner and around variants)
const unordered_set<string_view> TEXT_OBJECTS = {
    // Word
    "iw", "aw", "iW", "aW",
    // Quote/string
    "i\"", "a\"", "i'", "a'", "i`", "a`",
    // Parentheses
    "i(", "a(", "i)", "a)", "ib", "ab",
    // Braces
    "i{", "a{", "i}", "a}", "iB", "aB",
    // Brackets
    "i[", "a[", "i]", "a]",
    // Angle brackets
    "i<", "a<", "i>", "a>",
    // Paragraph and sentence
    "ip", "ap", "is", "as",
    // Tag
    "it", "at",
};

}  // namespace

bool isFindCommand(char key) {
  return key == 'f' || key == 'F' || key == 't' || key == 'T';
}

string_view readMotion(string_view keys, bool allowReplaySpecials) {
  if (keys.empty()) return {};
  if (isFindCommand(keys.front())) {
    const auto target = firstKey(keys.substr(1));
    if (!parseDisplayChar(target)) return {};
    return keys.substr(0, 1 + target.size());
  }
  if (keys.front() == '<') {
    const auto key = firstKey(keys);
    static constexpr array<string_view, 7> replaySpecials = {
        "<Space>", "<BS>", "<CR>", "<Enter>", "<Return>", "<Tab>", "<Del>"};
    if (ALL_MOTIONS.contains(key) || (allowReplaySpecials && ranges::contains(replaySpecials, key)))
      return key;
    return {};
  }
  for (size_t n = min(keys.size(), size_t{4}); n > 0; --n) {
    const auto candidate = keys.substr(0, n);
    if (ALL_MOTIONS.contains(candidate)) return candidate;
  }
  return {};
}

string_view readTextObject(string_view keys) {
  const auto object = keys.substr(0, 2);
  return TEXT_OBJECTS.contains(object) ? object : string_view{};
}

optional<ParsedOperator> parseOperator(string_view keys, size_t& i, int outerCount) {
  if (i >= keys.size() || (keys[i] != 'd' && keys[i] != 'c')) return nullopt;
  const size_t start = i;
  size_t operand = start + 1;
  const int innerCount = parseCount(keys, operand);
  const auto tail = keys.substr(operand);
  if (tail.empty()) return nullopt;

  string_view target;
  if (tail.front() == keys[start]) target = tail.substr(0, 1);
  else if (tail.front() == 'a' || tail.front() == 'i') target = readTextObject(tail);
  else target = readMotion(tail, true);
  if (target.empty()) return nullopt;

  i = operand + target.size();
  return ParsedOperator{i - start, operand - start, operatorCount(outerCount, innerCount)};
}
