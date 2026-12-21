#!/system/bin/sh
# santafe_tpu_usage.sh — proof-of-NPU validator for G6 bundles
#
# Reads /sys/.../tpu_usage per-UID per-DVFS-frequency time counters,
# runs the given inference command (or watches live), and prints the
# delta. A nonzero delta at NPU-tier DVFS buckets (>= 1 GHz) proves
# inference executed on the santafe TPU for the chosen UID.
#
# Usage:
#   santafe_tpu_usage.sh <cmd...>              # measure a Termux-native cmd
#   santafe_tpu_usage.sh --uid <N> <cmd...>    # measure for a different UID
#   santafe_tpu_usage.sh --uid <N> --watch     # live watcher for that UID
#   santafe_tpu_usage.sh --any-uid --watch     # watch any UID that moves
#   santafe_tpu_usage.sh --watch               # watch invoking UID
#   santafe_tpu_usage.sh --raw                 # single raw dump
#   santafe_tpu_usage.sh --uid-for <pkg>       # resolve pkg name to UID

set -u

P=/sys/devices/platform/sswrp_tpu@36000000/36558000.santafe
USAGE_FILE=$P/tpu_usage
FW=$(cat $P/firmware_version 2>/dev/null || echo "unknown")
TARGET_UID=$(id -u)
ANY_UID=0

while [ $# -gt 0 ]; do
  case "$1" in
    --uid) TARGET_UID="$2"; shift 2 ;;
    --any-uid) ANY_UID=1; shift ;;
    --uid-for)
      pkg="$2"
      pm list packages -U 2>/dev/null | awk -v p="$pkg" '$0 ~ p { split($0, a, "uid:"); print a[2] }'
      exit 0
      ;;
    *) break ;;
  esac
done

read_my_row() {
    awk -v u="$TARGET_UID" '$1 == u":" { for (i=2; i<=NF; i++) printf "%s ", $i; printf "\n" }' "$USAGE_FILE" 2>/dev/null
}

read_all_rows() {
    awk 'NR>1 { print }' "$USAGE_FILE" 2>/dev/null
}

read_header() {
    awk 'NR==1 { for (i=2; i<=NF; i++) printf "%s ", $i }' "$USAGE_FILE" 2>/dev/null
}

print_header() {
    printf "santafe_tpu_usage validator (G6)\n"
    printf "firmware: %s\n" "$FW"
    if [ "$ANY_UID" -eq 1 ]; then
        printf "mode: watch all UIDs\n\n"
    else
        pkg=$(pm list packages -U 2>/dev/null | awk -v u=":$TARGET_UID$" '$0 ~ u { split($0,a,"package:"); split(a[2],b," "); print b[1] }' | head -1)
        [ -z "$pkg" ] && pkg="(unmapped — may not exist on this device)"
        printf "UID: %s  package: %s\n\n" "$TARGET_UID" "$pkg"
    fi
}

print_diff() {
    before="$1"; after="$2"; freqs="$3"
    [ -z "$before" ] && before=$(echo "$freqs" | awk '{for(i=1;i<=NF;i++) printf "0 "; printf "\n"}')
    [ -z "$after" ]  && after="$before"
    nf=$(echo "$freqs" | awk '{print NF}')
    printf "%-14s %18s %18s %18s\n" "freq (kHz)" "before" "after" "delta"
    total_delta=0
    i=1
    while [ $i -le "$nf" ]; do
        f=$(echo "$freqs"  | awk -v i=$i '{print $i}')
        b=$(echo "$before" | awk -v i=$i '{print $i}')
        a=$(echo "$after"  | awk -v i=$i '{print $i}')
        : "${b:=0}"; : "${a:=0}"
        d=$((a - b))
        total_delta=$((total_delta + d))
        if [ "$d" -ne 0 ]; then
            printf "%-14s %18s %18s %18s  <-- active\n" "$f" "$b" "$a" "+$d"
        fi
        i=$((i+1))
    done
    printf "\nTOTAL delta: %s units\n" "$total_delta"
    if [ "$total_delta" -gt 0 ]; then
        printf "VERDICT: NPU execution CONFIRMED for UID %s\n" "$TARGET_UID"
        return 0
    else
        printf "VERDICT: NO NPU execution detected for UID %s (likely CPU fallback)\n" "$TARGET_UID"
        return 1
    fi
}

case "${1:-}" in
  --raw)
    cat "$USAGE_FILE"
    ;;
  --watch)
    print_header
    freqs=$(read_header)
    if [ "$ANY_UID" -eq 1 ]; then
        printf "watching all UIDs (Ctrl-C to stop)...\n"
        prev=$(read_all_rows)
        while :; do
            sleep 1
            cur=$(read_all_rows)
            if [ "$cur" != "$prev" ]; then
                printf "\n[%s] any-UID change detected:\n" "$(date '+%H:%M:%S')"
                # diff line-by-line for whichever UID moved
                echo "$cur" | while IFS= read -r cur_line; do
                    [ -z "$cur_line" ] && continue
                    uid=${cur_line%%:*}
                    prev_line=$(echo "$prev" | grep "^${uid}:" || echo "")
                    if [ "$cur_line" != "$prev_line" ]; then
                        printf "  UID %s moved\n" "$uid"
                        printf "    before: %s\n" "${prev_line#*: }"
                        printf "    after:  %s\n" "${cur_line#*: }"
                    fi
                done
                prev="$cur"
            fi
        done
    else
        printf "watching UID %s (Ctrl-C to stop)...\n" "$TARGET_UID"
        prev=$(read_my_row)
        while :; do
            sleep 1
            cur=$(read_my_row)
            if [ "$cur" != "$prev" ]; then
                printf "\n[%s] change detected:\n" "$(date '+%H:%M:%S')"
                print_diff "$prev" "$cur" "$freqs"
                prev="$cur"
            fi
        done
    fi
    ;;
  "")
    print_header
    echo "usage:"
    echo "  $0 <inference-cmd...>              # measure your own cmd"
    echo "  $0 --uid <N> <inference-cmd...>    # measure a specific UID"
    echo "  $0 [--uid N | --any-uid] --watch   # live watch"
    echo "  $0 --raw                           # dump the raw sysfs file"
    echo "  $0 --uid-for <pkg-pattern>         # resolve a pkg name to UID"
    exit 2
    ;;
  *)
    print_header
    freqs=$(read_header)
    before=$(read_my_row)
    printf "running: %s\n\n" "$*"
    "$@"
    rc=$?
    printf "\ncommand exit: %s\n\n" "$rc"
    after=$(read_my_row)
    print_diff "$before" "$after" "$freqs"
    ;;
esac
