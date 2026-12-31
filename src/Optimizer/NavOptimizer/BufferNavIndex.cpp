module;
#include <assert.h>

module vf.Optimizer.NavOptimizer.BufferNavIndex;

import std.compat;
import vf.VimCore.VimCore;
import vf.VimCore.VimMotionUtils;

using namespace VimCore;

BufferNavIndex::BufferNavIndex(const Lines& buffer) {
  if (buffer.empty()) return;

  const auto indexParagraphs = [&](CursorPos pos, auto motion, std::vector<Pos>& stops) {
    while (true) {
      const Pos before = pos.pos();
      motion(pos, buffer);
      if (pos.pos() == before) break;
      stops.push_back(pos.pos());
    }
  };
  indexParagraphs({0, 0}, motionParagraphNext, get(LandingType::Paragraph));
  indexParagraphs({buffer.lastLine(), buffer.back().lastCol()}, motionParagraphPrev, backwardParagraphs_);
  std::ranges::reverse(backwardParagraphs_);

  for (int line = 0; line < static_cast<int>(buffer.size()); ++line) {
    const std::string& ln = buffer[line];
    // An empty line is a word with no word-end landing.
    if (ln.empty()) {
      get(LandingType::WordBegin).emplace_back(line, 0);
      get(LandingType::BigWordBegin).emplace_back(line, 0);
    }

    int previousClass = 0;
    int currentClass = VimChar::wordClass(ln, 0);
    for (int col = 0; col < static_cast<int>(ln.size());) {
      const int next = VimChar::next(ln, col);
      const int nextClass = VimChar::wordClass(ln, next);
      if (currentClass != 0) {
        if (previousClass != currentClass) get(LandingType::WordBegin).emplace_back(line, col);
        if (previousClass == 0) get(LandingType::BigWordBegin).emplace_back(line, col);
        if (nextClass != currentClass) get(LandingType::WordEnd).emplace_back(line, col);
        if (nextClass == 0) get(LandingType::BigWordEnd).emplace_back(line, col);
      }
      col = next;
      previousClass = currentClass;
      currentClass = nextClass;
    }
  }

}

Pos BufferNavIndex::apply(LandingType type, Pos current, int count) const {
  if (count == 0) return current;

  const auto& positions = get(type, count > 0);
  if (positions.empty()) return current;

  Pos result = current;

  if (count > 0) {
    // Forward: find positions > current
    for (int i = 0; i < count; ++i) {
      auto it = std::upper_bound(positions.begin(), positions.end(), result);
      if (it == positions.end()) break;
      result = *it;
    }
  } else {
    // Backward: find positions < current
    for (int i = 0; i < -count; ++i) {
      auto it = std::lower_bound(positions.begin(), positions.end(), result);
      if (it == positions.begin()) break;
      result = *std::prev(it);
    }
  }

  return result;
}


/*
* Preconditions: currPos not in [rangeFirst, rangeLast], direction matches Forward
* Returns: list of valid sorted RepeatMovementResults by position containing:
*   pre-first if no matches at first and ahead of start 
*   all matches inside range
*   post-last if no matches at last
*/
template<bool Forward>
std::vector<RepeatMovementResult>
BufferNavIndex::getClosestInRange(LandingType type, Pos currPos,
                               Pos rangeFirst, Pos rangeLast) const {
  return getClosestInRange<Forward>(
      type, currPos, rangeFirst, rangeLast, [](Pos) { return true; });
}

template<bool Forward>
std::vector<RepeatMovementResult>
BufferNavIndex::getClosestInRange(
    LandingType type, Pos currPos, Pos rangeFirst, Pos rangeLast,
    const std::function<bool(Pos)>& isAllowedEndpoint) const {
  const auto& positions = get(type, Forward);
  if (positions.empty()) return {};

  if constexpr (Forward) {
    if (!(currPos < rangeFirst)) return {};
  } else {
    if (!(currPos > rangeLast)) return {};
  }

  std::vector<RepeatMovementResult> results;
  auto pushIfAllowed = [&](Pos pos, int cnt) {
    if (cnt > 1 && isAllowedEndpoint(pos)) {
      results.push_back(RepeatMovementResult(pos, cnt));
    }
  };

  // [frontIt, pastBackIt) = landings in inclusive [rangeFirst, rangeLast]
  auto frontIt    = std::lower_bound(positions.begin(), positions.end(), rangeFirst);
  auto pastBackIt = std::upper_bound(positions.begin(), positions.end(), rangeLast);

  bool hasLandingAtFront = (frontIt != pastBackIt && *frontIt == rangeFirst);
  bool hasLandingAtBack  = (frontIt != pastBackIt && *std::prev(pastBackIt) == rangeLast);

  if constexpr (Forward) {
    auto onePastCurrIt = std::upper_bound(positions.begin(), positions.end(), currPos);

    // Near-miss before rangeFirst: only if no landing at exactly rangeFirst
    if (!hasLandingAtFront && frontIt != positions.begin()) {
      auto nearMissIt = std::prev(frontIt);
      int cnt = static_cast<int>(std::distance(onePastCurrIt, nearMissIt)) + 1;
      pushIfAllowed(*nearMissIt, cnt);
    }

    // All in-range landings
    for (auto it = frontIt; it != pastBackIt; ++it) {
      int cnt = static_cast<int>(std::distance(onePastCurrIt, it)) + 1;
      pushIfAllowed(*it, cnt);
    }

    // Near-miss after rangeLast: only if no landing at exactly rangeLast
    if (!hasLandingAtBack && pastBackIt != positions.end()) {
      int cnt = static_cast<int>(std::distance(onePastCurrIt, pastBackIt)) + 1;
      pushIfAllowed(*pastBackIt, cnt);
    }
  } else {
    auto currLowerIt = std::lower_bound(positions.begin(), positions.end(), currPos);

    // Near-miss after rangeLast: only if no landing at exactly rangeLast
    if (!hasLandingAtBack && pastBackIt != positions.end()) {
      int cnt = static_cast<int>(std::distance(pastBackIt, currLowerIt));
      pushIfAllowed(*pastBackIt, cnt);
    }

    // All in-range landings (reverse order for natural backward ordering)
    for (auto it = pastBackIt; it != frontIt; ) {
      --it;
      int cnt = static_cast<int>(std::distance(it, currLowerIt));
      pushIfAllowed(*it, cnt);
    }

    // Near-miss before rangeFirst: only if no landing at exactly rangeFirst
    if (!hasLandingAtFront && frontIt != positions.begin()) {
      auto nearMissIt = std::prev(frontIt);
      int cnt = static_cast<int>(std::distance(nearMissIt, currLowerIt));
      pushIfAllowed(*nearMissIt, cnt);
    }
  }

  return results;
}

template std::vector<RepeatMovementResult>
BufferNavIndex::getClosestInRange<true>(LandingType, Pos, Pos, Pos) const;

template std::vector<RepeatMovementResult>
BufferNavIndex::getClosestInRange<false>(LandingType, Pos, Pos, Pos) const;

template std::vector<RepeatMovementResult>
BufferNavIndex::getClosestInRange<true>(
    LandingType, Pos, Pos, Pos, const std::function<bool(Pos)>&) const;

template std::vector<RepeatMovementResult>
BufferNavIndex::getClosestInRange<false>(
    LandingType, Pos, Pos, Pos, const std::function<bool(Pos)>&) const;
