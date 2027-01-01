// vimfy_quality: how good the optimizer's answers are on a frozen set of recorded
// problems, and what they cost to find. `freeze` picks the set once; `run` solves
// it and writes one row per problem; `compare` joins runs by problem. A run never
// says what makes it different, so a parameter, an edit to the code and another
// commit all compare the same way.
//
//   vimfy_quality freeze
//   vimfy_quality run base.tsv
//   vimfy_quality run new.tsv --set nav:useDirectionalPruning=0
//   vimfy_quality compare base.tsv new.tsv...

#include <cstdio>
#include <cstdlib>

#include <nlohmann/json.hpp>

import std.compat;
import vf.Effort.RunningEffort;
import vf.Journal.Evaluate;
import vf.Journal.Replay;
import vf.Journal.Windows;
import vf.Keyboard.Config;
import vf.Optimizer.Analyze;
import vf.Optimizer.CompositionOptimizer.CompositionOptimizer;
import vf.Optimizer.NavOptimizer.NavOptimizer;
import vf.Optimizer.OptimizerParamOverrides;
import vf.Optimizer.SearchControl;
import vf.Optimizer.SearchStats;
import vf.Types.Lines;
import vf.Types.NavContext;
import vf.Versions;

using namespace std;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// The plugin's defaults (lua/vimficiency/config/init.lua).
constexpr int SLICE_PADDING = 5;
constexpr int MAX_SEARCH_LINES = 500;
constexpr int RESULTS_CALCULATED = 20;

constexpr int WINDOW_ATOMS = 8;
constexpr int64_t IDLE_GAP_MS = 30000;
constexpr int BOOTSTRAP_ROUNDS = 2000;
constexpr double EPS = 1e-9;
constexpr string_view FORMAT = "vimfy_quality 2";
constexpr string_view PROBLEMS_FORMAT = "vimfy_quality problems 1";

enum Kind : uint8_t { MOVE, EDIT, KINDS };
constexpr array<string_view, KINDS> KIND_NAMES{"move", "edit"};

// SESSION is a saved session. JOURNAL is WINDOW_ATOMS commands in a row, cut from
// the journal wherever the count falls.
enum Source : uint8_t { SESSION, JOURNAL, SOURCES };
constexpr array<string_view, SOURCES> SOURCE_NAMES{"session", "journal"};

// FIRST stops at the first answer, which is what one search inside Composition
// gets. SHOWN is the best of RESULTS_CALCULATED, which is what the plugin shows.
enum Answer : uint8_t { FIRST, SHOWN, ANSWERS };
constexpr array<string_view, ANSWERS> ANSWER_NAMES{"first", "shown"};

struct Solved {
  double cost = -1;  // negative = no answer
  long states = 0;
  bool capped = false;
};

struct Row {
  uint64_t id = 0;
  Kind kind = MOVE;
  Source source = SESSION;
  string group;
  double userCost = 0;
  array<Solved, ANSWERS> solved;
  string seq;  // the SHOWN answer; moves only, since an edit's holds typed text
  // Not written out: no answer, only because every path passed the effort limit
  // set by the user's own keys.
  bool unbeaten = false;
};

struct Problem {
  uint64_t id;
  Kind kind;
  Source source;
  string group;  // recorded together, so likely to resemble each other
  SearchInputs inputs;
};

[[noreturn]] void fail(const string& what) {
  fprintf(stderr, "vimfy_quality: %s\n", what.c_str());
  exit(2);
}

class Hash {
public:
  void add(string_view bytes) {
    add(static_cast<int64_t>(bytes.size()));
    for (const unsigned char c : bytes) step(c);
  }
  void add(int64_t value) {
    for (int i = 0; i < 8; i++) step(static_cast<unsigned char>(value >> (8 * i)));
  }
  void add(const Lines& lines) {
    add(static_cast<int64_t>(lines.size()));
    for (const Line& line : lines) add(string_view(line));
  }
  uint64_t get() const { return hash; }

private:
  void step(unsigned char c) { hash = (hash ^ c) * 0x100000001b3; }
  uint64_t hash = 0xcbf29ce484222325;
};

uint64_t idOf(const SearchInputs& in) {
  Hash h;
  h.add(in.initialLines);
  h.add(in.goalLines);
  for (const CursorPos& pos : {in.initialPos, in.goalPos}) {
    h.add(int64_t(pos.line));
    h.add(int64_t(pos.col));
  }
  h.add(int64_t(in.boundary.hasLinesAbove()));
  h.add(int64_t(in.boundary.hasLinesBelow()));
  h.add(int64_t(in.initialPos.targetCol));
  h.add(int64_t(in.navContext.windowHeight));
  h.add(int64_t(in.navContext.scrollAmount));
  const ScreenLayout& screen = in.navContext.screen;
  for (const int v : {int(screen.wrap), screen.firstWidth, screen.continuationWidth, screen.tabstop,
                      int(screen.list), int(screen.unevenRows)}) h.add(int64_t(v));
  const IndentOptions& indent = in.indent;
  for (const int v : {int(indent.autoindent), int(indent.expandtab), int(indent.copyindent), indent.tabstop,
                      indent.shiftwidth}) h.add(int64_t(v));
  h.add(string_view(in.userTyped));
  return h.get();
}

// ---- freeze -----------------------------------------------------------------

template <class Work>
void inParallel(int jobs, size_t count, Work&& work) {
  atomic<size_t> next = 0;
  vector<jthread> pool;
  for (int t = 0; t < jobs; t++) {
    pool.emplace_back([&] { for (size_t i; (i = next++) < count;) work(i); });
  }
}

// The fields of a saved session (lua/vimficiency/session/disk.lua) that make up
// its search, so one reader takes both.
json toJson(const SearchInputs& in) {
  const ScreenLayout& screen = in.navContext.screen;
  const IndentOptions& indent = in.indent;
  json out{
      {"lines", json::array()}, {"goal_lines", json::array()},
      {"start_row", in.initialPos.line}, {"start_col", in.initialPos.col},
      {"end_row", in.goalPos.line}, {"end_col", in.goalPos.col},
      {"has_lines_above", in.boundary.hasLinesAbove()}, {"has_lines_below", in.boundary.hasLinesBelow()},
      {"window_height", in.navContext.windowHeight}, {"scroll_amount", in.navContext.scrollAmount},
      {"user_seq", in.userSeq}, {"user_typed", in.userTyped},
      {"indent", {{"autoindent", indent.autoindent}, {"expandtab", indent.expandtab},
                  {"copyindent", indent.copyindent}, {"tabstop", indent.tabstop},
                  {"shiftwidth", indent.shiftwidth}}}};
  for (const Line& line : in.initialLines) out["lines"].push_back(string(line));
  for (const Line& line : in.goalLines) out["goal_lines"].push_back(string(line));
  if (screen.known()) {
    out["screen"] = {{"wrap", screen.wrap}, {"first_width", screen.firstWidth},
                     {"continuation_width", screen.continuationWidth}, {"tabstop", screen.tabstop},
                     {"list", screen.list}, {"uneven_rows", screen.unevenRows}};
    out["start_curswant"] = in.initialPos.targetCol;
  }
  return out;
}

SearchInputs fromJson(const json& in) {
  SearchSlice slice;
  for (const json& line : in.at("lines")) slice.initialLines.push_back(line.get<string>());
  for (const json& line : in.at("goal_lines")) slice.goalLines.push_back(line.get<string>());
  slice.ends = {.startRow = in.at("start_row"), .startCol = in.at("start_col"),
                .endRow = in.at("end_row"), .endCol = in.at("end_col"),
                .windowHeight = in.at("window_height"), .scrollAmount = in.at("scroll_amount")};
  const json& indent = in.at("indent");
  slice.ends.indent = {indent.at("autoindent"), indent.at("expandtab"), indent.at("copyindent"),
                       indent.at("tabstop"), indent.at("shiftwidth")};
  if (in.contains("screen")) {
    const json& screen = in["screen"];
    slice.ends.screen = {.wrap = screen.at("wrap"), .firstWidth = screen.at("first_width"),
                         .continuationWidth = screen.at("continuation_width"), .tabstop = screen.at("tabstop"),
                         .list = screen.value("list", false), .unevenRows = screen.value("uneven_rows", false)};
    slice.ends.screenCheckedRadius = screen.value("checked_radius", 0);
    if (in.contains("start_curswant")) slice.ends.startCurswant = in["start_curswant"].get<int>();
  }
  slice.hasLinesAbove = in.at("has_lines_above");
  slice.hasLinesBelow = in.at("has_lines_below");
  slice.userSeq = in.at("user_seq");
  slice.userTyped = in.at("user_typed");
  return searchInputs(std::move(slice), {});
}

struct Counts {
  long recorded = 0, unreadable = 0, tooLarge = 0, unsupported = 0, notText = 0, unmoved = 0, repeated = 0;
};

using ProblemMap = map<uint64_t, Problem>;

void add(ProblemMap& found, Counts& counts, Source source, string group, SearchInputs inputs) {
  const Kind kind = inputs.initialLines == inputs.goalLines ? MOVE : EDIT;
  if (kind == MOVE && inputs.initialPos.pos() == inputs.goalPos.pos()) {
    counts.unmoved++;
    return;
  }
  try {
    (void)toJson(inputs).dump();
  } catch (const json::type_error&) {  // not UTF-8
    counts.notText++;
    return;
  }
  const uint64_t id = idOf(inputs);
  const auto [it, added] = found.try_emplace(id, Problem{id, kind, source, group, std::move(inputs)});
  if (added) return;
  counts.repeated++;
  // The earliest group, whichever thread came first.
  it->second.group = min(it->second.group, group);
}

vector<fs::path> filesIn(const fs::path& dir, string_view extension) {
  vector<fs::path> files;
  if (!fs::is_directory(dir)) return files;
  for (const auto& entry : fs::directory_iterator(dir)) {
    if (entry.path().extension() == extension) files.push_back(entry.path());
  }
  ranges::sort(files);
  return files;
}

ProblemMap readSessions(const fs::path& dir, Counts& counts) {
  ProblemMap found;
  for (const fs::path& path : filesIn(dir, ".json")) {
    counts.recorded++;
    try {
      ifstream in(path);
      const json session = json::parse(in);
      const auto finished = chrono::sys_seconds(chrono::seconds(session.at("finished_wall_epoch").get<int64_t>()));
      add(found, counts, SESSION, format("{:%Y%m%d-%H}", finished), fromJson(session));
    } catch (const json::exception&) {
      counts.unreadable++;
    }
  }
  return found;
}

ProblemMap readJournals(const fs::path& dir, int jobs, Counts& counts) {
  const vector<fs::path> files = filesIn(dir, ".vfj");
  const Journal::EvaluateParams params{.slicePadding = SLICE_PADDING, .maxSearchLines = MAX_SEARCH_LINES};
  ProblemMap found;
  mutex lock;
  inParallel(jobs, files.size(), [&](size_t f) {
    ifstream in(files[f], ios::binary);
    const string bytes(istreambuf_iterator<char>(in), {});
    Journal::Replay replay(bytes);
    const array<int, 1> sizes{WINDOW_ATOMS};
    Journal::WindowCutter cutter(sizes, IDLE_GAP_MS);
    Journal::Event event;
    vector<Journal::Window> windows;
    while (replay.next(event)) {
      windows.clear();
      cutter.push(event, windows);
      for (const Journal::Window& window : windows) {
        Journal::WindowSlice slice = Journal::sliceWindow(window, params);
        const lock_guard guard(lock);
        counts.recorded++;
        if (slice.outcome == Journal::Outcome::Scored) {
          add(found, counts, JOURNAL, files[f].stem().string(), std::move(slice.inputs));
        } else {
          (slice.outcome == Journal::Outcome::TooLarge ? counts.tooLarge : counts.unsupported)++;
        }
      }
    }
  });
  return found;
}

// `count` problems taken in turn from each day, so that a few busy days do not
// stand for the whole history. Within a day the ids, being hashes, pick at random.
vector<const Problem*> spreadOverDays(const ProblemMap& found, Kind kind, size_t count) {
  map<string, vector<const Problem*>> days;
  for (const auto& [id, problem] : found) {
    if (problem.kind == kind) days[problem.group.substr(0, 8)].push_back(&problem);
  }
  vector<const Problem*> picked;
  for (size_t turn = 0, before = 1; picked.size() != before; turn++) {
    before = picked.size();
    for (const auto& [day, problems] : days) {
      if (turn < problems.size() && picked.size() < count) picked.push_back(problems[turn]);
    }
  }
  return picked;
}

int freeze(const fs::path& out, const fs::path& data, size_t count, int jobs) {
  if (fs::exists(out)) {
    fail(out.string() + " exists, and earlier runs compare only on it; freeze another with --problems <file>");
  }
  Counts ofSessions, ofJournals;
  const ProblemMap sessions = readSessions(data / "sessions", ofSessions);
  ProblemMap journals = readJournals(data / "journal", jobs, ofJournals);
  ofJournals.repeated += erase_if(journals, [&](const auto& entry) { return sessions.contains(entry.first); });

  vector<const Problem*> picked;
  for (const Kind kind : {MOVE, EDIT}) {
    for (const auto& [id, problem] : sessions) {
      if (problem.kind == kind) picked.push_back(&problem);
    }
    const size_t have = ranges::count(picked, kind, &Problem::kind);
    picked.append_range(spreadOverDays(journals, kind, count - min(count, have)));
  }

  string text = json{{"format", PROBLEMS_FORMAT}}.dump() + '\n';
  array<array<int, SOURCES>, KINDS> written{};
  for (const Problem* problem : picked) {
    json line = toJson(problem->inputs);
    line["source"] = SOURCE_NAMES[problem->source];
    line["group"] = problem->group;
    const string encoded = line.dump();
    if (idOf(fromJson(json::parse(encoded))) != problem->id) fail("a problem does not read back as it was written");
    text += encoded + '\n';
    written[problem->kind][problem->source]++;
  }
  fs::create_directories(fs::absolute(out).parent_path());
  ofstream file(out, ios::binary | ios::noreplace);
  file << text;
  file.close();
  if (!file) fail("cannot write " + out.string());

  for (const auto& [name, c] : {pair{"sessions", ofSessions}, pair{"journal windows", ofJournals}}) {
    printf("%ld %s; left out %ld unmoved, %ld repeated, %ld too large, %ld unsupported, %ld not UTF-8, %ld unreadable\n",
           c.recorded, name, c.unmoved, c.repeated, c.tooLarge, c.unsupported, c.notText, c.unreadable);
  }
  for (const Kind kind : {MOVE, EDIT}) {
    printf("froze %d %ss from sessions and %d from the journal\n", written[kind][SESSION], KIND_NAMES[kind].data(),
           written[kind][JOURNAL]);
  }
  printf("%s (%.1f MB)\n", out.c_str(), text.size() / 1e6);
  return 0;
}

// ---- run --------------------------------------------------------------------

struct RunOptions {
  fs::path out;
  fs::path problems;
  string keyboard = "uniform";
  string overrides;
  vector<Source> sources{SESSION, JOURNAL};
  size_t sample = numeric_limits<size_t>::max();  // of each kind and source
  int jobs = 1;
};

struct ProblemSet {
  uint64_t id;  // of the whole file, whatever part of it a run samples
  vector<Problem> problems;
};

ProblemSet readProblems(const fs::path& path, span<const Source> sources, size_t sample) {
  ifstream in(path);
  if (!in) fail("no problems at " + path.string() + "; `vimfy_quality freeze` picks them");
  string line;
  array<array<ProblemMap, SOURCES>, KINDS> found;
  Hash hash;
  try {
    if (!getline(in, line) || json::parse(line).at("format") != PROBLEMS_FORMAT) {
      fail(path.string() + " does not hold problems of this format");
    }
    while (getline(in, line)) {
      const json record = json::parse(line);
      SearchInputs inputs = fromJson(record);
      const uint64_t id = idOf(inputs);
      hash.add(int64_t(id));
      const Kind kind = inputs.initialLines == inputs.goalLines ? MOVE : EDIT;
      const Source source = record.at("source") == SOURCE_NAMES[SESSION] ? SESSION : JOURNAL;
      found[kind][source].try_emplace(id, Problem{id, kind, source, record.at("group"), std::move(inputs)});
    }
  } catch (const json::exception& e) {
    fail(path.string() + ": " + e.what());
  }
  ProblemSet set{.id = hash.get()};
  for (auto& bySource : found) {
    for (const Source source : sources) {
      for (auto& [id, problem] : bySource[source] | views::take(sample)) set.problems.push_back(std::move(problem));
    }
  }
  return set;
}

Row solve(const Problem& problem, const Config& config, const OptimizerParamOverrides& overrides) {
  const SearchInputs& in = problem.inputs;
  Row row{.id = problem.id, .kind = problem.kind, .source = problem.source, .group = problem.group,
          .userCost = getEffort(in.userTyped, config)};
  for (const Answer answer : {FIRST, SHOWN}) {
    const int wanted = answer == FIRST ? 1 : RESULTS_CALCULATED;
    Solved& solved = row.solved[answer];
    const auto record = [&](const auto& results, SearchStopReason stop) {
      solved.capped = stop == SearchStopReason::MaxPopsReached;
      for (const auto& result : results) {
        if (solved.cost >= 0 && result.getCost() >= solved.cost) continue;
        solved.cost = result.getCost();
        if (problem.kind == MOVE) row.seq = result.getSequence().str();
      }
    };
    if (problem.kind == MOVE) {
      const auto params = overrides.resolved(
          NavOptimizerParams{}.withMaxResults(wanted).withMaxResultsPerEndPos(wanted));
      const auto result = NavOptimizer(config).optimize(
          in.initialLines, in.initialPos, in.goalPos, params, in.userTyped, in.boundary,
          in.navContext, SearchControl::NEVER_STOP);
      record(result.getResults(), result.getStats().stopReason());
      solved.states = result.getStats().nodesExplored();
    } else {
      auto params = overrides.resolved(CompositionOptimizerParams{}.withMaxResults(wanted));
      params.transform.indent = in.indent;
      const auto result = CompositionOptimizer(config).optimize(
          in.initialLines, in.initialPos, in.goalLines, in.goalPos, params, in.userTyped,
          in.boundary, in.navContext, SearchControl::NEVER_STOP);
      const auto& stats = result.getStats();
      record(result.getResults(), stats.stopReason());
      row.unbeaten = solved.cost < 0 && stats.stopReason() == SearchStopReason::FullyExplored &&
                     stats.statesOverEffortCap() > 0;
      solved.states = long(stats.nodesExplored()) + stats.navNodesExplored() + stats.editNodesExplored();
    }
  }
  return row;
}

int run(const RunOptions& options) {
  string encoded = options.overrides;
  const auto overrides = OptimizerParamOverrides::parse(encoded);
  if (!overrides) fail(formatOptimizerParamOverrideErrors(overrides.error()));
  if (options.keyboard != "uniform" && options.keyboard != "qwerty") fail("unknown keyboard " + options.keyboard);
  const Config config = options.keyboard == "qwerty" ? Config::qwerty() : Config::uniform();

  const auto [setId, problems] = readProblems(options.problems, options.sources, options.sample);
  vector<Row> rows(problems.size());
  inParallel(options.jobs, problems.size(),
             [&](size_t i) { rows[i] = solve(problems[i], config, *overrides); });

  ranges::replace(encoded, '\n', ' ');
  ofstream out(options.out);
  out << "# " << FORMAT << "\n# keyboard " << options.keyboard << "\n# scoring " << SCORING_VERSION
      << "\n# problems " << format("{:016x}", setId) << "\n# set " << encoded << '\n';
  for (const Row& row : rows) {
    out << format("{:016x}\t{}\t{}\t{}\t{}", row.id, KIND_NAMES[row.kind], SOURCE_NAMES[row.source],
                  row.group, row.userCost);
    for (const Solved& s : row.solved) out << format("\t{}\t{}\t{}", s.cost, s.states, int(s.capped));
    out << '\t' << row.seq << '\n';
  }
  out.close();
  if (!out) fail("cannot write " + options.out.string());

  for (const Source source : options.sources) {
    for (const Kind kind : {MOVE, EDIT}) {
      int n = 0, none = 0, unbeaten = 0, capped = 0;
      for (const Row& row : rows) {
        if (row.kind != kind || row.source != source) continue;
        n++;
        none += row.solved[SHOWN].cost < 0;
        unbeaten += row.unbeaten;
        capped += row.solved[SHOWN].capped;
      }
      const string why = kind == EDIT ? format(" ({} because every path passed the effort limit)", unbeaten) : "";
      printf("%d %s %ss: %d without an answer%s, %d hit the state cap\n", n, SOURCE_NAMES[source].data(),
             KIND_NAMES[kind].data(), none, why.c_str(), capped);
    }
  }
  return 0;
}

// ---- compare ----------------------------------------------------------------

struct Run {
  string name, keyboard, scoring, problems, set;
  map<uint64_t, Row> rows;
};

Run load(const fs::path& path) {
  ifstream in(path);
  if (!in) fail("cannot read " + path.string());
  Run run{.name = path.stem().string()};
  string line;
  if (!getline(in, line) || line != "# " + string(FORMAT)) fail(path.string() + " is not a run of this format");
  while (getline(in, line)) {
    if (line.starts_with("# ")) {
      const size_t space = line.find(' ', 2);
      const string key = line.substr(2, space - 2), value = line.substr(space + 1);
      if (key == "keyboard") run.keyboard = value;
      else if (key == "scoring") run.scoring = value;
      else if (key == "problems") run.problems = value;
      else if (key == "set") run.set = value;
      continue;
    }
    vector<string> fields;
    for (const auto field : string_view(line) | views::split('\t')) fields.emplace_back(string_view(field));
    if (fields.size() != 6 + 3 * ANSWERS) fail("malformed row in " + path.string() + ": " + line);
    Row row{.id = stoull(fields[0], nullptr, 16), .kind = fields[1] == KIND_NAMES[EDIT] ? EDIT : MOVE,
            .source = fields[2] == SOURCE_NAMES[SESSION] ? SESSION : JOURNAL, .group = fields[3],
            .userCost = stod(fields[4])};
    for (int a = 0; a < ANSWERS; a++) {
      row.solved[a] = {stod(fields[5 + 3 * a]), stol(fields[6 + 3 * a]), fields[7 + 3 * a] == "1"};
    }
    row.seq = fields.back();
    run.rows.emplace(row.id, std::move(row));
  }
  return run;
}

// One problem both runs answered: its relative change in cost, and its group.
struct Change {
  double relative;
  const string* group;
};

// 95% interval of the mean, resampling whole groups because the problems in
// one resemble each other.
pair<double, double> interval(const vector<Change>& changes) {
  map<string_view, pair<double, int>> byGroup;
  for (const Change& c : changes) {
    auto& [sum, n] = byGroup[*c.group];
    sum += c.relative;
    n++;
  }
  vector<pair<double, int>> groups;
  for (const auto& [name, total] : byGroup) groups.push_back(total);
  mt19937 rng(1);
  uniform_int_distribution<size_t> pick(0, groups.size() - 1);
  vector<double> means(BOOTSTRAP_ROUNDS);
  for (double& mean : means) {
    double sum = 0;
    long n = 0;
    for (size_t i = 0; i < groups.size(); i++) {
      const auto& [s, k] = groups[pick(rng)];
      sum += s;
      n += k;
    }
    mean = sum / n;
  }
  ranges::sort(means);
  return {means[BOOTSTRAP_ROUNDS / 40], means[BOOTSTRAP_ROUNDS - 1 - BOOTSTRAP_ROUNDS / 40]};
}

void report(const vector<Run>& runs, Kind kind, Source source, int worst) {
  vector<uint64_t> ids;
  size_t anywhere = 0;
  {
    map<uint64_t, size_t> in;
    for (const Run& run : runs) {
      for (const auto& [id, row] : run.rows) if (row.kind == kind && row.source == source) in[id]++;
    }
    anywhere = in.size();
    for (const auto& [id, n] : in) if (n == runs.size()) ids.push_back(id);
  }
  printf("\n%zu %s %ss in every run", ids.size(), SOURCE_NAMES[source].data(), KIND_NAMES[kind].data());
  if (anywhere > ids.size()) printf("; %zu more are missing from some run and are ignored", anywhere - ids.size());
  printf("\n");
  if (ids.empty()) return;

  map<uint64_t, double> best;
  for (const uint64_t id : ids) {
    double& cost = best[id] = -1;
    for (const Run& run : runs) {
      for (const Solved& s : run.rows.at(id).solved) if (s.cost >= 0 && (cost < 0 || s.cost < cost)) cost = s.cost;
    }
  }

  printf("%-20s %-6s | %8s %18s %7s %6s %5s %6s | %9s %7s %8s | %9s\n", "run", "answer", "cost", "95% interval",
         "better", "worse", "lost", "gained", "states", "total", "typical", "over best");
  for (const Answer answer : {SHOWN, FIRST}) {
    for (const Run& run : runs) {
      vector<Change> changes;
      int better = 0, worseCount = 0, lost = 0, gained = 0, answered = 0;
      double states = 0, baseStates = 0, logRatio = 0, overBest = 0;
      for (const uint64_t id : ids) {
        const Solved& was = runs.front().rows.at(id).solved[answer];
        const Row& row = run.rows.at(id);
        const Solved& now = row.solved[answer];
        states += now.states;
        baseStates += was.states;
        logRatio += log(max(1.0, double(now.states)) / max(1.0, double(was.states)));
        if (now.cost >= 0 && best[id] > EPS) {
          answered++;
          overBest += now.cost / best[id] - 1;
        }
        if (was.cost < 0 || now.cost < 0) {
          lost += was.cost >= 0;
          gained += now.cost >= 0;
          continue;
        }
        better += now.cost < was.cost - EPS;
        worseCount += now.cost > was.cost + EPS;
        if (was.cost > EPS) changes.push_back({now.cost / was.cost - 1, &row.group});
      }
      string cost = "base", range;
      if (&run != &runs.front() && !changes.empty()) {
        double sum = 0;
        for (const Change& c : changes) sum += c.relative;
        const auto [low, high] = interval(changes);
        cost = format("{:+.2f}%", 100 * sum / changes.size());
        range = format("{:+.2f} to {:+.2f}", 100 * low, 100 * high);
      }
      printf("%-20s %-6s | %8s %18s %7d %6d %5d %6d | %9.1f %6.2fx %7.2fx | %8.2f%%\n", run.name.c_str(),
             ANSWER_NAMES[answer].data(), cost.c_str(), range.c_str(), better, worseCount, lost, gained,
             states / ids.size(), states / max(1.0, baseStates), exp(logRatio / ids.size()),
             answered ? 100 * overBest / answered : 0.0);
    }
  }

  for (const Run& run : runs | views::drop(1)) {
    vector<pair<double, uint64_t>> rose;
    for (const uint64_t id : ids) {
      const double was = runs.front().rows.at(id).solved[SHOWN].cost, now = run.rows.at(id).solved[SHOWN].cost;
      if (was >= 0 && now > was + EPS) rose.push_back({now - was, id});
    }
    ranges::sort(rose, greater{});
    if (rose.size() > size_t(worst)) rose.resize(worst);
    for (const auto& [by, id] : rose) {
      const Row &was = runs.front().rows.at(id), &now = run.rows.at(id);
      printf("  %s worse by %.2f on %016lx: %s %.2f -> %s %.2f\n", run.name.c_str(), by, id, was.seq.c_str(),
             was.solved[SHOWN].cost, now.seq.c_str(), now.solved[SHOWN].cost);
    }
  }
}

int compare(const vector<fs::path>& paths, int worst) {
  vector<Run> runs;
  for (const fs::path& path : paths) runs.push_back(load(path));
  for (const Run& run : runs) {
    if (run.keyboard != runs.front().keyboard) fail("runs use different keyboards");
    if (run.problems != runs.front().problems) fail("runs solve different sets of problems");
    printf("%-20s keyboard %s, scoring version %s%s%s\n", run.name.c_str(), run.keyboard.c_str(),
           run.scoring.c_str(), run.set.empty() ? "" : ", ", run.set.c_str());
  }
  for (const Source source : {SESSION, JOURNAL}) {
    printf("\n======== %s problems ========\n", SOURCE_NAMES[source].data());
    for (const Kind kind : {MOVE, EDIT}) report(runs, kind, source, worst);
  }
  printf(
      "\ncost: mean change per problem against the first run, over problems both answered\n"
      "states: per problem; total and typical (geometric mean) are relative to the first run\n"
      "over best: mean cost above the cheapest answer in any of these runs\n");
  return 0;
}

constexpr string_view USAGE =
    "usage: vimfy_quality freeze [--count N] [--problems <file>]\n"
    "       vimfy_quality run <out.tsv> [--set scope:key=value]... [--keyboard uniform|qwerty]\n"
    "                     [--source session|journal] [--sample N] [--problems <file>] [--jobs N]\n"
    "       vimfy_quality compare <base.tsv> <run.tsv>... [--worst N]";

// stdpath("data")/vimficiency
fs::path dataDir() {
  if (const char* data = getenv("XDG_DATA_HOME"); data && *data) return fs::path(data) / "nvim/vimficiency";
  if (const char* home = getenv("HOME")) return fs::path(home) / ".local/share/nvim/vimficiency";
  fail("HOME is not set");
}

}  // namespace

int main(int argc, char** argv) {
  const vector<string> args(argv + 1, argv + argc);
  if (args.empty()) fail(string(USAGE));
  RunOptions options;
  options.problems = dataDir() / "quality/problems.jsonl";
  options.jobs = clamp(static_cast<int>(thread::hardware_concurrency()) / 2, 1, 8);
  size_t count = 2000;  // of each kind
  int worst = 5;
  vector<fs::path> paths;
  for (size_t i = 1; i < args.size(); i++) {
    if (!args[i].starts_with("--")) {
      paths.push_back(args[i]);
      continue;
    }
    if (i + 1 == args.size()) fail(string(USAGE));
    const string &flag = args[i], &value = args[++i];
    const auto number = [&] {
      int n = 0;
      const auto [end, error] = from_chars(value.data(), value.data() + value.size(), n);
      if (error != errc{} || end != value.data() + value.size() || n < 1) fail(flag + " needs a positive number");
      return n;
    };
    if (args[0] == "compare" && flag == "--worst") worst = number();
    else if (args[0] == "freeze" && flag == "--count") count = number();
    else if (args[0] != "compare" && flag == "--problems") options.problems = value;
    else if (args[0] != "run") fail(string(USAGE));
    else if (flag == "--set") options.overrides += value + '\n';
    else if (flag == "--keyboard") options.keyboard = value;
    else if (flag == "--source") {
      const auto it = ranges::find(SOURCE_NAMES, value);
      if (it == SOURCE_NAMES.end()) fail("unknown source " + value);
      options.sources = {static_cast<Source>(it - SOURCE_NAMES.begin())};
    }
    else if (flag == "--sample") options.sample = number();
    else if (flag == "--jobs") options.jobs = number();
    else fail(string(USAGE));
  }
  if (args[0] == "freeze" && paths.empty()) return freeze(options.problems, dataDir(), count, options.jobs);
  if (args[0] == "run" && paths.size() == 1) {
    options.out = paths.front();
    return run(options);
  }
  if (args[0] == "compare" && paths.size() >= 2) return compare(paths, worst);
  fail(string(USAGE));
}
