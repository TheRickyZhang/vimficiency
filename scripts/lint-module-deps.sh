#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

# mawk lacks 3-arg match(); without rg the extractor is silently empty.
command -v rg >/dev/null
command -v gawk >/dev/null

is_allowed_edge() {
  case "$1" in
    *"->Versions") return 0 ;;
    "Explore->Types"|"Explore->Keyboard"|"Explore->Effort"|"Explore->Boundary"|"Explore->VimCore"|"Explore->Interpreter"|"Explore->Optimizer") return 0 ;;
    "LuaExports->Types"|"LuaExports->Keyboard"|"LuaExports->Boundary"|"LuaExports->Interpreter"|"LuaExports->VimCore"|"LuaExports->Optimizer"|"LuaExports->Explore"|"LuaExports->Utils") return 0 ;;
    "LuaExports->Stats"|"LuaExports->Journal") [[ "$2" == src/LuaExports/StatsExports.cpp:* ]]; return ;;
    "LuaExports->Session") [[ "$3" == vf.Session.ResultView ]]; return ;;
    "Wasm->Types"|"Wasm->Keyboard"|"Wasm->Effort"|"Wasm->Boundary"|"Wasm->Utils") return 0 ;;
    "Wasm->Optimizer") [[ "$3" == vf.Optimizer.DiffPlanner.* ]]; return ;;
    "Journal->Types"|"Journal->Keyboard"|"Journal->Effort"|"Journal->Optimizer"|"Journal->Utils"|"Journal->Storage") return 0 ;;
    "Journal->LuaExports") [[ "$3" == vf.LuaExports.Common || "$3" == vf.LuaExports.Logic ]]; return ;;
    "Journal->Stats") [[ "$3" == vf.Stats.Rollup || "$3" == vf.Stats.Run || "$3" == vf.Stats.Commands ]]; return ;;
    "Stats->Interpreter")
      [[ "$3" == vf.Interpreter.SequenceParser || "$3" == vf.Interpreter.SequenceDisplay ||
         ( "$2" == src/Stats/Commands.cpp:* && "$3" == vf.Interpreter.ParserChar ) ]]
      return ;;
    "Stats->Types"|"Stats->Storage") return 0 ;;
    "CLI->Types"|"CLI->Boundary"|"CLI->Keyboard"|"CLI->Optimizer"|"CLI->Session"|"CLI->Utils") return 0 ;;
    "CompositionOptimizer->DiffPlanner"|"CompositionOptimizer->TransformOptimizer"|"CompositionOptimizer->NavOptimizer") return 0 ;;
    "Optimizer->Types"|"Optimizer->Utils"|"Optimizer->Keyboard"|"Optimizer->VimCore"|"Optimizer->Boundary"|"Optimizer->Interpreter"|"Optimizer->Effort") return 0 ;;
    "Effort->Keyboard") return 0 ;;
    "Interpreter->Types"|"Interpreter->VimCore"|"Interpreter->Keyboard"|"Interpreter->Utils") return 0 ;;
    "Session->Types"|"Session->Utils"|"Session->Interpreter") return 0 ;;
    "VimCore->Types"|"VimCore->Utils"|"VimCore->Boundary") return 0 ;;
    "Types->VimCore") [[ "$2" == src/Types/Lines.cppm:* && "$3" == vf.VimCore.Upstream.VimChar ]]; return ;;
    "Keyboard->Types"|"Keyboard->Utils") return 0 ;;
    "Boundary->Types"|"Boundary->Utils") return 0 ;;
    "Utils->Types") return 0 ;;
    *) return 1 ;;
  esac
}

declare -A seen_counts=()
declare -A bad_counts=()
declare -A bad_details=()

edges=$(
  rg -n -e '^\s*#\s*include\s*("[^"]+"|<proto/[^>]+>)' -e '^\s*(export\s+)?import\s+vf\.' src | gawk '
    function report(path, line, target, parts) {
      split(path, fparts, "/");
      src = fparts[2];
      sub(/\.cppm?$/, "", src);
      if (src == "lua_exports") src = "LuaExports";
      if (src == "main") src = "CLI";
      dst = parts[1];
      if (src == "Optimizer" && dst == "Optimizer" &&
          fparts[3] ~ /^(NavOptimizer|TransformOptimizer|CompositionOptimizer|DiffPlanner)$/ &&
          parts[2] ~ /^(NavOptimizer|TransformOptimizer|CompositionOptimizer|DiffPlanner)$/) {
        src = fparts[3];
        dst = parts[2];
      }
      printf "%s\t%s\t%s:%s\t%s\n", src, dst, path, line, target;
    }
    match($0, /^([^:]+):([0-9]+):\s*#\s*include\s*["<]([^">]+)[">]/, m) {
      if (split(m[3], parts, "/") > 1 &&
          (parts[1] != "proto" || (m[1] ~ /\.cppm$/ && m[3] ~ /\.pb\.h$/)))
        report(m[1], m[2], m[3], parts);
      next;
    }
    match($0, /^([^:]+):([0-9]+):\s*(export\s+)?import\s+vf\.([A-Za-z0-9_.]+);/, m) {
      split(m[4], parts, ".");
      report(m[1], m[2], "vf." m[4], parts);
    }
  '
)

while IFS=$'\t' read -r src_mod dst_mod location include_path; do
  if [[ "$src_mod" == "$dst_mod" ]]; then
    continue
  fi

  edge="${src_mod}->${dst_mod}"
  seen_counts["$edge"]=$(( ${seen_counts["$edge"]:-0} + 1 ))

  if ! is_allowed_edge "$edge" "$location" "$include_path"; then
    bad_counts["$edge"]=$(( ${bad_counts["$edge"]:-0} + 1 ))
    bad_details["$edge"]+=$'\n'"  - ${location} -> ${include_path}"
  fi
done <<< "$edges"

echo "Observed cross-module edges:"
if [[ ${#seen_counts[@]} -eq 0 ]]; then
  echo "  (none)"
else
  {
    for edge in "${!seen_counts[@]}"; do
      printf "%5d %s\n" "${seen_counts[$edge]}" "$edge"
    done
  } | sort -k2,2
fi

if [[ ${#bad_counts[@]} -gt 0 ]]; then
  echo
  echo "Disallowed module dependencies found:"
  {
    for edge in "${!bad_counts[@]}"; do
      printf "%5d %s\n" "${bad_counts[$edge]}" "$edge"
      printf "%s\n" "${bad_details[$edge]}"
    done
  } | sort -k2,2
  exit 1
fi

echo
echo "Module dependency lint passed."
