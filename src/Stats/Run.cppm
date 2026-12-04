export module vf.Stats.Run;

import std.compat;
import vf.Stats.Commands;
import vf.Stats.Score;

export namespace Stats {

enum class Source : uint8_t { Journal, Session };

// A journal sample or a logged session, as every stats query reads it.
struct Run {
  Source source = Source::Journal;
  int64_t wallEpoch = 0;
  // localDay(wallEpoch): every query filters by it.
  int64_t day = 0;
  // A journal run's; 0 for a session.
  int windowSize = 0;
  // A journal run's `last_atom`, or a session's index among the log's sessions.
  int index = 0;
  // A `vf.journal.Sample.Outcome`; a session's is the like-named one.
  int outcome = 0;
  bool navOnly = false;
  bool deadlineHit = false;
  double userCost = 0;
  // A search without a result uses the user's cost.
  double bestCost = 0;
  double analyzeMs = 0;
  int querySize = 0;
  std::string userKeys;
  std::string bestSeq;
  // A session's `saved_filename`; empty for a journal run.
  std::string savedFilename;
  std::string tag;
  RunCommands user;
  RunCommands optimizer;

  inline bool hasTiming() const { return analyzeMs > 0 && std::isfinite(analyzeMs); }
};

template <typename Recorded>
bool hasNoResult(const Recorded& recorded) {
  return recorded.outcome() == Recorded::no_result || recorded.outcome() == Recorded::unbeaten;
}

// Tallies a `vf.journal.Sample` or `vf.stats.Session` and `run.bestSeq`. One
// recorded before `typed_insert` existed counts no insert text on either side.
// `withinLine` indexes the commands that are a gj/gk which stayed on its line.
// A template because generated headers stay out of module interfaces.
template <typename Recorded>
void tallyCommands(Run& run, const Recorded& recorded, std::span<const int> withinLine = {}) {
  const bool insertText = recorded.has_typed_insert();
  CommandCounts user;
  int index = 0;
  for (const auto& command : recorded.commands()) {
    if (std::ranges::contains(withinLine, index++)) {
      countWithinLine(user, command.keys());
    } else {
      countKeys(user, command.keys(), false);
    }
  }
  if (insertText) countInsertKeys(user, recorded.typed_insert());
  CommandCounts optimizer;
  countKeys(optimizer, run.bestSeq, insertText);
  const bool beats = recorded.outcome() == Recorded::scored && run.userCost < run.bestCost;
  if (beats || hasNoResult(recorded)) run.tag = tagLabel(user, beats);
  run.user = intern(user);
  run.optimizer = intern(optimizer);
}

// A `vf.journal.Sample`.
template <typename Sample>
Run journalRun(const Sample& sample) {
  Run run{.wallEpoch = sample.wall_epoch(),
          .day = localDay(sample.wall_epoch()),
          .windowSize = sample.window_size(),
          .index = sample.last_atom(),
          .outcome = sample.outcome(),
          .navOnly = sample.nav_only(),
          .deadlineHit = sample.deadline_hit(),
          .userCost = sample.user_cost(),
          .bestCost = hasNoResult(sample) ? sample.user_cost() : sample.best_cost(),
          .analyzeMs = sample.analyze_ms(),
          .querySize = sample.query_size(),
          .bestSeq = sample.best_seq()};
  for (const auto& command : sample.commands()) run.userKeys += command.keys();
  tallyCommands(run, sample, {sample.within_line().data(), size_t(sample.within_line_size())});
  return run;
}

}  // namespace Stats
