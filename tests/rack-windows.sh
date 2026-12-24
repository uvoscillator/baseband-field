#!/bin/bash
# Opens every patch in a real Rack without a window (Git Bash on Windows): bash tests/rack-windows.sh <Rack folder>
# Rack runs its engine by itself when there is no sound card, so the modules are really working.
RACK="$1"; HERE="$(cd "$(dirname "$0")/.." && pwd)"
USERDIR="$(mktemp -d)/Rack тест"
mkdir -p "$USERDIR/plugins-win-x64"
cp "$HERE"/dist/*.vcvplugin "$USERDIR/plugins-win-x64/"
bad=0
for p in "$HERE"/patches/*.vcv; do
	rm -f "$USERDIR/log.txt"
	(sleep 12; echo) | (cd "$RACK" && timeout 90 ./Rack.exe -h -u "$(cygpath -w "$USERDIR")" "$(cygpath -w "$p")") >/dev/null 2>&1
	rc=$?
	log="$USERDIR/log.txt"
	if [ $rc = 0 ] && grep -q "Loaded plugin BasebandField" "$log" && grep -q "Destroying logger" "$log" && ! grep -qiE "fatal|could not (find|load)|failed to load" "$log"; then
		echo "ok    $(basename "$p")"
	else
		echo "FAIL  $(basename "$p") (exit code $rc)"; cat "$log"; bad=1
	fi
done
echo; echo "Last log:"; cat "$log"
exit $bad
