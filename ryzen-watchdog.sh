#!/bin/bash
#
# ryzen-watchdog.sh - shows what AMDRyzenWatchdog.kext found, in plain English.
#
#   bash ryzen-watchdog.sh              why the machine last reset, and the watchdog's state
#   bash ryzen-watchdog.sh install      save one line per boot, at every login
#   bash ryzen-watchdog.sh history      show the saved lines
#   bash ryzen-watchdog.sh uninstall    remove what install added
#   bash ryzen-watchdog.sh test         prove the watchdog works: RESETS THE MACHINE

LABEL="com.brkbrlz16.AMDRyzenWatchdog.history"
AGENT="$HOME/Library/LaunchAgents/$LABEL.plist"
DIR="$HOME/Library/Application Support/AMDRyzenWatchdog"
HISTORY="$DIR/history.txt"
LASTBOOT="$DIR/last-boot"

# Reads the kext's entry into $OUT. prop NAME prints one value from it.
load() { OUT=$(ioreg -rw0 -d1 -c AMDRyzenWatchdog); [ -n "$OUT" ]; }
prop() {
    printf '%s\n' "$OUT" | sed -n -e "s/^[ |]*\"$1\" = \"\(.*\)\"\$/\1/p" \
                                  -e "s/^[ |]*\"$1\" = \([0-9][0-9]*\)\$/\1/p" | head -1
}

# macOS logs a "shutdown" line for every clean shutdown and restart, so the
# line before the latest boot shows how the previous session ended.
clean_shutdown() {
    local before
    before=$(last reboot shutdown | awk 'boot && NF { print $1; exit } $1 == "reboot" { boot = 1 }')
    case "$before" in
        shutdown) echo yes ;;
        reboot)   echo no ;;
        *)        echo unknown ;;
    esac
}

# True if the watchdog did the reset: $1 is the reason, $2 what clean_shutdown said
FROZEN="because macOS was frozen (or the watchdog test was run)"
ran_out() { [ "$2" = no ] && case "$1" in *"hardware watchdog timer ran out"*) true ;; *) false ;; esac; }

# The history belongs to a user, so root would put it in the wrong place.
not_root() {
    if [ "$(id -u)" -eq 0 ]; then
        echo "Run this without sudo."
        exit 1
    fi
}

need_kext() {
    if ! load; then
        echo "AMDRyzenWatchdog is not loaded."
        echo "Check that it is enabled in config.plist, that you have rebooted, and that"
        echo "-ryzenwdoff is not in boot-args."
        exit 1
    fi
    local status
    status=$(prop "Status")
    if [ "$status" != "OK" ]; then
        echo "${status:-Unknown problem, the kext reported nothing}"
        exit 1
    fi
}

show() {
    local reason clean state
    need_kext
    reason=$(prop "Last reset")
    clean=$(clean_shutdown)
    state=$(prop "Watchdog")
    echo "Why the machine last reset or powered off:"
    printf '%s\n' "$reason" | awk '{ n = split($0, r, "; "); for (i = 1; i <= n; i++) print "  - " r[i] }'
    [ -n "$(prop "Last reset note")" ] && echo "  Note: $(prop "Last reset note")."
    if ran_out "$reason" "$clean"; then
        echo "  That happened $FROZEN."
    else
        case "$clean" in
            yes) echo "  macOS shut down cleanly before that." ;;
            no)  echo "  macOS did NOT shut down cleanly: forced off, frozen, kernel panic or power loss." ;;
            *)   echo "  Whether macOS shut down cleanly is unknown." ;;
        esac
    fi
    echo
    echo "Watchdog: $state"
    case "$state" in Off*|"Not started"*) ;; *)
        echo "  Signal every $(prop "Signal seconds") s, reset after $(prop "Timeout seconds") s without one"
        [ -n "$(prop "Signals sent")" ] &&
            echo "  Signals sent: $(prop "Signals sent"), seconds left at the last one: $(prop "Seconds left at last signal")"
    esac
    [ -n "$(prop "Watchdog note")" ] && echo "  Note: $(prop "Watchdog note")."
    [ -n "$(prop "Watchdog conflict")" ] && echo "  Address used by: $(prop "Watchdog conflict")"
    # How the BIOS left it only matters while the kext isn't using it
    case "$state" in Running*) ;; *) echo "  Hardware: $(prop "Watchdog hardware")" ;; esac
    echo
    echo "Raw values: $(prop "Last reset raw"), $(prop "Watchdog raw")"
    echo "Kext version: $(prop "Version")"
}

# Adds the current boot to the history, once.
record() {
    local boot sec when text clean
    load && [ "$(prop "Status")" = "OK" ] || return 1
    boot=$(sysctl -n kern.bootsessionuuid)
    [ -n "$boot" ] && [ "$boot" = "$(cat "$LASTBOOT" 2>/dev/null)" ] && return 0
    sec=$(sysctl -n kern.boottime | sed -n 's/^{ sec = \([0-9]*\),.*/\1/p')
    when=$(date -r "${sec:-0}" '+%Y-%m-%d %H:%M' 2>/dev/null)
    text=$(prop "Last reset")
    clean=$(clean_shutdown)
    if ran_out "$text" "$clean"; then
        text="$text $FROZEN"
    elif [ "$clean" = no ]; then
        text="$text, but macOS did NOT shut down cleanly"
    fi
    mkdir -p "$DIR"
    echo "${when:-unknown time}  $text  [$(prop "Last reset raw")]" >> "$HISTORY"
    echo "$boot" > "$LASTBOOT"
}

install() {
    local copy="$DIR/ryzen-watchdog.sh"
    not_root
    need_kext
    mkdir -p "$DIR" "$HOME/Library/LaunchAgents"
    # Through a temporary file, because $0 may be the installed copy itself.
    if ! cat "$0" > "$copy.new" || ! [ -s "$copy.new" ] || ! mv -f "$copy.new" "$copy"; then
        rm -f "$copy.new"
        echo "Could not copy the script. Nothing was changed."
        exit 1
    fi
    cat > "$AGENT" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>$LABEL</string>
	<key>ProgramArguments</key>
	<array>
		<string>/bin/bash</string>
		<string>$copy</string>
		<string>record</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
</dict>
</plist>
PLIST
    launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
    record
    # Right after a bootout, macOS sometimes needs a moment.
    if launchctl bootstrap "gui/$(id -u)" "$AGENT" 2>/dev/null ||
       { sleep 2; launchctl bootstrap "gui/$(id -u)" "$AGENT"; }; then
        echo "Installed. One line is saved per boot, at login. Nothing keeps running."
        echo "macOS may say that a background item was added; that is this."
    else
        echo "macOS did not accept the login item. The current boot was still saved."
        exit 1
    fi
}

uninstall() {
    local answer
    not_root
    launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
    rm -f "$AGENT" "$DIR/ryzen-watchdog.sh" "$LASTBOOT"
    if [ -f "$HISTORY" ]; then
        read -r -p "Delete the saved history too? [y/N] " answer
        case "$answer" in [yY]*) rm -f "$HISTORY" ;; *) echo "Kept: $HISTORY" ;; esac
    fi
    rmdir "$DIR" 2>/dev/null
    echo "Uninstalled. The kext itself is in your EFI and was not touched."
}

history() {
    if [ ! -s "$HISTORY" ]; then
        echo "No history yet. Run: bash ryzen-watchdog.sh install"
        exit 1
    fi
    echo "Each line is a boot, with the reason for the reset or power-off before it."
    echo
    cat "$HISTORY"
}

test_watchdog() {
    local answer timeout
    need_kext
    if [ "$(prop "Watchdog")" != "Running" ]; then
        echo "The watchdog is not running, so there is nothing to test."
        echo "It says: $(prop "Watchdog")"
        exit 1
    fi
    timeout=$(prop "Timeout seconds")
    echo "This stops the watchdog's signal on purpose. If it works, the machine RESETS"
    echo "within $timeout seconds, without shutting down. Save your work and close your apps first."
    read -r -p "Type RESET to continue: " answer
    if [ "$answer" != "RESET" ]; then
        echo "Cancelled, nothing was changed."
        exit 0
    fi
    sync
    sudo sysctl debug.amdryzenwatchdog_test=1 >/dev/null
    load
    if [[ "$(prop "Watchdog")" == "Test running"* ]]; then
        echo "Signal stopped. The reset should come within $timeout seconds."
        echo "If nothing happens after that, the watchdog doesn't work here: restart normally."
    else
        echo "Could not start the test, nothing was changed."
        exit 1
    fi
}

case "${1:-}" in
    "")        show ;;
    install)   install ;;
    uninstall) uninstall ;;
    history)   history ;;
    test)      test_watchdog ;;
    record)    record ;;
    *)         sed -n '3,9p' "$0" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac
