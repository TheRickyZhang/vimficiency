// vimfy_golf: runs the optimizer on VimGolf challenges and compares its key
// count with the site's best score. Reads the directory scripts/golf-fetch.sh
// fills and writes a Markdown report to stdout, with optional TSV and JSON files.
//
// One process per challenge, because a failed CHECK inside a search aborts.

#include <nlohmann/json.hpp>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

import std.compat;
import vf.Interpreter.SequenceParser;
import vf.Keyboard.Config;
import vf.Optimizer.Analyze;
import vf.Optimizer.CompositionOptimizer.CompositionOptimizer;
import vf.Optimizer.SearchControl;
import vf.Optimizer.SearchStats;
import vf.Types.KeyNotation;
import vf.Types.Lines;

using namespace std;
namespace fs = std::filesystem;
using json = nlohmann::json;
using Clock = SearchControl::Clock;

namespace {

// The plugin's defaults (lua/vimficiency/config/init.lua).
constexpr int SLICE_PADDING = 5;
constexpr int MAX_SEARCH_LINES = 500;
constexpr int RESULTS_CALCULATED = 20;
constexpr int DEADLINE_MS = 2000;

// A score counts every key up to Vim's exit, and `ZZ` is the cheapest exit.
constexpr int EXIT_KEYS = 2;
// Past the deadline a search returns its best so far; setup phases do not poll it.
constexpr chrono::seconds KILL_AFTER_DEADLINE{20};

enum class Outcome : uint8_t {
  Scored,
  TooLarge,     // the changed region is taller than MAX_SEARCH_LINES
  NoResult,     // the search found no sequence
  Unsupported,  // text the optimizer does not model
  Missing,      // listed, but its text was not fetched
  Crashed,
  TimedOut,
  COUNT,
};

constexpr string_view OUTCOME_NAMES[] = {
    "Scored", "TooLarge", "NoResult", "Unsupported", "Missing", "Crashed", "TimedOut",
};
static_assert(size(OUTCOME_NAMES) == static_cast<size_t>(Outcome::COUNT));

string_view name(Outcome outcome) { return OUTCOME_NAMES[static_cast<size_t>(outcome)]; }

struct Evaluated {
  Outcome outcome = Outcome::Crashed;
  string detail;
  // Keys of `seq` plus EXIT_KEYS.
  int keys = 0;
  string seq;
};

struct Row {
  string id;
  string title;
  int bestScore = 0;
  Evaluated evaluated;
  double ms = 0;
};

struct Options {
  fs::path dir;
  fs::path tsv;
  fs::path jsonPath;
  string only;
  int jobs = max(1, static_cast<int>(thread::hardware_concurrency()));
  int deadlineMs = DEADLINE_MS;
};

json readJson(const fs::path& path) {
  ifstream in(path, ios::binary);
  if (!in) throw runtime_error("cannot read " + path.string());
  return json::parse(in);
}

// Every line ends in CR LF, so Vim reads the file as 'fileformat' dos.
bool dosText(string_view text) {
  if (text.find('\r') == text.npos || text.front() == '\n') return false;
  for (size_t i = 0; i < text.size(); i++) {
    const bool cr = text[i] == '\r';
    const bool beforeLf = i + 1 < text.size() && text[i + 1] == '\n';
    if (cr != beforeLf) return false;
  }
  return true;
}

// Vim hides a DOS file's carriage returns and a file's final newline.
struct BufferText {
  string text;
  bool dos = false;
  bool finalNewline = false;
};

BufferText bufferText(string text) {
  BufferText buffer;
  buffer.dos = dosText(text);
  if (buffer.dos) erase(text, '\r');
  buffer.finalNewline = text.ends_with('\n');
  if (buffer.finalNewline) text.pop_back();
  buffer.text = std::move(text);
  return buffer;
}

// `:0`, which the VimGolf client opens every challenge with, under 'startofline'.
int openingCol(const Line& line) {
  const size_t nonBlank = line.find_first_not_of(" \t");
  if (nonBlank != line.npos) return static_cast<int>(nonBlank);
  return max(0, line.lastCol());
}

// VimGolf does not score where the cursor ends, but a search needs a goal
// cursor, so the motions it adds to get there are cut.
string beforeFinalMotion(string_view seq) {
  const auto tokens = parseSequence(seq);
  if (!tokens) throw runtime_error("unparsed result: " + formatSequenceParseError(tokens.error(), seq));
  size_t parsed = 0;
  size_t kept = 0;
  for (const TaggedToken& tagged : *tokens) {
    parsed += tagged.token.size();
    if (tagged.kind != TokenKind::Movement) kept = parsed;
  }
  if (parsed != seq.size()) throw runtime_error("tokens do not cover the result: " + string(seq));
  return string(seq.substr(0, kept));
}

// VimGolf scores the bytes Vim logs: one per named key, and one per byte of a
// multibyte character.
int scoredKeys(string_view seq) {
  int keys = 0;
  for (const string_view key : splitKeys(seq)) keys += isKeyName(key) ? 1 : static_cast<int>(key.size());
  return keys;
}

Evaluated evaluate(const json& challenge, int deadlineMs) {
  const BufferText in = bufferText(challenge.at("in").at("data").get<string>());
  const BufferText out = bufferText(challenge.at("out").at("data").get<string>());
  if (in.dos != out.dos) return {Outcome::Unsupported, "line endings change"};
  if (in.finalNewline != out.finalNewline) return {Outcome::Unsupported, "final newline changes"};
  for (const string_view text : {string_view(in.text), string_view(out.text)}) {
    if (text.find('\r') != text.npos) return {Outcome::Unsupported, "carriage return"};
    if (text.find('\0') != text.npos) return {Outcome::Unsupported, "NUL byte"};
  }

  const Lines initial = Lines::unflatten(in.text);
  const Lines goal = Lines::unflatten(out.text);
  if (initial == goal) return {Outcome::Scored, "", EXIT_KEYS, ""};

  const SearchRegion region = computeSearchRegion(0, 0, initial, goal, SLICE_PADDING);
  if (region.paddedHeight() - 1 > MAX_SEARCH_LINES) return {Outcome::TooLarge};

  // The cursor goal is the top, which a search reaches from anywhere in about
  // the same few keys, so it barely steers which edits win. Window-relative
  // motions stay out: the player's terminal size is not part of a challenge.
  const SessionEnds ends{
      .startCol = openingCol(initial[0]),
      .indent = {.autoindent = true},
  };
  const SearchInputs inputs = searchInputs(sliceSearch(initial, goal, ends, "", "", region), {});
  const Clock::time_point deadline = Clock::now() + chrono::milliseconds(deadlineMs);
  const AnalyzeOutput analyzed =
      analyze(inputs, RESULTS_CALCULATED, Config::uniform(), SearchControl(deadline));

  if (analyzed.results.empty()) {
    if (ssize(analyzed.diffs) > CompositionOptimizer::MAX_PLANNED_EDITS) {
      return {Outcome::NoResult, format("{} planned edits", analyzed.diffs.size())};
    }
    if (Clock::now() >= deadline) return {Outcome::NoResult, "deadline"};
    return {Outcome::NoResult, to_string(analyzed.stopReason)};
  }

  Evaluated best{.outcome = Outcome::Scored, .keys = numeric_limits<int>::max()};
  for (const Result& result : analyzed.results) {
    string seq = beforeFinalMotion(result.getSequence().view());
    const int keys = scoredKeys(seq) + EXIT_KEYS;
    if (keys < best.keys) {
      best.keys = keys;
      best.seq = std::move(seq);
    }
  }
  return best;
}

string oneLine(string text) {
  ranges::replace_if(text, [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
  return text;
}

// The child's whole report: outcome, keys, detail and sequence, tab-separated.
// Key notation and `oneLine` details hold no tab or newline.
string serialize(const Evaluated& evaluated) {
  return format("{}\t{}\t{}\t{}\n", static_cast<int>(evaluated.outcome), evaluated.keys,
                oneLine(evaluated.detail), evaluated.seq);
}

Evaluated deserialize(string_view report) {
  if (!report.ends_with('\n')) return {Outcome::Crashed, "incomplete report"};
  report.remove_suffix(1);
  array<string_view, 4> fields;
  for (size_t i = 0; i < fields.size(); i++) {
    const size_t tab = i + 1 < fields.size() ? report.find('\t') : report.npos;
    if (i + 1 < fields.size() && tab == report.npos) return {Outcome::Crashed, "malformed report"};
    fields[i] = report.substr(0, tab);
    if (tab != report.npos) report.remove_prefix(tab + 1);
  }
  Evaluated evaluated;
  int outcome = 0;
  from_chars(fields[0].data(), fields[0].data() + fields[0].size(), outcome);
  from_chars(fields[1].data(), fields[1].data() + fields[1].size(), evaluated.keys);
  evaluated.outcome = static_cast<Outcome>(outcome);
  evaluated.detail = fields[2];
  evaluated.seq = fields[3];
  return evaluated;
}

struct Child {
  pid_t pid = 0;
  int fd = -1;
  size_t row = 0;
  Clock::time_point begun;
  string report;
  bool killed = false;
};

Child spawn(size_t row, const fs::path& challengePath, int deadlineMs) {
  int ends[2];
  if (pipe(ends) != 0) throw runtime_error("pipe failed");
  const pid_t pid = fork();
  if (pid < 0) throw runtime_error("fork failed");
  if (pid == 0) {
    close(ends[0]);
    // Anything a search prints belongs in the log, not the report.
    dup2(STDERR_FILENO, STDOUT_FILENO);
    Evaluated evaluated;
    try {
      evaluated = evaluate(readJson(challengePath), deadlineMs);
    } catch (const exception& e) {
      evaluated = {Outcome::Crashed, e.what()};
    }
    const string report = serialize(evaluated);
    const ssize_t written = write(ends[1], report.data(), report.size());
    _exit(written == ssize(report) ? 0 : 1);
  }
  close(ends[1]);
  return {.pid = pid, .fd = ends[0], .row = row, .begun = Clock::now()};
}

Evaluated reap(const Child& child) {
  int status = 0;
  waitpid(child.pid, &status, 0);
  close(child.fd);
  if (child.killed) return {Outcome::TimedOut};
  if (WIFSIGNALED(status)) return {Outcome::Crashed, strsignal(WTERMSIG(status))};
  return deserialize(child.report);
}

void runAll(vector<Row>& rows, const Options& options) {
  const auto killAfter = chrono::milliseconds(options.deadlineMs) + KILL_AFTER_DEADLINE;
  vector<Child> running;
  size_t next = 0;
  while (next < rows.size() || !running.empty()) {
    for (; next < rows.size() && ssize(running) < options.jobs; next++) {
      const fs::path path = options.dir / "challenges" / (rows[next].id + ".json");
      if (!fs::exists(path)) {
        rows[next].evaluated = {Outcome::Missing};
        continue;
      }
      running.push_back(spawn(next, path, options.deadlineMs));
    }

    vector<pollfd> fds;
    for (const Child& child : running) fds.push_back({child.fd, POLLIN, 0});
    poll(fds.data(), fds.size(), 100);

    for (size_t i = running.size(); i-- > 0;) {
      Child& child = running[i];
      bool closed = false;
      if (fds[i].revents != 0) {
        char buffer[4096];
        const ssize_t got = read(child.fd, buffer, sizeof buffer);
        if (got > 0) child.report.append(buffer, got);
        closed = got <= 0;
      }
      if (!closed) {
        if (!child.killed && Clock::now() - child.begun > killAfter) {
          kill(child.pid, SIGKILL);
          child.killed = true;
        }
        continue;
      }
      Row& row = rows[child.row];
      row.ms = chrono::duration<double, milli>(Clock::now() - child.begun).count();
      row.evaluated = reap(child);
      running.erase(running.begin() + i);
    }
  }
}

vector<Row> listedChallenges(const Options& options) {
  vector<Row> rows;
  for (const json& listed : readJson(options.dir / "challenges.json").at("challenges")) {
    Row row{
        .id = listed.at("id").get<string>(),
        .title = listed.at("title").get<string>(),
        .bestScore = listed.at("best_score").is_null() ? 0 : listed.at("best_score").get<int>(),
    };
    // The id becomes a file name and a link.
    if (row.id.size() != 24 || !ranges::all_of(row.id, [](unsigned char c) { return isalnum(c); })) {
      throw runtime_error("malformed challenge id: " + row.id);
    }
    if (options.only.empty() || options.only == row.id) rows.push_back(std::move(row));
  }
  return rows;
}

bool compared(const Row& row) {
  return row.evaluated.outcome == Outcome::Scored && row.bestScore > 0;
}

double ratio(const Row& row) {
  return static_cast<double>(row.evaluated.keys) / row.bestScore;
}

constexpr pair<double, string_view> BANDS[] = {
    {1.0, "Below best"}, {1.0, "Matched best"}, {1.25, "Over 1 to 1.25×"},
    {1.5, "Over 1.25 to 1.5×"}, {2.0, "Over 1.5 to 2×"}, {5.0, "Over 2 to 5×"},
    {10.0, "Over 5 to 10×"}, {numeric_limits<double>::infinity(), "Over 10×"},
};

size_t scoreBand(const Row& row) {
  if (row.evaluated.keys < row.bestScore) return 0;
  size_t band = 1;
  while (ratio(row) > BANDS[band].first) band++;
  return band;
}

string cell(string_view text) {
  string out;
  for (const char c : text) {
    switch (c) {
      case '|': out += "&#124;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '&': out += "&amp;"; break;
      case '[': out += "\\["; break;
      case ']': out += "\\]"; break;
      case '\n': case '\r': case '\t': out += ' '; break;
      default: out += c;
    }
  }
  return out;
}

void writeJson(const vector<Row>& rows, const Options& options, optional<double> median) {
  json challenges = json::array();
  for (const Row& row : rows) {
    const Evaluated& e = row.evaluated;
    json entry = {{"id", row.id}, {"title", row.title}, {"outcome", name(e.outcome)}};
    if (row.bestScore > 0) entry["best"] = row.bestScore;
    if (e.outcome == Outcome::Scored) {
      entry["keys"] = e.keys;
      entry["sequence"] = e.seq;
    }
    if (compared(row)) entry["band"] = scoreBand(row);
    if (e.outcome == Outcome::NoResult || e.outcome == Outcome::Unsupported) entry["detail"] = e.detail;
    challenges.push_back(std::move(entry));
  }
  json data = {{"deadlineMs", options.deadlineMs}, {"challenges", std::move(challenges)}};
  for (const auto& band : BANDS) data["bands"].push_back(band.second);
  if (median) data["median"] = *median;
  ofstream out(options.jsonPath);
  out << data << '\n';
  out.close();
  if (!out) throw runtime_error("cannot write " + options.jsonPath.string());
}

void writeReport(const vector<Row>& rows, const Options& options) {
  array<int, static_cast<size_t>(Outcome::COUNT)> counts{};
  for (const Row& row : rows) counts[static_cast<size_t>(row.evaluated.outcome)]++;

  cout << "## VimGolf comparison\n\n"
       << rows.size() << " challenges, each searched for at most " << options.deadlineMs
       << " ms. Optimizer keys include `ZZ` and leave the cursor anywhere, as a VimGolf score does."
       << " They are counted under the optimizer's model of Neovim, not replayed in Vim.\n\n"
       << "| Outcome | Challenges |\n|---|---:|\n";
  for (size_t i = 0; i < counts.size(); i++) {
    cout << "| " << OUTCOME_NAMES[i] << " | " << counts[i] << " |\n";
  }

  vector<const Row*> scored;
  for (const Row& row : rows) {
    if (compared(row)) scored.push_back(&row);
  }
  ranges::sort(scored, [](const Row* a, const Row* b) { return ratio(*a) > ratio(*b); });

  optional<double> median;
  if (!scored.empty()) {
    median = ratio(*scored[scored.size() / 2]);
    array<int, size(BANDS)> bands{};
    for (const Row* row : scored) bands[scoreBand(*row)]++;
    cout << "\nOver the " << scored.size() << " challenges with both scores, the median is "
         << format("{:.2f}× the best score.\n\n", *median)
         << "| Optimizer keys against the best score | Challenges |\n|---|---:|\n";
    for (size_t i = 0; i < bands.size(); i++) {
      cout << "| " << BANDS[i].second << " | " << bands[i] << " |\n";
    }
  }

  cout << "\n<details><summary>Every challenge</summary>\n\n"
       << "| Challenge | Best | Optimizer | Ratio | Outcome |\n|---|---:|---:|---:|---|\n";
  const auto line = [](const Row& row) {
    const Evaluated& e = row.evaluated;
    cout << "| [" << cell(row.title) << "](https://www.vimgolf.com/challenges/" << row.id << ") | "
         << row.bestScore << " | ";
    if (e.outcome == Outcome::Scored) {
      cout << e.keys << " | " << (row.bestScore > 0 ? format("{:.2f}", ratio(row)) : "") << " | ";
    } else {
      cout << " | | ";
    }
    cout << name(e.outcome);
    if (!e.detail.empty()) cout << ": " << cell(e.detail);
    cout << " |\n";
  };
  for (const Row* row : scored) line(*row);
  for (size_t outcome = 0; outcome < counts.size(); outcome++) {
    for (const Row& row : rows) {
      if (static_cast<size_t>(row.evaluated.outcome) == outcome && !compared(row)) line(row);
    }
  }
  cout << "\n</details>\n";
  if (!options.jsonPath.empty()) writeJson(rows, options, median);
}

void writeTsv(const vector<Row>& rows, const fs::path& path) {
  ofstream out(path, ios::binary);
  if (!out) throw runtime_error("cannot write " + path.string());
  out << "id\ttitle\tbest\toutcome\tdetail\tkeys\tms\tsequence\n";
  for (const Row& row : rows) {
    const Evaluated& e = row.evaluated;
    out << row.id << '\t' << oneLine(row.title) << '\t' << row.bestScore << '\t' << name(e.outcome)
        << '\t' << e.detail << '\t' << (e.outcome == Outcome::Scored ? to_string(e.keys) : "")
        << '\t' << format("{:.0f}", row.ms) << '\t' << e.seq << '\n';
  }
}

Options parseOptions(int argc, char* argv[]) {
  Options options;
  for (int i = 1; i < argc; i++) {
    const string_view arg = argv[i];
    const auto value = [&]() -> string {
      if (i + 1 >= argc) throw runtime_error(format("{} needs a value", arg));
      return argv[++i];
    };
    if (arg == "--jobs") options.jobs = stoi(value());
    else if (arg == "--deadline-ms") options.deadlineMs = stoi(value());
    else if (arg == "--tsv") options.tsv = value();
    else if (arg == "--json") options.jsonPath = value();
    else if (arg == "--only") options.only = value();
    else if (arg.starts_with("--") || !options.dir.empty()) throw runtime_error(format("unknown argument {}", arg));
    else options.dir = arg;
  }
  if (options.dir.empty() || options.jobs < 1 || options.deadlineMs < 1) {
    throw runtime_error(
        "usage: vimfy_golf <dir> [--jobs N] [--deadline-ms N] [--tsv FILE] [--json FILE] [--only ID]");
  }
  return options;
}

}  // namespace

int main(int argc, char* argv[]) {
  try {
    const Options options = parseOptions(argc, argv);
    vector<Row> rows = listedChallenges(options);
    runAll(rows, options);
    writeReport(rows, options);
    if (!options.tsv.empty()) writeTsv(rows, options.tsv);
    return 0;
  } catch (const exception& e) {
    cerr << "vimfy_golf: " << e.what() << "\n";
    return 1;
  }
}
