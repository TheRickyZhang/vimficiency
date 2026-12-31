export module vf.Optimizer.DiffPlanner.SealMatchedRuns;

import std.compat;
export import vf.Optimizer.DiffPlanner.PlannerCosts;

export {

namespace VimDiff {

// Raw spans of one alignment block. Consecutive blocks are separated by a sealed
// run that no plan on the Myers alignment gains by editing into, so deletions
// never cross it.
struct Block {
  int aBegin, aEnd, bBegin, bEnd;
  inline int n() const { return aEnd - aBegin; }
  inline int m() const { return bEnd - bBegin; }
};

// Splits the alignment at every Myers-matched run that is cheaper to move over
// than to retype, keeping a margin inside the blocks where retyping still wins:
//   gate:   type(core) > move(core) + REGION_PENALTY + entry+<Esc> + keepSlack(core)
//   margin: keep depth d while ins(d) <= stopSlack / startSlack at the run's edge + move(d)
// In both, deletes reach only as far as the nearest sealed core.
// Text outside the blocks is identical on both sides at the same offsets.
std::vector<Block> sealMatchedRuns(const FlatText& initial, const FlatText& goal,
                                   const Typing& typing, TilingCost& del, TilingCost& move,
                                   const Lines& initialLines, const Lines& goalLines);

}  // namespace VimDiff

}  // export
