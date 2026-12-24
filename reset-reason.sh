#!/bin/bash
#
# reset-reason.sh - shows what RyzenResetReason.kext found, in plain English.
#
#   bash reset-reason.sh              why the machine last reset
#   bash reset-reason.sh history      the same for earlier boots (last 14 days)
#   bash reset-reason.sh history 30   ... for the last 30 days
#
# It only reads. No sudo needed on an admin account.

# Same table as RyzenResetReason/ResetDecode.hpp
reason() {
    case "$1" in
        0)  echo "Overheated: the thermal trip pin shut the machine off" ;;
        1)  echo "Power button held for 4 seconds (forced power-off)" ;;
        2)  echo "The shutdown pin was triggered" ;;
        4)  echo "Remote management power-off" ;;
        9)  echo "Overheated: the CPU hit its internal thermal limit" ;;
        16) echo "The hardware reset pin was triggered" ;;
        17) echo "PCI reset by software" ;;
        18) echo "Restart by software (0x04)" ;;
        19) echo "Restart by software (0x06)" ;;
        20) echo "Full power-cycle restart by software (0x0E)" ;;
        21) echo "ACPI power state change (shutdown or sleep)" ;;
        22) echo "The keyboard controller reset line was triggered" ;;
        23) echo "The CPU shut itself down (often a triple fault)" ;;
        24) echo "The firmware's failed-boot timer ran out" ;;
        25) echo "The hardware watchdog timer ran out" ;;
        26) echo "Remote management reset" ;;
        27) echo "Uncorrected hardware error (data fabric sync flood)" ;;
        29) echo "Warm reset handshake failed inside the chipset" ;;
        30) echo "Parity error" ;;
        31) echo "Sync flood triggered by software" ;;
    esac
}

# Prints one "- reason" line per known bit that is set in $1
decode() {
    local raw=$(( $1 )) bit found=0
    if [ "$raw" -eq 4294967295 ]; then
        echo "  - Cannot be read on this machine"
        return
    fi
    for (( bit = 0; bit < 32; bit++ )); do
        if (( (raw >> bit) & 1 )) && [ -n "$(reason $bit)" ]; then
            echo "  - $(reason $bit)"
            found=1
        fi
    done
    if [ $found -eq 0 ]; then
        if [ "$raw" -eq 0 ]; then
            echo "  - No reason recorded"
        else
            echo "  - No known reason"
        fi
    fi
}

show() {
    local out raw status
    out=$(ioreg -rw0 -d1 -c RyzenResetReason)
    if [ -z "$out" ]; then
        echo "RyzenResetReason is not loaded."
        echo "Check that it is enabled in config.plist and that -ryzenresetoff is not in boot-args."
        exit 1
    fi
    prop() { printf '%s\n' "$out" | sed -n "s/^[ |]*\"$1\" = \"\(.*\)\"\$/\1/p" | head -1; }

    status=$(prop "Status")
    if [ "$status" != "OK" ]; then
        echo "${status:-Unknown problem, the kext reported nothing}"
        exit 1
    fi
    raw=$(prop "Last reset raw")

    echo "Why the machine last reset or powered off:"
    decode "$raw"
    [ -n "$(prop "Last reset note")" ] && echo "  Note: $(prop "Last reset note")."
    echo
    echo "AMD watchdog: $(prop "Watchdog")"
    echo
    echo "Raw values: $raw, $(prop "Watchdog raw")"
    echo "Kext version: $(prop "Version")"
}

history() {
    local days="${1:-14}" lines
    case "$days" in ''|*[!0-9]*) echo "Days must be a number."; exit 1 ;; esac
    echo "Reading the system log, this can take a minute..."
    lines=$(log show --last "${days}d" --style compact \
                --predicate 'process == "kernel" AND eventMessage CONTAINS "RyzenResetReason: reset="' 2>/dev/null |
            sed -nE 's/^([0-9-]{10}) ([0-9]{2}:[0-9]{2}).*RyzenResetReason: reset=(0x[0-9a-fA-F]{8}).*/\1 \2 \3/p')
    if [ -z "$lines" ]; then
        echo "Nothing found. macOS may already have deleted the older entries."
        exit 1
    fi
    echo "Each entry is a boot, with the reason for the reset or power-off before it."
    printf '%s\n' "$lines" | while read -r day time raw; do
        echo
        echo "$day $time   ($raw)"
        decode "$raw"
    done
}

case "${1:-}" in
    "")      show ;;
    history) history "${2:-}" ;;
    *)       sed -n '3,9p' "$0" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac
