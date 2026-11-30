module vf.Stats.Commands;

import std.compat;
import vf.Interpreter.SequenceDisplay;
import vf.Interpreter.SequenceParser;
import vf.Types.KeyNotation;

using namespace std;

namespace Stats {

namespace {

// Below this many uses by either side, a ratio is mostly noise.
constexpr int MIN_OCCURRENCES = 10;
// Shares within 5% of each other count as the same.
constexpr double DEADBAND = 0.05;

// Twins move or act alike in opposite directions: the target picks one, not habit.
constexpr array<pair<string_view, string_view>, 20> TWINS = {{
    {"j", "k"}, {"h", "l"}, {"w", "b"}, {"e", "ge"}, {"W", "B"}, {"E", "gE"}, {"{", "}"},
    {"(", ")"}, {"f_", "F_"}, {"t_", "T_"}, {";", ","}, {"n", "N"}, {"*", "#"}, {"gg", "G"},
    {"gj", "gk"}, {"<C-o>", "<C-i>"}, {"x", "X"}, {"o", "O"}, {"p", "P"}, {"gp", "gP"},
}};

constexpr array<string_view, 2> PUT_FAMILIES = {"p|P", "gp|gP"};
constexpr array<string_view, 3> UNDO_FAMILIES = {"u", "U", "<C-r>"};
// Only a gj/gk that stayed on its line keeps this family; the rest are j/k.
constexpr array<string_view, 1> SCREEN_LINE_FAMILIES = {"gj|gk"};
constexpr array<string_view, 1> BYTE_FAMILIES = {"go"};
constexpr array<string_view, 3> SCREEN_FAMILIES = {"H", "M", "L"};
constexpr array<string_view, 1> JUMP_HISTORY_FAMILIES = {"<C-o>|<C-i>"};
constexpr UnmodeledCommands PASTE{"paste", PUT_FAMILIES};
constexpr UnmodeledCommands UNDO{"undo or redo", UNDO_FAMILIES};
constexpr array UNBEATEN_TAGS = {PASTE, UNDO};
constexpr array<UnmodeledCommands, 6> BEATS_TAGS = {{
    {"screen-line movement (gj/gk)", SCREEN_LINE_FAMILIES}, PASTE, UNDO,
    {"byte-offset jump (go)", BYTE_FAMILIES}, {"screen position (H/M/L)", SCREEN_FAMILIES},
    {"jump history", JUMP_HISTORY_FAMILIES},
}};
// Motions whose count is a position, not a repeat.
constexpr array<pair<string_view, string_view>, 4> POSITIONS = {{
    {"G", " (line number)"}, {"gg", " (line number)"}, {"|", " (column)"}, {"%", " (percent)"},
}};
constexpr string_view SAME_LINE = " (same line)";

// A count starts at 1-9: `0` is a motion.
size_t countDigits(string_view text) {
  if (text.starts_with('0')) return 0;
  size_t i = 0;
  while (i < text.size() && text[i] >= '0' && text[i] <= '9') i++;
  return i;
}

// The count `text` starts with, removed from it; 0 when there is none.
int takeCount(string_view& text) {
  const size_t digits = countDigits(text);
  int count = 0;
  from_chars(text.data(), text.data() + digits, count);
  text.remove_prefix(digits);
  return count;
}

// fa, Fb, 2tc, re → f_, F_, 2t_, r_: the target character is arbitrary.
string collapseTarget(string_view token) {
  const size_t i = countDigits(token);
  if (i < token.size() && string_view("fFtTrR").contains(token[i])) {
    const string_view target = token.substr(i + 1);
    if (target.size() == 1 || (target.size() > 2 && target.front() == '<' && target.back() == '>')) {
      return string(token.substr(0, i + 1)) + "_";
    }
  }
  return string(token);
}

string displayTyped(string_view text) {
  string out;
  int stretch = 0;
  auto flush = [&] {
    if (stretch > 0) out += format("⟨{}⟩", stretch);
    stretch = 0;
  };
  for (const string_view key : splitKeys(text)) {
    if (isCharacterKey(key) && parseDisplayChar(key) != '\n') {
      stretch++;
      continue;
    }
    flush();
    out += VF::SequenceDisplay::displayKeyNotation(key);
  }
  flush();
  return out;
}

struct Family {
  string name;
  // The whole count, `2d3w` counting 6; 0 when there is none.
  int count = 0;
  // What a count addresses when it is a position; empty otherwise.
  string_view position;
  bool sameLine = false;
};

// A command's twin family. Synonyms fold first: `ce` acts as `cw` (`:h cw`),
// and a `gj`/`gk` that crossed lines as `j`/`k` (countWithinLine keeps the
// rest apart).
Family commandFamily(string_view command) {
  Family out{.sameLine = command.ends_with(SAME_LINE)};
  if (out.sameLine) command.remove_suffix(SAME_LINE.size());
  out.count = takeCount(command);
  string_view op;
  if (command.size() > 1 && string_view("dcy").contains(command[0])) {
    op = command.substr(0, 1);
    command.remove_prefix(1);
    if (const int inner = takeCount(command)) out.count = max(out.count, 1) * inner;
  }
  string_view motion = command;
  if (op == "c" && motion == "e") motion = "w";
  if (op == "c" && motion == "E") motion = "W";
  if (!out.sameLine && motion == "gj") motion = "j";
  if (!out.sameLine && motion == "gk") motion = "k";

  out.name = format("{}{}", op, motion);
  for (const auto& [first, second] : TWINS) {
    if (motion == first || motion == second) out.name = format("{}{}|{}{}", op, first, op, second);
  }
  const auto position = ranges::find(POSITIONS, motion, &pair<string_view, string_view>::first);
  if (position != POSITIONS.end()) out.position = position->second;
  return out;
}

// A command's row: its family and the bucket of its count, or what a position
// count addresses.
string rowName(string_view command) {
  const Family family = commandFamily(command);
  string row = family.name;
  if (family.count > 0 && !family.position.empty()) {
    row += family.position;
  } else if (family.count >= 7) {
    row += " ×7+";
  } else if (family.count >= 4) {
    row += " ×4–6";
  } else if (family.count >= 2) {
    row += " ×2–3";
  }
  return family.sameLine ? row + string(SAME_LINE) : row;
}

int total(const CommandCounts& counts) {
  int sum = 0;
  for (const auto& [command, n] : counts.commands) sum += n;
  return sum;
}

struct Interned {
  vector<string> names;
  map<string, int, less<>> ids;
};

Interned& interned() {
  static Interned table;
  return table;
}

}  // namespace

void CommandCounts::merge(const CommandCounts& other) {
  for (const auto& [command, n] : other.commands) commands[command] += n;
  typedChars += other.typedChars;
}

void CommandCounts::merge(const RunCommands& other) {
  const vector<string>& names = interned().names;
  for (const auto& [id, n] : other.commands) commands[names[id]] += n;
  typedChars += other.typedChars;
}

bool RunCommands::uses(int command) const {
  const auto it = ranges::lower_bound(commands, command, {}, &pair<int, int>::first);
  return it != commands.end() && it->first == command;
}

RunCommands intern(const CommandCounts& counts) {
  Interned& table = interned();
  RunCommands out{.typedChars = counts.typedChars};
  for (const auto& [command, n] : counts.commands) {
    const auto [it, added] = table.ids.try_emplace(command, ssize(table.names));
    if (added) table.names.push_back(command);
    out.commands.emplace_back(it->second, n);
  }
  ranges::sort(out.commands);
  return out;
}

int internedId(string_view command) {
  const Interned& table = interned();
  const auto it = table.ids.find(command);
  return it == table.ids.end() ? -1 : it->second;
}

span<const UnmodeledCommands> commandTags(bool beats) {
  return beats ? span<const UnmodeledCommands>(BEATS_TAGS) : span<const UnmodeledCommands>(UNBEATEN_TAGS);
}

bool UnmodeledCommands::matches(string_view command, bool counted) const {
  const Family family = commandFamily(command);
  return (counted || family.count == 0) && ranges::contains(families, family.name);
}

vector<string> UnmodeledCommands::variants(bool counted) const {
  vector<string> variants;
  for (const string& name : interned().names) {
    if (matches(name, counted)) variants.push_back(name);
  }
  return variants;
}

string tagLabel(const CommandCounts& user, bool beats) {
  string label;
  for (const auto& tag : commandTags(beats)) {
    if (ranges::any_of(user.commands | views::keys, [&](const string& key) { return tag.matches(key, beats); })) {
      if (!label.empty()) label += ", ";
      label += tag.name;
    }
  }
  return label;
}

void countKeys(CommandCounts& counts, string_view keys, bool insertText) {
  const auto tokens = parseSequence(keys);
  if (!tokens) {
    counts.commands[string(keys)]++;
    return;
  }
  for (const TaggedToken& token : *tokens) {
    switch (token.kind) {
      case TokenKind::Escape:
        break;
      case TokenKind::TypedText:
        if (insertText) countInsertKeys(counts, token.token);
        break;
      default:
        counts.commands[collapseTarget(token.token)]++;
    }
  }
}

bool movedWithinLine(string_view keys, Pos before, Pos after) {
  takeCount(keys);
  return (keys == "gj" || keys == "gk") && after.line == before.line && after.col != before.col;
}

void countWithinLine(CommandCounts& counts, string_view keys) {
  counts.commands[string(keys) + " (same line)"]++;
}

void countInsertKeys(CommandCounts& counts, string_view pressed) {
  for (const string_view key : splitKeys(pressed)) {
    if (isCharacterKey(key)) {
      counts.typedChars++;
    } else {
      counts.commands[string(key)]++;
    }
  }
}

string displayKeys(string_view keys) {
  const auto tokens = parseSequence(keys);
  if (!tokens) return VF::SequenceDisplay::displayKeyNotation(keys);
  string out;
  for (const TaggedToken& token : *tokens) {
    out += token.kind == TokenKind::TypedText ? displayTyped(token.token)
                                               : VF::SequenceDisplay::displayKeyNotation(token.token);
  }
  return out;
}

CommandComparison compareCommands(const CommandCounts& user, const CommandCounts& optimizer) {
  struct Tally {
    int user = 0;
    int optimizer = 0;
    map<string, int> userVariants;
    set<string> variants;
  };
  map<string, Tally> rows;
  for (const auto& [command, n] : user.commands) {
    Tally& row = rows[rowName(command)];
    row.user += n;
    row.userVariants[command] += n;
    row.variants.insert(command);
  }
  for (const auto& [command, n] : optimizer.commands) {
    Tally& row = rows[rowName(command)];
    row.optimizer += n;
    row.variants.insert(command);
  }

  const int userTotal = total(user);
  const int optimizerTotal = total(optimizer);
  CommandComparison out;
  for (const auto& [text, row] : rows) {
    if (row.user + row.optimizer < MIN_OCCURRENCES) continue;
    const double userShare = userTotal > 0 ? double(row.user) / userTotal : 0;
    const double optimizerShare = optimizerTotal > 0 ? double(row.optimizer) / optimizerTotal : 0;
    CommandRow entry{.text = text,
                     .user = row.user,
                     .optimizer = row.optimizer,
                     .userShare = userShare,
                     .optimizerShare = optimizerShare,
                     .variants = {row.variants.begin(), row.variants.end()}};
    entry.ratio = optimizerShare > 0 ? userShare / optimizerShare
                  : userShare > 0    ? numeric_limits<double>::infinity()
                                     : 0;
    if (row.variants.size() > 1) {
      for (const auto& [variant, n] : row.userVariants) {
        if (!entry.split.empty()) entry.split += " · ";
        entry.split += variant + " " + to_string(n);
      }
    }
    if (row.optimizer == 0) {
      out.never.push_back(std::move(entry));
    } else if (entry.ratio > 1 + DEADBAND) {
      out.more.push_back(std::move(entry));
    } else if (entry.ratio < 1 - DEADBAND) {
      out.less.push_back(std::move(entry));
    }
  }

  auto furthest = [](bool above) {
    return [above](const CommandRow& a, const CommandRow& b) {
      if (a.ratio != b.ratio) return above ? a.ratio > b.ratio : a.ratio < b.ratio;
      return a.text < b.text;
    };
  };
  ranges::sort(out.more, furthest(true));
  ranges::sort(out.less, furthest(false));
  ranges::sort(out.never, [](const CommandRow& a, const CommandRow& b) {
    return a.user != b.user ? a.user > b.user : a.text < b.text;
  });
  return out;
}

}  // namespace Stats
