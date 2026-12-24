#!/bin/bash
# Bridge between the SINK module (VCV Rack) and an FL2000 adapter. Double-click, enter the password, keep the window open.
# macOS needs the password to detach the built-in USB drive of the adapter. It is not saved anywhere.
# To stop: Ctrl+C.

CHANNEL=g        # r, g or b (g and b only with the patched fl2k_file from build_fl2k.sh)
FS=10000000      # SINK sends exactly 10 MHz, do not change
PORT=45200
FL2K=""          # path to fl2k_file; empty = find it automatically

cd "$(dirname "$0")" || exit 1
fail() { echo; echo "ERROR: $1"; read -r -p "Press Enter to close "; exit 1; }
if [ -z "$FL2K" ]; then
	for P in ../fl2k/osmo-fl2k/build/src/fl2k_file "$HOME/Desktop/RADIO/fl2k/osmo-fl2k/build/src/fl2k_file" /opt/homebrew/bin/fl2k_file /usr/local/bin/fl2k_file; do
		[ -x "$P" ] && { FL2K="$(cd "$(dirname "$P")" && pwd)/fl2k_file"; break; }
	done
fi
[ -x "$FL2K" ] || fail "fl2k_file not found. Write its path into the FL2K= line of this file"
if grep -q "channel r|g|b" "$FL2K"; then CH="-c $CHANNEL"
else
	CH=""
	[ "$CHANNEL" = r ] || echo "This fl2k_file cannot choose a channel: the signal will be on R"
fi
echo "fl2k_file: $FL2K $CH"
sudo -v || fail "the adapter cannot be opened without the password"

sudo /bin/bash -c '
FL2K="$1"; CH="$2"; FS="$3"; PORT="$4"
trap "echo; echo Bridge closed; exit 0" INT TERM
echo "Waiting for SINK: choose FL2000 and press Transmit"
while true; do
	# check whether the port is open without connecting to it
	if netstat -an -p tcp 2>/dev/null | grep -q "127\.0\.0\.1[.:]$PORT .*LISTEN"; then
		echo "$(date +%H:%M:%S)  on air"
		nc -d 127.0.0.1 "$PORT" | "$FL2K" -d 0 -r 0 -s "$FS" $CH -
		echo "$(date +%H:%M:%S)  stopped"
	fi
	sleep 1
done' bridge "$FL2K" "$CH" "$FS" "$PORT"
