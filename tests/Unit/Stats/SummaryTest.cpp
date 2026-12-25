#include "Unit/Stats/StatsFixture.h"

import vf.Versions;

using namespace std;
namespace fs = std::filesystem;

namespace {

class StatsSummaryTest : public StatsFixture {
protected:
  // Journal totals, excluding disk coverage and tags that need individual runs.
  string journalPart(vf::stats::SummaryRequest::Weight weight, const string& journalDir = "") {
    vf::stats::Summary s = summarize(false, weight, journalDir);
    s.mutable_journal()->clear_scored_bytes();
    s.mutable_journal()->clear_journal_bytes();
    s.mutable_journal()->clear_no_result_tags();
    s.mutable_journal()->clear_beats_tags();
    return s.journal().SerializeAsString();
  }
};

}  // namespace

TEST_F(StatsSummaryTest, EmptyLogStillHasTheCurrentScoring) {
  const auto summary = summarize();
  EXPECT_EQ(summary.recorded_sessions(), 0);
  EXPECT_TRUE(summary.scoring_label().starts_with(format("scoring {}·", SCORING_VERSION)));
  EXPECT_EQ(summary.hidden_runs(), 0);
  EXPECT_EQ(summary.sessions().score().spans(), 0);
  EXPECT_FALSE(summary.sessions().has_timing());
}

TEST_F(StatsSummaryTest, EveryStampsSessionsCountUnlessCurrentOnly) {
  vf::stats::Stamp other = stamp;
  other.set_slice_padding(9);
  append(other, session(10, 1));
  append(stamp, session(10, 5));
  append(stamp, session(10, 10));

  const auto all = summarize();
  EXPECT_EQ(all.recorded_sessions(), 3);
  EXPECT_EQ(all.sessions().sessions(), 3);
  EXPECT_EQ(all.hidden_runs(), 0);
  EXPECT_NEAR(all.sessions().score().score(), 100.0 * 16 / 30, 1e-9);

  const auto current = summarize(true);
  EXPECT_EQ(current.recorded_sessions(), 3);
  EXPECT_EQ(current.sessions().sessions(), 2);
  EXPECT_EQ(current.hidden_runs(), 1);
  EXPECT_DOUBLE_EQ(current.sessions().score().score(), 75);
  EXPECT_EQ(current.scoring_label(), all.scoring_label());
}

TEST_F(StatsSummaryTest, SearchesWithoutSequencesScoreAtUserEffort) {
  append(stamp, session(10, 0, vf::stats::Session::no_result));
  append(stamp, session(30, 0, vf::stats::Session::unbeaten));
  append(stamp, session(10, 20));
  append(stamp, session(10, 5));

  const auto s = summarize().sessions();
  EXPECT_EQ(s.no_result(), 2);
  const auto empty = runs(s.no_result_drill());
  ASSERT_EQ(empty.runs_size(), 2);
  for (const auto& row : empty.runs()) EXPECT_EQ(row.best_cost(), row.user_cost());
  EXPECT_EQ(s.beats(), 1);
  EXPECT_EQ(runs(s.beats_drill()).total(), 1);
  EXPECT_EQ(s.score().spans(), 4);
  EXPECT_NEAR(s.score().score(), 100.0 * 55 / 60, 1e-9);
}

TEST_F(StatsSummaryTest, UniformWeightingCountsEachSessionOnce) {
  append(stamp, session(30, 0, vf::stats::Session::unbeaten));
  append(stamp, session(10, 5));
  EXPECT_DOUBLE_EQ(summarize(false, vf::stats::SummaryRequest::uniform).sessions().score().score(), 75);
}

TEST_F(StatsSummaryTest, ChartAndTimingCoverTheLast30Days) {
  auto old = session(10, 5);
  old.set_finished_wall_epoch(NOW - 40 * DAY);
  old.set_analyze_ms(999);
  append(stamp, old);
  append(stamp, session(10, 10));
  auto untimed = session(10, 10);
  untimed.set_analyze_ms(0);
  append(stamp, untimed);

  const auto s = summarize().sessions();
  EXPECT_EQ(s.score().spans(), 2);
  ASSERT_EQ(s.days_size(), 1);
  EXPECT_DOUBLE_EQ(s.days(0).score(), 100);
  EXPECT_EQ(s.timing().n(), 1);
  EXPECT_DOUBLE_EQ(s.timing().max(), 10);
  EXPECT_EQ(runs(s.timing().drill()).total(), 1);
}

TEST_F(StatsSummaryTest, ChartUnitsGroupTimestampedSamplesAndDrillIntoTheirBucket) {
  auto recent = sample(4, 10, 5);
  recent.set_wall_epoch(NOW);
  auto older = sample(4, 10, 12);
  older.set_wall_epoch(NOW - 35 * 60);
  older.set_deadline_hit(true);
  addCommand(older, "p");
  auto unscored = sample(4, 0, 0, vf::journal::Sample::too_large);
  unscored.set_wall_epoch(older.wall_epoch());
  journal("a", 100, params, {recent, older, unscored});
  auto req = request();
  for (auto unit : {vf::stats::minutes, vf::stats::hours, vf::stats::days, vf::stats::weeks}) {
    req.set_chart_unit(unit);
    const auto chart = summarize(req).journal();
    const bool minutes = unit == vf::stats::minutes;
    EXPECT_EQ(chart.score().spans(), minutes ? 1 : 2);
    EXPECT_DOUBLE_EQ(chart.score().score(), minutes ? 50 : 75);
    EXPECT_EQ(chart.beats(), minutes ? 0 : 1);
    EXPECT_EQ(runs(chart.beats_drill()).total(), chart.beats());
    EXPECT_EQ(chart.beats_tags_size(), chart.beats());
    EXPECT_EQ(chart.deadline_hit(), chart.beats());
    EXPECT_EQ(runs(chart.unscored_drill()).total(), minutes ? 0 : 1);
    EXPECT_EQ(chart.unscored_size(), minutes ? 0 : 1);
    int listed = 0;
    for (const auto& bucket : chart.days()) listed += runs(bucket.drill()).total();
    EXPECT_EQ(listed, chart.score().spans());
  }

  req.set_chart_unit(vf::stats::minutes);
  req.set_chart_bucket_size(5);
  req.set_chart_buckets(8);
  const auto wide = summarize(req).journal();
  ASSERT_EQ(wide.days_size(), 2);
  EXPECT_EQ(wide.days(0).days_ago(), 7);
  EXPECT_EQ(wide.days(1).days_ago(), 0);
  for (const auto& bucket : wide.days()) {
    const auto& range = bucket.drill().epoch_seconds();
    EXPECT_EQ(range.last() - range.first() + 1, 5 * 60);
    EXPECT_EQ(runs(bucket.drill()).total(), 1);
  }
  req.set_chart_buckets(7);
  EXPECT_EQ(summarize(req).journal().score().spans(), 1);
}

TEST_F(StatsSummaryTest, JournalChartsTheMiddleSizeAndListsEvery) {
  auto nav = sample(4, 10, 11);
  nav.set_nav_only(true);
  auto cut = sample(4, 10, 5);
  cut.set_deadline_hit(true);
  journal("a", 100, params,
          {sample(2, 10, 9), nav, cut, sample(4, 0, 0, vf::journal::Sample::too_large),
           sample(4, 10, 0, vf::journal::Sample::unbeaten), sample(8, 10, 2)});

  const auto j = summarize().journal();
  EXPECT_TRUE(j.present());
  EXPECT_EQ(j.scored_bytes(), 100);
  EXPECT_EQ(j.journal_bytes(), 100);
  EXPECT_EQ(j.charted_size(), 4);
  ASSERT_EQ(j.sizes_size(), 3);
  EXPECT_DOUBLE_EQ(j.sizes(0).score().score(), 90);
  EXPECT_DOUBLE_EQ(j.sizes(2).score().score(), 20);
  EXPECT_EQ(j.score().spans(), 3);
  EXPECT_NEAR(j.score().score(), 100.0 * 25 / 30, 1e-9);
  EXPECT_DOUBLE_EQ(j.breakdown().nav().score().score(), 100);
  EXPECT_DOUBLE_EQ(j.breakdown().edit().score().score(), 75);
  ASSERT_EQ(j.unscored_size(), 1);
  EXPECT_EQ(j.unscored(0).outcome(), "too_large");
  EXPECT_EQ(j.no_result(), 1);
  EXPECT_EQ(j.beats(), 1);
  EXPECT_EQ(runs(j.beats_drill()).total(), 1);
  EXPECT_EQ(j.deadline_hit(), 1);
}

TEST_F(StatsSummaryTest, SessionKindAndSizeDrillsListOnlyTheSessionsTheyCount) {
  auto move = session(10, 5);
  move.mutable_query()->set_nav_only(true);
  move.mutable_query()->set_query_size(64);
  append(stamp, move);
  auto edit = session(10, 0, vf::stats::Session::unbeaten);
  edit.mutable_query()->set_query_size(65);
  edit.set_analyze_ms(0);
  append(stamp, edit);
  move.set_user_cost(0);
  append(stamp, move);

  auto sampled = sample(4, 10, 5);
  sampled.set_nav_only(true);
  sampled.set_query_size(64);
  journal("a", 100, params, {sampled});
  const auto summary = summarize();
  const auto& sessions = summary.sessions();
  const auto& nav = sessions.breakdown().nav();
  const auto& edits = sessions.breakdown().edit();
  EXPECT_EQ(sessions.sessions(), 3);
  EXPECT_EQ(sessions.score().spans(), nav.score().spans() + edits.score().spans());
  EXPECT_EQ(nav.score().spans(), 1);
  EXPECT_DOUBLE_EQ(nav.score().score(), 50);
  EXPECT_EQ(edits.score().spans(), 1);
  EXPECT_DOUBLE_EQ(edits.score().score(), 100);
  for (const auto* drill : {&nav.drill(), &nav.sizes(0).drill(), &edits.drill(), &edits.sizes(1).drill()}) {
    const auto listed = runs(*drill);
    ASSERT_EQ(listed.total(), 1);
    EXPECT_TRUE(listed.runs(0).id().has_session());
    EXPECT_EQ(listed.runs(0).nav_only(), drill->kind() == vf::stats::Filter::nav);
  }
  EXPECT_EQ(nav.sizes(0).timing().n(), 2);
  EXPECT_EQ(runs(nav.sizes(0).timing().drill()).total(), 2);
  EXPECT_EQ(edits.sizes(1).timing().n(), 0);
  EXPECT_EQ(runs(summary.journal().breakdown().nav().drill()).total(), 1);
}

TEST_F(StatsSummaryTest, JournalTimingBucketsDrillIntoExactlyTheirTimedQueries) {
  auto motion = sample(4, 10, 5);
  motion.set_nav_only(true);
  motion.set_query_size(1);
  motion.set_analyze_ms(2);
  auto slower = motion;
  slower.set_analyze_ms(7);
  auto untimed = motion;
  untimed.set_analyze_ms(0);
  auto edit = sample(4, 10, 0, vf::journal::Sample::no_result);
  edit.set_query_size(513);
  edit.set_analyze_ms(12);
  edit.set_deadline_hit(true);
  auto tail = edit;
  tail.set_query_size(2049);
  auto otherSize = motion;
  otherSize.set_window_size(8);
  const auto zeroEffort = sample(4, 0, 0, vf::journal::Sample::no_result);
  journal("a", 100, params, {motion, slower, untimed, edit, tail, zeroEffort, otherSize});

  const auto j = summarize().journal();
  ASSERT_EQ(j.breakdown().nav().sizes_size(), 7);
  ASSERT_EQ(j.breakdown().edit().sizes_size(), 7);
  const auto& first = j.breakdown().nav().sizes(0);
  EXPECT_EQ(first.first(), 1);
  EXPECT_EQ(first.last(), 64);
  EXPECT_EQ(first.timing().n(), 2);
  EXPECT_DOUBLE_EQ(first.timing().p50(), 2);
  const auto listed = runs(first.timing().drill(), vf::stats::RunsRequest::slowest);
  ASSERT_EQ(listed.total(), 2);
  EXPECT_DOUBLE_EQ(listed.runs(0).analyze_ms(), 7);
  EXPECT_EQ(j.breakdown().nav().sizes(1).timing().n(), 0);
  // The untimed run scores too.
  EXPECT_EQ(first.score().spans(), 3);
  EXPECT_DOUBLE_EQ(first.score().score(), 50);
  EXPECT_EQ(runs(first.drill()).total(), 3);
  EXPECT_EQ(first.score().spans(), j.breakdown().nav().score().spans());
  EXPECT_FALSE(j.breakdown().nav().sizes(1).has_drill());

  const auto& editBucket = j.breakdown().edit().sizes(4);
  EXPECT_EQ(editBucket.first(), 513);
  EXPECT_EQ(editBucket.last(), 1024);
  EXPECT_EQ(editBucket.deadline_hit(), 1);
  EXPECT_EQ(editBucket.timing().n(), 1);
  EXPECT_EQ(runs(editBucket.timing().drill()).total(), 1);
  EXPECT_EQ(editBucket.score().spans(), 1);
  EXPECT_DOUBLE_EQ(editBucket.score().score(), 100);
  EXPECT_EQ(j.no_result(), 3);
  EXPECT_EQ(j.deadline_hit(), 2);
  EXPECT_EQ(j.commands().spans(), 3);
  const auto& open = j.breakdown().edit().sizes(6);
  EXPECT_EQ(open.first(), 2049);
  EXPECT_EQ(open.last(), 0);
  EXPECT_EQ(runs(open.timing().drill()).total(), 1);

  age("a");
  ASSERT_EQ(rollUp(params), 1);
  const auto archived = summarize().journal();
  EXPECT_EQ(runs(archived.no_result_drill()).rolled_up(), 3);
  EXPECT_EQ(runs(archived.breakdown().edit().drill()).rolled_up(), 2);
  EXPECT_DOUBLE_EQ(archived.score().score(), j.score().score());
  EXPECT_EQ(archived.breakdown().nav().sizes(0).timing().n(), 0);
  EXPECT_EQ(runs(first.timing().drill()).total(), 0);
}

TEST_F(StatsSummaryTest, JournalScoredUnderOtherSettingsIsLeftOut) {
  vf::journal::SampleParams stale = params;
  stale.set_deadline_ms(1);
  journal("old", 50, stale, {sample(4, 10, 1)});
  journal("new", 30, params, {sample(4, 10, 5)});

  const auto j = summarize().journal();
  EXPECT_EQ(j.journal_bytes(), 80);
  EXPECT_EQ(j.scored_bytes(), 30);
  EXPECT_DOUBLE_EQ(j.score().score(), 50);
}

TEST_F(StatsSummaryTest, NoJournalDirectoryIsNotPresent) {
  fs::remove_all(dir / "journal");
  EXPECT_FALSE(summarize().journal().present());
}

TEST_F(StatsSummaryTest, EachSourceHasItsOwnCommandTableOfItsScoredSpans) {
  for (int i = 0; i < 10; i++) {
    auto s = session(10, 5);
    addCommand(s, "w");
    s.set_best_seq("e");
    append(stamp, s);
  }
  auto failed = session(10, 0, vf::stats::Session::no_result);
  addCommand(failed, "b");
  append(stamp, failed);

  vector<vf::journal::Sample> samples;
  for (int i = 0; i < 10; i++) {
    auto charted = sample(4, 10, 5);
    charted.set_last_atom(i);
    addCommand(charted, "l");
    charted.set_best_seq("j");
    samples.push_back(charted);
  }
  auto other = sample(8, 10, 5);
  other.set_last_atom(10);
  addCommand(other, "w");
  other.set_best_seq("e");
  samples.push_back(other);
  journal("a", 10, params, samples);

  const auto summary = summarize();
  const auto& sessions = summary.sessions().commands();
  EXPECT_EQ(sessions.spans(), 10);
  ASSERT_EQ(sessions.never_size(), 1);
  EXPECT_EQ(sessions.never(0).text(), "w|b");
  EXPECT_EQ(sessions.never(0).user(), 10);
  EXPECT_EQ(sessions.never(0).drill().source(), vf::stats::Filter::sessions);
  ASSERT_EQ(sessions.less_size(), 1);
  EXPECT_EQ(sessions.less(0).text(), "e|ge");
  EXPECT_EQ(sessions.less(0).optimizer(), 10);

  const auto& runs = summary.journal().commands();
  EXPECT_EQ(runs.spans(), 10);
  ASSERT_EQ(runs.never_size(), 1);
  EXPECT_EQ(runs.never(0).text(), "h|l");
  EXPECT_EQ(runs.never(0).user(), 10);
  EXPECT_EQ(runs.never(0).drill().source(), vf::stats::Filter::journal);
  ASSERT_EQ(runs.less_size(), 1);
  EXPECT_EQ(runs.less(0).text(), "j|k");
  EXPECT_EQ(runs.less(0).optimizer(), 10);
}

TEST_F(StatsSummaryTest, SummaryDetailsAndTheirDrillsCoverTheChartsBuckets) {
  const array<int64_t, 3> ages = {60, 35 * 60, 40 * DAY};
  vector<vf::journal::Sample> samples;
  for (int i = 0; i < 30; i++) {
    auto run = sample(4, 10, 5);
    run.set_wall_epoch(NOW - ages[i / 10]);
    run.set_last_atom(i);
    addCommand(run, "l");
    run.set_best_seq("j");
    samples.push_back(run);

    auto s = session(10, 5);
    s.set_finished_wall_epoch(NOW - ages[i / 10]);
    addCommand(s, "w");
    s.set_best_seq("e");
    append(stamp, s);
  }
  journal("a", 10, params, samples);

  auto req = request();
  for (const auto [unit, spans] : {pair{vf::stats::minutes, 10}, pair{vf::stats::hours, 20},
                                   pair{vf::stats::days, 20}, pair{vf::stats::weeks, 30}}) {
    req.set_chart_unit(unit);
    const auto summary = summarize(req);
    EXPECT_EQ(summary.sessions().sessions(), spans);
    EXPECT_EQ(summary.sessions().mark(), spans);
    EXPECT_EQ(summary.sessions().command_count(), 2 * spans);
    EXPECT_EQ(summary.sessions().timing().n(), spans);
    EXPECT_EQ(runs(summary.sessions().timing().drill()).total(), spans);
    EXPECT_EQ(summary.sessions().score().spans(), spans);
    for (const auto& edit : {summary.sessions().breakdown().edit(), summary.journal().breakdown().edit()}) {
      EXPECT_EQ(edit.score().spans(), spans);
      EXPECT_EQ(runs(edit.drill()).total(), spans);
    }
    EXPECT_EQ(summary.journal().score().spans(), spans);
    for (const auto& commands : {summary.sessions().commands(), summary.journal().commands()}) {
      EXPECT_EQ(commands.spans(), spans);
      ASSERT_EQ(commands.less_size(), 1);
      EXPECT_EQ(commands.less(0).optimizer(), spans);
      EXPECT_EQ(runs(commands.less(0).drill()).total(), spans);
    }
  }
}

TEST_F(StatsSummaryTest, TheUsersInsertTextIsWhatTheyPressedNotWhatRan) {
  for (int i = 0; i < 10; i++) {
    auto s = session(10, 5);
    // A pairing mapping ran `()<C-g>U<Left>` for the `(` pressed.
    addCommand(s, "if()<C-g>U<Left>x<BS><Esc>");
    s.set_typed_insert("f(x<BS>");
    s.set_best_seq("if()<Esc>");
    append(stamp, s);
  }

  const auto c = summarize().sessions().commands();
  EXPECT_EQ(c.user_typed_chars(), 30);
  EXPECT_EQ(c.optimizer_typed_chars(), 30);
  ASSERT_EQ(c.never_size(), 1);
  EXPECT_EQ(c.never(0).text(), "<BS>");
  EXPECT_EQ(c.never(0).user(), 10);
  ASSERT_EQ(c.less_size(), 1);
  EXPECT_EQ(c.less(0).text(), "i");
}

TEST_F(StatsSummaryTest, RunsRecordedWithoutPressedInsertKeysCountNoInsertText) {
  vector<vf::journal::Sample> samples;
  for (int i = 0; i < 10; i++) {
    auto s = sample(4, 10, 5);
    s.clear_typed_insert();
    s.set_last_atom(i);
    addCommand(s, "ifoo<C-w><Esc>");
    s.set_best_seq("ifo<BS><Esc>");
    samples.push_back(s);
  }
  journal("a", 10, params, samples);

  const auto c = summarize().journal().commands();
  EXPECT_EQ(c.spans(), 10);
  EXPECT_EQ(c.user_typed_chars(), 0);
  EXPECT_EQ(c.optimizer_typed_chars(), 0);
  // `i` alone, on both sides.
  EXPECT_EQ(c.more_size(), 0);
  EXPECT_EQ(c.less_size(), 0);
}

TEST_F(StatsSummaryTest, RollupsCountExactlyAsTheSamplesTheyReplace) {
  journal("old1", 100, params, variedSamples(NOW - 60));
  journal("old2", 80, params, variedSamples(NOW - 3 * DAY));
  journal("recent", 50, params, variedSamples(NOW - DAY));
  const string effort = journalPart(vf::stats::SummaryRequest::effort);
  const string uniform = journalPart(vf::stats::SummaryRequest::uniform);
  const auto before = summarize();
  EXPECT_GT(before.journal().days_size(), 1);
  EXPECT_GT(before.journal().no_result(), 0);
  ASSERT_EQ(before.journal().no_result_tags_size(), 1);
  EXPECT_EQ(before.journal().no_result_tags(0).runs(), 3);
  EXPECT_GT(before.journal().deadline_hit(), 0);
  EXPECT_GT(before.journal().unscored_size(), 0);
  EXPECT_GT(before.journal().commands().user_typed_chars(), 0);
  EXPECT_GT(before.journal().commands().more_size() + before.journal().commands().less_size(), 0);

  age("old1");
  age("old2");
  EXPECT_EQ(rollUp(params), 2);

  EXPECT_FALSE(fs::exists(journalPath("old1")));
  EXPECT_FALSE(fs::exists(dir / "journal" / "old1.samples"));
  EXPECT_FALSE(fs::exists(journalPath("old2")));
  EXPECT_TRUE(fs::exists(journalPath("recent")));
  const auto after = summarize();
  EXPECT_EQ(after.journal().journal_bytes(), 50);
  ASSERT_EQ(after.journal().no_result_tags_size(), 1);
  const auto& other = after.journal().no_result_tags(0);
  EXPECT_EQ(other.name(), "other");
  EXPECT_EQ(other.runs(), 1);
  const auto otherRuns = runs(other.drill());
  EXPECT_EQ(otherRuns.total(), 1);
  EXPECT_EQ(otherRuns.rollup_runs_without_commands(), 2);
  EXPECT_EQ(journalPart(vf::stats::SummaryRequest::effort), effort);
  EXPECT_EQ(journalPart(vf::stats::SummaryRequest::uniform), uniform);
}

TEST_F(StatsSummaryTest, RollUpLeavesRecentAndUnfinishedJournals) {
  journal("recent", 10, params, {sample(4, 10, 5)});
  journal("grown", 10, params, {sample(4, 10, 5)});
  appendFile(journalPath("grown"), "more");
  vf::journal::SampleParams stale = params;
  stale.set_deadline_ms(1);
  journal("stale", 10, stale, {sample(4, 10, 5)});
  age("grown");
  age("stale");

  EXPECT_EQ(rollUp(params), 0);

  for (const string name : {"recent", "grown", "stale"}) {
    EXPECT_TRUE(fs::exists(journalPath(name))) << name;
    EXPECT_TRUE(fs::exists(dir / "journal" / (name + ".samples"))) << name;
  }
  EXPECT_FALSE(fs::exists(dir / "journal" / "rollup.vfr"));
}

TEST_F(StatsSummaryTest, AJournalIsRolledUpOnceEvenWhenItsDeletionWasCutShort) {
  journal("old", 10, params, {sample(4, 10, 5)});
  const string journalBytes = readFile(journalPath("old"));
  const string samplesBytes = readFile(dir / "journal" / "old.samples");
  age("old");
  EXPECT_EQ(rollUp(params), 1);
  const string rollup = readFile(dir / "journal" / "rollup.vfr");

  // As a run that died between the append and the deletion leaves it.
  appendFile(journalPath("old"), journalBytes);
  appendFile(dir / "journal" / "old.samples", samplesBytes);
  age("old");
  EXPECT_EQ(summarize().journal().score().spans(), 1);

  EXPECT_EQ(rollUp(params), 1);
  EXPECT_FALSE(fs::exists(journalPath("old")));
  EXPECT_EQ(readFile(dir / "journal" / "rollup.vfr"), rollup);
  EXPECT_EQ(rollUp(params), 0);
  EXPECT_EQ(summarize().journal().score().spans(), 1);
}

TEST_F(StatsSummaryTest, RollupsUnderOtherParamsCountUnlessCurrentOnly) {
  vf::journal::SampleParams stale = params;
  stale.set_deadline_ms(1);
  auto old = sample(4, 10, 5);
  old.set_wall_epoch(NOW - 35 * DAY);
  journal("old", 10, stale,
          {old, sample(2, 10, 5), sample(4, 0, 0, vf::journal::Sample::too_large)});
  journal("new", 10, params, {sample(4, 10, 5)});
  age("old");
  EXPECT_EQ(rollUp(stale), 1);

  const auto all = summarize();
  EXPECT_EQ(all.hidden_runs(), 0);
  EXPECT_EQ(all.journal().sizes(0).score().spans(), 1);
  EXPECT_EQ(all.journal().unscored_size(), 1);
  EXPECT_EQ(all.journal().score().spans(), 1);

  auto wide = request();
  wide.set_chart_bucket_size(3);
  const auto chart = summarize(wide).journal();
  ASSERT_EQ(chart.days_size(), 2);
  EXPECT_EQ(chart.score().spans(), 2);
  const auto& archived = chart.days(0).drill();
  EXPECT_EQ(archived.days().last() - archived.days().first() + 1, 3);
  EXPECT_EQ(runs(archived).rolled_up(), 1);

  const auto current = summarize(true);
  EXPECT_EQ(current.hidden_runs(), 3);
  EXPECT_EQ(current.journal().score().spans(), 1);
  EXPECT_EQ(current.journal().sizes(0).score().spans(), 0);
  EXPECT_EQ(current.journal().unscored_size(), 0);
}

TEST_F(StatsSummaryTest, CachedSamplesGrowWithWhatIsAppended) {
  journal("a", 10, params, variedSamples(NOW));
  summarize();

  vf::journal::SampleFile more;
  for (const vf::journal::Sample& s : variedSamples(NOW - 2 * DAY)) {
    *more.add_records()->mutable_sample() = s;
  }
  more.add_records()->set_journal_size(30);
  const string bytes = more.SerializeAsString();
  appendFile(journalPath("a"), string(20, 'x'));
  // A sampler is part way through a record.
  appendFile(dir / "journal" / "a.samples", bytes.substr(0, bytes.size() / 2));
  summarize();
  appendFile(dir / "journal" / "a.samples", bytes.substr(bytes.size() / 2));

  fs::copy(dir / "journal", dir / "fresh");
  for (const auto weight : {vf::stats::SummaryRequest::effort, vf::stats::SummaryRequest::uniform}) {
    const auto cached = summarize(false, weight);
    const auto fresh = summarize(false, weight, (dir / "fresh").string());
    EXPECT_EQ(cached.journal().scored_bytes(), 30);
    EXPECT_EQ(cached.journal().SerializeAsString(), fresh.journal().SerializeAsString());
  }
}

TEST_F(StatsSummaryTest, AReplacedSamplesFileIsReadAgain) {
  journal("a", 10, params, {sample(4, 10, 5)});
  EXPECT_EQ(summarize().journal().score().spans(), 1);

  vf::journal::SampleParams stale = params;
  stale.set_deadline_ms(1);
  fs::remove(dir / "journal" / "a.samples");
  samplesOf("a", 10, stale, {sample(4, 10, 5), sample(4, 10, 5), sample(4, 10, 5)});
  EXPECT_EQ(summarize().journal().score().spans(), 0);

  fs::remove(dir / "journal" / "a.samples");
  samplesOf("a", 10, params, {sample(4, 10, 5), sample(4, 10, 5)});
  EXPECT_EQ(summarize().journal().score().spans(), 2);
}

namespace {

class StatsFormatTest : public StatsFixture {
protected:
  fs::path rollupPath() const { return dir / "journal" / "rollup.vfr"; }

  void rewrite(const fs::path& path, const string& bytes) {
    fs::remove(path);
    appendFile(path, bytes);
  }

  vf::journal::RollupFile rollups() {
    vf::journal::RollupFile file;
    EXPECT_TRUE(file.ParseFromString(readFile(rollupPath())));
    return file;
  }

  void setRollupFormat(int format) {
    vf::journal::RollupFile file = rollups();
    for (vf::journal::Rollup& rollup : *file.mutable_records()) rollup.set_format(format);
    rewrite(rollupPath(), file.SerializeAsString());
  }

  vf::stats::SessionLog sessionLog() {
    vf::stats::SessionLog out;
    EXPECT_TRUE(out.ParseFromString(readFile(log())));
    return out;
  }

  void rolledUpJournal() {
    journal("old", 10, params, {sample(4, 10, 5)});
    age("old");
    ASSERT_EQ(rollUp(params), 1);
  }
};

}  // namespace

TEST_F(StatsFormatTest, ARollupIsWrittenWithItsFormat) {
  rolledUpJournal();
  const auto file = rollups();
  ASSERT_EQ(file.records_size(), 1);
  EXPECT_EQ(file.records(0).format(), ROLLUP_FORMAT);
}

TEST_F(StatsFormatTest, ARollupWrittenBeforeFormatsStillReads) {
  rolledUpJournal();
  setRollupFormat(0);
  EXPECT_EQ(summarize().journal().score().spans(), 1);
}

TEST_F(StatsFormatTest, ArchivedNoResultsWithoutEffortStillCountInTheirOutcome) {
  rolledUpJournal();
  auto file = rollups();
  auto& record = *file.mutable_records(0);
  record.set_format(1);
  auto& empty = *record.add_entries();
  empty.set_day(record.entries(0).day());
  empty.set_window_size(4);
  empty.set_outcome(vf::journal::Sample::no_result);
  empty.set_runs(2);
  rewrite(rollupPath(), file.SerializeAsString());

  const auto j = summarize().journal();
  EXPECT_EQ(j.no_result(), 2);
  EXPECT_EQ(runs(j.no_result_drill()).rolled_up(), 2);
  EXPECT_EQ(j.score().spans(), 1);
  EXPECT_EQ(runs(j.days(0).drill()).rolled_up(), 1);
}

TEST_F(StatsFormatTest, ANewerRollupIsSkippedAndItsJournalIsRolledUpOnlyOnce) {
  rolledUpJournal();
  setRollupFormat(ROLLUP_FORMAT + 1);
  const string rollup = readFile(rollupPath());
  journal("old", 10, params, {sample(4, 10, 5)});
  age("old");

  EXPECT_EQ(summarize().journal().score().spans(), 0);
  EXPECT_EQ(summarize(true).hidden_runs(), 0);
  EXPECT_EQ(rollUp(params), 1);
  EXPECT_FALSE(fs::exists(journalPath("old")));
  EXPECT_FALSE(fs::exists(dir / "journal" / "old.samples"));
  EXPECT_EQ(readFile(rollupPath()), rollup);
  EXPECT_EQ(summarize().journal().score().spans(), 0);
}

TEST_F(StatsFormatTest, ANewLogStartsWithItsHeaderOnce) {
  append(stamp, session(10, 5));
  append(stamp, session(10, 5));
  const auto records = sessionLog().records();
  ASSERT_EQ(records.size(), 4);
  ASSERT_TRUE(records[0].has_header());
  EXPECT_EQ(records[0].header().format(), SESSION_LOG_FORMAT);
  EXPECT_TRUE(records[1].has_stamp());
  EXPECT_TRUE(records[2].has_session());
  EXPECT_TRUE(records[3].has_session());
}

TEST_F(StatsFormatTest, AppendAfterATornSessionPreservesWholeRecords) {
  append(stamp, session(10, 5));
  appendFile(log(), "\x0a\x7f");
  EXPECT_EQ(summarize().sessions().sessions(), 1);
  append(stamp, session(20, 5));
  const auto file = sessionLog();
  ASSERT_EQ(file.records_size(), 4);
  EXPECT_EQ(file.records(3).session().user_cost(), 20);
}

TEST_F(StatsFormatTest, RetentionAfterATornRollupKeepsBothJournalsTotals) {
  rolledUpJournal();
  appendFile(rollupPath(), "\x0a\xff");
  journal("second", 10, params, {sample(4, 10, 5)});
  age("second");
  ASSERT_EQ(rollUp(params), 1);
  const auto file = rollups();
  ASSERT_EQ(file.records_size(), 2);
  EXPECT_EQ(file.records(0).journal(), "old.vfj");
  EXPECT_EQ(file.records(1).journal(), "second.vfj");
  EXPECT_EQ(summarize().journal().score().spans(), 2);
}

TEST_F(StatsFormatTest, ALogWithoutAHeaderStillReadsAndGainsNone) {
  append(stamp, session(10, 5));
  append(stamp, session(10, 10));
  vf::stats::SessionLog headerless = sessionLog();
  headerless.mutable_records()->DeleteSubrange(0, 1);
  rewrite(log(), headerless.SerializeAsString());

  EXPECT_EQ(summarize().sessions().sessions(), 2);
  append(stamp, session(10, 5));
  const auto records = sessionLog().records();
  ASSERT_EQ(records.size(), 4);
  EXPECT_TRUE(records[0].has_stamp());
  EXPECT_EQ(summarize().sessions().sessions(), 3);
}

TEST_F(StatsFormatTest, MissingMeasurementsAreOutdatedInFormatOneAndMalformedInFormatTwo) {
  append(stamp, session(10, 5));
  auto file = sessionLog();
  auto* header = file.mutable_records(0)->mutable_header();
  auto* entry = file.mutable_records(2)->mutable_session();
  entry->clear_query();
  auto checkError = [&](string_view reason) {
    rewrite(log(), file.SerializeAsString());
    const auto result = Stats::summarize(request(true).SerializeAsString(), NOW);
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().contains(reason)) << result.error();
    EXPECT_TRUE(result.error().contains("byte ")) << result.error();
  };
  header->set_format(1);
  checkError("outdated session");
  header->set_format(SESSION_LOG_FORMAT);
  checkError("malformed session: missing query");
  entry->mutable_query()->set_query_size(0);
  checkError("malformed session: query_size");
}

TEST_F(StatsFormatTest, InvalidSessionsAndBrokenRecordsFailWithoutAppending) {
  vf::stats::AppendSessionRequest req;
  req.set_path(log());
  *req.mutable_session() = session(10, 5);
  req.mutable_session()->clear_query();
  const auto invalid = Stats::appendSession(req.SerializeAsString());
  ASSERT_FALSE(invalid);
  EXPECT_TRUE(invalid.error().contains("malformed session: missing query")) << invalid.error();
  EXPECT_FALSE(fs::exists(log()));

  req.mutable_session()->mutable_query()->set_query_size(1);
  ASSERT_TRUE(Stats::appendSession(req.SerializeAsString()));
  const string valid = readFile(log());
  for (const string broken : {string("x"), string("\x0a\x01\xff", 3), string("\x0a\x00", 2)}) {
    rewrite(log(), valid + broken);
    const auto summary = Stats::summarize(request().SerializeAsString(), NOW);
    ASSERT_FALSE(summary);
    EXPECT_TRUE(summary.error().contains("malformed session log record")) << summary.error();
    const auto appended = Stats::appendSession(req.SerializeAsString());
    ASSERT_FALSE(appended);
    EXPECT_EQ(appended.error(), summary.error());
    EXPECT_EQ(readFile(log()), valid + broken);
  }
}

TEST_F(StatsFormatTest, ALogOfANewerFormatIsAnError) {
  vf::stats::SessionLog newer;
  newer.add_records()->mutable_header()->set_format(SESSION_LOG_FORMAT + 1);
  appendFile(log(), newer.SerializeAsString());

  const auto summary = Stats::summarize(request().SerializeAsString(), NOW);
  ASSERT_FALSE(summary);
  EXPECT_TRUE(summary.error().contains("newer")) << summary.error();

  vf::stats::AppendSessionRequest append;
  append.set_path(log());
  *append.mutable_session() = session(10, 5);
  EXPECT_FALSE(Stats::appendSession(append.SerializeAsString()));
  EXPECT_EQ(sessionLog().records_size(), 1);
}
