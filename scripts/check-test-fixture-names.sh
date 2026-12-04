#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

# A fixture sharing a production type's name can violate the one-definition rule.
rg --no-heading -n -g '*.cpp' -g '*.cppm' -g '*.h' \
  '^\s*(export\s+)?(struct|class)\s+\w+' src tests |
  gawk '
    match($0, /^([^:]+:[0-9]+):\s*(export\s+)?(struct|class)\s+(\w+)/, m) {
      if (m[1] ~ /^src\//) production[m[4]] = m[1]
      else if ($0 ~ /:\s*public\s+(::)?testing::Test(WithParam)?([[:space:]{<]|$)/)
        fixture[m[4]] = m[1]
    }
    END {
      for (name in fixture) {
        if (name in production) {
          print name ": " fixture[name] " conflicts with " production[name]
          failed = 1
        }
      }
      if (failed) exit 1
    }'
