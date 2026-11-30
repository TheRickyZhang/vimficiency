#include <gtest/gtest.h>

import std.compat;
import vf.LuaExports.AsyncJob;
import vf.Optimizer.GlobalRuntimeOptions;
import vf.Optimizer.SearchControl;

using VF::LuaExports::AsyncJob;

namespace {

TEST(AsyncJobTest, ReadyPublishesTheState) {
  auto job = std::make_unique<AsyncJob<int>>(
      0, 0, [](int& value, const SearchControl&) { value = 42; });
  while (!job->ready()) std::this_thread::yield();
  EXPECT_TRUE(job->error().empty());
  EXPECT_EQ(job->state(), 42);
}

TEST(AsyncJobTest, ThrowingRunBecomesReadyWithAnError) {
  auto job = std::make_unique<AsyncJob<int>>(
      0, 0, [](int&, const SearchControl&) { throw std::out_of_range("boom"); });
  while (!job->ready()) std::this_thread::yield();
  EXPECT_EQ(job->error(), "C++ exception: boom");
}

TEST(AsyncJobTest, WorkerUsesCountPenaltiesFromLaunch) {
  auto& options = globalRuntimeOptions();
  const auto previous = options;
  options.useCountPenaltyOverrides = true;
  auto& word = options.countPenaltyOverrides[toIndex(CountClass::EditWord)];
  word = PartialCountPenaltyParams{.base = 17.0};
  std::promise<void> configured;
  AsyncJob<double> job(0, 0, [&](double& effort, const SearchControl&) {
    configured.get_future().wait();
    effort = runtimeCountPenalty<CountClass::EditWord>({.count = 2});
  });
  const double expected = runtimeCountPenalty<CountClass::EditWord>({.count = 2});
  word->base = 29.0;
  configured.set_value();
  while (!job.ready()) std::this_thread::yield();
  EXPECT_EQ(job.state(), expected);
  EXPECT_NE(job.state(), runtimeCountPenalty<CountClass::EditWord>({.count = 2}));
  options = previous;
}

// Records, at destruction, whether the run body had finished with it.
struct SpinState {
  std::atomic<bool>* finishedAtDestruction;
  bool finished = false;
  ~SpinState() { finishedAtDestruction->store(finished); }
};

// The cancel path drops a job whose worker is still running. The worker must
// be joined before the state it writes is destroyed — the member order in
// AsyncJob is what guarantees it.
TEST(AsyncJobTest, DroppingACancelledJobJoinsBeforeItsStateDies) {
  std::atomic<bool> finishedAtDestruction{false};
  {
    auto job = std::make_unique<AsyncJob<SpinState>>(
        SpinState{&finishedAtDestruction}, 0,
        [](SpinState& s, const SearchControl& control) {
          while (!control.cancelRequested()) std::this_thread::yield();
          s.finished = true;
        });
    job->cancel();
  }
  EXPECT_TRUE(finishedAtDestruction.load());
}

}  // namespace
