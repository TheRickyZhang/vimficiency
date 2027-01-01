#include <gtest/gtest.h>

import std.compat;
import vf.Optimizer.CompositionOptimizer.CompositionOptimizerParams;
import vf.Optimizer.CompositionOptimizer.CompositionNavParams;
import vf.Optimizer.NavOptimizer.NavHeuristic;
import vf.Optimizer.NavOptimizer.NavOptimizerParams;
import vf.Optimizer.OptimizerParamOverrides;
import vf.Optimizer.TransformOptimizer.TransformOptimizerParams;

namespace {

OptimizerParamOverrides parseGood(std::string_view encoded) {
  auto parsed = OptimizerParamOverrides::parse(encoded);
  EXPECT_TRUE(parsed.has_value())
      << (parsed ? "" : formatOptimizerParamOverrideErrors(parsed.error()));
  if (!parsed) return {};
  return std::move(*parsed);
}

TEST(OptimizerParamOverrides, EmptyInputLeavesParamsUntouched) {
  const auto overrides = parseGood("");
  EXPECT_TRUE(overrides.empty());

  NavOptimizerParams nav;
  const auto navBefore = nav;
  nav = overrides.resolved(nav);
  EXPECT_EQ(nav.maxResults, navBefore.maxResults);
  EXPECT_EQ(nav.effortWeight, navBefore.effortWeight);
  EXPECT_EQ(nav.fMotionThreshold, navBefore.fMotionThreshold);
}

TEST(OptimizerParamOverrides, SharedKeysApplyToAllOptimizers) {
  const auto overrides = parseGood(
      "shared:effortWeight=1.5\n"
      "shared:distanceWeight=0.5\n"
      "shared:maxResults=42");

  NavOptimizerParams nav;
  nav = overrides.resolved(nav);
  EXPECT_DOUBLE_EQ(nav.effortWeight, 1.5);
  EXPECT_DOUBLE_EQ(nav.distanceWeight, 0.5);
  EXPECT_EQ(nav.maxResults, 42);

  TransformOptimizerParams tx;
  tx = overrides.resolved(tx);
  EXPECT_DOUBLE_EQ(tx.effortWeight, 1.5);
  EXPECT_DOUBLE_EQ(tx.distanceWeight, 0.5);
  EXPECT_EQ(tx.maxResults, 42);

  CompositionOptimizerParams comp;
  comp = overrides.resolved(comp);
  EXPECT_DOUBLE_EQ(comp.effortWeight, 1.5);
  EXPECT_DOUBLE_EQ(comp.distanceWeight, 0.5);
  EXPECT_EQ(comp.maxResults, 42);
}

TEST(OptimizerParamOverrides, PerOptimizerScopeWinsOverShared) {
  const auto overrides = parseGood(
      "shared:maxResults=20\n"
      "nav:maxResults=5\n"
      "transform:maxResults=99");

  NavOptimizerParams nav;
  nav = overrides.resolved(nav);
  EXPECT_EQ(nav.maxResults, 5);

  TransformOptimizerParams tx;
  tx = overrides.resolved(tx);
  EXPECT_EQ(tx.maxResults, 99);

  // Composition only sees `shared:` since no `composition:maxResults` line.
  CompositionOptimizerParams comp;
  comp = overrides.resolved(comp);
  EXPECT_EQ(comp.maxResults, 20);
}

TEST(OptimizerParamOverrides, SharedScopeRejectsConcreteKeys) {
  const auto parsed = OptimizerParamOverrides::parse(
      "shared:fMotionThreshold=7\n"
      "shared:maxResultsPerEndPos=3\n"
      "shared:minPrefixCount=5\n"
      "shared:maxPrefixCount=12");

  ASSERT_FALSE(parsed.has_value());
  const auto message = formatOptimizerParamOverrideErrors(parsed.error());
  EXPECT_NE(message.find("shared:fMotionThreshold"), std::string::npos);
  EXPECT_NE(message.find("shared:maxResultsPerEndPos"), std::string::npos);
  EXPECT_EQ(message.find("shared:minPrefixCount"), std::string::npos);
  EXPECT_EQ(message.find("shared:maxPrefixCount"), std::string::npos);
}

TEST(OptimizerParamOverrides, ConcreteScopesApplyBaseAndConcreteKeys) {
  const auto overrides = parseGood(
      "nav:minPrefixCount=3\n"
      "nav:fMotionThreshold=7\n"
      "nav:maxResultsPerEndPos=3\n"
      "composition:fMotionThreshold=9\n"
      "transform:maxResultsPerStartPos=4");

  NavOptimizerParams nav;
  nav = overrides.resolved(nav);
  EXPECT_EQ(nav.minPrefixCount, 3);
  EXPECT_EQ(nav.fMotionThreshold, 7);
  EXPECT_EQ(nav.maxResultsPerEndPos, 3);

  CompositionOptimizerParams comp;
  comp = overrides.resolved(comp);
  EXPECT_EQ(comp.fMotionThreshold, 9);

  TransformOptimizerParams tx;
  tx = overrides.resolved(tx);
  EXPECT_EQ(tx.maxResultsPerStartPos, 4);
}

TEST(OptimizerParamOverrides, BoolParsedAsZeroOneOrTrueFalse) {
  // Boolean encoding: the Lua-side `encode_optimizer_overrides` emits
  // 0/1, but the parser also tolerates true/false for human-authored
  // overrides (e.g. via :Vimfy debug commands).
  for (auto encoded : {"transform:allowLinewisePureDeletion=0",
                       "transform:allowLinewisePureDeletion=false"}) {
    const auto overrides = parseGood(encoded);
    TransformOptimizerParams transform;
    transform = overrides.resolved(transform);
    EXPECT_FALSE(transform.allowLinewisePureDeletion) << "encoded: " << encoded;
  }
  for (auto encoded : {"transform:allowLinewisePureDeletion=1",
                       "transform:allowLinewisePureDeletion=true"}) {
    TransformOptimizerParams transform;
    transform.allowLinewisePureDeletion = false;  // start from non-default
    transform = parseGood(encoded).resolved(transform);
    EXPECT_TRUE(transform.allowLinewisePureDeletion) << "encoded: " << encoded;
  }
}

TEST(OptimizerParamOverrides, InvalidLinesRejectPayload) {
  const auto parsed = OptimizerParamOverrides::parse(
      "shared:effortWeight=2.5\n"
      "this line has no colon\n"
      "shared:noEqualSign\n"
      "unknown_scope:maxResults=10\n"
      "shared:distanceWeight=bad\n"
      "shared:distanceWeight=0.25");

  ASSERT_FALSE(parsed.has_value());
  const auto message = formatOptimizerParamOverrideErrors(parsed.error());
  EXPECT_NE(message.find("line 2"), std::string::npos);
  EXPECT_NE(message.find("line 3"), std::string::npos);
  EXPECT_NE(message.find("unknown scope"), std::string::npos);
  EXPECT_NE(message.find("invalid value"), std::string::npos);
}

TEST(OptimizerParamOverrides, CompositionSpecificKeyAppliesOnlyToComposition) {
  const auto overrides = parseGood(
      "composition:overshootPenalty=10.0\n"
      "composition:diffAlgorithm=1");

  CompositionOptimizerParams comp;
  comp = overrides.resolved(comp);
  EXPECT_DOUBLE_EQ(comp.overshootPenalty, 10.0);
  EXPECT_EQ(comp.diffAlgorithm, 1);

  // Nav and Transform never read the composition scope.
  NavOptimizerParams nav;
  nav = overrides.resolved(nav);
  // Nothing to assert on Nav directly; this is a "doesn't crash, doesn't
  // mis-set" sanity check.
  EXPECT_EQ(nav.maxResults, NavOptimizerParams{}.maxResults);
}

TEST(OptimizerParamOverrides, DistanceSettingsReachCompositionsNavigation) {
  const auto overrides = parseGood(
      "composition:distanceShape=3\n"
      "composition:colWeight=0.5");
  const NavOptimizerParams nav =
      navParamsForCompositionMotion(overrides.resolved(CompositionOptimizerParams{}));
  EXPECT_EQ(nav.distanceShape, DistanceShape::Linear);
  EXPECT_DOUBLE_EQ(nav.colWeight, 0.5);

  EXPECT_FALSE(OptimizerParamOverrides::parse("nav:distanceShape=4").has_value());
  EXPECT_FALSE(OptimizerParamOverrides::parse("nav:distanceShape=-1").has_value());
}

TEST(OptimizerParamOverrides, CountPrefixSettersHonorBaseValidation) {
  // OptimizerParamsBase::validate() asserts the prefix-count fields are in
  // bounds. resolved() calls validate() after applying
  // so callers can't slip through bad values.
  const auto overrides = parseGood(
      "shared:minPrefixCount=5\n"
      "shared:maxPrefixCount=12");
  NavOptimizerParams nav;
  nav = overrides.resolved(nav);
  EXPECT_EQ(nav.minPrefixCount, 5);
  EXPECT_EQ(nav.maxPrefixCount, 12);
  EXPECT_TRUE(nav.countPrefixesEnabled());
}

}  // namespace
