module;
#include "BuildConfig.h"

export module vf.Versions;

import std.compat;

export {

// Bump when a journal record changes meaning, so readers stop at older files.
inline constexpr int JOURNAL_FORMAT = 3;
// Bump when what a `.samples` file holds changes, so older files are rescored.
inline constexpr int SAMPLES_FORMAT = 9;
// Bump when rollup totals change meaning.
inline constexpr int ROLLUP_FORMAT = 2;
// Bump when a session log record changes meaning; a newer log is an error.
inline constexpr int SESSION_LOG_FORMAT = 2;
// Bump the revision when scoring changes. Bit 30 separates legacy-profile history.
inline constexpr int SCORING_VERSION = 13 | (VIMF_LEGACY_VIM << 30);

// Recorded signatures of what each version above guards.
inline constexpr std::string_view JOURNAL_SCHEMA = "961fed64b949312f";
inline constexpr std::string_view SAMPLES_SCHEMA = "4d711bee4bea1612";
inline constexpr std::string_view ROLLUP_SCHEMA = "682df1809976163a";
inline constexpr std::string_view SESSION_LOG_SCHEMA = "638a58dfe28d1f8b";
inline constexpr std::string_view SCORING_SIGNATURE =
    VIMF_LEGACY_VIM ? "29d0d89d5d6acdf4" : "839cd8c27af6fef4";

}  // export
