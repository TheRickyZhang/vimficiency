// Adds Insert folds to journals and saved sessions captured before capture
// recorded them, as tests/Debug/InsertFoldReplay.lua finds them by replay.
//   VIMFY_DATA=~/.local/share/nvim/vimficiency VIMFY_FOLDS=<dir> \
//     ./build/tests/vimfy_debug --gtest_filter='InsertFoldBackfill.Candidates'
//   nvim --headless -u NONE -i NONE --cmd 'set rtp^=. shell=/bin/false' -l tests/Debug/InsertFoldReplay.lua <dir>
//   VIMFY_DATA=... VIMFY_FOLDS=<dir> ./build/tests/vimfy_debug --gtest_filter='InsertFoldBackfill.Apply'
// Apply copies every file it changes under VIMFY_DATA/backup-insert-folds first,
// and skips a journal a running Neovim still writes.

#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/file.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "proto/journal.pb.h"

import std.compat;
import vf.Interpreter.SequenceParser;
import vf.Journal.Replay;
import vf.Storage.RecordFile;
import vf.Types.KeyNotation;
import vf.Types.Lines;

using namespace std;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

// Keys whose replay could reach past the scratch buffer or end the replay. The
// replay also runs with a shell that fails. Typed text only needs the Insert set.
const set<string_view> UNSAFE_KEYS = {":", "!", "=", "Q", "K", "Z", "<Cmd>", "<C-r>", "<C-o>", "<C-\\>", "<C-z>"};
const set<string_view> UNSAFE_INSERT_KEYS = {"<C-c>", "<Cmd>", "<C-r>", "<C-o>", "<C-\\>", "<C-z>"};

bool noneUnsafe(string_view keys, const set<string_view>& unsafe) {
  return ranges::none_of(splitKeys(keys), [&](string_view key) { return unsafe.contains(key); });
}

// Where the parser can't place the keys, every key is checked as a command.
bool safeToReplay(string_view keys) {
  const auto tokens = parseSequence(keys);
  if (!tokens) return noneUnsafe(keys, UNSAFE_KEYS);
  return ranges::all_of(*tokens, [](const TaggedToken& t) {
    return noneUnsafe(t.token, t.kind == TokenKind::TypedText ? UNSAFE_INSERT_KEYS : UNSAFE_KEYS);
  });
}

const vector<string> SESSION_SHELVES = {"sessions", "saved", "pinned"};

struct Paths {
  fs::path data;
  fs::path folds;
};

Paths paths() {
  const char* data = getenv("VIMFY_DATA");
  const char* folds = getenv("VIMFY_FOLDS");
  if (!data || !folds) return {};
  return {data, folds};
}

// VIMFY_RECHECK lists the edits that already have folds instead, with them.
bool recheck() { return getenv("VIMFY_RECHECK"); }

json keyList(string_view text) {
  json out = json::array();
  for (const auto key : splitKeys(text)) out.push_back(string(key));
  return out;
}

json lineList(const Lines& lines) {
  json out = json::array();
  for (const Line& line : lines) out.push_back(string(line));
  return out;
}

json indentOf(const auto& indent) {
  return {{"autoindent", indent.autoindent}, {"expandtab", indent.expandtab},
          {"copyindent", indent.copyindent}, {"tabstop", indent.tabstop},
          {"shiftwidth", indent.shiftwidth}};
}

// A pressed key and what it resolved to, for each key the journal shows always
// resolving one way.
using Mappings = map<string, string, less<>>;

Mappings learnMappings(const vector<Journal::Event>& events) {
  map<string, set<string>, less<>> seen;
  for (const Journal::Event& e : events) {
    if (e.kind != Journal::EventKind::Atom || e.keys.empty() || splitKeys(e.typed).size() != 1) continue;
    seen[e.typed].insert(e.keys);
  }
  Mappings out;
  for (auto& [pressed, resolved] : seen) {
    if (resolved.size() == 1 && *resolved.begin() != pressed) out[pressed] = *resolved.begin();
  }
  return out;
}

// One edit for the replay, or null when it has nothing safe to replay. Each
// variant is keys to feed and, before each of them, the offset in `typed`: the
// resolved keys first, when they line up with the pressed ones, then the
// pressed keys with the journal's mappings applied before the insert, then the
// pressed keys as they are.
json candidate(string_view keys, string_view typed, json from, json to, json indent, const Mappings& mappings = {}) {
  const auto pressed = splitKeys(typed);
  json offsets = json::array({0});
  for (const auto key : pressed) offsets.push_back(offsets.back().get<size_t>() + key.size());
  json variants = json::array();
  const auto resolved = splitKeys(keys);
  if (resolved.size() == pressed.size() && safeToReplay(keys)) variants.push_back({{"source", "resolved"}, {"keys", keyList(keys)}, {"offsets", offsets}});
  if (typed != keys && safeToReplay(typed)) {
    json applied = json::object();
    for (const auto key : pressed) {
      const auto it = mappings.find(key);
      if (it != mappings.end() && noneUnsafe(it->second, UNSAFE_KEYS)) applied[it->first] = it->second;
    }
    // Mappings can leave Insert, so the parser's view of the typed text doesn't hold.
    if (!applied.empty() && noneUnsafe(typed, UNSAFE_KEYS)) variants.push_back({{"source", "mapped"}, {"keys", keyList(typed)}, {"offsets", offsets}, {"mappings", applied}});
    variants.push_back({{"source", "pressed"}, {"keys", keyList(typed)}, {"offsets", offsets}});
  }
  if (variants.empty()) return nullptr;
  return {{"variants", std::move(variants)}, {"typed", string(typed)},
          {"from", std::move(from)}, {"to", std::move(to)}, {"indent", std::move(indent)}};
}

void journalCandidates(const fs::path& path, json& out) {
  const string bytes = readFrom(path, 0);
  Journal::Replay replay(bytes);
  vector<Journal::Event> events;
  Journal::Event event;
  while (replay.next(event)) {
    if (event.kind == Journal::EventKind::Atom || event.kind == Journal::EventKind::Resync ||
        event.kind == Journal::EventKind::Start) {
      events.push_back(std::move(event));
    }
  }
  const Mappings mappings = learnMappings(events);
  auto state = [](const Journal::Event& e) {
    return json{{"lines", lineList(*e.lines)}, {"row", e.row}, {"col", e.col}};
  };
  for (size_t i = 1; i < events.size(); ++i) {
    const Journal::Event& atom = events[i];
    const Journal::Event& before = events[i - 1];
    if (atom.kind != Journal::EventKind::Atom || atom.foldOffsets.empty() == recheck() || atom.typed.empty()) continue;
    // Only an atom alone in its tick, after a state of its own, has both ends recorded.
    if (before.kind == Journal::EventKind::Start || before.tick == atom.tick) continue;
    if (i + 1 < events.size() && events[i + 1].tick == atom.tick) continue;
    if (before.buf != atom.buf || before.win != atom.win || !before.normalMode || !atom.normalMode) continue;
    if (!before.lines || !atom.lines || before.row >= ssize(*before.lines)) continue;
    json edit = candidate(atom.keys, atom.typed, state(before), state(atom), indentOf(before.indent), mappings);
    if (edit.is_null()) continue;
    edit["file"] = path.string();
    edit["atom"] = atom.atomIndex;
    if (recheck()) edit["stored"] = atom.foldOffsets;
    out.push_back(std::move(edit));
  }
}

json readJson(const fs::path& path) {
  ifstream in(path, ios::binary);
  return json::parse(in);
}

string sessionText(const json& session) { return session.dump(2) + "\n"; }

void sessionCandidates(const fs::path& path, json& out, int& unstable) {
  const string original = readFrom(path, 0);
  const json session = json::parse(original, nullptr, false);
  if (session.is_discarded() || !session.contains("recording")) return;
  // Apply rewrites the whole file; only one that encodes back unchanged is touched.
  if (sessionText(session) != original) {
    unstable++;
    return;
  }
  const json& recording = session["recording"];
  vector<string> lines = session["lines"].get<vector<string>>();
  json indent = session.contains("indent") ? session["indent"] : json(nullptr);
  int row = recording["row"], col = recording["col"];
  string mode = recording["mode"];
  const json& steps = recording["steps"];
  for (size_t i = 0; i < steps.size(); ++i) {
    const json& step = steps[i];
    json from = {{"lines", lines}, {"row", row}, {"col", col}};
    for (const json& delta : step["deltas"]) {
      const int first = delta["first"], count = delta["old_count"];
      lines.erase(lines.begin() + first, lines.begin() + first + count);
      const auto added = delta["lines"].get<vector<string>>();
      lines.insert(lines.begin() + first, added.begin(), added.end());
    }
    if (lines.empty()) lines.emplace_back();
    const string before = std::exchange(mode, step["mode"].get<string>());
    row = step["row"];
    col = step["col"];
    if (step.contains("fold_offsets") != recheck() || before != "n" || mode != "n") continue;
    const string keys = step["keys"];
    const string typed = step.contains("typed") ? step["typed"].get<string>() : keys;
    json edit = candidate(keys, typed, std::move(from), {{"lines", lines}, {"row", row}, {"col", col}}, indent);
    if (edit.is_null()) continue;
    edit["file"] = path.string();
    edit["step"] = i;
    if (recheck()) edit["stored"] = step["fold_offsets"];
    out.push_back(std::move(edit));
  }
}

void writeAtomically(const fs::path& path, string_view bytes) {
  const auto mtime = fs::last_write_time(path);
  const fs::path temp = path.string() + ".tmp";
  {
    ofstream out(temp, ios::binary | ios::trunc);
    out.exceptions(ios::badbit | ios::failbit);
    out << bytes;
  }
  const int fd = ::open(temp.c_str(), O_RDONLY | O_CLOEXEC);
  ASSERT_GE(fd, 0);
  ASSERT_EQ(::fsync(fd), 0);
  ::close(fd);
  fs::last_write_time(temp, mtime);
  fs::rename(temp, path);
}

void backup(const Paths& p, const fs::path& path) {
  const fs::path target = p.data / "backup-insert-folds" / fs::relative(path, p.data);
  fs::create_directories(target.parent_path());
  fs::copy_file(path, target, fs::copy_options::skip_existing);
}

// Holds an exclusive lock on `path`; false while another process holds any.
struct ExclusiveLock {
  int fd = -1;
  explicit ExclusiveLock(const fs::path& path) {
    fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) != 0) {
      ::close(fd);
      fd = -1;
    }
  }
  ~ExclusiveLock() {
    if (fd >= 0) ::close(fd);
  }
  explicit operator bool() const { return fd >= 0; }
};

int64_t lastJournalSize(const fs::path& samples) {
  const string bytes = readFrom(samples, 0);
  string_view rest = bytes, entry;
  vf::journal::SampleRecord record;
  int64_t size = -1;
  while (nextRecord(rest, entry) && record.ParseFromArray(entry.data(), entry.size())) {
    if (record.has_journal_size()) size = record.journal_size();
  }
  return size;
}

// Returns the number of atoms given folds.
int applyJournal(const Paths& p, const fs::path& path, const map<int, vector<uint32_t>>& folds) {
  const ExclusiveLock lock(path);
  if (!lock) {
    cout << "skipped, still open: " << path.filename().string() << "\n";
    return 0;
  }
  const string bytes = readFrom(path, 0);
  string out;
  out.reserve(bytes.size() + folds.size() * 8);
  string_view rest = bytes, entry;
  vf::journal::Record record;
  int atoms = 0, changed = 0;
  while (true) {
    const string_view before = rest;
    if (!nextRecord(rest, entry)) break;
    const string_view whole = before.substr(0, before.size() - rest.size());
    if (!record.ParseFromArray(entry.data(), entry.size()) || !record.has_atom()) {
      out += whole;
      continue;
    }
    const auto it = folds.find(atoms++);
    if (it == folds.end() || record.atom().fold_offsets_size() > 0) {
      out += whole;
      continue;
    }
    for (const uint32_t offset : it->second) record.mutable_atom()->add_fold_offsets(offset);
    vf::journal::File file;
    *file.add_records() = record;
    out += file.SerializeAsString();
    changed++;
  }
  out += rest;
  if (changed == 0) return 0;

  backup(p, path);
  fs::path samples = path;
  samples.replace_extension(".samples");
  const bool sampled = fs::exists(samples) && lastJournalSize(samples) == int64_t(bytes.size());
  writeAtomically(path, out);
  if (sampled) {
    backup(p, samples);
    vf::journal::SampleFile file;
    file.add_records()->set_journal_size(out.size());
    ofstream(samples, ios::binary | ios::app) << file.SerializeAsString();
  }
  return changed;
}

int applySession(const Paths& p, const fs::path& path, const map<int, vector<uint32_t>>& folds) {
  const string original = readFrom(path, 0);
  json session = json::parse(original);
  if (sessionText(session) != original) return 0;
  json& steps = session["recording"]["steps"];
  int changed = 0;
  for (const auto& [step, offsets] : folds) {
    if (steps[step].contains("fold_offsets")) continue;
    steps[step]["fold_offsets"] = offsets;
    changed++;
  }
  if (changed == 0) return 0;
  backup(p, path);
  writeAtomically(path, sessionText(session));
  return changed;
}

TEST(InsertFoldBackfill, Candidates) {
  const Paths p = paths();
  if (p.data.empty()) GTEST_SKIP() << "set VIMFY_DATA and VIMFY_FOLDS";
  fs::create_directories(p.folds);
  json out = json::array();
  int journals = 0, sessions = 0, unstable = 0;
  for (const auto& entry : fs::directory_iterator(p.data / "journal")) {
    if (entry.path().extension() != ".vfj") continue;
    journals++;
    journalCandidates(entry.path(), out);
  }
  const size_t fromJournals = out.size();
  for (const string& shelf : SESSION_SHELVES) {
    if (!fs::is_directory(p.data / shelf)) continue;
    for (const auto& entry : fs::directory_iterator(p.data / shelf)) {
      if (entry.path().extension() != ".json") continue;
      sessions++;
      sessionCandidates(entry.path(), out, unstable);
    }
  }
  ofstream(p.folds / "candidates.json") << out.dump(-1, ' ', false, json::error_handler_t::replace);
  cout << format("journals={} sessions={} (re-encode differs: {}) candidates: journal={} session={}\n",
                 journals, sessions, unstable, fromJournals, out.size() - fromJournals);
}

TEST(InsertFoldBackfill, Apply) {
  const Paths p = paths();
  if (p.data.empty()) GTEST_SKIP() << "set VIMFY_DATA and VIMFY_FOLDS";
  const ExclusiveLock sampler(p.data / "journal" / "sampler.lock");
  ASSERT_TRUE(sampler) << "the sampler is running";
  map<string, map<int, vector<uint32_t>>> journalFolds, sessionFolds;
  for (const json& found : readJson(p.folds / "folds.json")) {
    const auto offsets = found["offsets"].get<vector<uint32_t>>();
    if (found.contains("atom")) journalFolds[found["file"]][found["atom"]] = offsets;
    else sessionFolds[found["file"]][found["step"]] = offsets;
  }
  int atoms = 0, journals = 0, steps = 0, sessions = 0;
  for (const auto& [file, folds] : journalFolds) {
    const int changed = applyJournal(p, file, folds);
    atoms += changed;
    journals += changed > 0;
  }
  for (const auto& [file, folds] : sessionFolds) {
    const int changed = applySession(p, file, folds);
    steps += changed;
    sessions += changed > 0;
  }
  cout << format("folded atoms={} in journals={}; steps={} in sessions={}\n", atoms, journals, steps, sessions);
}

}  // namespace

namespace {

// Journals whose samples cover the whole file; Apply must not change this count.
TEST(InsertFoldBackfill, Coverage) {
  const Paths p = paths();
  if (p.data.empty()) GTEST_SKIP() << "set VIMFY_DATA and VIMFY_FOLDS";
  int journals = 0, covered = 0;
  for (const auto& entry : fs::directory_iterator(p.data / "journal")) {
    if (entry.path().extension() != ".vfj") continue;
    journals++;
    fs::path samples = entry.path();
    samples.replace_extension(".samples");
    covered += fs::exists(samples) && lastJournalSize(samples) == int64_t(entry.file_size());
  }
  cout << format("journals={} fully sampled={}\n", journals, covered);
}

}  // namespace

namespace {

// VIMFY_JOURNAL_FILE=<file.vfj> VIMFY_ATOMS=<first>-<last>
TEST(InsertFoldBackfill, DumpAtoms) {
  const char* file = getenv("VIMFY_JOURNAL_FILE");
  const char* range = getenv("VIMFY_ATOMS");
  if (!file || !range) GTEST_SKIP() << "set VIMFY_JOURNAL_FILE and VIMFY_ATOMS";
  const string text = range;
  const int first = stoi(text.substr(0, text.find('-'))), last = stoi(text.substr(text.find('-') + 1));
  const string bytes = readFrom(file, 0);
  Journal::Replay replay(bytes);
  Journal::Event e;
  while (replay.next(e)) {
    if (e.kind == Journal::EventKind::Resync) cout << format("  resync tick={} buf={} win={} row={} col={}\n", e.tick, e.buf, e.win, e.row, e.col);
    if (e.kind != Journal::EventKind::Atom || e.atomIndex < first || e.atomIndex > last) continue;
    string folds;
    for (const auto o : e.foldOffsets) folds += to_string(o) + " ";
    cout << format("#{} tick={} buf={} win={} kind={} normal={} keys={} typed={} insert({})={} folds=[{}]\n", e.atomIndex,
                   e.tick, e.buf, e.win, e.atomKind, e.normalMode, e.keys, e.typed, e.typedInsertKnown, e.typedInsert, folds);
  }
}

}  // namespace
