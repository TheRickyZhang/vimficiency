module;
#include <utf8proc.h>

module vf.VimCore.Upstream.VimChar;

import std.compat;

// Neovim's utfc_ptr2len, utf_head_off and utf_class_tab define the byte offsets
// and classes here. https://github.com/neovim/neovim/blob/7fea6d0e7c2e5929733a5bcc7b478fd8544a873b/src/nvim/mbyte.c
// Vim's original word classes: https://github.com/vim/vim/blob/v9.1.0000/src/mbyte.c
namespace {

// Preserve the utf8proc and Unicode data notices in standalone binary distributions.
[[gnu::used, gnu::retain]] const char utf8procLicense[] =
#include "Utf8procLicense.inc"
;

struct Codepoint {
  int value;
  int bytes;
};

Codepoint decode(std::string_view line, int col) {
  const auto lead = static_cast<unsigned char>(line[col]);
  const int bytes = std::countl_one(lead);
  // Vim recognizes complete two- through six-byte sequences, including overlong
  // encodings. An unpaired or truncated byte advances on its own.
  if (bytes < 2 || bytes > 6 || static_cast<int>(line.size()) - col < bytes)
    return {lead, 1};

  int value = lead & (0x7f >> bytes);
  for (int i = 1; i < bytes; ++i) {
    const auto part = static_cast<unsigned char>(line[col + i]);
    if ((part & 0xc0) != 0x80) return {lead, 1};
    value = (value << 6) | (part & 0x3f);
  }
  return {value, bytes};
}

int codepointHead(std::string_view line, int col) {
  int start = col;
  while (start > 0 && col - start < 5 && (line[start] & 0xc0) == 0x80) --start;
  return decode(line, start).bytes > col - start ? start : col;
}

bool lamAlef(int left, int right) {
  // Default 'arabicshape' with 'termbidi' off.
  return left == 0x0644 && (right == 0x0622 || right == 0x0623 || right == 0x0625 || right == 0x0627);
}

bool independentBreak(int left, int right) {
  const auto& current = *utf8proc_get_property(right);
  if (current.boundclass == UTF8PROC_BOUNDCLASS_EXTENDED_PICTOGRAPHIC && left == 0x200d)
    return false;
  if (current.indic_conjunct_break == UTF8PROC_INDIC_CONJUNCT_BREAK_CONSONANT) {
    const auto preceding = utf8proc_get_property(left)->indic_conjunct_break;
    if (preceding == UTF8PROC_INDIC_CONJUNCT_BREAK_LINKER || preceding == UTF8PROC_INDIC_CONJUNCT_BREAK_EXTEND)
      return false;
  }
  // A stateless break is conclusive outside emoji ZWJ and Indic linker context.
  // Regional indicators may require walking back farther to recover pair parity.
  return !lamAlef(left, right) && utf8proc_grapheme_break_stateful(left, right, nullptr);
}

struct ClassRange {
  int first;
  int last;
  int wordClass;
};

// Non-default intervals measured with Neovim 0.13-dev charclass(nr2char(c))
// for U+0100..U+10FFFF. Class 3 is supplied by utf8proc's emoji properties.
constexpr ClassRange wordClasses[] = {
    {0x037e, 0x037e, 1},
    {0x0387, 0x0387, 1},
    {0x055a, 0x055f, 1},
    {0x0589, 0x0589, 1},
    {0x05be, 0x05be, 1},
    {0x05c0, 0x05c0, 1},
    {0x05c3, 0x05c3, 1},
    {0x05f3, 0x05f4, 1},
    {0x060c, 0x060c, 1},
    {0x061b, 0x061b, 1},
    {0x061f, 0x061f, 1},
    {0x066a, 0x066d, 1},
    {0x06d4, 0x06d4, 1},
    {0x0700, 0x070d, 1},
    {0x0964, 0x0965, 1},
    {0x0970, 0x0970, 1},
    {0x0df4, 0x0df4, 1},
    {0x0e4f, 0x0e4f, 1},
    {0x0e5a, 0x0e5b, 1},
    {0x0f04, 0x0f12, 1},
    {0x0f3a, 0x0f3d, 1},
    {0x0f85, 0x0f85, 1},
    {0x104a, 0x104f, 1},
    {0x10fb, 0x10fb, 1},
    {0x1361, 0x1368, 1},
    {0x166d, 0x166e, 1},
    {0x1680, 0x1680, 0},
    {0x169b, 0x169c, 1},
    {0x16eb, 0x16ed, 1},
    {0x1735, 0x1736, 1},
    {0x17d4, 0x17dc, 1},
    {0x1800, 0x180a, 1},
    {0x2000, 0x200b, 0},
    {0x200c, 0x2027, 1},
    {0x2028, 0x2029, 0},
    {0x202a, 0x202e, 1},
    {0x202f, 0x202f, 0},
    {0x2030, 0x205e, 1},
    {0x205f, 0x205f, 0},
    {0x2060, 0x206f, 1},
    {0x2070, 0x207f, 0x2070},
    {0x2080, 0x2094, 0x2080},
    {0x20a0, 0x27ff, 1},
    {0x2800, 0x28ff, 0x2800},
    {0x2900, 0x2998, 1},
    {0x29d8, 0x29db, 1},
    {0x29fc, 0x29fd, 1},
    {0x2e00, 0x2e7f, 1},
    {0x3000, 0x3000, 0},
    {0x3001, 0x3020, 1},
    {0x3040, 0x309f, 0x3040},
    {0x30a0, 0x30ff, 0x30a0},
    {0x3300, 0x9fff, 0x4e00},
    {0xac00, 0xd7a3, 0xac00},
    {0xf900, 0xfaff, 0x4e00},
    {0xfd3e, 0xfd3f, 1},
    {0xfe30, 0xfe6b, 1},
    {0xff00, 0xff0f, 1},
    {0xff1a, 0xff20, 1},
    {0xff3b, 0xff40, 1},
    {0xff5b, 0xff65, 1},
    {0x1d000, 0x1d24f, 1},
    {0x1d400, 0x1d7ff, 1},
    {0x1f000, 0x1f946, 1},
    {0x20000, 0x2a6df, 0x4e00},
    {0x2a700, 0x2b81f, 0x4e00},
    {0x2f800, 0x2fa1f, 0x4e00},
};

}  // namespace

int VimChar::nextCluster(std::string_view line, int col) {
  auto current = decode(line, col);
  if (current.bytes == 1 && static_cast<unsigned char>(line[col]) >= 0x80) return col + 1;
  int end = col + current.bytes;
  utf8proc_int32_t state = 0;
  while (end < static_cast<int>(line.size()) && static_cast<unsigned char>(line[end]) >= 0x80) {
    const auto following = decode(line, end);
    if (utf8proc_grapheme_break_stateful(current.value, following.value, &state) &&
        !lamAlef(current.value, following.value)) break;
    end += following.bytes;
    current = following;
  }
  return end;
}

int VimChar::clusterHead(std::string_view line, int col) {
  int anchor = codepointHead(line, col);
  int right = decode(line, anchor).value;
  while (anchor > 0 && static_cast<unsigned char>(line[anchor]) >= 0x80) {
    const int before = codepointHead(line, anchor - 1);
    const int left = decode(line, before).value;
    if (independentBreak(left, right)) break;
    anchor = before;
    right = left;
  }

  // Replay from a known boundary to recover context for flags, ZWJ and conjuncts.
  for (int end = next(line, anchor); end <= col; end = next(line, anchor)) anchor = end;
  return anchor;
}

int VimChar::multibyteWordClass(std::string_view line, int col) {
  const int value = decode(line, col).value;
  if (value < 0x100) return latin1WordClass(value);
  const auto boundClass = utf8proc_get_property(value)->boundclass;
  if (boundClass == UTF8PROC_BOUNDCLASS_EXTENDED_PICTOGRAPHIC ||
      boundClass == UTF8PROC_BOUNDCLASS_REGIONAL_INDICATOR) return 3;

  const auto* range = std::ranges::lower_bound(wordClasses, value, {}, &ClassRange::last);
  return range != std::end(wordClasses) && range->first <= value ? range->wordClass : 2;
}
