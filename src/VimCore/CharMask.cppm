export module vf.VimCore.CharMask;

import std.compat;

export {

namespace VimCore {

struct CharMask {
  explicit constexpr CharMask(char c) : bits(classify(c)) {}

  // Character model:
  // CharMask represents an actual char, never a boundary sentinel.
  //
  //   char kind         blank  whitespace  newLine  bigWord  smallWord
  //   space/tab        yes    yes         no       no       no
  //   newline          yes    no          yes      no       no
  //   alnum/_          no     no          no       yes      yes
  //   punctuation      no     no          no       yes      no
  static constexpr bool isWhitespace(char c)     { return c == ' '        || c == '\t'; }
  static constexpr bool isBlank(char c)          { return isWhitespace(c) || c == '\n'; }
  static constexpr bool isNewline(char c)        { return c == '\n'; }
  static constexpr bool isSmallWord(char c)      { return isAlnumAscii(c) || c == '_'; }
  static constexpr bool isBigWord(char c)        { return !isBlank(c); }
  static constexpr bool isSentenceEnd(char c)    { return c == '.'        || c == '!' || c == '?'; }
  static constexpr bool isSentenceCloser(char c) { return c == ')'        || c == ']' || c == '"' || c == '\''; }

  constexpr bool whitespace() const     { return has(Whitespace); }
  constexpr bool blank() const          { return has(Blank); }
  constexpr bool newLine() const        { return blank() && !whitespace(); }
  constexpr bool smallWord() const      { return has(SmallWord); }
  constexpr bool bigWord() const        { return !blank(); }
  constexpr bool sentenceEnd() const    { return has(SentenceEnd); }
  constexpr bool sentenceCloser() const { return has(SentenceCloser); }


private:
  enum CharBit : uint8_t {
    Whitespace     = 1 << 0,
    Blank          = 1 << 1,
    SmallWord      = 1 << 2,
    SentenceEnd    = 1 << 3,
    SentenceCloser = 1 << 4,
  };

  uint8_t bits = 0;

  constexpr bool has(CharBit bit) const {
    return (bits & static_cast<uint8_t>(bit)) != 0;
  }

  // The byte-based diff cost model uses ASCII word classes.
  static constexpr bool isAlnumAscii(char c) {
    return ('a' <= c && c <= 'z') ||
           ('A' <= c && c <= 'Z') ||
           ('0' <= c && c <= '9');
  }

  static constexpr uint8_t classify(char c) {
    if (isWhitespace(c)) return Whitespace | Blank;
    if (isNewline(c)) return Blank;

    uint8_t result = 0;
    if (isSmallWord(c)) result |= SmallWord;
    if (isSentenceEnd(c)) result |= SentenceEnd;
    if (isSentenceCloser(c)) result |= SentenceCloser;
    return result;
  }
};

} // namespace VimCore

}  // export
