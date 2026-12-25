// SequenceParser.cpp - Implementation of sequence parsing for animation

module vf.Interpreter.SequenceParser;

import std.compat;
import vf.Interpreter.ParserChar;
import vf.Types.KeyNotation;
import vf.Utils.PrettyText;


using namespace std;

string formatSequenceParseError(const SequenceParseError& error, string_view seq) {
  constexpr size_t PREVIEW_BYTES = 40;
  auto quote = [=](string_view text) {
    string quoted = format("{:?}", VF::prettify(text.substr(0, PREVIEW_BYTES)));
    if (text.size() > PREVIEW_BYTES) quoted += "...";
    return quoted;
  };

  const string_view tail = seq.substr(error.offset);
  const string_view key = firstKey(tail);
  const bool incomplete = error.kind == SequenceParseErrorKind::MalformedSpecialKey && key == "<";
  const size_t begin = seq.size() > PREVIEW_BYTES && error.offset > PREVIEW_BYTES / 2
      ? error.offset - PREVIEW_BYTES / 2 : 0;
  return format("{} {} at byte {} of {}{}",
                incomplete ? "incomplete special key" : "unrecognized key",
                quote(incomplete ? tail : key), error.offset + 1,
                begin ? "..." : "", quote(seq.substr(begin)));
}

namespace {

// Commands that enter insert mode (standalone, no motion required)
const unordered_set<string> INSERT_STANDALONE = {
    "i", "I", "a", "A", "o", "O", "s", "S", "R"
};

// Commands that enter visual mode. `<C-v>` is handled as a special key
// in `tryParseVisual` — this set is for the simple one/two-char forms.
const unordered_set<string> VISUAL_BARE = {
    "v", "V", "gh", "gH"
};

// Check if position i starts a special key like <Esc>, <C-d>, etc.
// Returns the full key string if found, empty string otherwise
string tryParseSpecialKey(string_view sv, size_t i) {
  if (i >= sv.size() || sv[i] != '<') return "";
  size_t close = sv.find('>', i);
  if (close == string_view::npos) return "";
  return string(sv.substr(i, close - i + 1));
}

string displayMotion(string_view motion) {
  if (motion.size() >= 2 && isFindCommand(motion.front())) {
    if (auto target = parseDisplayChar(motion.substr(1))) return motion.front() + displayChar(*target);
  }
  return string(motion);
}

// Try to parse a delete command at position i
// Returns (command string, length consumed) or ("", 0)
pair<string, size_t> tryParseDelete(string_view sv, size_t i) {
  if (i >= sv.size()) return {"", 0};

  char c = sv[i];

  // Single-char deletes/edits that stay in normal mode
  if (c == 'x' || c == 'X' || c == 'D' || c == '.' || c == '~') {
    return {string(1, c), 1};
  }

  // r targets follow the same display-char grammar as find targets.
  if (c == 'r' && i + 1 < sv.size()) {
    if (sv[i + 1] == '<') {
      string special = tryParseSpecialKey(sv, i + 1);
      if (!special.empty()) {
        auto parsed = parseDisplayChar(special);
        if (parsed.has_value()) {
          return {"r" + displayChar(*parsed), 1 + special.size()};
        }
        return {"r" + special, 1 + special.size()};
      }
    }
    return {"r" + displayChar(sv[i + 1]), 2};
  }

  // J, gJ (join lines)
  if (c == 'J') {
    return {"J", 1};
  }
  if (c == 'g' && i + 1 < sv.size() && sv[i + 1] == 'J') {
    return {"gJ", 2};
  }

  return {"", 0};
}

// Try to parse a visual-mode-entering token at position i.
// Returns (token string, length consumed) or ("", 0).
// Recognizes `v`, `V`, `gh`, `gH`, `<C-v>`. Select mode (`gh`, `gH`) is not
// tracked: what follows it parses as if in Normal mode.
pair<string, size_t> tryParseVisual(string_view sv, size_t i) {
  if (i >= sv.size()) return {"", 0};

  char c = sv[i];

  // `<C-v>` — visual block.
  if (c == '<') {
    string special = tryParseSpecialKey(sv, i);
    if (special == "<C-v>") return {special, special.size()};
    return {"", 0};
  }

  // Two-char forms: `gh`, `gH`.
  if (c == 'g' && i + 1 < sv.size()) {
    string two(sv.substr(i, 2));
    if (VISUAL_BARE.count(two)) return {two, 2};
  }

  // Single-char forms: `v`, `V`.
  string one(1, c);
  if (VISUAL_BARE.count(one)) return {one, 1};

  return {"", 0};
}

// Try to parse a change command (enters insert mode) at position i
// Returns (command string, length consumed) or ("", 0)
pair<string, size_t> tryParseChange(string_view sv, size_t i) {
  if (i >= sv.size()) return {"", 0};

  char c = sv[i];

  // Standalone insert commands
  if (INSERT_STANDALONE.count(string(1, c))) {
    return {string(1, c), 1};
  }

  // C = change to end of line
  if (c == 'C') {
    return {"C", 1};
  }

  return {"", 0};
}

// An operator on the Visual selection: it takes no motion and ends Visual
// mode. `I` and `A` start Insert in every Visual mode, not only blockwise.
pair<TaggedToken, size_t> tryParseVisualOperator(string_view sv, size_t i) {
  const char c = sv[i];
  if (string_view("csCSRIA").contains(c)) return {TaggedToken(string(1, c), TokenKind::Change), 1};
  if (string_view("dxXD~J").contains(c)) return {TaggedToken(string(1, c), TokenKind::Delete), 1};
  if (sv.substr(i).starts_with("<Del>")) return {TaggedToken("<Del>", TokenKind::Delete), 5};
  if (sv.substr(i).starts_with("gJ") || c == 'r') {
    auto [edit, len] = tryParseDelete(sv, i);
    if (len > 0) return {TaggedToken(edit, TokenKind::Delete), len};
  }
  return {TaggedToken("", TokenKind::Delete), 0};
}

// Parse typed text until <Esc> is found
// Returns (typed text, length consumed including <Esc>)
// If no <Esc> found, returns all remaining text. Malformed `<...>` (no
// closing `>`) is treated as a literal `<` character so the loop always
// advances — no sentinel/error channel.
pair<string, size_t> parseTypedText(string_view sv, size_t i) {
  string typed;
  size_t start = i;

  while (i < sv.size()) {
    if (sv[i] == '<') {
      string special = tryParseSpecialKey(sv, i);
      if (special.empty()) {
        typed += sv[i];
        i++;
        continue;
      }
      if (special == "<Esc>") {
        // Don't include <Esc> in typed text
        return {typed, i - start};
      }
      typed += special;
      i += special.size();
    } else {
      typed += sv[i];
      i++;
    }
  }

  return {typed, i - start};
}

}  // namespace

expected<vector<TaggedToken>, SequenceParseError>
parseSequence(string_view sv) {
  vector<TaggedToken> tokens;
  size_t i = 0;
  bool inInsertMode = false;
  // The key that entered Visual mode; empty outside it.
  string visual;

  while (i < sv.size()) {
    if (inInsertMode) {
      // In insert mode, look for <Esc> or capture typed text
      if (sv[i] == '<') {
        string special = tryParseSpecialKey(sv, i);
        if (special == "<Esc>") {
          tokens.push_back(TaggedToken("<Esc>", TokenKind::Escape));
          i += special.size();
          inInsertMode = false;
          continue;
        }
      }

      auto [typed, len] = parseTypedText(sv, i);
      if (!typed.empty()) {
        tokens.push_back(TaggedToken(typed, TokenKind::TypedText));
      }
      i += len;
      continue;
    }

    // Parse optional count prefix only in command mode. Once a change
    // command has entered insert mode, digits are literal typed text and
    // must not be consumed as counts.
    const size_t tokenStart = i;
    int count = parseCount(sv, i);
    const string countStr(sv.substr(tokenStart, i - tokenStart));

    if (i >= sv.size()) break;

    if (!visual.empty()) {
      // Pressing the same Visual key ends it; another switches to its mode.
      if (auto [key, len] = tryParseVisual(sv, i); key == "v" || key == "V" || key == "<C-v>") {
        tokens.push_back(TaggedToken(countStr + key, TokenKind::Visual));
        visual = key == visual ? "" : key;
        i += len;
        continue;
      }
      if (auto [op, len] = tryParseVisualOperator(sv, i); len > 0) {
        op.token = Token(countStr + string(op.token));
        inInsertMode = op.kind == TokenKind::Change;
        tokens.push_back(std::move(op));
        visual.clear();
        i += len;
        continue;
      }
      if (sv.substr(i).starts_with("<Esc>")) {
        tokens.push_back(TaggedToken("<Esc>", TokenKind::Escape));
        visual.clear();
        i += 5;
        continue;
      }
      // Text objects and `o`/`O` (to the other end) change the selection.
      const auto motion = readMotion(sv.substr(i), true);
      string selection = displayMotion(motion);
      size_t len = motion.size();
      if (const auto textObject = readTextObject(sv.substr(i)); !textObject.empty()) {
        selection = textObject;
        len = textObject.size();
      } else if (sv[i] == 'o' || sv[i] == 'O') {
        selection = string(1, sv[i]);
        len = 1;
      }
      if (len == 0) {
        return unexpected(SequenceParseError{
            .kind = sv[i] == '<' ? SequenceParseErrorKind::MalformedSpecialKey : SequenceParseErrorKind::UnknownCharacter,
            .offset = i,
        });
      }
      tokens.push_back(TaggedToken(countStr + selection, TokenKind::Movement));
      i += len;
      continue;
    }

    const char command = sv[i];
    if (auto op = parseOperator(sv, i, count)) {
      inInsertMode = command == 'c';
      tokens.emplace_back(sv.substr(tokenStart, i - tokenStart),
                          inInsertMode ? TokenKind::Change : TokenKind::Delete, *op);
      continue;
    }

    // Try to parse change command (enters insert mode)
    auto [changeCmd, changeLen] = tryParseChange(sv, i);
    if (!changeCmd.empty()) {
      tokens.push_back(TaggedToken(countStr + changeCmd, TokenKind::Change));
      i += changeLen;
      inInsertMode = true;
      continue;
    }

    // Try to parse visual-entering command.
    auto [visualCmd, visualLen] = tryParseVisual(sv, i);
    if (!visualCmd.empty()) {
      tokens.push_back(TaggedToken(countStr + visualCmd, TokenKind::Visual));
      if (visualCmd != "gh" && visualCmd != "gH") visual = visualCmd;
      i += visualLen;
      continue;
    }

    // Try to parse delete command
    auto [deleteCmd, deleteLen] = tryParseDelete(sv, i);
    if (!deleteCmd.empty()) {
      tokens.push_back(TaggedToken(countStr + deleteCmd, TokenKind::Delete));
      i += deleteLen;
      continue;
    }

    // Try to parse motion
    const auto motion = readMotion(sv.substr(i), true);
    if (!motion.empty()) {
      tokens.push_back(TaggedToken(countStr + displayMotion(motion), TokenKind::Movement));
      i += motion.size();
      continue;
    }

    // Standalone `<Esc>` in Normal context — legitimate after visual
    // selection or as a no-op. Previously this path errored; recognizing
    // it keeps sequences like `vape<Esc>` tokenizing cleanly instead of
    // falling through to Lua's char-by-char fallback.
    if (sv[i] == '<') {
      string special = tryParseSpecialKey(sv, i);
      if (special == "<Esc>") {
        tokens.push_back(TaggedToken("<Esc>", TokenKind::Escape));
        i += special.size();
        continue;
      }
      return unexpected(SequenceParseError{
          .kind = SequenceParseErrorKind::MalformedSpecialKey,
          .offset = i,
      });
    }
    return unexpected(SequenceParseError{
        .kind = SequenceParseErrorKind::UnknownCharacter,
        .offset = i,
    });
  }

  return tokens;
}

expected<vector<string>, SequenceParseError>
parseSequenceStrings(string_view seq) {
  return parseSequence(seq).transform(
      [](const vector<TaggedToken>& tokens) {
        vector<string> out;
        out.reserve(tokens.size());
        for (const auto& tagged : tokens) {
          out.push_back(tagged.token);
        }
        return out;
      });
}
