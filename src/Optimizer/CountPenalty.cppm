export module vf.Optimizer.CountPenalty;

import std.compat;

export {

enum class CountClass {
#define X(name, str) name,
#include "XMacroCountClass.inc"
#undef X
  COUNT
};

constexpr size_t toIndex(CountClass c) {
  return static_cast<size_t>(c);
}

inline constexpr size_t CountClassCOUNT = toIndex(CountClass::COUNT);

struct CountPenaltyInput {
  int count = 0;
  int span = 0;
};

struct CountPenaltyParams {
  double base = 0.0;
  double countSlope = 0.0;
  double spanSlope = 0.0;
};

// Count cost by count, in thirty-seconds so every value and sum is exact. Steps
// never grow; counts past the table pay its last entry.
inline constexpr int COUNT_LADDER_MAX_COUNT = 16;
inline constexpr std::array<int, COUNT_LADDER_MAX_COUNT + 1> COUNT_LADDER_32NDS = {
    0, 0, 13, 24, 33, 41, 48, 55, 61, 67, 72, 77, 82, 86, 90, 93, 96};

constexpr double countLadder(int count) {
  return COUNT_LADDER_32NDS[std::clamp(count, 0, COUNT_LADDER_MAX_COUNT)] / 32.0;
}

// Every class pays the ladder alone unless overridden.
inline constexpr CountPenaltyParams DEFAULT_COUNT_PENALTY_PARAMS{0.0, 1.0, 0.0};

// BEGIN override logic
struct PartialCountPenaltyParams {
  std::optional<double> base;
  std::optional<double> countSlope;
  std::optional<double> spanSlope;
};

using CountPenaltyOverrideTable =
    std::array<std::optional<PartialCountPenaltyParams>, CountClassCOUNT>;

// END override logic

// Encapsulate implementation details to not be callable from other files
struct CountPenalty final {
  template<CountClass C>
  static inline double value(const CountPenaltyInput& in) {
    return eval(DEFAULT_COUNT_PENALTY_PARAMS, in);
  }

  template<CountClass C>
  static inline double value(const CountPenaltyInput& in,
                             const CountPenaltyOverrideTable& overrides) {
    CountPenaltyParams p = DEFAULT_COUNT_PENALTY_PARAMS;
    const auto& maybeOverride = overrides[toIndex(C)];
    if (maybeOverride) {
      p = applyOverrides(p, *maybeOverride);
    }
    return eval(p, in);
  }

private:
  static inline CountPenaltyParams applyOverrides(CountPenaltyParams p,
                                                  const PartialCountPenaltyParams& o) {
    if (o.base) p.base = *o.base;
    if (o.countSlope) p.countSlope = *o.countSlope;
    if (o.spanSlope) p.spanSlope = *o.spanSlope;
    return p;
  }

  static inline double eval(const CountPenaltyParams& p,
                            const CountPenaltyInput& in) {
    if (in.count <= 1) return 0.0;

    int span = std::max(0, in.span);
    return p.base +
           p.countSlope * countLadder(in.count) +
           p.spanSlope * static_cast<double>(span);
  }
};

template<CountClass C>
inline double countPenalty(const CountPenaltyInput& in) {
  return CountPenalty::template value<C>(in);
}

template<CountClass C>
inline double countPenalty(const CountPenaltyInput& in,
                           const CountPenaltyOverrideTable& overrides) {
  return CountPenalty::template value<C>(in, overrides);
}

}  // export
