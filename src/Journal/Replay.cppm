export module vf.Journal.Replay;

import std.compat;
import vf.Types.Lines;
import vf.Types.NavContext;
import vf.Optimizer.Analyze;

namespace Journal {

struct BufferText {
  UntouchedRows untouched;
  int minHeight = std::numeric_limits<int>::max();
  std::shared_ptr<Lines> lines;
  int version = 0;
  bool discontinuous = false;
  std::string filetype;
};

}  // namespace Journal

export namespace Journal {

enum class EventKind : uint8_t {
  Start,   // a journal header: nothing before it carries over
  Resync,
  Atom,
  TickEnd,  // the events since the last boundary are a whole tick; carries nothing else
};

enum class Decision : uint8_t { Record, Skip, Abort };

// A journal record that says where a window stands, with its buffer's text at
// that point. Rows and columns are 0-indexed.
struct Event {
  UntouchedRows untouched;
  int minHeight = std::numeric_limits<int>::max();
  EventKind kind = EventKind::Start;
  int64_t ms = 0;
  int tick = 0;

  // Start only.
  int64_t wallEpoch = 0;

  int buf = 0;
  int win = 0;
  // Null when the journal holds no text for `buf`.
  SharedLines lines;
  // Differs between two events of a journal exactly when `lines` may.
  int textVersion = 0;
  // A snapshot replaced text the deltas did not lead to, so what changed it
  // is unknown.
  bool discontinuous = false;
  // As of `buf`'s last snapshot.
  std::string filetype;
  int row = 0;
  int col = 0;
  int windowHeight = 0;
  int scrollAmount = 0;
  IndentOptions indent;
  ScreenLayout screen;
  int screenCheckedRadius = 0;
  std::optional<int> curswant;
  // Only then is the state one a command can start from.
  bool normalMode = false;

  // Atom only.
  int atomIndex = 0;  // among the journal's atom records
  std::vector<int> visitedRows;
  std::string keys;
  // CmdAtom's `type`; empty in journals older than it.
  std::string atomKind;
  std::string typed;
  std::vector<uint32_t> foldOffsets;
  // Of `typed`, the keys read in Insert mode; unknown in journals older than it.
  std::string typedInsert;
  bool typedInsertKnown = false;
  Decision decision = Decision::Record;
  bool lossy = false;
};

// Rebuilds buffer text from a journal's snapshots and deltas and yields its
// other records in order. `bytes` must outlive the replay.
class Replay {
public:
  inline explicit Replay(std::string_view bytes) : rest(bytes) {}

  // False at EOF or the first unreadable record, which stays in remainingBytes().
  bool next(Event& out);
  inline size_t remainingBytes() const { return rest.size(); }

private:
  std::string_view rest;
  bool started = false;
  std::unordered_map<int, BufferText> buffers;
  int versions = 0;
  int atoms = 0;
};

}  // namespace Journal
