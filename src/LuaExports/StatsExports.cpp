#include "LuaExports/Api.h"
#include "proto/common.pb.h"

import std.compat;
import vf.Journal.Sampler;
import vf.LuaExports.Common;
import vf.Stats.SessionLog;
import vf.Stats.Summary;

using namespace std;
using namespace VF::LuaExports;

namespace {

template <class Fn>
VFByteSlice statsRequest(string& storage, const char* data, size_t len, Fn body) {
  return guarded(storage, [&]() -> ProtoResult {
    auto bytes = requestBytes(data, len);
    if (!bytes) return unexpected(bytes.error());
    return body(*bytes);
  });
}

}  // namespace

extern "C" {

VFByteSlice vf_append_session(const char* request, size_t request_len) {
  static string storage;
  return statsRequest(storage, request, request_len, [](string_view bytes) -> ProtoResult {
    const auto appended = Stats::appendSession(bytes);
    if (!appended) return unexpectedError(appended.error());
    return proto(vf::Empty{});
  });
}

VFByteSlice vf_stats_summary(const char* request, size_t request_len) {
  static string storage;
  return statsRequest(storage, request, request_len, [](string_view bytes) -> ProtoResult {
    const int64_t now = chrono::duration_cast<chrono::seconds>(
        chrono::system_clock::now().time_since_epoch()).count();
    auto summary = Stats::summarize(bytes, now);
    if (!summary) return unexpectedError(summary.error());
    return Proto{std::move(*summary)};
  });
}

VFByteSlice vf_stats_journal_coverage(const char* request, size_t request_len) {
  static string storage;
  return statsRequest(storage, request, request_len, [](string_view bytes) -> ProtoResult {
    auto coverage = Stats::journalCoverage(bytes);
    if (!coverage) return unexpectedError(coverage.error());
    return Proto{std::move(*coverage)};
  });
}

VFByteSlice vf_stats_runs(const char* request, size_t request_len) {
  static string storage;
  return statsRequest(storage, request, request_len, [](string_view bytes) -> ProtoResult {
    auto runs = Stats::listRuns(bytes);
    if (!runs) return unexpectedError(runs.error());
    return Proto{std::move(*runs)};
  });
}

VFByteSlice vf_stats_run(const char* request, size_t request_len) {
  static string storage;
  return statsRequest(storage, request, request_len, [](string_view bytes) -> ProtoResult {
    auto detail = Journal::runDetail(bytes);
    if (!detail) return unexpectedError(detail.error());
    return Proto{std::move(*detail)};
  });
}

}
