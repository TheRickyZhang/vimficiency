export module vf.Optimizer.SearchFrontier;

import std.compat;

export {

namespace Search {

// Shared A* admission for range-goal searches: effort cap, then cost-map
// relaxation. Terminal states are never cached so distinct paths to the same
// goal cell can each emit a result.
template<class State, class CostMap, class IsTerminalFn>
inline bool admitRangeState(const State& state,
                            CostMap& costMap,
                            double maxEffort,
                            IsTerminalFn&& isTerminal) {
  if (state.getEffort() > maxEffort) return false;

  const double newCost = state.getCost();
  auto it = costMap.find(state.getKey());

  if (it == costMap.end()) {
    if (!isTerminal(state)) {
      costMap.emplace(state.getKey(), newCost);
    }
    return true;
  }

  if (newCost <= it->second) {
    it->second = newCost;
    return true;
  }

  return false;
}

template<class State, class PriorityQueue, class CostMap, class IsTerminalFn>
inline bool enqueueRangeState(State&& state,
                              PriorityQueue& pq,
                              CostMap& costMap,
                              double maxEffort,
                              IsTerminalFn&& isTerminal) {
  if (!admitRangeState(state, costMap, maxEffort, isTerminal)) return false;
  pq.push(std::move(state));
  return true;
}

// Takes the key and cost alone, so a state is only built once admitted. The
// caller must push an admitted state: it is already counted as pending.
template<class Key, class CostMap, class PendingByStart, class StartActive>
inline bool admitImprovedTransformState(const Key& key,
                                        double newCost,
                                        CostMap& costMap,
                                        PendingByStart& pendingByStart,
                                        const StartActive& startActive,
                                        int maxEqualArrivals) {
  if (!startActive[key.startIndex]) return false;

  // A start keeps at most `maxEqualArrivals` results, so a state needs no more
  // equal-cost ways in than that.
  auto [it, fresh] = costMap.try_emplace(key, newCost, 0);
  auto& queued = it->second;
  if (!fresh) {
    if (newCost > queued.cost) return false;
    if (newCost < queued.cost - 1e-9) queued.arrivals = 0;
    else if (queued.arrivals >= maxEqualArrivals) return false;
    queued.cost = newCost;
  }
  queued.arrivals++;
  pendingByStart[key.startIndex]++;
  return true;
}

// Moves the best state out. The queues order states by cost and start index
// alone, which a move leaves in place for pop().
template<class PriorityQueue>
inline typename PriorityQueue::value_type popBest(PriorityQueue& pq) {
  auto best = std::move(const_cast<typename PriorityQueue::value_type&>(pq.top()));
  pq.pop();
  return best;
}

}  // namespace Search

}  // export
