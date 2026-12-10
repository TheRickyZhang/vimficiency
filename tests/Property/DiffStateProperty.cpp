// Property: generated buffer pairs must diff/apply back to the exact goal, and
// each emitted DiffState must have coherent range/type/deleted-text metadata.
// Sequential application also has to match batch application because
// CompositionOptimizer applies planned edits against changing buffers.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Keyboard.Config;
import vf.Optimizer.DiffPlanner.DiffState;
import vf.Optimizer.DiffPlanner.MyersDiff;
import vf.Optimizer.DiffPlanner.VimDiff;
import vf.tests.Property.PropertyDomains;
import vf.Types.Lines;

using namespace std;

namespace {

struct DiffCase {
  Lines initial;
  Lines goal;
};

// Kept out of the PropertyDomains module: GCC 16 at -O3 drops a fuzztest
// static local when StructOf is instantiated over a module-attached type,
// leaving an undefined reference at link time.
struct DiffCaseSpec {
  vector<string> initial;
  vector<string> goal;
  bool identity;
};

auto DiffCaseSpecDomain() {
  return fuzztest::StructOf<DiffCaseSpec>(
      PropertyDomains::LineVecDomain(1, 6, 0, 40),
      PropertyDomains::LineVecDomain(1, 6, 0, 40),
      fuzztest::Arbitrary<bool>());
}

DiffCase toDiffCase(const DiffCaseSpec& spec) {
  Lines initial(spec.initial);
  Lines goal = spec.identity ? initial : Lines(spec.goal);
  return DiffCase{.initial = std::move(initial), .goal = std::move(goal)};
}

void validateInvariants(
    const vector<DiffState>& diffs, const Lines& initial, const Lines&) {
  string startFlat = initial.flatten();

  for (size_t i = 0; i + 1 < diffs.size(); i++) {
    const auto& a = diffs[i];
    const auto& b = diffs[i + 1];
    EXPECT_TRUE(a.endPos.line < b.beginPos.line ||
                (a.endPos.line == b.beginPos.line &&
                 a.endPos.col <= b.beginPos.col))
        << "diff[" << i << "] overlaps diff[" << (i + 1) << "]";
  }

  for (size_t i = 0; i < diffs.size(); i++) {
    const auto& d = diffs[i];

    int typeCount = d.isPureInsertion() + d.isPureDeletion() + d.isReplacement();
    EXPECT_LE(typeCount, 1) << "diff[" << i << "] has multiple type flags";

    if (!d.deletedText.empty() || !d.insertedText.empty()) {
      EXPECT_EQ(typeCount, 1) << "diff[" << i << "] has no type flag";
    }

    if (d.isPureInsertion()) {
      EXPECT_EQ(d.beginPos, d.endPos)
          << "pure insertion diff[" << i << "] has non-empty range";
    }

    if (d.isPureDeletion() || d.isReplacement()) {
      EXPECT_NE(d.beginPos, d.endPos) << "deletion/replacement diff[" << i << "] has empty range";
    }

    if (d.hasDeletedContent()) {
      int flatBegin = DiffText::positionToFlatIndex(d.beginPos, initial);
      string actual = startFlat.substr(flatBegin, d.deletedText.size());
      EXPECT_EQ(actual, d.deletedText)
          << "diff[" << i << "] deletedText mismatch";
    }
  }
}

void RoundTripAndStructureAcrossBufferStyles(
    const DiffCaseSpec& spec) {
  DiffCase test = toDiffCase(spec);

  auto diffs = MyersDiff::calculate(test.initial, test.goal);
  EXPECT_EQ(MyersDiff::applyAllDiffState(diffs, test.initial), test.goal)
      << "Round-trip failed: '" << test.initial.flatten()
      << "' -> '" << test.goal.flatten() << "'";
  validateInvariants(diffs, test.initial, test.goal);

  // Identity is a semantic contract for the diff planner, not just an edge
  // case: consumers use empty diffs to mean "no edit phase required."
  if (test.initial == test.goal) {
    EXPECT_TRUE(diffs.empty());
  }
}

Lines applySequentially(const vector<DiffState>& diffs, const Lines& initialLines) {
  Lines current = initialLines;
  OriginalDiffMapper mapper;

  for (const auto& originalDiff : diffs) {
    DiffState currentDiff = mapper.mapDiffToCurrent(
        originalDiff, initialLines, current);
    current = MyersDiff::applyDiffState(currentDiff, current);
    mapper.recordApplied(originalDiff, initialLines);
  }

  return current;
}

void SequentialApplicationMatchesBatchApplication(
    const DiffCaseSpec& spec) {
  DiffCase test = toDiffCase(spec);
  if (test.initial == test.goal) return;

  auto diffs = MyersDiff::calculate(test.initial, test.goal);
  Lines expected = MyersDiff::applyAllDiffState(diffs, test.initial);
  ASSERT_EQ(expected, test.goal) << "applyAllDiffState sanity check failed";

  // Composition applies planned diffs one at a time against changing
  // fencepost buffers; this checks original-coordinate remapping.
  Lines sequential = applySequentially(diffs, test.initial);
  EXPECT_EQ(sequential, expected)
      << "Sequential application failed"
      << "\ninitial: " << test.initial.flatten()
      << "\ngoal: " << test.goal.flatten()
      << "\nsequential: " << sequential.flatten()
      << "\ndiffs: " << diffs.size();
}

void VimDiffRemapsAcrossLineBreak(const string& first, const string& second,
                                  const string& tail, bool join) {
  const string kept = "the unchanged middle line separates the two edits";
  Lines initial{first + second, kept, tail + "x"};
  Lines goal{first, second, kept, tail + "y"};
  if (join) swap(initial, goal);

  static const Config config = Config::uniform();
  const auto diffs = VimDiff::calculate(initial, goal, config).diffs;
  SCOPED_TRACE(::testing::Message() << initial << " -> " << goal);
  ASSERT_GE(diffs.size(), 2u);
  ASSERT_EQ(MyersDiff::applyAllDiffState(diffs, initial), goal);
  EXPECT_EQ(applySequentially(diffs, initial), goal);
}

}  // namespace

FUZZ_TEST(DiffStateGeneratedPropertyTest, RoundTripAndStructureAcrossBufferStyles)
    .WithDomains(DiffCaseSpecDomain());

FUZZ_TEST(DiffStateGeneratedPropertyTest, SequentialApplicationMatchesBatchApplication)
    .WithDomains(DiffCaseSpecDomain());

FUZZ_TEST(DiffStateGeneratedPropertyTest, VimDiffRemapsAcrossLineBreak)
    .WithDomains(PropertyDomains::LineTextDomain(0, 8), PropertyDomains::LineTextDomain(0, 8),
                 PropertyDomains::LineTextDomain(0, 8), fuzztest::Arbitrary<bool>())
    .WithSeeds({{"left", "right", "tail", false}, {"left", "right", "tail", true}});
