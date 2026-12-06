#!/usr/bin/env bash
# Runs a build command and keeps its output in $RUNNER_TEMP/build.log. When the
# build fails, the first compiler/linker errors are put into one annotation, so
# they can be read on the run's summary page without opening the whole log.
set -o pipefail
log="${RUNNER_TEMP:-/tmp}/build.log"
"$@" 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
if [ "$status" -ne 0 ]; then
  errors=$(grep -E 'error( [A-Z]+[0-9]+)?:|undefined reference|Undefined symbols|CMake Error|ld: ' "$log" \
    | sed -E -e 's# \[[^]]*\.vcxproj\]$##' \
             -e 's#[A-Za-z]:[\\/]a[\\/][^\\/]+[\\/][^\\/]+[\\/]##g' \
             -e 's#/(home|Users)/runner/work/[^/]+/[^/]+/##g' \
    | awk '!seen[$0]++' | head -n 70)
  [ -z "$errors" ] && errors=$(tail -n 40 "$log")
  msg=$(printf '%s\n' "$errors" | tr -d '\r' | sed -e 's/%/%25/g' | awk 'BEGIN { ORS = "%0A" } { print }')
  echo "::error title=Build failed::${msg}"
fi
exit "$status"
