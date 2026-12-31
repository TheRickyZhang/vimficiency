export module vf.Optimizer.NavOptimizer.NavHeuristic;

import std.compat;
export import vf.Types.Lines;
export import vf.Types.CursorPos;

export {

// How an estimate grows with a distance d; values of the `distanceShape` parameter.
namespace DistanceShape {

inline constexpr int Log2 = 0;      // log2(1 + d)
inline constexpr int Power035 = 1;  // d^0.35
inline constexpr int Sqrt = 2;
inline constexpr int Linear = 3;
inline constexpr int COUNT = 4;

}  // namespace DistanceShape

namespace NavHeuristic {

inline double shapedDistance(int shape, int d) {
  switch (shape) {
    case DistanceShape::Log2:     return std::log2(1.0 + d);
    case DistanceShape::Power035: return std::pow(d, 0.35);
    case DistanceShape::Sqrt:     return std::sqrt(d);
    default:                      return d;
  }
}

// Hot path: small distances are looked up, larger ones computed.
constexpr int SHAPE_TABLE_SIZE = 1024;
using ShapeTable = std::array<double, SHAPE_TABLE_SIZE>;

inline const std::array<ShapeTable, DistanceShape::COUNT> SHAPE_TABLES = [] {
  std::array<ShapeTable, DistanceShape::COUNT> tables{};
  for (int shape = 0; shape < DistanceShape::COUNT; ++shape)
    for (int d = 0; d < SHAPE_TABLE_SIZE; ++d)
      tables[shape][d] = shapedDistance(shape, d);
  return tables;
}();

// Column gap when a line's two ends count as neighbours: motions such as `b` and `w`
// cross line breaks, and `0` and `$` reach either end in one key.
inline int cyclicCols(int from, int fromSize, int to, int toSize) {
  const std::int64_t start = from;  // a remembered column can be far past the line
  const std::int64_t straight = std::abs(to - start);
  const std::int64_t leftward = start + (toSize - to);
  const std::int64_t rightward = std::max<std::int64_t>(0, fromSize - start) + to;
  return static_cast<int>(std::min({straight, leftward, rightward}));
}

// Estimated effort between two positions, before `distanceWeight`.
class Distance {
public:
  inline Distance(int shape, double colWeight)
      : shape(shape), table(&SHAPE_TABLES.at(shape)), colWeight(colWeight) {}

  inline double operator()(const Lines& lines, Pos from, Pos to) const {
    const int cols = cyclicCols(from.col, static_cast<int>(lines[from.line].size()),
                                to.col, static_cast<int>(lines[to.line].size()));
    return shaped(std::abs(to.line - from.line)) + colWeight * shaped(cols);
  }

private:
  inline double shaped(int d) const {
    return d < SHAPE_TABLE_SIZE ? (*table)[d] : shapedDistance(shape, d);
  }

  int shape;
  const ShapeTable* table;
  double colWeight;
};

// From the remembered column when `j`/`k` could still use it.
inline double distanceToRange(const Distance& distance, const Lines& lines,
                              const CharInterval& range, const CursorPos& pos) {
  if (range.containsPos(pos)) return 0.0;

  const Pos closest = (pos < range.first) ? range.first : range.last;
  const bool usesCol = closest.line == pos.line || pos.targetCol == TARGETCOL_EOL;
  return distance(lines, Pos(pos.line, usesCol ? pos.col : pos.targetCol), closest);
}

// NavStateFactory cost function: weighted effort plus weighted distance to the goal.
struct StateScorer {
  const CharInterval& range;
  const Lines& lines;
  Distance distance;
  double effortWeight;
  double distanceWeight;

  inline double operator()(CursorPos pos, double effort) const {
    return effortWeight * effort + distanceWeight * distanceToRange(distance, lines, range, pos);
  }
};

} // namespace NavHeuristic

}  // export
