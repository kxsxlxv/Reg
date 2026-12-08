#!/usr/bin/env bash
# Independent Linux filesystem/string probes only; does not build or run Reg.
set -euo pipefail
if [[ "$(uname -s)" != Linux ]]; then
    printf '%s\n' 'These probes require Linux.' >&2
    exit 2
fi
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
doc="$root/docs/pre-release-hardening"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
compiler="${CXX:-c++}"
flags=(-std=c++17 -O2 -DNDEBUG -Wall -Wextra -Werror -pedantic -pthread
       -I "$root/src" -I "$root/tests")
probes=(
    stream_probe
    local_text_file_probe
    url_redaction_probe
    profile_name_collision_probe
    temp_dir_probe
    profile_file_probe
    staged_file_probe
)
for probe in "${probes[@]}"; do
    printf '\n== %s ==\n' "$probe"
    "$compiler" "${flags[@]}" "$doc/$probe.cpp" -o "$work/$probe"
    if [[ "$probe" == url_redaction_probe ]]; then
        "$work/$probe"
    else
        mkdir -- "$work/$probe.data"
        "$work/$probe" "$work/$probe.data"
    fi
done
printf '\n== api_shape_probe (compile only) ==\n'
"$compiler" "${flags[@]}" -fsyntax-only "$doc/api_shape_probe.cpp"
printf '\n%s\n' 'PASS: seven independent probes and one compile-only check'
