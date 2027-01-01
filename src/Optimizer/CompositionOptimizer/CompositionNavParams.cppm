export module vf.Optimizer.CompositionOptimizer.CompositionNavParams;

import std.compat;
export import vf.Optimizer.CompositionOptimizer.CompositionOptimizerParams;
export import vf.Optimizer.NavOptimizer.NavOptimizerParams;

export {

inline NavOptimizerParams navParamsForCompositionMotion(
    const CompositionOptimizerParams& params) {
  // The 0.9 default was tuned on moves alone, not on those between edits.
  return NavOptimizerParams{}
      .withDistanceWeight(1.0)
      .withMinCountRepeat(params.minPrefixCount)
      .withMaxCountRepeat(params.maxPrefixCount)
      .withFMotionThreshold(params.fMotionThreshold)
      .withDistanceShape(params.distanceShape)
      .withColWeight(params.colWeight);
}

}  // export
