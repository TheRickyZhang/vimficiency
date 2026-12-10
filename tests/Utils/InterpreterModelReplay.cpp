module;
#include <cassert>

module vf.tests.Utils.InterpreterModelReplay;

import std.compat;
import vf.Interpreter.EditInterpreter;
import vf.Interpreter.MovementInterpreter;
import vf.Interpreter.ParserChar;
import vf.Interpreter.SequenceParser;
import vf.Types.KeyNotation;
import vf.Types.Mode;
import vf.VimCore.VimEditUtils;

using namespace std;

namespace {

bool applyInsertSpecial(Lines& lines, CursorPos& cursor, Mode& mode,
                        string_view special, int* pendingAutoindentLen, const IndentOptions& options) {
  // `<CR>` carries autoindent semantics — route through `applyEdit` so the
  // strip-leading-RHS-and-prepend-autoindent rule fires and pendingAutoindent
  // gets set for the next `<Esc>`.
  if (special == "<CR>") {
    Edit::applyEdit(lines, cursor, mode, ParsedEdit(special), nullptr, false,
                    0, 0, false, pendingAutoindentLen, options);
    return true;
  }

  optional<char> display = parseDisplayChar(special);
  if (display) {
    char c = *display;
    VimCore::insertText(lines, cursor, string_view(&c, 1));
    // Any user-typed char (including space) clears the pending-strip state.
    if (pendingAutoindentLen != nullptr) *pendingAutoindentLen = 0;
    return true;
  }

  static constexpr array<string_view, 8> editSpecials = {
      "<BS>", "<Del>", "<C-u>", "<C-w>",
      "<Left>", "<Right>", "<Up>", "<Down>",
  };
  if (find(editSpecials.begin(), editSpecials.end(), special)
      != editSpecials.end()) {
    Edit::applyEdit(lines, cursor, mode, ParsedEdit(special), nullptr, false,
                    0, 0, false, pendingAutoindentLen, options);
    if (pendingAutoindentLen != nullptr) *pendingAutoindentLen = 0;
    return true;
  }
  return false;
}

void applyTypedText(Lines& lines, CursorPos& cursor, Mode& mode,
                    string_view text, int* pendingAutoindentLen, const IndentOptions& options) {
  assert(mode == Mode::Insert);
  size_t i = 0;
  while (i < text.size()) {
    if (text.substr(i).starts_with("<C-v><Tab>")) {
      VimCore::insertText(lines, cursor, "\t");
      *pendingAutoindentLen = 0;
      i += std::string_view("<C-v><Tab>").size();
      continue;
    }
    if (text[i] == '<') {
      size_t close = text.find('>', i);
      if (close != string_view::npos) {
        string_view special = text.substr(i, close - i + 1);
        if (applyInsertSpecial(lines, cursor, mode, special,
                               pendingAutoindentLen, options)) {
          i = close + 1;
          continue;
        }
      }
    }

    size_t nextSpecial = text.find('<', i + 1);
    string_view literal = text.substr(i, nextSpecial - i);
    VimCore::insertText(lines, cursor, literal);
    // Literal user typing clears pending strip.
    if (pendingAutoindentLen != nullptr) *pendingAutoindentLen = 0;
    i += literal.size();
  }
}

ParsedEdit parsedTokenEdit(const TaggedToken& token) {
  const string_view text = token.token;
  if (token.parsedOperator) return ParsedEdit{text, *token.parsedOperator};
  size_t i = 0;
  const int count = parseCount(text, i);
  return ParsedEdit{text.substr(i), count};
}

template<class Actions>
InterpreterReplayResult replayActions(
    Lines lines, CursorPos cursor, const Actions& actions, const IndentOptions& options) {
  Mode mode = Mode::Normal;
  string pendingMovements;
  // Tracks Vim's `did_ai` across tokens within this sequence — set by `<CR>`
  // when autoindent inserts whitespace, cleared by `<Esc>` (and by typed text
  // that isn't part of the autoindent itself).
  int pendingAutoindentLen = 0;
  DotRepeat lastEdit;
  string insertKeys;
  auto apply = [&](const ParsedEdit& edit) {
    Edit::applyEdit(lines, cursor, mode, edit, &lastEdit, false,
                    0, 0, false, &pendingAutoindentLen, options);
  };
  auto type = [&](string_view text) {
    applyTypedText(lines, cursor, mode, text, &pendingAutoindentLen, options);
  };
  auto leaveInsert = [&] {
    // For i/a the count repeats the insert body. For o/O each copy starts
    // with a newline. A change operator already consumed its count.
    if (lastEdit.base.size() == 1 && string_view("iIaAoO").contains(lastEdit.base[0])) {
      const bool openLine = lastEdit.base == "o" || lastEdit.base == "O";
      if (openLine || !insertKeys.empty()) {
        for (int n = 1; n < lastEdit.count; ++n) {
          if (openLine) apply(ParsedEdit{"<CR>"});
          type(insertKeys);
        }
      }
    }
    apply(ParsedEdit{"<Esc>"});
  };
  auto flushMovements = [&] {
    if (!pendingMovements.empty()) {
      cursor = simulateMovements(cursor, pendingMovements, lines);
      pendingMovements.clear();
    }
  };

  auto replayBatch = [&](string_view action) {
    auto tokens = parseSequence(action);
    assert(tokens.has_value());
    for (const TaggedToken& token : *tokens) {
      string_view text = token.token;
      switch (token.kind) {
        case TokenKind::Movement:
          pendingMovements += text;
          pendingAutoindentLen = 0;
          break;
        case TokenKind::Delete:
        case TokenKind::Change:
        case TokenKind::Visual:
        case TokenKind::Escape: {
          flushMovements();
          if (mode == Mode::Insert && token.kind == TokenKind::Escape) {
            leaveInsert();
            break;
          }
          const auto pe = parsedTokenEdit(token);
          if (token.kind == TokenKind::Change) {
            DotRepeat change;
            Edit::applyEdit(lines, cursor, mode, pe, &change, false,
                            0, 0, false, &pendingAutoindentLen, options);
            if (mode != Mode::Insert) return;  // clearopbeep flushes this batch.
            lastEdit = std::move(change);
          } else {
            apply(pe);
          }
          if (mode == Mode::Insert) {
            if (pe.edit == ".") {
              type(insertKeys);
              leaveInsert();
            } else {
              insertKeys = {};
            }
          }
          break;
        }
        case TokenKind::TypedText:
          flushMovements();
          insertKeys = text;
          type(insertKeys);
          break;
      }
    }
  };
  for (const auto& action : actions) {
    replayBatch(action);
    flushMovements();
  }
  return {std::move(lines), cursor, mode};
}

}  // namespace

InterpreterReplayResult applyUserSequence(
    Lines lines, CursorPos cursor, string_view sequence, const IndentOptions& options) {
  return replayActions(std::move(lines), cursor, array{sequence}, options);
}

InterpreterReplayResult applyUserActions(
    Lines lines, CursorPos cursor, span<const string> actions, const IndentOptions& options) {
  return replayActions(std::move(lines), cursor, actions, options);
}
