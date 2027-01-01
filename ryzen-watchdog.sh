#!/bin/bash
#
# ryzen-watchdog.sh - shows why this machine last reset, and what crashed, in plain English.
#
#   bash ryzen-watchdog.sh              why the machine last reset, and the watchdog's state
#   bash ryzen-watchdog.sh crash        show the newest crash report, even an old one
#   bash ryzen-watchdog.sh install      save one line per boot, at every login
#   bash ryzen-watchdog.sh history      show the saved lines
#   bash ryzen-watchdog.sh uninstall    remove what install added
#   bash ryzen-watchdog.sh test         prove the watchdog works: RESETS THE MACHINE

VERSION="0.2.3"
LABEL="com.brkbrlz16.AMDRyzenWatchdog.history"
AGENT="$HOME/Library/LaunchAgents/$LABEL.plist"
DIR="$HOME/Library/Application Support/AMDRyzenWatchdog"
HISTORY="$DIR/history.txt"
LASTBOOT="$DIR/last-boot"
REPORTS="/Library/Logs/DiagnosticReports"
COPY="$REPORTS/.contents.panic"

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

# ---------------------------------------------------------------------------
# Crash reports (kernel panics), written by macOS itself
# ---------------------------------------------------------------------------

boot_time() { sysctl -n kern.boottime | sed -n 's/^{ sec = \([0-9]*\),.*/\1/p'; }

# When macOS wrote report $1. The file's own date can't be used: macOS changes it
# later. The name has the right time, or else the first line of the report. Only
# the hidden copy has neither, and macOS leaves its date alone.
report_time() {
    local stamp
    stamp=$(printf '%s\n' "${1##*/}" |
        sed -n 's/.*\([0-9]\{4\}-[0-9][0-9]-[0-9][0-9]-[0-9]\{6\}\).*/\1/p')
    [ -n "$stamp" ] || stamp=$(head -1 "$1" 2>/dev/null | LC_ALL=C sed -n \
        's/.*"timestamp" *: *"\([0-9-]\{10\}\) \([0-9][0-9]\):\([0-9][0-9]\):\([0-9][0-9]\).*/\1-\2\3\4/p')
    if [ -n "$stamp" ]; then
        date -j -f '%Y-%m-%d-%H%M%S' "$stamp" +%s 2>/dev/null
    elif [ "$1" = "$COPY" ]; then
        stat -f %m "$1" 2>/dev/null
    fi
}

# "time path" of the newest crash report. macOS moves the ones it has sent to
# Apple to Retired, and deletes reports after a while, but keeps a hidden copy of
# the last one. The copy is only used when the normal report is gone.
newest_report() {
    local file time best=0 path=""
    for file in "$REPORTS"/*.panic "$REPORTS"/Retired/*.panic; do
        [ -f "$file" ] || continue
        time=$(report_time "$file")
        [ "${time:-0}" -gt "$best" ] && best=$time path=$file
    done
    if [ -s "$COPY" ]; then
        time=$(report_time "$COPY")
        [ "${time:-0}" -gt $((best + 300)) ] && best=$time path=$COPY
    fi
    [ -n "$path" ] && printf '%s %s\n' "$best" "$path"
}

# The same, but only if it is about the last restart. macOS can't write a report
# before the machine has started again, so an older one is about an earlier crash.
last_report() {
    local newest boot
    newest=$(newest_report)
    boot=$(boot_time)
    [ -n "$newest" ] && [ -n "$boot" ] && [ "${newest%% *}" -ge $((boot - 30)) ] &&
        printf '%s\n' "$newest"
}

# The panic text, from "panic(cpu" on, one line per line. In the file it is
# usually one long line with \n in it.
panic_text() {
    LC_ALL=C awk '
        !on { at = index($0, "panic(cpu"); if (!at) next; on = 1; $0 = substr($0, at) }
        { gsub(/\\n/, "\n"); gsub(/\\t/, "\t"); gsub(/\\"/, "\""); gsub(/\\\//, "/"); print }
    ' "$1" 2>/dev/null
}

# "name version" of every kext in the crash, without the ones they depend on
crash_kexts() {
    LC_ALL=C awk '
        /Kernel Extensions in backtrace:/ { on = 1; next }
        !on || /dependency/ { next }
        /^[ \t]*[A-Za-z0-9._-]+\([^)]*\)\[/ {
            sub(/^[ \t]*/, ""); sub(/\)\[.*/, ""); sub(/\(/, " ")
            if (!seen[$0]++) print
            next
        }
        { exit }'
}

is_hardware() { case "$1" in *"): Machine Check at "*|*"Machine-check capabilities:"*) true ;; *) false ;; esac; }

# $1 is "time path"
describe_crash() {
    local file="${1#* }" text message task kexts own
    text=$(panic_text "$file")
    echo "  Saved: $(date -r "${1%% *}" '+%Y-%m-%d %H:%M')"
    if [ -z "$text" ]; then
        echo "  This script could not read it. Open it yourself:"
        echo "  $file"
        return
    fi
    message=$(printf '%s\n' "$text" | LC_ALL=C sed -n -e '1s/^panic(cpu [^)]*): *//' -e '1s/, registers: *$//' -e 1p | cut -c 1-300)
    task=$(printf '%s\n' "$text" | LC_ALL=C sed -n 's/^Panicked task .* pid [0-9]*: *//p' | head -1)
    echo "  What macOS said: $message"
    if is_hardware "$text"; then
        echo "  In plain words: this looks like a HARDWARE FAULT. The processor itself reported an"
        echo "  error. Common causes are an unstable undervolt or overclock, bad memory, or heat."
    else
        case "$message" in
            *"watchdog timeout"*"WindowServer"*)
                echo "  In plain words: the screen froze (WindowServer, the part of macOS that draws it, stopped"
                echo "  answering), so macOS restarted the machine. The graphics driver is the usual suspect." ;;
            *"watchdog timeout"*)
                echo "  In plain words: a part of macOS stopped answering, so macOS restarted the machine." ;;
            *"Kernel trap at"*)
                echo "  In plain words: a driver or macOS itself did something invalid, so macOS stopped." ;;
        esac
    fi
    [ -n "$task" ] && echo "  Running at that moment: $task"
    kexts=$(printf '%s\n' "$text" | crash_kexts)
    own=$(printf '%s\n' "$kexts" | grep -v '^com\.apple\.')
    if [ -n "$own" ]; then
        echo "  Added kexts involved:"
        printf '%s\n' "$own" | sed 's/^/    - /'
    fi
    if [ -n "$kexts" ] && [ "$kexts" != "$own" ]; then
        echo "  Apple kexts involved:"
        printf '%s\n' "$kexts" | grep '^com\.apple\.' | sed 's/^/    - /'
    fi
    if [ -n "$kexts" ]; then
        echo "  A kext on this list was part of the crash, but isn't always the cause of it."
    else
        echo "  The report names no kexts."
    fi
    echo "  Full report: $file"
    [ "$file" = "$COPY" ] && echo "  (a hidden copy that macOS keeps; the normal report is gone)"
    return 0
}

crash() {
    local file
    file=$(newest_report)
    if [ -n "$file" ]; then
        echo "Newest crash report on this machine:"
        describe_crash "$file"
    elif [ -d "$REPORTS" ] && ! [ -r "$REPORTS" ]; then
        echo "Crash reports can only be read from an administrator account."
    else
        echo "There are no crash reports on this machine."
    fi
}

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
    local reason clean state report
    need_kext
    reason=$(prop "Last reset")
    clean=$(clean_shutdown)
    state=$(prop "Watchdog")
    echo "Why the machine last reset or powered off:"
    printf '%s\n' "$reason" | awk '{ n = split($0, r, "; "); for (i = 1; i <= n; i++) print "  - " r[i] }'
    [ -n "$(prop "Last reset note")" ] && echo "  Note: $(prop "Last reset note")."
    report=$(last_report)
    if ran_out "$reason" "$clean"; then
        echo "  That happened $FROZEN."
    elif [ -n "$report" ]; then
        if [ "$clean" = yes ]; then
            echo "  macOS crashed (kernel panic) while it was shutting down."
        else
            echo "  macOS crashed (kernel panic)."
        fi
    else
        case "$clean" in
            yes) echo "  macOS shut down cleanly before that." ;;
            no)  echo "  macOS did NOT shut down cleanly: forced off, frozen, kernel panic or power loss." ;;
            *)   echo "  Whether macOS shut down cleanly is unknown." ;;
        esac
    fi
    echo
    if [ -n "$report" ]; then
        echo "Crash report:"
        describe_crash "$report"
        echo
    elif [ -d "$REPORTS" ] && ! [ -r "$REPORTS" ]; then
        echo "Crash report: can only be read from an administrator account."
        echo
    elif ran_out "$reason" "$clean"; then
        echo "Crash report: none. macOS was too stuck to save one, which is normal after a"
        echo "watchdog reset."
        echo
    elif [ "$clean" = no ]; then
        echo "Crash report: none found. If you only just logged in, try again in a minute."
        echo
    fi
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
    echo "Kext version: $(prop "Version"), script version: $VERSION"
}

# Adds the current boot to the history, once. "record wait" is what runs at
# login: macOS may still be writing the crash report then, so after a bad
# shutdown it gives macOS up to a minute.
record() {
    local boot sec when text clean report tries=0
    load && [ "$(prop "Status")" = "OK" ] || return 1
    boot=$(sysctl -n kern.bootsessionuuid)
    [ -n "$boot" ] && [ "$boot" = "$(cat "$LASTBOOT" 2>/dev/null)" ] && return 0
    sec=$(boot_time)
    when=$(date -r "${sec:-0}" '+%Y-%m-%d %H:%M' 2>/dev/null)
    text=$(prop "Last reset")
    clean=$(clean_shutdown)
    report=$(last_report)
    while [ "${1:-}" = wait ] && [ "$clean" = no ] && [ -z "$report" ] && [ $tries -lt 12 ]; do
        sleep 5
        tries=$((tries + 1))
        report=$(last_report)
    done
    if ran_out "$text" "$clean"; then
        text="$text $FROZEN"
    elif [ -n "$report" ]; then
        text="$text, macOS crashed"
    elif [ "$clean" = no ]; then
        text="$text, but macOS did NOT shut down cleanly"
    fi
    if [ -n "$report" ]; then
        text="$text, crash report saved"
        is_hardware "$(panic_text "${report#* }")" && text="$text (looks like a hardware fault)"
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
		<string>wait</string>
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
    crash)     crash ;;
    install)   install ;;
    uninstall) uninstall ;;
    history)   history ;;
    test)      test_watchdog ;;
    record)    record "${2:-}" ;;
    *)         sed -n '3,10p' "$0" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac
