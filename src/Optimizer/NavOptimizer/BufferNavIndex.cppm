module;
#include <cassert>

export module vf.Optimizer.NavOptimizer.BufferNavIndex;

import std.compat;
export import vf.Types.Pos;
export import vf.Types.Lines;
export import vf.Types.LandingType;

export {

// A one-line halo keeps artificial end-of-buffer paragraph landings outside the slice.
inline constexpr int BUFFER_INDEX_CONTEXT_LINES = 1;

struct RepeatMovementResult {
  Pos pos{};
  int count{}; // Only use count <= 1 -> invalid

  RepeatMovementResult() = default;
  inline RepeatMovementResult(Pos pos, int count) : pos(pos), count(count) {
    // Generally no point in in having count <= 1
    assert(count > 1);
  }
  inline bool valid() const { return count > 1; }
};

class BufferNavIndex {
  // Future optimization: could merge all vectors into one contiguous array
  // with offset indices per type, improving cache locality
  std::array<std::vector<Pos>, static_cast<size_t>(LandingType::COUNT)> positions_;
  std::vector<Pos> backwardParagraphs_;

  inline const std::vector<Pos>& get(LandingType type, bool forward) const {
    if (!forward && type == LandingType::Paragraph) return backwardParagraphs_;
    return positions_[static_cast<size_t>(type)];
  }
  inline std::vector<Pos>& get(LandingType type) {
    return positions_[static_cast<size_t>(type)];
  }

public:
  BufferNavIndex() = default;

  BufferNavIndex(const Lines& buffer);

  // Apply motion: count > 0 forward, count < 0 backward
  // Returns current if motion cannot complete
  Pos apply(LandingType type, Pos current, int count) const;

  // Returns all landings in inclusive [rangeFront, rangeBack], plus conditional near-misses.
  // Near-miss before rangeFront: only if no landing at exactly rangeFront.
  // Near-miss after rangeBack: only if no landing at exactly rangeBack.
  // If currPos is not strictly on the requested side of the range, returns {}.
  template<bool Forward>
  std::vector<RepeatMovementResult> getClosestInRange(
      LandingType type, Pos currPos,
      Pos rangeFront, Pos rangeBack) const;

  template<bool Forward>
  std::vector<RepeatMovementResult> getClosestInRange(
      LandingType type, Pos currPos,
      Pos rangeFront, Pos rangeBack,
      const std::function<bool(Pos)>& isAllowedEndpoint) const;

  // Debug
  inline size_t count(LandingType type, bool forward = true) const { return get(type, forward).size(); }
  inline const std::vector<Pos>& getPositions(LandingType type, bool forward = true) const { return get(type, forward); }
};

}  // export
