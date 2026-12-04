export module vf.Optimizer.NavOptimizer.NavState;

import std.compat;
import vf.Utils.HashCombine;
export import vf.Effort.RunningEffort;
export import vf.Keyboard.Config;
export import vf.Keyboard.KeyedSequence;
export import vf.Types.CursorPos;
export import vf.Types.Mode;
export import vf.Types.Sequence;

export {

struct NavStateKey {
  Pos pos;
  int targetCol;
  Key lastKey;
  auto operator<=>(const NavStateKey&) const = default;
};

struct NavStateKeyHash {
  inline size_t operator()(const NavStateKey& key) const {
    size_t hash = std::hash<Pos>{}(key.pos);
    hashCombine(hash, key.targetCol);
    hashCombine(hash, key.lastKey);
    return hash;
  }
};

// Ranked navigation search state. NavStateFactory is the only construction and
// transition path, so effort and cost are updated together.
class NavState {
  template<class CostFn>
  friend class NavStateFactory;

  // Visible, core editor state
  CursorPos pos;

  // Progress so far
  Sequence movementSequence;

  // Necessary for ranking states
  double effort;
  double cost;
  bool priceBigrams;

  // Internal mechanism
  RunningEffort runningEffort;

  inline NavState(CursorPos pos, RunningEffort runningEffort, double effort, double cost, bool priceBigrams)
    : pos(pos), effort(effort), cost(cost), priceBigrams(priceBigrams),
      runningEffort(std::move(runningEffort)) {
  }

public:
  inline bool operator<(const NavState& other) const {
    return cost < other.cost;
  }
  inline bool operator>(const NavState& other) const {
    return cost > other.cost;
  }

  inline NavStateKey getKey() const {
    return {pos.pos(), pos.targetCol, priceBigrams ? runningEffort.getLastKey() : Key::None};
  }
  inline CursorPos getPos()                       const { return pos; }
  inline const Sequence& getSequence()            const { return movementSequence; }
  inline double getEffort()                      const { return effort; }
  inline double getCost()                        const { return cost; }
  inline const RunningEffort& getRunningEffort() const { return runningEffort; }

private:
  // Internal: apply motion to this state (mutates)
  void applyMotionImpl(const KeyedSequence& ks, const RunningEffort& precomputed,
                       CursorPos endpoint, const Config& config);
  void applyCountedMotionImpl(const KeyedSequence& baseMotion, int cnt,
                              CursorPos endpoint, const Config& config,
                              double extraPenalty);
  void applyFMotionImpl(const KeyedSequence& fMotion, CursorPos endpoint, const Config& config);
};

template<class CostFn>
class NavStateFactory {
  const Config& config;
  CostFn computeCost;

  inline double costFor(const NavState& state) const {
    return computeCost(state.getPos(), state.getEffort());
  }

public:
  inline NavStateFactory(const Config& config, CostFn computeCost)
      : config(config), computeCost(std::move(computeCost)) {}

  [[nodiscard]] inline NavState initial(CursorPos pos) const {
    return initial(pos, RunningEffort());
  }

  [[nodiscard]] inline NavState initial(CursorPos pos, RunningEffort runningEffort) const {
    double effort = runningEffort.getEffort();
    const auto& w = config.weights;
    const bool priceBigrams = w.same_key_weight != 0 || w.same_finger_weight != 0 ||
        w.alt_hand_weight != 0 || w.good_roll_weight != 0 || w.bad_roll_weight != 0;
    return NavState(pos, std::move(runningEffort), effort, computeCost(pos, effort), priceBigrams);
  }

  [[nodiscard]] inline NavState afterMotion(
      const NavState& state, const KeyedSequence& ks,
      const RunningEffort& precomputed, CursorPos endpoint) const {
    NavState newState = state;
    newState.applyMotionImpl(ks, precomputed, endpoint, config);
    newState.cost = costFor(newState);
    return newState;
  }

  [[nodiscard]] inline NavState afterCountedMotion(
      const NavState& state, const KeyedSequence& baseMotion, int cnt,
      CursorPos endpoint, double extraPenalty) const {
    NavState newState = state;
    newState.applyCountedMotionImpl(baseMotion, cnt, endpoint, config, extraPenalty);
    newState.cost = costFor(newState);
    return newState;
  }

  [[nodiscard]] inline NavState afterFMotion(
      const NavState& state, const KeyedSequence& fMotion, CursorPos endpoint) const {
    NavState newState = state;
    newState.applyFMotionImpl(fMotion, endpoint, config);
    newState.cost = costFor(newState);
    return newState;
  }
};

template<class CostFn>
NavStateFactory(const Config&, CostFn) -> NavStateFactory<CostFn>;

}  // export
