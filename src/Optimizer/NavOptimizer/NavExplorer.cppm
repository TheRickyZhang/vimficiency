module;
#include <cassert>

export module vf.Optimizer.NavOptimizer.NavExplorer;

import std.compat;
export import vf.Boundary.NavBoundary;
export import vf.Optimizer.BufferNavIndex;
export import vf.Optimizer.NavOptimizer.NavClassMask;
export import vf.Optimizer.NavOptimizer.MovementToSpec;
export import vf.Optimizer.CountPenalty;
export import vf.Optimizer.GlobalRuntimeOptions;
export import vf.Keyboard.KeyedSequence;
export import vf.Keyboard.ToKeys.MovementToKeys;
export import vf.Optimizer.NavOptimizer.NavOptimizerParams;
export import vf.Optimizer.NavOptimizer.NavState;
export import vf.Types.Lines;
export import vf.Types.NavContext;
export import vf.VimCore.VimCore;
export import vf.VimCore.VimEndpointUtils;
export import vf.VimCore.VimMotionUtils;
export import vf.VimCore.VimOptions;
import vf.VimCore.Upstream.ScreenMotion;

export {

// NavExplorer encapsulates motion candidate generation for A* search.
// It owns only read-only optimization inputs and streams transition intents
// to caller-provided callbacks.
class NavExplorer {
  enum class GoalSide {
    Before,
    InRange,
    After,
  };

  struct DirectionalBoundary {
    int edgeOffset;
    bool hasLinesOutside;
  };

  struct PrefixRange {
    int min;
    int max;
  };

public:
  inline NavExplorer(const Lines& lines,
                 const NavContext& navContext,
                 const NavBoundary& boundary,
                 const NavOptimizerParams& params,
                 const CharInterval& goalRange,
                 const BufferNavIndex& bufferNavIndex,
                 int lineOffset)
      : lines_(lines),
        navContext_(navContext),
        screenLines_(lines, navContext.screen),
        boundary_(boundary),
        params_(params),
        goalRange_(goalRange),
        bufferNavIndex_(bufferNavIndex),
        bufferLineOffset_(lineOffset) {}

  template<class OnStatic>
  void exploreAllStandardMotions(const NavState& base, OnStatic&& onStatic) {
    exploreHorizontalMotions(base.getPos(), NavClassMask::All, onStatic);
    exploreVerticalMovements(base, onStatic);
    exploreScreenMotion(base.getPos(), 1, onStatic);
    exploreScreenMotion(base.getPos(), -1, onStatic);
    exploreWordMovements(Movement::WORD_MOTIONS, base, onStatic);
    exploreParagraphMovements<true>(Movement::FORWARD_PARAGRAPH_MOVEMENTS, base, onStatic);
    exploreParagraphMovements<false>(Movement::BACKWARD_PARAGRAPH_MOVEMENTS, base, onStatic);
    exploreSentenceMovements<true>(Movement::FORWARD_SENTENCE_MOVEMENTS, base, onStatic);
    exploreSentenceMovements<false>(Movement::BACKWARD_SENTENCE_MOVEMENTS, base, onStatic);
    exploreScrollMovements(base, onStatic);
    exploreJumpMotions(base, onStatic);
  }

  template<class OnStatic>
  void exploreDirectionalStandardMotions(const NavState& base, OnStatic&& onStatic) {
    CursorPos pos = base.getPos();
    NavClassMask m = classesForRange(pos, goalRange_.first, goalRange_.last);
    exploreClasses(base, m, onStatic);
    // `jb` and `ke` reach either end of a line from the line past it.
    if (pos.line == goalRange_.first.line && pos < goalRange_.first && !has(m, NavClassMask::Down))
      emitLineStep<true>(base, onStatic);
    if (pos.line == goalRange_.last.line && pos > goalRange_.last && !has(m, NavClassMask::Up))
      emitLineStep<false>(base, onStatic);
    if (pos < goalRange_.first) exploreScreenMotion(pos, 1, onStatic);
    if (pos > goalRange_.last) exploreScreenMotion(pos, -1, onStatic);
  }

  template<class OnCounted, class OnFMotion>
  void exploreCountedMotions(const NavState& base,
                             OnCounted&& onCounted,
                             OnFMotion&& onFMotion) {
    CursorPos pos = base.getPos();
    GoalSide side = goalSide(pos);

    if (side == GoalSide::InRange) return;

    exploreFMotions(pos, onFMotion);

    bool lineLocal = isOnGoalEdgeLine(pos.line);
    if (side == GoalSide::Before) {
      exploreCountedMotionsForDirection<true>(base, lineLocal, onCounted);
    } else {
      exploreCountedMotionsForDirection<false>(base, lineLocal, onCounted);
    }
  }

private:

  const Lines& lines_;
  const NavContext& navContext_;
  VimCore::ScreenLines screenLines_;
  const NavBoundary& boundary_;
  const NavOptimizerParams& params_;
  const CharInterval& goalRange_;
  const BufferNavIndex& bufferNavIndex_;
  int bufferLineOffset_ = 0;

  inline DirectionalBoundary boundaryForDirection(bool forward) const {
    return {
        forward ? boundary_.rightColOffset() : boundary_.leftColOffset(),
        forward ? boundary_.hasLinesBelow() : boundary_.hasLinesAbove(),
    };
  }

  template<bool Forward>
  bool hasHiddenContextOppositeScan(const CursorPos& pos) const {
    if constexpr (Forward) {
      return pos.line == 0 &&
          (boundary_.hasLinesAbove() || boundary_.leftColOffset() > 0);
    } else {
      return pos.line == lines_.lastLine() &&
          (boundary_.hasLinesBelow() || boundary_.rightColOffset() > 0);
    }
  }

  inline int caretTargetCol(const CursorPos& pos) const {
    return VimCore::firstNonBlankCursorCol(lines_[pos.line]);
  }

  inline int clampTargetColToLine(int targetCol, int line) const {
    if (screenLines_.supported()) return screenLines_.byteColAtDisplayCol(line, targetCol);
    return VimCore::clampCol(lines_, targetCol, line);
  }

  inline CursorPos motionEndpoint(KSId id, CursorPos pos) const {
    if (!screenLines_.supported()) return pos;
    switch (id) {
      case KSId::j: case KSId::k: case KSId::gj: case KSId::gk: case KSId::Dollar:
        return pos;
      case KSId::gg: case KSId::G: case KSId::CtrlD: case KSId::CtrlU:
        if constexpr (!VimOptions::startOfLine()) return pos;
        break;
      default: break;
    }
    pos.targetCol = screenLines_.cursorDisplayCol(pos);
    return pos;
  }

  inline std::optional<CursorPos> screenEndpoint(CursorPos pos, int count) const {
    if (!navContext_.screen.wrap || !screenLines_.supported()) return std::nullopt;
    if (boundary_.leftColOffset() || boundary_.rightColOffset()) return std::nullopt;
    if (!screenLines_.hasWrappedLines() &&
        (pos.targetCol == TARGETCOL_EOL ||
         (pos.targetCol >= 0 && pos.targetCol < navContext_.screen.firstWidth))) return std::nullopt;
    const auto result = screenLines_.motion(pos, pos.targetCol, count);
    if (!result || !result->completed) return std::nullopt;
    CursorPos endpoint(result->pos.line, result->pos.col, result->desiredDisplayCol);
    if (!isValidLocalLandingPosition(endpoint)) return std::nullopt;
    return endpoint;
  }

  template<class OnStatic>
  void exploreScreenMotion(CursorPos pos, int count, OnStatic& onStatic) const {
    if (auto endpoint = screenEndpoint(pos, count))
      emitMotion(count > 0 ? KSId::gj : KSId::gk, *endpoint, onStatic);
  }

  inline int maxLineIndex() const {
    return lines_.lastLine();
  }

  inline bool hasLinesAboveBoundary() const {
    return boundary_.hasLinesAbove();
  }

  inline bool hasLinesBelowBoundary() const {
    return boundary_.hasLinesBelow();
  }

  inline bool isValidLocalLandingPosition(const CursorPos& pos) const {
    if (!lines_.contains(pos)) return false;
    return boundary_.isPositionInBounds(
        pos, lines_.lastLine(), lines_.getSize(lines_.lastLine()));
  }

  inline int scrollShift(bool forward) const {
    return forward ? navContext_.scrollAmount : -navContext_.scrollAmount;
  }

  inline std::optional<PrefixRange> boundedPrefixRange(int cappedMax) const {
    int maxBound = std::min(cappedMax, params_.maxPrefixCount);
    if (maxBound < params_.minPrefixCount) return std::nullopt;
    return PrefixRange{params_.minPrefixCount, maxBound};
  }

  inline bool isValidPrefixCount(int count) const {
    return count >= params_.minPrefixCount && count <= params_.maxPrefixCount;
  }

  inline GoalSide goalSide(const CursorPos& pos) const {
    if (pos < goalRange_.first) return GoalSide::Before;
    if (pos > goalRange_.last) return GoalSide::After;
    return GoalSide::InRange;
  }

  inline bool isOnGoalEdgeLine(int line) const {
    return line == goalRange_.first.line || line == goalRange_.last.line;
  }

  // The column on `line` from which `j`/`k` would reach `goal`.
  inline int goalColOnLine(Pos goal, int line) const {
    if (line == goal.line) return goal.col;
    return clampTargetColToLine(
        screenLines_.supported() ? screenLines_.cursorDisplayCol(goal) : goal.col, line);
  }

  inline int fMotionThreshold() const {
    return params_.fMotionThreshold;
  }

  template<class OnStatic>
  void emitMotion(KSId id, CursorPos endpoint, OnStatic& onStatic) const {
    onStatic(id, KeyedSequence::byId(id), motionEndpoint(id, endpoint));
  }

  template<CountClass C, class OnCounted>
  void exploreCountMotion(KSId baseMotion,
                          int cnt,
                          const CursorPos& newPos,
                          OnCounted& onCounted) const {
    assert(cnt >= 0 && cnt <= CountPrefixLimits::MAX_PREFIX_COUNT);
    assert(isValidLocalLandingPosition(newPos) &&
           "counted motion producer emitted invalid landing position");
    double penalty = runtimeCountPenalty<C>(CountPenaltyInput{cnt, cnt});
    onCounted(baseMotion, KeyedSequence::byId(baseMotion), cnt, motionEndpoint(baseMotion, newPos), penalty);
  }

  struct CountedEndpoint {
    int count = 0;
    CursorPos localPos{};
    Pos globalPos{};
  };

  template<bool Forward, class OnCounted>
  // Counted `)` / `(` cannot use BufferNavIndex alone: Neovim's sentence scan
  // depends on the current scan state, not just the next indexed sentence start.
  void exploreExactCountedSentenceMotions(const NavState& base,
                                          OnCounted& onCounted) {
    CursorPos pos = base.getPos();
    if (hasHiddenContextOppositeScan<Forward>(pos)) return;

    int off = bufferLineOffset_;
    Pos globalPos(pos.line + off, pos.col);
    Pos globalRangeFirst(goalRange_.first.line + off, goalRange_.first.col);
    Pos globalRangeLast(goalRange_.last.line + off, goalRange_.last.col);

    if constexpr (Forward) {
      if (!(globalPos < globalRangeFirst)) return;
    } else {
      if (!(globalPos > globalRangeLast)) return;
    }

    std::optional<CountedEndpoint> beforeRange;
    std::optional<CountedEndpoint> afterRange;
    std::vector<CountedEndpoint> inRange;
    auto remember = [&](CountedEndpoint endpoint) {
      if (endpoint.globalPos < globalRangeFirst) {
        if (!beforeRange || beforeRange->globalPos < endpoint.globalPos) {
          beforeRange = endpoint;
        }
      } else if (endpoint.globalPos > globalRangeLast) {
        if (!afterRange || endpoint.globalPos < afterRange->globalPos) {
          afterRange = endpoint;
        }
      } else {
        inRange.push_back(endpoint);
      }
    };

    auto dirBoundary = boundaryForDirection(Forward);
    CursorPos endpoint = pos;
    for (int count = 1; count <= params_.maxPrefixCount; count++) {
      CursorPos next = VimCore::sentenceMotionEndpoint(
          endpoint, lines_, Forward,
          dirBoundary.edgeOffset, dirBoundary.hasLinesOutside);
      if (next == POSITION_OUTSIDE_BOUNDARY) break;
      if (next.pos() == endpoint.pos()) break;
      if (!isValidLocalLandingPosition(next)) break;

      endpoint = next;
      if (!isValidPrefixCount(count)) continue;
      remember({
          count,
          endpoint,
          Pos(endpoint.line + off, endpoint.col),
      });
    }

    bool hasFrontLanding = any_of(inRange.begin(), inRange.end(),
        [&](const CountedEndpoint& endpoint) {
          return endpoint.globalPos == globalRangeFirst;
        });
    bool hasBackLanding = any_of(inRange.begin(), inRange.end(),
        [&](const CountedEndpoint& endpoint) {
          return endpoint.globalPos == globalRangeLast;
        });

    constexpr KSId motion = Forward ? KSId::RParen : KSId::LParen;
    auto emit = [&](const CountedEndpoint& endpoint) {
      exploreCountMotion<CountClass::MovementSentence>(
          motion, endpoint.count, endpoint.localPos, onCounted);
    };

    if constexpr (Forward) {
      if (!hasFrontLanding && beforeRange) emit(*beforeRange);
      for (const auto& endpoint : inRange) emit(endpoint);
      if (!hasBackLanding && afterRange) emit(*afterRange);
    } else {
      if (!hasBackLanding && afterRange) emit(*afterRange);
      for (auto it = inRange.rbegin(); it != inRange.rend(); ++it) emit(*it);
      if (!hasFrontLanding && beforeRange) emit(*beforeRange);
    }
  }

  template<class OnStatic>
  void exploreHorizontalMotions(CursorPos pos, NavClassMask classes, OnStatic& onStatic) {
    const bool left = has(classes, NavClassMask::Left);
    const bool right = has(classes, NavClassMask::Right);
    const Line& line = lines_[pos.line];
    const int lastCol = line.lastCol();
    auto emit = [&](KSId id, CursorPos endpoint) {
      if (isValidLocalLandingPosition(endpoint)) emitMotion(id, endpoint, onStatic);
    };
    if (left && pos.col > 0)
      emit(KSId::h, {pos.line, VimChar::previous(line, pos.col)});
    if (right && pos.col < lastCol)
      emit(KSId::l, {pos.line, VimChar::next(line, pos.col)});
    if (left && (pos.col != 0 || pos.targetCol != 0))
      emit(KSId::Zero, {pos.line, 0});
    const int fnb = caretTargetCol(pos);
    if ((left && fnb < pos.col) || (right && fnb > pos.col))
      emit(KSId::Caret, {pos.line, fnb});
    if (right && pos.col < lastCol)
      emit(KSId::Dollar, {pos.line, lastCol, TARGETCOL_EOL});
  }

  template<bool Down, class OnStatic>
  void emitLineStep(const NavState& base, OnStatic& onStatic) {
    CursorPos pos = base.getPos();
    if (Down ? pos.line >= maxLineIndex() : pos.line <= 0) return;
    int newLine = Down ? pos.line + 1 : pos.line - 1;
    int newCol = clampTargetColToLine(pos.targetCol, newLine);
    emitMotion(Down ? KSId::j : KSId::k, {newLine, newCol, pos.targetCol}, onStatic);
  }

  inline CursorPos jumpLanding(CursorPos pos, int line) const {
    if constexpr (VimOptions::startOfLine()) return {line, VimCore::firstNonBlankCursorCol(lines_[line])};
    return {line, clampTargetColToLine(pos.targetCol, line), pos.targetCol};
  }

  template<bool Top, class OnStatic>
  void emitBufferEdge(const NavState& base, OnStatic& onStatic) {
    if (Top ? hasLinesAboveBoundary() : hasLinesBelowBoundary()) return;
    CursorPos pos = base.getPos();
    int line = Top ? 0 : maxLineIndex();
    emitMotion(Top ? KSId::gg : KSId::G, jumpLanding(pos, line), onStatic);
  }

  template<class OnStatic>
  void exploreVerticalMovements(const NavState& base, OnStatic& onStatic) {
    emitLineStep<true>(base, onStatic);
    emitLineStep<false>(base, onStatic);
  }

  inline static bool isForwardWordTarget(VimCore::WordMotionTarget target) {
    return target == VimCore::WordMotionTarget::NextBegin ||
           target == VimCore::WordMotionTarget::NextEnd;
  }

  inline VimCore::WordBoundaryContext wordBoundaryForDirection(bool forward) const {
    auto dirBoundary = boundaryForDirection(forward);
    VimCore::WordBoundaryContext boundary;
    if (forward) {
      boundary.rightColOffset = dirBoundary.edgeOffset;
      boundary.hasLinesBelow = dirBoundary.hasLinesOutside;
    } else {
      boundary.leftColOffset = dirBoundary.edgeOffset;
      boundary.hasLinesAbove = dirBoundary.hasLinesOutside;
    }
    return boundary;
  }

  template<class OnStatic>
  void exploreWordMovements(const std::vector<Movement::WordMovementSpec>& specs,
                            const NavState& base,
                            OnStatic& onStatic) {
    CursorPos pos = base.getPos();

    for (const auto& spec : specs) {
      CursorPos endpoint = VimCore::wordMotionEndpoint(
          pos, lines_, spec.target, spec.big,
          wordBoundaryForDirection(isForwardWordTarget(spec.target)));

      if (endpoint != POSITION_OUTSIDE_BOUNDARY) {
        emitMotion(spec.ksId, endpoint, onStatic);
      }
    }
  }

  template<bool Forward, class OnStatic>
  void exploreParagraphMovements(const std::vector<Movement::ParagraphMovementSpecNoDir>& specs,
                               const NavState& base,
                               OnStatic& onStatic) {
    CursorPos pos = base.getPos();
    if (hasHiddenContextOppositeScan<Forward>(pos)) return;

    auto dirBoundary = boundaryForDirection(Forward);
    int endpointLine = VimCore::motionParagraphEndpoint(
        pos.line, lines_, Forward, dirBoundary.hasLinesOutside);

    if (endpointLine == VimCore::LINE_OUTSIDE_BOUNDARY) return;

    int endpointCol = 0;
    if constexpr (Forward) {
      int lastLine = maxLineIndex();
      if (endpointLine == lastLine &&
          !VimCore::isParagraphSeparatorLine(lines_[endpointLine])) {
        endpointCol = lines_[endpointLine].lastCol();
      }
    }

    CursorPos endpoint(endpointLine, endpointCol);
    for (const auto& spec : specs) {
      emitMotion(spec.ksId, endpoint, onStatic);
    }
  }

  template<bool Forward, class OnStatic>
  void exploreSentenceMovements(const std::vector<Movement::SentenceMovementSpecNoDir>& specs,
                              const NavState& base,
                              OnStatic& onStatic) {
    CursorPos pos = base.getPos();
    if (hasHiddenContextOppositeScan<Forward>(pos)) return;

    auto dirBoundary = boundaryForDirection(Forward);
    CursorPos endpoint = VimCore::sentenceMotionEndpoint(
        pos, lines_, Forward, dirBoundary.edgeOffset, dirBoundary.hasLinesOutside);
    if (endpoint == POSITION_OUTSIDE_BOUNDARY) return;
    if (!isValidLocalLandingPosition(endpoint)) return;
    if (endpoint.pos() == pos.pos()) return;

    for (const auto& spec : specs) {
      emitMotion(spec.ksId, endpoint, onStatic);
    }
  }

  template<bool Forward, class OnStatic>
  void exploreScrollMovements(const NavState& base, OnStatic& onStatic) {
    if (screenLines_.hasWrappedLines()) return;
    CursorPos pos = base.getPos();

    const auto& specs = Forward ? Movement::FORWARD_SCROLL_MOVEMENTS : Movement::BACKWARD_SCROLL_MOVEMENTS;
    int shift = scrollShift(Forward);
    for (const auto& spec : specs) {
      int targetLine = VimCore::scrollEndpoint(
          pos.line, maxLineIndex() + 1, shift,
          hasLinesAboveBoundary(), hasLinesBelowBoundary());

      if (targetLine != VimCore::LINE_OUTSIDE_BOUNDARY) {
        emitMotion(spec.ksId, jumpLanding(pos, targetLine), onStatic);
      }
    }
  }

  template<class OnStatic>
  void exploreScrollMovements(const NavState& base, OnStatic& onStatic) {
    exploreScrollMovements<true>(base, onStatic);
    exploreScrollMovements<false>(base, onStatic);
  }

  template<class OnStatic>
  void exploreJumpMotions(const NavState& base, OnStatic& onStatic) {
    emitBufferEdge<true>(base, onStatic);
    emitBufferEdge<false>(base, onStatic);
  }

  template<class OnFMotion>
  void exploreFMotions(const CursorPos& pos, OnFMotion& onFMotion) const {
    if (goalRange_.first.line != goalRange_.last.line) return;

    int firstCol = goalColOnLine(goalRange_.first, pos.line);
    int lastCol = goalColOnLine(goalRange_.last, pos.line);
    if (pos.col < firstCol) {
      exploreFMotionsNear<true>(pos, lastCol, onFMotion);
    } else if (pos.col > lastCol) {
      exploreFMotionsNear<false>(pos, firstCol, onFMotion);
    }
  }

  template<bool Forward, class OnFMotion>
  void exploreFMotionsNear(const CursorPos& pos, int goalCol, OnFMotion& onFMotion) const {
    constexpr char firstMotion = Forward ? 'f' : 'F';
    constexpr char repeatMotion = ';';

    auto infos = VimCore::generateFMotions<Forward>(
        pos.col, goalCol, lines_[pos.line], fMotionThreshold());

    for (const auto& [c, col, cnt] : infos) {
      auto charIt = CHAR_TO_KEYS.find(c);
      if (charIt == CHAR_TO_KEYS.end()) continue;

      KeyedSequence fMotion;
      fMotion.keys.reserve(2 + cnt);
      fMotion.append(firstMotion);
      fMotion.append(c);
      fMotion.append(repeatMotion, cnt);

      CursorPos endpoint(pos.line, col);
      if (screenLines_.supported()) endpoint.targetCol = screenLines_.cursorDisplayCol(endpoint);
      onFMotion(fMotion, endpoint);
    }
  }

  template<bool Forward, LandingType LT, CountClass C, KSId ForwardKS, KSId BackwardKS,
           class OnCounted>
  void exploreCountedSpec(const NavState& base, OnCounted& onCounted) {
    CursorPos pos = base.getPos();
    constexpr KSId motionId = Forward ? ForwardKS : BackwardKS;

    if constexpr (LT == LandingType::Paragraph) {
      if (hasHiddenContextOppositeScan<Forward>(pos)) return;
    }

    int off = bufferLineOffset_;

    Pos globalPos(pos.line + off, pos.col);
    Pos globalRangeFirst(goalRange_.first.line + off, goalRange_.first.col);
    Pos globalRangeLast(goalRange_.last.line + off, goalRange_.last.col);

    if constexpr (Forward) {
      if (!(globalPos < globalRangeFirst)) return;
    } else {
      if (!(globalPos > globalRangeLast)) return;
    }

    auto isAllowedEndpoint = [&](Pos indexedPos) {
      CursorPos localPos(indexedPos.line - off, indexedPos.col);
      if constexpr (LT == LandingType::Paragraph) {
        if (Forward && localPos.line == maxLineIndex() && boundary_.hasLinesBelow()) return false;
        if (!Forward && localPos.line == 0 && boundary_.hasLinesAbove()) return false;
      }
      return isValidLocalLandingPosition(localPos);
    };
    auto results = bufferNavIndex_.getClosestInRange<Forward>(
        LT, globalPos, globalRangeFirst, globalRangeLast, isAllowedEndpoint);
    for (const auto& r : results) {
      if (!isValidPrefixCount(r.count)) continue;

      CursorPos localPos(r.pos.line - off, r.pos.col);
      exploreCountMotion<C>(motionId, r.count, localPos, onCounted);
    }
  }

  template<bool Forward, class OnCounted>
  void exploreLineCountMotions(const NavState& base, OnCounted& onCounted) {
    exploreCountedSpec<Forward, LandingType::WordBegin, CountClass::MovementWord,
                       KSId::w, KSId::b>(base, onCounted);
    exploreCountedSpec<Forward, LandingType::WordEnd, CountClass::MovementWord,
                       KSId::e, KSId::ge>(base, onCounted);
    exploreCountedSpec<Forward, LandingType::BigWordBegin, CountClass::MovementBigWord,
                       KSId::W, KSId::B>(base, onCounted);
    exploreCountedSpec<Forward, LandingType::BigWordEnd, CountClass::MovementBigWord,
                       KSId::E, KSId::gE>(base, onCounted);
  }

  template<bool Forward, class OnCounted>
  void exploreGlobalCountMotions(const NavState& base, OnCounted& onCounted) {
    exploreCountedSpec<Forward, LandingType::Paragraph, CountClass::MovementParagraph,
                       KSId::RBrace, KSId::LBrace>(base, onCounted);
    exploreExactCountedSentenceMotions<Forward>(base, onCounted);
  }

  template<bool Forward, class OnCounted>
  void exploreCountedVerticalMotions(const NavState& base, OnCounted& onCounted) {
    CursorPos pos = base.getPos();
    int lastLine = maxLineIndex();

    constexpr int MAX_LINE_JUMP = 20;
    int linesAvailable = Forward ? (lastLine - pos.line) : pos.line;
    int maxCount = std::min(MAX_LINE_JUMP, linesAvailable);
    auto countRange = boundedPrefixRange(maxCount);
    if (!countRange) return;

    const KSId motion = Forward ? KSId::j : KSId::k;
    for (int cnt = countRange->min; cnt <= countRange->max; cnt++) {
      int newLine = Forward ? (pos.line + cnt) : (pos.line - cnt);
      int newCol = clampTargetColToLine(pos.targetCol, newLine);
      CursorPos newPos(newLine, newCol, pos.targetCol);
      if (!isValidLocalLandingPosition(newPos)) continue;
      exploreCountMotion<CountClass::MovementLine>(motion, cnt,
                                                 newPos, onCounted);
    }
  }

  template<bool Forward, class OnCounted>
  void exploreCountedHorizontalMotions(const NavState& base, OnCounted& onCounted) {
    CursorPos pos = base.getPos();
    const Line& line = lines_[pos.line];
    const int edge = Forward ? line.lastCol() : 0;
    int col = pos.col;
    for (int count = 1; count <= params_.maxPrefixCount && col != edge; ++count) {
      col = Forward ? VimChar::next(line, col) : VimChar::previous(line, col);
      CursorPos endpoint(pos.line, col);
      if (count >= params_.minPrefixCount && isValidLocalLandingPosition(endpoint)) {
        exploreCountMotion<CountClass::MovementChar>(
            Forward ? KSId::l : KSId::h, count, endpoint, onCounted);
      }
    }
  }

  template<bool Forward, class OnCounted>
  void exploreCountedMotionsForDirection(const NavState& base,
                                         bool canUseLineLocalMotions,
                                         OnCounted& onCounted) {
    if (canUseLineLocalMotions) {
      exploreLineCountMotions<Forward>(base, onCounted);
      exploreCountedHorizontalMotions<Forward>(base, onCounted);
    }
    exploreGlobalCountMotions<Forward>(base, onCounted);
    exploreCountedVerticalMotions<Forward>(base, onCounted);
    if (navContext_.screen.wrap && screenLines_.supported()) {
      for (int count = params_.minPrefixCount; count <= params_.maxPrefixCount; ++count) {
        auto endpoint = screenEndpoint(base.getPos(), Forward ? count : -count);
        if (!endpoint) break;
        exploreCountMotion<CountClass::MovementLine>(Forward ? KSId::gj : KSId::gk,
                                                    count, *endpoint, onCounted);
      }
    }
  }

  template<class OnStatic>
  void exploreClasses(const NavState& base, NavClassMask m, OnStatic& onStatic) {
    using M = NavClassMask;
    if (has(m, M::Left) || has(m, M::Right))
      exploreHorizontalMotions(base.getPos(), m, onStatic);
    if (has(m, M::Up))            exploreUpMotions(base, onStatic);
    if (has(m, M::Down))          exploreDownMotions(base, onStatic);
    if (has(m, M::ForwardCross))  exploreForwardCrossingMotions(base, onStatic);
    if (has(m, M::BackwardCross)) exploreBackwardCrossingMotions(base, onStatic);
  }

  template<class OnStatic>
  void exploreUpMotions(const NavState& base, OnStatic& onStatic) {
    emitLineStep<false>(base, onStatic);
    exploreScrollMovements<false>(base, onStatic);
    emitBufferEdge<true>(base, onStatic);
  }

  template<class OnStatic>
  void exploreDownMotions(const NavState& base, OnStatic& onStatic) {
    emitLineStep<true>(base, onStatic);
    exploreScrollMovements<true>(base, onStatic);
    emitBufferEdge<false>(base, onStatic);
  }

  template<class OnStatic>
  void exploreForwardCrossingMotions(const NavState& base, OnStatic& onStatic) {
    exploreWordMovements(Movement::FORWARD_WORD_MOVEMENTS, base, onStatic);
    exploreParagraphMovements<true>(Movement::FORWARD_PARAGRAPH_MOVEMENTS, base, onStatic);
    exploreSentenceMovements<true>(Movement::FORWARD_SENTENCE_MOVEMENTS, base, onStatic);
  }

  template<class OnStatic>
  void exploreBackwardCrossingMotions(const NavState& base, OnStatic& onStatic) {
    exploreWordMovements(Movement::BACKWARD_WORD_MOVEMENTS, base, onStatic);
    exploreParagraphMovements<false>(Movement::BACKWARD_PARAGRAPH_MOVEMENTS, base, onStatic);
    exploreSentenceMovements<false>(Movement::BACKWARD_SENTENCE_MOVEMENTS, base, onStatic);
  }
};

}  // export
