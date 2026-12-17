#!/usr/bin/env bash
# Ubuntu host + USB ADB, with optional independent Linux SSH capture.
# Recorders run ON each device after USB/SSH is disconnected.
# No device reboot, flight/payload command, log clearing or network changes.
set -euo pipefail
umask 077

# Independent, read-only Linux capture. Called before any Android/ADB checks.
run_ssh_capture() (
    set -euo pipefail
    umask 077
    local action=${1:-} role=${2:-} target=${3:-}
    local duration=${ROUKE_CAPTURE_SECONDS:-1200} port=${ROUKE_SSH_PORT:-}
    [[ $# == 3 && $role =~ ^(osdk|psdk)$ ]] || {
        echo 'Usage: ssh-start|ssh-status|ssh-finish osdk|psdk user@host-or-alias' >&2; exit 2;
    }
    [[ $action =~ ^ssh-(start|status|finish)$ ]] || exit 2
    [[ $target =~ ^([A-Za-z0-9_][A-Za-z0-9_.-]*@)?[A-Za-z0-9][A-Za-z0-9_.-]*$ ]] || {
        echo 'SSH target must be a hostname, IPv4 address or SSH config alias, optionally user@host.' >&2; exit 2;
    }
    [[ $duration =~ ^[1-9][0-9]{2,3}$ ]] && (( duration >= 180 && duration <= 3600 )) || {
        echo 'ROUKE_CAPTURE_SECONDS must be 180..3600 seconds.' >&2; exit 2;
    }
    if [[ -n $port ]]; then
        [[ $port =~ ^[1-9][0-9]{0,4}$ ]] && (( port <= 65535 )) || {
            echo 'ROUKE_SSH_PORT must be 1..65535.' >&2; exit 2;
        }
    fi
    local tool work output archive part session stamp leaf
    for tool in ssh tar mktemp date mkdir mv rm cat sed grep; do
        command -v "$tool" >/dev/null || { echo "Missing Ubuntu command: $tool" >&2; exit 2; }
    done
    work=$(mktemp -d "${TMPDIR:-/tmp}/rouke-ssh.XXXXXXXX")
    local -a SSH=(ssh -o ConnectTimeout=10 -o ServerAliveInterval=5 -o ServerAliveCountMax=3
        -o ControlMaster=auto -o ControlPersist=90 -o "ControlPath=$work/control")
    [[ -z $port ]] || SSH+=(-p "$port")
    # A private, short-lived master reuses one interactive password/key login.
    # Host-key verification and user SSH configuration retain their defaults.
    trap '"${SSH[@]}" -O exit "$target" </dev/null >/dev/null 2>&1 || true; [[ -z ${part:-} ]] || rm -f -- "$part"; rm -f -- "$work/control" "$work/finish.txt" "$work/archive-list.txt"; rmdir -- "$work" 2>/dev/null || true' EXIT
    ssh_remote() {
        "${SSH[@]}" "$target" sh -s -- "$1" "$role" "$duration" "${2:-none}" <<'SSH_REMOTE'
set -eu
umask 077
ACTION=$1 ROLE=$2 DURATION=$3 EXPECTED=$4
case "$ROLE" in osdk|psdk) ;; *) exit 2 ;; esac
case "$DURATION" in ''|*[!0-9]*) exit 2 ;; esac
[ "$DURATION" -ge 180 ] && [ "$DURATION" -le 3600 ] || exit 2
ROOT="$HOME/.cache/qgc-rouke-diagnostics/$ROLE"
valid_session() { printf '%s\n' "$1" | grep -Eq '^session_[0-9]{8}_[0-9]{6}_[0-9]+$'; }
SESSION=$(cat "$ROOT/current" 2>/dev/null || true)
if [ -n "$SESSION" ] && ! valid_session "$SESSION"; then
    echo 'Invalid current-session marker; refusing to overwrite or signal any process.' >&2; exit 8
fi
CAP="$ROOT/$SESSION"
ticks() { sed 's/.*) //' "/proc/$1/stat" 2>/dev/null | awk '{print $20}'; }
same_process() {
    _kind=$1
    [ -n "$SESSION" ] && [ -r "$CAP/$_kind.pid" ] && [ -r "$CAP/$_kind.ticks" ] && [ -r "$CAP/$_kind.token" ] || return 1
    _pid=$(cat "$CAP/$_kind.pid")
    case "$_pid" in ''|*[!0-9]*) return 1 ;; esac
    [ "$_pid" -gt 1 ] && kill -0 "$_pid" 2>/dev/null || return 1
    [ "$(cat /proc/sys/kernel/random/boot_id)" = "$(cat "$CAP/$_kind.boot")" ] || return 1
    [ "$(ticks "$_pid")" = "$(cat "$CAP/$_kind.ticks")" ] || return 1
    tr '\000' '\n' < "/proc/$_pid/cmdline" | grep -Fqx -- "$(cat "$CAP/$_kind.token")"
}
stop_owned() {
    _stop_kind=$1
    if same_process "$_stop_kind"; then
        kill -TERM "$(cat "$CAP/$_stop_kind.pid")" 2>/dev/null || true
        _wait=0
        while same_process "$_stop_kind" && [ "$_wait" -lt 3 ]; do sleep 1; _wait=$((_wait + 1)); done
        if same_process "$_stop_kind"; then
            printf 'TRUNCATED worker=%s reason=TERM_timeout\n' "$_stop_kind" >> "$CAP/capture-status.txt"
            kill -KILL "$(cat "$CAP/$_stop_kind.pid")" 2>/dev/null || true
        fi
    fi
}
snapshot() {
    { date '+wall=%Y-%m-%dT%H:%M:%S%z timezone=%Z epoch=%s';
      printf 'uptime='; cat /proc/uptime;
      printf 'boot_id='; cat /proc/sys/kernel/random/boot_id; } > "$CAP/snapshot-$1.txt" 2>&1
}
show_status() {
    printf 'SSH role=%s session=%s\n' "$ROLE" "$SESSION"
    date '+remote_now=%Y-%m-%dT%H:%M:%S%z timezone=%Z epoch=%s'
    for _worker in recorder clock tcpdump journal; do
        if same_process "$_worker"; then printf '%s=running\n' "$_worker"; else printf '%s=not_running\n' "$_worker"; fi
    done
    [ ! -r "$CAP/heartbeat.txt" ] || cat "$CAP/heartbeat.txt"
    [ ! -r "$CAP/finished.txt" ] || cat "$CAP/finished.txt"
    [ ! -r "$CAP/exported.txt" ] || cat "$CAP/exported.txt"
    [ ! -r "$CAP/capture-status.txt" ] || cat "$CAP/capture-status.txt"
}
case "$ACTION" in
start)
    for _tool in sh nohup timeout awk sed tr grep cat date sleep mkdir mv rm wc tar df sort; do
        command -v "$_tool" >/dev/null || { echo "MISSING required_command=$_tool" >&2; exit 4; }
    done
    [ -r /proc/uptime ] && [ -r /proc/sys/kernel/random/boot_id ] || { echo 'MISSING Linux proc uptime/boot identity' >&2; exit 4; }
    mkdir -p "$ROOT"
    _free=$(df -Pk "$ROOT" | awk 'END {print $4}')
    case "$_free" in ''|*[!0-9]*) echo 'Cannot verify remote free space.' >&2; exit 4 ;; esac
    [ "$_free" -ge 65536 ] || { echo 'Need at least 64 MiB free for SSH diagnostics.' >&2; exit 4; }
    mkdir "$ROOT/.start.lock" 2>/dev/null || { echo 'Start lock exists; another start may be in progress. Inspect it before removal.' >&2; exit 3; }
    trap 'rmdir "$ROOT/.start.lock" 2>/dev/null || true' EXIT
    trap 'exit 1' HUP INT TERM
    # Re-read under the start lock so concurrent starts cannot replace current.
    SESSION=$(cat "$ROOT/current" 2>/dev/null || true)
    if [ -n "$SESSION" ]; then
        valid_session "$SESSION" || { echo 'Invalid current-session marker.' >&2; exit 8; }
        CAP="$ROOT/$SESSION"
        for _worker in recorder clock tcpdump journal; do
            if same_process "$_worker"; then echo 'A capture is still running. Use ssh-finish first.' >&2; exit 3; fi
        done
        [ -f "$CAP/exported.txt" ] || { echo 'Previous capture has not been exported. Use ssh-finish first.' >&2; exit 3; }
    fi
    SESSION="session_$(date +%Y%m%d_%H%M%S)_$$"
    CAP="$ROOT/$SESSION"
    mkdir "$CAP"
    printf '%s\n' "$SESSION" > "$ROOT/current.new"
    mv "$ROOT/current.new" "$ROOT/current"
    cat /proc/sys/kernel/random/boot_id > "$CAP/boot-id.txt"
    printf '%s\n' "$DURATION" > "$CAP/duration-seconds.txt"
    printf 'START role=%s duration_seconds=%s\n' "$ROLE" "$DURATION" > "$CAP/capture-status.txt"
    snapshot start
    cat > "$CAP/clock-worker.sh" <<'SSH_CLOCK'
#!/bin/sh
CAP=$1 DURATION=$2
umask 077
printf '%s\n' "$$" > "$CAP/clock.pid"
sed 's/.*) //' "/proc/$$/stat" | awk '{print $20}' > "$CAP/clock.ticks"
cat /proc/sys/kernel/random/boot_id > "$CAP/clock.boot"
printf '%s\n' "$CAP/clock-worker.sh" > "$CAP/clock.token"
read _up _rest < /proc/uptime
START=${_up%%.*}
BOOT=$(cat /proc/sys/kernel/random/boot_id)
while :; do
    read UP _rest < /proc/uptime
    NOW=${UP%%.*}
    printf '%s uptime=%s boot=%s\n' "$(date '+epoch=%s wall=%Y-%m-%dT%H:%M:%S%z timezone=%Z%z')" "$UP" "$BOOT" >> "$CAP/clock-samples.txt"
    printf 'elapsed=%s uptime=%s\n' "$((NOW - START))" "$UP" > "$CAP/heartbeat.txt"
    [ ! -f "$CAP/stop.request" ] || break
    if [ "$((NOW - START))" -ge "$DURATION" ]; then
        printf 'duration_limit\n' > "$CAP/stop.request"
        break
    fi
    sleep 1
done
printf 'clock_complete\n' > "$CAP/clock.done"
SSH_CLOCK
    cat > "$CAP/recorder.sh" <<'SSH_RECORDER'
#!/bin/sh
CAP=$1 DURATION=$2
umask 077
ticks() { sed 's/.*) //' "/proc/$1/stat" 2>/dev/null | awk '{print $20}'; }
mark_worker() {
    printf '%s\n' "$2" > "$CAP/$1.pid"
    ticks "$2" > "$CAP/$1.ticks"
    cat /proc/sys/kernel/random/boot_id > "$CAP/$1.boot"
    printf '%s\n' "$3" > "$CAP/$1.token"
}
note() { printf '%s\n' "$*" >> "$CAP/capture-status.txt"; }
same_process() {
    _kind=$1
    [ -r "$CAP/$_kind.pid" ] && [ -r "$CAP/$_kind.ticks" ] && [ -r "$CAP/$_kind.token" ] || return 1
    _pid=$(cat "$CAP/$_kind.pid")
    case "$_pid" in ''|*[!0-9]*) return 1 ;; esac
    [ "$_pid" -gt 1 ] && kill -0 "$_pid" 2>/dev/null || return 1
    [ "$(cat /proc/sys/kernel/random/boot_id)" = "$(cat "$CAP/$_kind.boot")" ] || return 1
    [ "$(ticks "$_pid")" = "$(cat "$CAP/$_kind.ticks")" ] || return 1
    tr '\000' '\n' < "/proc/$_pid/cmdline" | grep -Fqx -- "$(cat "$CAP/$_kind.token")"
}
stop_owned() {
    _stop_kind=$1
    if same_process "$_stop_kind"; then
        kill -TERM "$(cat "$CAP/$_stop_kind.pid")" 2>/dev/null || true
        _wait=0
        while same_process "$_stop_kind" && [ "$_wait" -lt 3 ]; do sleep 1; _wait=$((_wait + 1)); done
        if same_process "$_stop_kind"; then
            note "TRUNCATED worker=$_stop_kind reason=TERM_timeout"
            kill -KILL "$(cat "$CAP/$_stop_kind.pid")" 2>/dev/null || true
        fi
    fi
    # Do not wait on an unverified/live child: identity or permission failures
    # must not leave finish blocked indefinitely.
}
snapshot() {
    { date '+wall=%Y-%m-%dT%H:%M:%S%z timezone=%Z epoch=%s';
      printf 'uptime='; cat /proc/uptime;
      printf 'boot_id='; cat /proc/sys/kernel/random/boot_id; } > "$CAP/snapshot-$1.txt" 2>&1
}
run_read() {
    _name=$1; shift
    if command -v "$1" >/dev/null 2>&1; then
        timeout 2 "$@" || note "MISSING_OR_TRUNCATED $_name exit=$?"
    else note "MISSING command=$1 purpose=$_name"; fi
}
sample() {
    _phase=$1
    read _up _rest < /proc/uptime
    printf '\nSAMPLE phase=%s uptime=%s\n' "$_phase" "$_up" >> "$CAP/processes.txt"
    run_read process_list ps -eo pid=,ppid=,user=,comm= > "$CAP/process-current.txt" 2>> "$CAP/process.stderr"
    cat "$CAP/process-current.txt" >> "$CAP/processes.txt"
    printf '\nSAMPLE phase=%s uptime=%s\n' "$_phase" "$_up" >> "$CAP/sockets.txt"
    run_read socket_list ss -H -a -n -t -u -p > "$CAP/socket-current.txt" 2>> "$CAP/socket.stderr"
    cat "$CAP/socket-current.txt" >> "$CAP/sockets.txt"
    # Process names only: never collect argv, environ, passwords or credentials.
    awk 'tolower($4) ~ /(mav.*router|^aj|sdk)/ {print $1}' "$CAP/process-current.txt" > "$CAP/pids.current"
    # The same known control ports are the ONLY packet-capture filter.
    awk '($1 == "udp" && ($5 ~ /:8888$/ || $6 ~ /:8888$/)) || ($1 == "tcp" && ($5 ~ /:(5000|6000|30002|10086)$/ || $6 ~ /:(5000|6000|30002|10086)$/))' "$CAP/socket-current.txt" > "$CAP/control-socket-current.txt"
    grep -o 'pid=[0-9]*' "$CAP/control-socket-current.txt" | sed 's/pid=//' >> "$CAP/pids.current"
    if [ "$_phase" = start ] && grep -qv 'pid=' "$CAP/control-socket-current.txt"; then note 'MISSING control_socket_owner reason=process_permission_or_kernel_visibility'; fi
    sort -un "$CAP/pids.current" > "$CAP/pids.sorted"
    if [ ! -s "$CAP/pids.sorted" ] && [ "$_phase" = start ]; then note 'MISSING control_process_identity reason=no_matching_names_or_socket_owners'; fi
    while read -r _p; do
        case "$_p" in ''|*[!0-9]*) continue ;; esac
        [ "$_p" -gt 1 ] || continue
        _tick=$(ticks "$_p")
        [ -n "$_tick" ] || { note "MISSING process pid=$_p reason=gone_or_permission"; continue; }
        _key="$_p-$_tick"
        if [ "$_phase" = periodic ] && [ -f "$CAP/seen/$_key" ]; then continue; fi
        : > "$CAP/seen/$_key"
        printf '\nIDENTITY phase=%s uptime=%s pid=%s ticks=%s\n' "$_phase" "$_up" "$_p" "$_tick" >> "$CAP/executable-identities.txt"
        _exe=$(readlink -f "/proc/$_p/exe" 2>> "$CAP/identity.stderr") || _exe=''
        if [ -z "$_exe" ]; then
            note "MISSING executable pid=$_p reason=permission_or_gone"
        else
            printf 'exe=%s\n' "$_exe" >> "$CAP/executable-identities.txt"
            if command -v sha256sum >/dev/null 2>&1; then
                timeout 2 sha256sum "/proc/$_p/exe" >> "$CAP/executable-identities.txt" 2>> "$CAP/identity.stderr" || note "MISSING_OR_TRUNCATED sha256 pid=$_p"
            else note 'MISSING command=sha256sum'; fi
        fi
        for _fd in 1 2; do
            _dest=$(readlink "/proc/$_p/fd/$_fd" 2>> "$CAP/identity.stderr") || _dest=''
            if [ -n "$_dest" ]; then
                printf 'pid=%s fd=%s target=%s\n' "$_p" "$_fd" "$_dest" >> "$CAP/process-log-destinations.txt"
                # Read a bounded tail only from an ordinary redirected log file,
                # never from the live descriptor (which may be a service pipe).
                case "$_dest" in
                    /proc/*|/sys/*|/dev/*) ;;
                    /*)
                        if [ -f "$_dest" ] && [ -r "$_dest" ]; then
                            run_read application_log_tail tail -c 262144 -- "$_dest" \
                                > "$CAP/application-log-tails/$_key-fd$_fd-$_phase.log" 2>> "$CAP/identity.stderr"
                        fi ;;
                esac
            else note "MISSING log_destination pid=$_p fd=$_fd reason=permission_or_gone"; fi
        done
    done < "$CAP/pids.sorted"
}
network_snapshot() {
    { run_read ip_address ip -details address;
      run_read ip_route ip route show table all;
      run_read ip_rule ip rule show;
      for _f in /proc/net/route /proc/net/tcp /proc/net/tcp6 /proc/net/udp /proc/net/udp6; do
          printf '\nFILE %s\n' "$_f"
          cat "$_f" || note "MISSING file=$_f";
      done; } > "$CAP/network-$1.txt" 2>> "$CAP/network.stderr"
}
finish_capture() {
    trap '' HUP INT TERM
    printf '%s\n' "${REASON:-unexpected_exit}" > "$CAP/stop.request"
    for _child in tcpdump journal; do
        if [ -f "$CAP/$_child.pid" ] && ! same_process "$_child" && [ ! -f "$CAP/$_child.reported" ]; then
            note "MISSING_OR_EXITED worker=$_child reason=permission_no_data_or_exit see=$_child.stderr"
            : > "$CAP/$_child.reported"
        fi
    done
    if [ -s "$CAP/journal.stderr" ]; then note 'MISSING_OR_WARNING journal scope_may_be_restricted see=journal.stderr'; fi
    if [ -f "$CAP/journal.txt" ] && [ "$(wc -c < "$CAP/journal.txt")" -ge 4194304 ]; then note 'TRUNCATED_OR_LIMIT_REACHED journal see=journal.stderr'; fi
    stop_owned clock
    stop_owned tcpdump
    stop_owned journal
    snapshot finish
    # Final metadata is useful even if an earlier external command failed.
    sample finish
    network_snapshot finish
    note "FINISHED reason=${REASON:-unexpected_exit}"
    printf 'finished reason=%s\n' "${REASON:-unexpected_exit}" > "$CAP/finished.txt"
}
mark_worker recorder "$$" "$CAP/recorder.sh"
mkdir -p "$CAP/seen" "$CAP/application-log-tails"
REASON=unexpected_exit
trap finish_capture EXIT
trap 'REASON=signal; exit 1' INT TERM
trap '' HUP
sh "$CAP/clock-worker.sh" "$CAP" "$DURATION" </dev/null > "$CAP/clock.stdout" 2> "$CAP/clock.stderr" &
CLOCK=$!
note 'INFO process-log-destinations.txt records stdout/stderr paths; application-log-tails contains up to 256KiB per readable regular-file destination; pipes/devices and unrelated log directories are not read'
for _tool in ps ss ip readlink sha256sum sort tcpdump journalctl; do
    command -v "$_tool" >/dev/null 2>&1 || note "MISSING command=$_tool"
done
if command -v tcpdump >/dev/null 2>&1; then
    TCPDUMP=$(command -v tcpdump)
    note 'INFO pcap=UDP8888,TCP5000/6000/30002/10086 rotation=4x8MB; rotation can overwrite early packets'
    # Keep the invoking identity: tcpdump's default root privilege drop cannot
    # rotate files inside this user's private (0700) session directory.
    timeout -k 2 "$DURATION" "$TCPDUMP" -p -i any -s0 -U -C8 -W4 -Z "$(id -un)" -w "$CAP/control.pcap" 'udp port 8888 or (tcp and (port 5000 or port 6000 or port 30002 or port 10086))' </dev/null > "$CAP/tcpdump.stdout" 2> "$CAP/tcpdump.stderr" &
    mark_worker tcpdump "$!" "$CAP/control.pcap"
fi
if command -v journalctl >/dev/null 2>&1; then
    JOURNAL=$(command -v journalctl)
    # Hard file-size limit plus periodic inspection; no wall-time --since filter.
    (ulimit -f 8192; exec timeout -k 2 "$DURATION" "$JOURNAL" --no-pager -n 100 -f -o short-monotonic) </dev/null > "$CAP/journal.txt" 2> "$CAP/journal.stderr" &
    mark_worker journal "$!" "$JOURNAL"
fi
sample start
network_snapshot start
NEXT=0
while [ ! -f "$CAP/stop.request" ]; do
    if ! same_process clock; then REASON=clock_exited; note 'ABNORMAL clock worker exited before stop request'; break; fi
    read _up _rest < /proc/uptime
    NOW=${_up%%.*}
    if [ "$NOW" -ge "$NEXT" ]; then
        sample periodic
        NEXT=$((NOW + 10))
        for _child in tcpdump journal; do
            if [ -f "$CAP/$_child.pid" ] && ! same_process "$_child" && [ ! -f "$CAP/$_child.reported" ]; then
                note "MISSING_OR_EXITED worker=$_child reason=permission_no_data_or_exit see=$_child.stderr"
                : > "$CAP/$_child.reported"
            fi
        done
        if [ -f "$CAP/journal.txt" ] && [ "$(wc -c < "$CAP/journal.txt")" -ge 7340032 ] && same_process journal; then
            note 'TRUNCATED journal reason=size_limit'
            stop_owned journal
            : > "$CAP/journal.reported"
        fi
    fi
    sleep 1
done
if [ -f "$CAP/stop.request" ]; then REASON=$(cat "$CAP/stop.request"); fi
exit 0
SSH_RECORDER
    # All three descriptors are detached; no SSH/USB connection must stay open.
    nohup sh "$CAP/recorder.sh" "$CAP" "$DURATION" </dev/null > "$CAP/recorder.stdout" 2> "$CAP/recorder.stderr" &
    _launch_wait=0
    while [ "$_launch_wait" -lt 3 ]; do
        if same_process recorder && same_process clock; then break; fi
        [ ! -f "$CAP/finished.txt" ] || break
        sleep 1
        _launch_wait=$((_launch_wait + 1))
    done
    if ! same_process recorder || ! same_process clock || [ -f "$CAP/finished.txt" ]; then
        echo 'Recorder/clock startup failed or exited early. Use ssh-finish to preserve its error logs.' >&2
        cat "$CAP/recorder.stderr" "$CAP/clock.stderr" >&2 || true
        exit 4
    fi
    show_status
    echo 'Capture workers launched; checking survival across a fresh SSH channel.'
    ;;
verify)
    [ -n "$SESSION" ] && [ -d "$CAP" ] && [ ! -f "$CAP/finished.txt" ] && same_process recorder && same_process clock || {
        echo 'Capture did not survive the launch channel closing. Use ssh-finish to preserve error logs.' >&2; exit 4;
    }
    show_status
    ;;
status)
    [ -n "$SESSION" ] && [ -d "$CAP" ] || { echo 'No SSH capture found for this role.' >&2; exit 7; }
    show_status
    ;;
finish)
    [ -n "$SESSION" ] && [ -d "$CAP" ] || { echo 'No SSH capture found for this role.' >&2; exit 7; }
    if [ ! -f "$CAP/finished.txt" ]; then
        printf 'finish_requested\n' > "$CAP/stop.request"
        _tries=0
        while same_process recorder && [ ! -f "$CAP/finished.txt" ] && [ "$_tries" -lt 15 ]; do sleep 1; _tries=$((_tries + 1)); done
        if same_process recorder && [ ! -f "$CAP/finished.txt" ]; then
            echo 'Recorder is still finishing; export is blocked. Retry ssh-finish shortly.' >&2; exit 5
        fi
        if [ ! -f "$CAP/finished.txt" ]; then
            printf 'ABNORMAL recorder_missing; recovering only verified owned workers\n' >> "$CAP/capture-status.txt"
            for _worker in clock tcpdump journal; do stop_owned "$_worker"; done
            snapshot finish
            printf 'finished reason=recorder_missing_recovered\n' > "$CAP/finished.txt"
        fi
    fi
    for _worker in recorder clock tcpdump journal; do
        if same_process "$_worker"; then echo "Worker $_worker is still exiting. Retry ssh-finish." >&2; exit 5; fi
    done
    show_status
    cat "$CAP/snapshot-finish.txt"
    printf 'EXPORT_SESSION=%s\n' "$SESSION"
    ;;
export|ack)
    valid_session "$EXPECTED" && [ "$EXPECTED" = "$SESSION" ] && [ -d "$CAP" ] && [ -f "$CAP/finished.txt" ] || {
        echo 'Session changed or capture has not finished; refusing export/ack.' >&2; exit 8;
    }
    for _worker in recorder clock tcpdump journal; do
        if same_process "$_worker"; then echo "Worker $_worker still running; retry finish." >&2; exit 5; fi
    done
    if [ "$ACTION" = export ]; then
        tar -czf - -C "$ROOT" "$SESSION"
    else
        date '+exported=%Y-%m-%dT%H:%M:%S%z epoch=%s' > "$CAP/exported.txt"
        echo 'Remote capture marked exported; originals retained.'
    fi
    ;;
*) echo 'Unsupported SSH capture action.' >&2; exit 2 ;;
esac
SSH_REMOTE
    }
    printf 'Local '; date '+now=%Y-%m-%dT%H:%M:%S%z timezone=%Z epoch=%s'
    case "$action" in
        ssh-start)
            ssh_remote start
            ssh_remote verify
            echo 'Capture verified after SSH channel reconnect; SSH/USB may now disconnect. Remote files are retained.'
            ;;
        ssh-status) ssh_remote status ;;
        ssh-finish)
            if ! ssh_remote finish > "$work/finish.txt"; then cat "$work/finish.txt"; exit 5; fi
            cat "$work/finish.txt"
            session=$(sed -n 's/^EXPORT_SESSION=\(session_[0-9]\{8\}_[0-9]\{6\}_[0-9][0-9]*\)$/\1/p' "$work/finish.txt")
            [[ $session =~ ^session_[0-9]{8}_[0-9]{6}_[0-9]+$ ]] || { echo 'No valid finished session marker; export blocked.' >&2; exit 8; }
            output=${ROUKE_CAPTURE_OUTPUT_DIR:-$HOME}
            mkdir -p -- "$output"
            stamp=$(date +%Y%m%d_%H%M%S)
            part=$(mktemp "$output/.rouke-ssh-$role-$stamp-XXXXXXXX.tar.gz.part")
            if ! ssh_remote export "$session" > "$part"; then
                echo 'SSH export failed. Remote capture remains locked and can be exported again.' >&2; exit 6
            fi
            if ! tar -tzf "$part" > "$work/archive-list.txt" || ! grep -Fqx "$session/snapshot-start.txt" "$work/archive-list.txt" || ! grep -Fqx "$session/finished.txt" "$work/archive-list.txt"; then
                echo 'Archive validation failed. Remote capture remains locked; retry ssh-finish.' >&2; exit 6
            fi
            # Strip only the temporary filename's leading dot and .part suffix.
            leaf=${part##*/}
            archive="$output/${leaf#.}"
            archive=${archive%.part}
            mv -- "$part" "$archive"
            part=''
            if ! ssh_remote ack "$session"; then
                printf 'Archive saved and validated: %s\nRemote acknowledgement failed; retry ssh-finish before starting a new capture.\n' "$archive" >&2; exit 6
            fi
            printf 'SSH capture exported and validated: %s\n' "$archive"
            ;;
    esac
)

# Index only the continuous logcat ring in capture order. Launch/tail dumps
# overlap that ring and can contain events from earlier QGC processes.
fpv_report() {
    python3 - "$1" <<'PY_FPV'
import csv
import re
import sys
from collections import Counter
from ipaddress import IPv4Address
from pathlib import Path

root = Path(sys.argv[1])
device = root / "device"
if not device.is_dir():
    sys.exit("Expected a pulled capture directory with device/ inside")
rotated = sorted((p for p in device.glob("logcat.txt.*") if p.suffix[1:].isdigit()),
                 key=lambda p: int(p.suffix[1:]), reverse=True)
files = rotated + [device / "logcat.txt"]
profiles = {"rtsp://192.168.144.25:8554/main.264": "local",
            "rtsp://119.45.168.211:52154/main.264": "4G"}
stages = {
    "RTSP_PIPELINE_START": "启动拉流",
    "FPV_SOURCE": "RTSP 缓冲",
    "FPV_SDP": "取得 SDP",
    "Negotiated compressed video source caps": "压缩流 CAPS",
    "First source media frame reached the receiver": "压缩首帧",
    "Decoder element instantiated": "创建解码器",
    "Decoder produced its first output frame": "解码首帧",
    "First decoded video frame reached the sink": "首帧到达 sink",
}
errors = ("RTSP_PIPELINE_START_FAILED", "RTSP_PIPELINE_TIMEOUT",
          "GStreamer error", "Android primary RTSP decoding did not become healthy",
          "Android primary video pipeline stopped")
samples = {"FPV_RTP_CAPS": "RTP 轨道", "FPV_RTP_IN": "RTP 入口",
           "FPV_JITTER": "抖动缓冲", "FPV_CONFIG": "码流配置", "FPV_AU": "压缩帧统计"}
events = re.compile("|".join(map(re.escape, (*errors, *stages, *samples))))
fields = re.compile(r'(\w+)\s+(?:"([^"]*)"|([^\s]+))')
link = re.compile(r"Selecting [\"']?(?:cellular|local)\b|Flight controller heartbeat on|Automatic local to 4G|Weak local signal (?:prompt|response)|RC_OVERRIDE frame rate Hz|4G candidate |FPV_VIDEO_PROFILE")
stamp = re.compile(r"^\s*(?:\d{4}-)?\d\d-\d\d\s+(\d\d:\d\d:\d\d\.\d+)\s+(\d+)\s+\d+\s+")
address = re.compile(r'\brtsp://[^\s"<>]+')
generation = re.compile(r"\bgeneration[ =:]+(\d+)\b")
timeline = re.compile(r"QGC_FPV_CAPTURE|flyviewlink|comms\.tcplink|119\.45\.168\.211:62154|watchdog|timed? ?out|FATAL EXCEPTION|ANR in org\.mavlink|dropped \d+ lines", re.I)
rtsp = re.compile(r"rtspsrc|rtspconnection|\b(?:OPTIONS|DESCRIBE|SETUP|PLAY|TEARDOWN)\b|RTP/AVP|interleaved=|client_port|server_port|application/x-rtp|rtp(?:bin|session|jitterbuffer|h26[45]depay)|udpsrc|not-negotiated|packet loss|discont", re.I)
decoder = re.compile(r"amcvid|mediacodec|ccodec|acodec|omx\.|c2\.|androidvideo|androidh26|[hv]26[45]parse|avdec_|qgcsink|qtsink|glupload|qtgl|EGL_BAD|SurfaceTexture|SurfaceFlinger.*qgroundcontrol", re.I)
groups, switches, capped = {}, [], set()

def lines(name):
    path = device / name
    if path.is_file():
        with path.open(encoding="utf-8", errors="replace") as stream:
            yield from stream

# USB can disconnect Ethernet. Keep full indexes and TSV, but only diagnose
# the unplugged intervals. Captures are limited to one hour, including midnight.
windows = []
start = None
for line in lines("timeline.txt"):
    wall = re.search(r"wall=\S+T(\d\d:\d\d:\d\d)", line)
    if not wall:
        continue
    state = line.split(" uptime=")[0].strip().upper()
    if state in ("USB_SYSFS_DISCONNECTED", "USB_SYSFS_NOT ATTACHED"):
        start = start or wall[1]
    elif start and state.startswith(("USB_SYSFS_", "USB_RETURN_FINISH", "CAPTURE_END_")):
        windows.append((start, wall[1]))
        start = None
if start:
    windows.append((start, None))

def between(t, begin, end):
    return begin <= t <= end if begin <= end else t >= begin or t <= end

def in_test(time):
    t = time[:8]
    for begin, end in windows:
        if end is None:
            return t >= begin or (begin >= "23:" and t < "01:")
        if t != end and between(t, begin, end):
            return True
    return not windows

cloud = "119.45.168.211"
counts, first_ref = Counter(), {}
def count(label, ref):
    counts[label] += 1
    first_ref.setdefault(label, ref)

first_4g = last_4g = None
cloud_source = {}

indexes = {name: (root / ("fpv-" + name + ".txt")).open("wb")
           for name in ("timeline", "rtsp", "decoder")}
stats_file = (root / "fpv-stats.tsv").open("w", encoding="utf-8", newline="")
columns = ("time profile pid generation tag session ssrc stage media encoding latencyMs "
           "received rtcp invalidHeaders pushed lost late duplicates avgJitterNs codec format alignment width height "
           "fps bitDepth chroma codecProfile level scanReady lengthSize configVPS configSPS configPPS "
           "seen inspected keyframes vps sps pps malformed unmapped corrupt discont final source").split()
stats = csv.DictWriter(stats_file, columns, delimiter="\t", extrasaction="ignore")
stats.writeheader()

def save(name, ref, line):
    out = indexes[name]
    if out.tell() < 24 * 1024 * 1024:
        out.write((ref + " " + line.rstrip() + "\n").encode("utf-8"))
    else:
        capped.add(name)

for path in files:
    if not path.is_file():
        continue
    with path.open(encoding="utf-8", errors="replace") as stream:
        for number, line in enumerate(stream, 1):
            ref = f"{path.name}:{number}"
            event = events.search(line)
            change = link.search(line)
            network = cloud in line and ("qgc.comms.tcplink" in line or "Could not connect to " + cloud in line)
            if event or change or network or timeline.search(line):
                save("timeline", ref, line)
            if (event and event.group().startswith(("FPV_RTP", "FPV_JITTER", "FPV_SDP", "FPV_SOURCE"))) or rtsp.search(line) or "gst_rtsp_connection" in line:
                save("rtsp", ref, line)
            if event or decoder.search(line):
                save("decoder", ref, line)
            if not (event or change or network):
                continue
            m = stamp.match(line)
            if not m:
                continue
            time, pid = m.groups()
            active = in_test(time)
            if active and (network or (change and ("4G candidate " in line or "cellular" in line))):
                first_4g = first_4g or time[:8]
                last_4g = time[:8]
            if active and network and "qgc.comms.tcplink" in line and "62154" in line:
                if "Attempting to connect to host:" in line:
                    count("TCP 尝试", ref)
                elif "Socket connected:" in line:
                    count("TCP 已连接", ref)
                elif "TCP handshake timed out after" in line:
                    timeout = re.search(r"timed out after (\d+) ms", line)
                    count(f"TCP 超时 ({timeout[1]} ms)" if timeout else "TCP 超时", ref)
                elif "Socket error:" in line:
                    count("TCP 套接字错误", ref)
                elif "Connection to " in line and "failed:" in line:
                    reason = line.split("failed:", 1)[1].split(" (qgc.")[0].strip(' "')
                    count("TCP 超时 (Socket operation timed out)" if reason == "Socket operation timed out" else "TCP " + reason, ref)
            if active and network and pid in cloud_source and "gst_rtsp_connection" in line and "Could not connect to " + cloud in line:
                reason = line.split("Could not connect to " + cloud, 1)[1].split(" (qgc.")[0].strip(": ")
                count("RTSP " + reason, ref)
                groups[cloud_source[pid]]["connect_error"] = f"{reason}  [{ref}]"
            if active and change:
                switches.append(f"{time}  {line[change.start():].strip()[:185]}  [{ref}]")
                if re.search(r"Flight controller heartbeat on [\"']?cellular\b", line):
                    count("飞控心跳确认", ref)
                elif "4G candidate rejected" in line:
                    count("候选链路未通过", ref)
                elif "4G candidate confirmed" in line:
                    count("候选链路通过", ref)
            if not event:
                continue
            # Group video stages by URI and generation. TCP and GStreamer
            # connection errors above use their explicit destination address.
            uri = address.search(line, event.end())
            gen = generation.search(line, event.end())
            if not uri or uri.group() not in profiles or not gen:
                continue
            key = (pid, profiles[uri.group()], gen.group(1))
            tag = event.group()
            detail = line[gen.end():].strip()
            if tag in samples or tag == "FPV_SOURCE":
                values = {name: quoted or plain for name, quoted, plain in fields.findall(detail)}
                values["codecProfile"] = values.pop("profile", "")
                values.update(time=time, profile=key[1], pid=pid, generation=key[2], tag=tag, source=ref)
                stats.writerow(values)
            if not active:
                continue
            if key[1] == "4G":
                first_4g = first_4g or time[:8]
                last_4g = time[:8]
            if tag in ("RTSP_PIPELINE_START", "FPV_SOURCE"):
                if key[1] == "4G":
                    cloud_source[pid] = key
                else:
                    cloud_source.pop(pid, None)
            group = groups.setdefault(key, {"first": time, "events": {}, "errors": [], "last": {}})
            if tag in samples:
                # Session ids distinguish audio/video. SSRCs in a session
                # can change on the server, so keep their samples separate.
                track = (tag, values.get("session"), values.get("ssrc"), values.get("stage"))
                group["last"][track] = (values, f"{time}  {detail[:440]}  [{ref}]")
                continue
            if tag in errors:
                group["errors"].append(f"{time}  {tag} {detail[:660]}  [{ref}]")
            else:
                label = stages[tag]
                if label not in ("RTSP 缓冲", "压缩流 CAPS", "创建解码器", "解码首帧"):
                    detail = ""
                group["events"].setdefault(label, f"{time} {detail[:260]}  [{ref}]")

stats_file.close()
for out in indexes.values():
    out.close()

# Route lookups during USB restoration can precede the polled USB marker.
# Restrict route samples to the first through last observed 4G events.
routes, neighbors = Counter(), Counter()
sockets = {62154: Counter(), 52154: Counter()}
remote = IPv4Address(cloud).packed[::-1].hex().upper()
uid = next((m[1] for m in (re.search(r"\buserId=(\d+)", line) for line in lines("package.txt")) if m), None)
for name in ("network-stats.txt", "socket-queues.txt"):
    active = tcp = False
    for line in lines(name):
        if line.startswith(("NET_SAMPLE ", "SOCKET_SAMPLE ")):
            wall = re.search(r"wall=\S+T(\d\d:\d\d:\d\d)", line)
            active = bool(wall and in_test(wall[1]))
            if active and name == "network-stats.txt" and first_4g:
                active = between(wall[1], first_4g, last_4g)
            gateways = set()
            tcp = False
        elif active and line.startswith(("ROUTE " + cloud + " ", "APP_ROUTE " + cloud + " ")):
            source, _, detail = line.strip().partition(" " + cloud + " ")
            if not detail:
                continue
            routes[("QGC UID" if source == "APP_ROUTE" else "ADB", detail)] += 1
            gateway = re.search(r"\bvia (\S+) dev (\S+)", detail)
            if gateway:
                gateways.add(gateway.groups())
        elif active and line.startswith("NEIGH "):
            parts = line.split()
            if len(parts) == 4 and (parts[1], parts[2]) in gateways:
                neighbors[" ".join(parts[1:])] += 1
        elif active and line.startswith("Uid:") and len(line.split()) >= 2:
            uid = line.split()[1]
        elif active and line.startswith("PROC_BEGIN "):
            tcp = "path=/proc/net/tcp" in line
        elif active and tcp:
            # /proc/net/tcp{,6} stores IPv4 and IPv4-mapped addresses in host byte order.
            fields_tcp = line.split()
            if len(fields_tcp) < 8 or fields_tcp[7] != uid:
                continue
            addr, _, port = fields_tcp[2].upper().partition(":")
            if addr not in (remote, "0000000000000000FFFF0000" + remote) or not re.fullmatch("[0-9A-F]{4}", port):
                continue
            if int(port, 16) not in sockets:
                continue
            src = fields_tcp[1].split(":")[0][-8:]
            state = {"01": "ESTABLISHED", "02": "SYN_SENT"}.get(fields_tcp[3], "state=" + fields_tcp[3])
            if re.fullmatch("[0-9A-Fa-f]{8}", src):
                sockets[int(port, 16)][f"{IPv4Address(bytes.fromhex(src)[::-1])} {state}"] += 1

summary = ["A8 Mini | local → 4G → local", "4G 网络诊断  " + cloud]
summary.append("仅统计 USB 断开区间  " + "、".join(a + "–" + (b or "结束") for a, b in windows)
               if windows else "缺少 USB 断开标记，以下按全时段统计，包含 USB 插拔影响。")
if first_4g:
    summary.append(f"  4G 事件区间  {first_4g}–{last_4g}")
for (source, route), n in routes.most_common(6):
    summary.append(f"  路由 {source}  {route}  ×{n}")
for neighbor, n in neighbors.most_common(6):
    summary.append(f"  网关邻居  {neighbor}  ×{n}")
video = [g["events"] for (_, profile, _), g in groups.items() if profile == "4G"]
for port, label in ((62154, "数传 TCP"), (52154, "图传 RTSP")):
    items = [f"{k} ×{n} [{first_ref[k]}]" for k, n in counts.items() if k.startswith("RTSP ") == (port == 52154)]
    if port == 52154 and video:
        items.insert(0, f"有视频事件的拉流 {len(video)} 次，取得 SDP {sum('取得 SDP' in v for v in video)} 次，首帧到达 sink {sum('首帧到达 sink' in v for v in video)} 次")
    summary.append(f"  {label} {port}  " + ("，".join(items) or "未记录连接事件"))
    if sockets[port]:
        summary.append("    QGC 套接字采样  " + "，".join(f"{key} ×{n}" for key, n in sockets[port].items()))
summary.append("\n链路选择、地址应用与飞控心跳")
summary.extend(switches or ["未记录链路切换标记，请核对 APK、采集时段及 fpv-timeline.txt。"])
if not video:
    summary.append("未记录带 4G 地址和重连编号的视频事件，不能判定 4G 图传结果。")
if video and not any("RTSP 缓冲" in events_seen for events_seen in video):
    summary.append("未检测到 FPV_SOURCE。核对新版 APK、视频地址、日志开关及采集时段。")
for (pid, profile, gen), group in groups.items():
    summary.append(f"\n{group['first']}  {profile}  PID {pid}  generation {gen}")
    found = group["events"]
    for stage in stages.values():
        if stage in found:
            summary.append(f"  {stage}  {found[stage]}")
    last = group["last"]
    for (tag, _, _, _), (values, text) in last.items():
        summary.append(f"  {samples[tag]}  {text}")
    au = last.get(("FPV_AU", None, None, None), ({}, ""))[0]
    config = last.get(("FPV_CONFIG", None, None, None), ({}, ""))[0]
    has_rtp = any(track[0] in ("FPV_RTP_IN", "FPV_JITTER") and data.get("received", "0") != "0"
                  for track, (data, _) in last.items())
    if any(track[0] == "FPV_JITTER" and data.get("late", "0") != "0"
           for track, (data, _) in last.items()):
        summary.append("  有迟到包。按 session、SSRC 查看 fpv-stats.tsv 中 late、lost 随时间的变化。")
    if "首帧到达 sink" in found:
        hint = "已到 sink，若仍黑屏，核对画面绑定、GL 渲染和后续断流。"
    elif "解码首帧" in found:
        hint = "已输出解码帧，核对 GL 上传、视频 sink 和渲染协商。"
    elif config.get("scanReady") == "false":
        hint = "未取得可按 AU 扫描的配置。核对 alignment、codec_data 和解析器协商。"
    elif au.get("inspected", "0") != "0" and au.get("keyframes") == "0":
        hint = "已扫描的压缩帧中未见 H.264 IDR 或 H.265 IRAP，核对关键帧周期与丢包。"
    elif au.get("keyframes", "0") != "0":
        hint = "已识别关键帧，核对配置及帧内参数集、数据完整性和解码器输出。"
    elif "创建解码器" in found and "压缩首帧" in found:
        hint = "核对实际解码器、参数集、关键帧和 MediaCodec 首帧输出。"
    elif "压缩首帧" in found:
        hint = "核对压缩流 CAPS、解码器选择与初始化。"
    elif has_rtp:
        hint = "RTP 已到接收管线。按轨道核对视频包、抖动缓冲输出、解包及解析器。"
    elif "压缩流 CAPS" in found or "创建解码器" in found:
        hint = "核对 RTP 数据到达、丢包、解包和关键帧。"
    elif "取得 SDP" in found:
        hint = "已收到会话描述，核对 SETUP 的 Transport、PLAY 应答、RTP 回传和采样覆盖。"
    elif "connect_error" in group:
        hint = "RTSP 建连失败  " + group["connect_error"]
    else:
        hint = "核对 RTSP 连接、DESCRIBE、SETUP 的 Transport、PLAY 和 RTP 入流。"
    summary.append("  " + hint)
    for error in group["errors"][-3:]:
        summary.append("  错误  " + error)
summary.append("\n采集区间")
if (device / "timeline.txt").is_file():
    summary.extend((device / "timeline.txt").read_text(encoding="utf-8", errors="replace").splitlines())
if not (device / "recorder.done").is_file():
    summary.append("采集器结束标记缺失，请核对 device/recorder.stderr.txt。")
if rotated and int(rotated[0].suffix[1:]) >= 31:
    summary.append("日志已达到轮转上限，开头可能被覆盖。")
if capped:
    summary.append("以下索引达到容量上限，后续内容见原始 logcat：" + ", ".join(sorted(capped)))
summary.append("RTP 和 AU 显示末次采样，final true 为探针释放时的计数。lost 与 late 可重叠。完整序列见 fpv-stats.tsv，USB 插拔时间见 device/timeline.txt。")
(root / "fpv-summary.txt").write_text("\n".join(summary) + "\n", encoding="utf-8")
print("FPV 摘要已生成，记录到 %d 次有视频事件的 4G 拉流。" % sum(k[1] == "4G" for k in groups))
PY_FPV
}

MODE=${1:-help}
PROFILE=rouke
case "$MODE" in
    ssh-start|ssh-status|ssh-finish) run_ssh_capture "$@"; exit $? ;;
    fpv-start) MODE=start; PROFILE=fpv ;;
    fpv-report) fpv_report "${2:?请指定已导出的日志目录}"; exit $? ;;
    start|finish|status) ;;
    help|-h|--help)
        printf 'Usage: bash %s fpv-start|start|finish|status\n' "$0"
        printf 'fpv-start 采集 A8 Mini 的 local → 4G → local 切换和 Android 硬解，重新接 USB 后用 finish 导出。\n'
        printf '       bash %s fpv-report 已导出的日志目录（Python 3 离线重建摘要）\n' "$0"
        printf '       bash %s ssh-start|ssh-status|ssh-finish osdk|psdk user@host\n' "$0"
        printf 'start 重启 QGC 并在遥控器本地采集；成功后拔 USB 测试。\nfinish 重新接 USB 后导出；status 仅供连接 USB 时检查。\n'
        printf 'ssh-* 独立采集机载电脑/载荷的时间、进程、控制端口和可用日志，不需要 ADB；不修改设备时间或发送指令。\n'
        printf '可选：ANDROID_SERIAL、ROUKE_CAPTURE_SECONDS（默认 1200）、ROUKE_CAPTURE_OUTPUT_DIR（默认 HOME）、ROUKE_CAPTURE_VERBOSE_VIDEO=1（详细视频日志）。\n'
        printf 'SSH 可选：ROUKE_SSH_PORT；支持已有 SSH 配置别名，密码由 SSH 自行提示。\n'
        exit 0 ;;
    *) echo 'Unknown mode. Use help for capture commands.' >&2; exit 2 ;;
esac
for tool in adb awk tr grep mktemp tar tee date mkdir; do
    command -v "$tool" >/dev/null || { echo "Missing Ubuntu command: $tool" >&2; exit 2; }
done
DURATION=${ROUKE_CAPTURE_SECONDS:-1200}
VERBOSE_VIDEO=${ROUKE_CAPTURE_VERBOSE_VIDEO:-0}
[[ $VERBOSE_VIDEO == 0 || $VERBOSE_VIDEO == 1 ]] || { echo 'ROUKE_CAPTURE_VERBOSE_VIDEO must be 0 or 1.' >&2; exit 2; }
[[ $DURATION =~ ^[1-9][0-9]{2,3}$ ]] && (( DURATION >= 180 && DURATION <= 3600 )) || {
    echo 'ROUKE_CAPTURE_SECONDS must be 180..3600 seconds.' >&2; exit 2;
}
ADB=(adb)
[[ -z ${ANDROID_SERIAL:-} ]] || ADB+=(-s "$ANDROID_SERIAL")
SERIAL=$("${ADB[@]}" get-serialno | tr -d '\r\n')
[[ -n $SERIAL && $SERIAL != unknown ]] || { echo 'Connect and authorize one Android device; use ANDROID_SERIAL if needed.' >&2; exit 2; }
ADB=(adb -s "$SERIAL")
[[ $("${ADB[@]}" get-state | tr -d '\r') == device ]] || exit 2
REMOTE_ROOT=/sdcard/Download/QGC_Rouke_Diagnostics

"${ADB[@]}" shell sh -s -- "$MODE" "$DURATION" "$VERBOSE_VIDEO" "$PROFILE" <<'ANDROID'
set -eu
MODE=$1
DURATION=$2
VERBOSE_VIDEO=${3:-0}
PROFILE=$4
ROOT=/sdcard/Download/QGC_Rouke_Diagnostics
PACKAGE=org.mavlink.qgroundcontrol
ACTIVITY=org.mavlink.qgroundcontrol.QGCActivity
CAP=$(cat "$ROOT/current" 2>/dev/null || true)
valid_capture() {
    printf '%s\n' "$1" | grep -Eq '^/sdcard/Download/QGC_Rouke_Diagnostics/session_[0-9]{8}_[0-9]{6}_[0-9]+$'
}
valid_capture "$CAP" || CAP=''
if [ "$MODE" != start ] && [ -n "$CAP" ] && [ -f "$CAP/fpv-profile.txt" ]; then PROFILE=fpv; fi
# PID reuse protection: boot + /proc start ticks + an exact command argument.
same_process() {
    KIND=$1
    [ -n "$CAP" ] && [ -r "$CAP/$KIND.pid" ] && [ -r "$CAP/$KIND.ticks" ] || return 1
    P=$(cat "$CAP/$KIND.pid")
    case "$P" in ''|*[!0-9]*) return 1 ;; esac
    [ "$P" -gt 1 ] && kill -0 "$P" 2>/dev/null || return 1
    [ "$(cat /proc/sys/kernel/random/boot_id)" = "$(cat "$CAP/boot-id.txt")" ] || return 1
    [ "$(sed 's/.*) //' "/proc/$P/stat" 2>/dev/null | awk '{print $20}')" = "$(cat "$CAP/$KIND.ticks")" ] || return 1
    if [ "$KIND" = logger ]; then TOKEN="$CAP/logcat.txt"; else TOKEN="$CAP/recorder.sh"; fi
    tr '\000' '\n' < "/proc/$P/cmdline" | grep -Fqx "$TOKEN"
}
snapshot() {
    DEST=$1
    { date '+%Y-%m-%dT%H:%M:%S%z'; cat /proc/uptime; cat /proc/sys/kernel/random/boot_id;
      getprop ro.build.fingerprint; getprop ro.product.model; getprop ro.build.version.release;
      getprop ro.build.version.sdk; df -Pk /sdcard; } > "$CAP/device-$DEST.txt" 2>&1
    { ip addr; ip route; ip rule; ip route get 192.168.144.100; ip route get 192.168.144.110;
      if [ "$PROFILE" = fpv ]; then
          ip route get 119.45.168.211; ip route get 192.168.144.25; ip route get 192.168.144.125
      fi
      cat /proc/net/dev /proc/net/route /proc/net/udp /proc/net/udp6; } > "$CAP/network-$DEST.txt" 2>&1 || true
    dumpsys -t 3 usb > "$CAP/usb-$DEST.txt" 2>&1 || true
    dumpsys -t 3 connectivity > "$CAP/connectivity-$DEST.txt" 2>&1 || true
    dumpsys -t 3 wifi > "$CAP/wifi-$DEST.txt" 2>&1 || true
    dumpsys -t 3 ethernet > "$CAP/ethernet-$DEST.txt" 2>&1 || true
    dumpsys -t 3 media.codec > "$CAP/media-codec-$DEST.txt" 2>&1 || true
    dumpsys -t 3 media.resource_manager > "$CAP/media-resource-$DEST.txt" 2>&1 || true
}

if [ "$MODE" = status ]; then
    [ -n "$CAP" ] && [ -d "$CAP" ] || { echo 'No capture found on this controller.' >&2; exit 7; }
    echo "Device capture: $CAP"
    echo "Profile: $PROFILE"
    if same_process recorder; then echo 'recorder: running'; else echo 'recorder: not running'; fi
    if same_process logger; then echo 'logcat: running'; else echo 'logcat: not running'; fi
    cat "$CAP/heartbeat.txt" "$CAP/recorder.done" 2>/dev/null || true
    df -Pk /sdcard
    exit 0
fi
if [ "$MODE" = start ]; then
    if same_process recorder || same_process logger; then
        echo 'A capture is running. Use finish before starting another.' >&2; exit 3
    fi
    if [ -n "$CAP" ] && [ ! -f "$CAP/exported.txt" ]; then
        echo 'Previous capture has not been exported successfully. Use finish first.' >&2; exit 3
    fi
    pm path "$PACKAGE" | grep -q '^package:' || { echo 'QGC package not installed.' >&2; exit 4; }
    command -v logcat >/dev/null
    if [ -x /system/bin/nohup ]; then NOHUP=/system/bin/nohup
    elif /system/bin/toybox nohup true >/dev/null 2>&1; then NOHUP='/system/bin/toybox nohup'
    else echo 'No working nohup; do not unplug USB.' >&2; exit 4; fi
    FREE_KB=$(df -Pk /sdcard | awk 'END {print $4}')
    case "$FREE_KB" in ''|*[!0-9]*) echo 'Cannot verify free space.' >&2; exit 4 ;; esac
    [ "$FREE_KB" -ge 1048576 ] || { echo 'Need at least 1 GiB free on controller.' >&2; exit 4; }
    mkdir -p "$ROOT"
    CAP="$ROOT/session_$(date +%Y%m%d_%H%M%S)_$$"
    mkdir "$CAP"
    printf '%s\n' "$CAP" > "$ROOT/current"
    cat /proc/sys/kernel/random/boot_id > "$CAP/boot-id.txt"
    printf '%s\n' "$DURATION" > "$CAP/duration-seconds.txt"
    if [ "$PROFILE" = fpv ]; then
        printf 'A8 Mini local 192.168.144.25:8554 / 4G 119.45.168.211:52154\n' > "$CAP/fpv-profile.txt"
    fi
    snapshot start
    dumpsys -l > "$CAP/dumpsys-services.txt" 2>&1 || true
    dumpsys package "$PACKAGE" > "$CAP/package.txt" 2>&1 || true
    logcat -g > "$CAP/logd-start.txt" 2>&1 || true
    # Keep Qt's GStreamer logging bridge; do not set GST_DEBUG via an env override.
    # Keep RTSP SETUP/Transport and QGC caps/decoder/first-frame markers by
    # default; avoid per-frame decoder/jitter/GL debug during congestion tests.
    GST_LEVELS='2,rtspsrc:5'
    if [ "$VERBOSE_VIDEO" = 1 ]; then
        GST_LEVELS='2,rtspsrc:5,rtpsession:4,rtpjitterbuffer:5,rtph265depay:4,rtph264depay:4,h265parse:4,h264parse:4,decodebin3:4,amcvideodec:5,amc:4,videodecoder:4,qtsink:5,qgcsinkbin:5,qtglwidget:5,qtglutility:4,glupload:4,glcolorconvert:4'
    elif [ "$PROFILE" = fpv ]; then
        GST_LEVELS="$GST_LEVELS,rtpsession:4,rtpjitterbuffer:4,rtph264depay:4,rtph265depay:4,h264parse:4,h265parse:4,decodebin3:4,amcvideodec:4,amc:4,videodecoder:4,qtsink:4,qgcsinkbin:4,qtglwidget:4,glupload:4"
    fi
    if [ "$PROFILE" = fpv ]; then
        GST_LEVELS="$GST_LEVELS,rtspconnection:4,rtpbin:4,udpsrc:4,parsebin:4"
    fi
    printf 'profile=%s\nverbose_video=%s\ngst_debug=%s\n' "$PROFILE" "$VERBOSE_VIDEO" "$GST_LEVELS" > "$CAP/capture-profile.txt"
    VIDEO_LOGS='gcs.custom.customplugin,gcs.custom.videomanager.dualvideo,gcs.custom.video.androidh264hardwaredecoderadapter,gcs.custom.video.androidh265decoderfallback,gcs.custom.video.androidh265hardwaredecoderadapter,gcs.custom.video.androidvideodecoderpolicy,gcs.custom.video.androidvideodecoderrecovery,gcs.custom.video.a8rtsprecovery,gcs.custom.gimbal.pulledvideoresolution,qgc.comms.udplink,qgc.videomanager.videomanager,qgc.videomanager.videoreceiver.gstreamer,qgc.videomanager.videoreceiver.gstreamer.gstvideoreceiver,qgc.videomanager.videoreceiver.gstreamer.api'
    if [ "$PROFILE" = fpv ]; then
        LINK_LOGS='gcs.custom.flyviewlink,qgc.comms.tcplink,qgc.comms.linkmanager,gcs.custom.video.fpvstream'
    else
        LINK_LOGS='gcs.custom.gimbal.rouke.payload,gcs.custom.gimbal.rouke.control,gcs.custom.gimbal.rouke.trace,gcs.custom.gimbal.rouke.raw,gcs.custom.gimbal.rouke.channels,gcs.custom.gimbal.rouke.native,gcs.custom.android.unircchannel,gcs.custom.android.unircchannel.trace,qgc.android.androidserial,qgc.android.libs.qtandroidserialport.qserialport_android'
    fi
    APP_ARGS="--logging:$LINK_LOGS,$VIDEO_LOGS --gst-debug=$GST_LEVELS"
    printf '%s\n' "$APP_ARGS" > "$CAP/launch-arguments.txt"
    cat > "$CAP/recorder.sh" <<'RECORDER'
#!/system/bin/sh
# No ADB file descriptors survive the nohup launch.
CAP=$1
DURATION=$2
VERBOSE_VIDEO=${3:-0}
PROFILE=$4
PERIOD=5
if [ "$PROFILE" = fpv ]; then PERIOD=2; fi
PACKAGE=org.mavlink.qgroundcontrol
if [ "$PROFILE" = fpv ]; then
    QGC_UID=$(awk -F= '/^[[:space:]]*userId=[0-9]+$/ {print $2; exit}' "$CAP/package.txt" 2>/dev/null)
fi
printf '%s\n' "$$" > "$CAP/recorder.pid"
sed 's/.*) //' "/proc/$$/stat" | awk '{print $20}' > "$CAP/recorder.ticks"
START=$(cut -d. -f1 /proc/uptime)
stamp() { printf '%s uptime=%s wall=%s\n' "$1" "$(cut -d. -f1 /proc/uptime)" "$(date '+%Y-%m-%dT%H:%M:%S%z')" >> "$CAP/timeline.txt"; }
# Read-only kernel counters. Access may be denied on production Android;
# record that explicitly rather than interpreting unavailable data as zero.
read_proc() {
    printf 'PROC_BEGIN path=%s\n' "$1"
    if [ -r "$1" ]; then
        cat "$1" || printf 'PROC_UNAVAILABLE path=%s reason=read_error\n' "$1"
    else
        printf 'PROC_UNAVAILABLE path=%s reason=permission_or_missing\n' "$1"
    fi
}
sample_network() {
    printf '\nNET_SAMPLE uptime=%s elapsed=%s wall=%s\n' "$NOW" "$ELAPSED" "$(date '+%Y-%m-%dT%H:%M:%S%z')"
    read_proc /proc/net/dev
    printf 'PROC_BEGIN path=/proc/net/snmp section=Udp\n'
    if [ -r /proc/net/snmp ]; then
        awk '$1 == "Udp:" {print; found=1} END {if (!found) print "PROC_UNAVAILABLE path=/proc/net/snmp reason=no_udp_fields"}' /proc/net/snmp ||
            printf 'PROC_UNAVAILABLE path=/proc/net/snmp reason=read_error\n'
    else printf 'PROC_UNAVAILABLE path=/proc/net/snmp reason=permission_or_missing\n'; fi
    printf 'PROC_BEGIN path=/proc/stat section=cpu_total\n'
    if [ -r /proc/stat ]; then
        awk '$1 == "cpu" {print; found=1} END {if (!found) print "PROC_UNAVAILABLE path=/proc/stat reason=no_cpu_fields"}' /proc/stat ||
            printf 'PROC_UNAVAILABLE path=/proc/stat reason=read_error\n'
    else printf 'PROC_UNAVAILABLE path=/proc/stat reason=permission_or_missing\n'; fi
    read_proc /proc/net/softnet_stat
    if [ "$PROFILE" = fpv ]; then
        awk '$1 == "Tcp:"' /proc/net/snmp
        for HOST in 119.45.168.211 192.168.144.25 192.168.144.125; do
            printf 'ROUTE %s ' "$HOST"; ip route get "$HOST"
        done
        # Android selects routes by UID. Inspect routing and neighbor tables
        # locally, without opening a second TCP connection to either service.
        if [ -n "$QGC_UID" ]; then
            printf 'APP_ROUTE 119.45.168.211 '
            ip route get 119.45.168.211 uid "$QGC_UID" 2>&1
        fi
        ip -4 neigh show | awk '$2 == "dev" {print "NEIGH", $1, $3, $NF}'
    fi
    APP_PIDS=$(pidof "$PACKAGE" 2>/dev/null || true)
    if [ -z "$APP_PIDS" ]; then printf 'APP_UNAVAILABLE package=%s reason=no_pid\n' "$PACKAGE"; fi
    for P in $APP_PIDS; do
        printf 'APP_SAMPLE pid=%s\n' "$P"
        read_proc "/proc/$P/stat"
        if [ -r "/proc/$P/status" ]; then
            awk '/^(Name|Uid|Threads):/ {print}' "/proc/$P/status" || true
        else printf 'PROC_UNAVAILABLE path=/proc/%s/status reason=permission_or_missing\n' "$P"; fi
    done
}
stamp CAPTURE_BEGIN_USB_CONNECTED
log -p i -t QGC_ROUKE_CAPTURE "CAPTURE_BEGIN $CAP" 2>/dev/null || true
# ~512 MiB ring, all PIDs retained (MediaCodec services and crashes matter).
logcat -b main -b system -b crash -b events -v threadtime -T 1 \
    -f "$CAP/logcat.txt" -r 16384 -n 31 '*:V' &
LOGGER=$!
printf '%s\n' "$LOGGER" > "$CAP/logger.pid"
sed 's/.*) //' "/proc/$LOGGER/stat" | awk '{print $20}' > "$CAP/logger.ticks"
REASON=logger_exited
I=0
LAST_USB=''
while kill -0 "$LOGGER" 2>/dev/null; do
    NOW=$(cut -d. -f1 /proc/uptime)
    ELAPSED=$((NOW - START))
    if [ -f "$CAP/stop" ]; then REASON=finish_requested; break; fi
    if [ "$ELAPSED" -ge "$DURATION" ]; then REASON=duration_limit; break; fi
    printf 'uptime=%s elapsed=%s remaining=%s\n' "$NOW" "$ELAPSED" "$((DURATION - ELAPSED))" > "$CAP/heartbeat.txt"
    {
        printf '\nuptime=%s elapsed=%s wall=%s usb.config=%s usb.state=%s\n' "$NOW" "$ELAPSED" "$(date '+%Y-%m-%dT%H:%M:%S%z')" "$(getprop sys.usb.config)" "$(getprop sys.usb.state)"
    } >> "$CAP/progress.txt" 2>&1
    sample_network >> "$CAP/network-stats.txt" 2>&1
    # Configuration props alone do NOT prove that the physical cable is connected.
    for STATE in /sys/class/android_usb/android0/state /sys/class/udc/*/state; do
        [ -r "$STATE" ] || continue
        USB=$(cat "$STATE" 2>/dev/null) || continue
        if [ "$USB" != "$LAST_USB" ]; then
            stamp "USB_SYSFS_$USB"; LAST_USB=$USB
            if [ "$PROFILE" = fpv ]; then log -p i -t QGC_FPV_CAPTURE "USB_SYSFS_$USB" 2>/dev/null || true; fi
        fi
        break
    done
    if [ "$((I % 3))" -eq 0 ]; then
        {
            printf '\nuptime=%s elapsed=%s\n' "$NOW" "$ELAPSED"
            ip addr; ip route; ip route get 192.168.144.100; ip route get 192.168.144.110
            if [ "$VERBOSE_VIDEO" = 1 ]; then dumpsys -t 2 usb; fi
        } >> "$CAP/network-progress.txt" 2>&1
    fi
    if [ "$PROFILE" = fpv ] || [ "$((I % 3))" -eq 0 ]; then
        {
            printf '\nSOCKET_SAMPLE uptime=%s elapsed=%s wall=%s\n' "$NOW" "$ELAPSED" "$(date '+%Y-%m-%dT%H:%M:%S%z')"
            read_proc /proc/net/udp
            read_proc /proc/net/udp6
            if [ "$PROFILE" = fpv ]; then
                for TABLE in /proc/net/tcp /proc/net/tcp6; do
                    printf 'PROC_BEGIN path=%s remote_ports=62154,52154,8554\n' "$TABLE"
                    awk 'BEGIN {ports=sprintf(":(%04X|%04X|%04X)$",62154,52154,8554)}
                         NR==1 || toupper($3) ~ ports' "$TABLE" || printf 'PROC_UNAVAILABLE path=%s\n' "$TABLE"
                done
            fi
        } >> "$CAP/socket-queues.txt" 2>&1
        FREE_KB=$(df -Pk /sdcard | awk 'END {print $4}')
        case "$FREE_KB" in ''|*[!0-9]*) ;; *)
            if [ "$FREE_KB" -lt 262144 ]; then REASON=low_storage; break; fi ;;
        esac
    fi
    if { [ "$PROFILE" = fpv ] && [ "$((I % 10))" -eq 0 ]; } ||
       { [ "$PROFILE" != fpv ] && [ "$VERBOSE_VIDEO" = 1 ] && [ "$((I % 6))" -eq 0 ]; }; then
        # Unsupported/permission errors are retained; root is not required.
        dumpsys -t 3 media.codec > "$CAP/media-codec-$I.txt" 2>&1 || true
        dumpsys -t 3 media.resource_manager > "$CAP/media-resource-$I.txt" 2>&1 || true
        dumpsys -t 3 connectivity > "$CAP/connectivity-$I.txt" 2>&1 || true
    fi
    if [ "$ELAPSED" -ge 25 ] && [ ! -f "$CAP/startup-logcat.txt" ]; then
        logcat -b main -b system -b crash -d -v threadtime \
            -f "$CAP/startup-logcat.txt" '*:V' 2> "$CAP/startup-ring-error.txt" || true
    fi
    I=$((I + 1))
    # Aim for the selected cadence without counting sampling work twice. A slow
    # platform command can still delay a sample; always use recorded uptime.
    WAIT=$((NOW + PERIOD - $(cut -d. -f1 /proc/uptime)))
    [ "$WAIT" -gt 0 ] || WAIT=1
    sleep "$WAIT"
done
stamp "CAPTURE_END_$REASON"
log -p i -t QGC_ROUKE_CAPTURE "CAPTURE_END $REASON $CAP" 2>/dev/null || true
TICKS=$(sed 's/.*) //' "/proc/$LOGGER/stat" 2>/dev/null | awk '{print $20}')
if [ -n "$TICKS" ] && [ "$TICKS" = "$(cat "$CAP/logger.ticks")" ] && \
    tr '\000' '\n' < "/proc/$LOGGER/cmdline" | grep -Fqx "$CAP/logcat.txt"; then
    kill -TERM "$LOGGER" 2>/dev/null || true
fi
wait "$LOGGER" 2>/dev/null || true
logcat -b main -b system -b crash -b events -d -v threadtime \
    -f "$CAP/logcat-tail.txt" '*:V' 2> "$CAP/tail-error.txt" || true
printf '%s\n' "$REASON" > "$CAP/recorder.done"
RECORDER
    $NOHUP /system/bin/sh "$CAP/recorder.sh" "$CAP" "$DURATION" "$VERBOSE_VIDEO" "$PROFILE" \
        </dev/null > "$CAP/recorder.stdout.txt" 2> "$CAP/recorder.stderr.txt" &
    sleep 2
    same_process recorder && same_process logger || { echo 'Recorder failed; do not unplug. Use finish to collect errors.' >&2; exit 5; }
    am force-stop "$PACKAGE"
    am start -W -n "$PACKAGE/$ACTIVITY" --es applicationArguments "$APP_ARGS" > "$CAP/app-start.txt" 2>&1
    if grep -Ei 'Error:|Exception|does not exist|unable to resolve' "$CAP/app-start.txt"; then exit 6; fi
    I=0
    while ! pidof "$PACKAGE" >/dev/null 2>&1 && [ "$I" -lt 10 ]; do sleep 1; I=$((I + 1)); done
    pidof "$PACKAGE" > "$CAP/app-pid-start.txt" || { echo 'QGC did not stay running; use finish.' >&2; exit 6; }
    # Verify the installed APK, not just that a process with this name exists.
    # Older APKs accept the flags but cannot emit the three control trace streams.
    APP_PID=$(awk '{print $1}' "$CAP/app-pid-start.txt")
    I=0
    while :; do
        if [ "$PROFILE" = fpv ]; then
            sleep 2
            while [ "$I" -lt 6 ]; do
                logcat -b main -d -v threadtime --pid="$APP_PID" '*:V' \
                    > "$CAP/app-diagnostic-readiness.txt" 2> "$CAP/app-diagnostic-readiness-error.txt" || true
                if grep -q 'FPV_DIAGNOSTICS schema=2' "$CAP/app-diagnostic-readiness.txt"; then
                    echo 'FPV_DIAGNOSTICS schema=2' > "$CAP/diagnostics-schema.txt"
                    echo 'FPV 增强诊断已启用（schema=2）。'
                    break
                fi
                sleep 1
                I=$((I + 1))
            done
            if [ ! -f "$CAP/diagnostics-schema.txt" ]; then
                echo '未看到 FPV 增强诊断标记。请核对已安装本版 APK；仍会保存原始日志。' >&2
            fi
            pidof "$PACKAGE" | grep -qw "$APP_PID" || { echo 'QGC exited during startup. Use finish.' >&2; exit 6; }
            log -p i -t QGC_FPV_CAPTURE "READY_TO_UNPLUG pid=$APP_PID" 2>/dev/null || true
            break
        fi
        logcat -b main -d -v threadtime --pid="$APP_PID" '*:V' \
            > "$CAP/app-diagnostic-readiness.txt" 2> "$CAP/app-diagnostic-readiness-error.txt" || true
        if awk 'index($0, "ROUKE_DIAGNOSTICS schema=5 msgid=53022 len=132 crc=37") && /(^|[[:space:]])reservePolicy=ignored([[:space:]]|$)/ {found=1} END {exit !found}' "$CAP/app-diagnostic-readiness.txt"; then
            printf 'schema=5 reservePolicy=ignored verified for QGC pid=%s\n' "$APP_PID" > "$CAP/diagnostics-schema.txt"
            break
        fi
        if [ "$I" -ge 20 ]; then
            echo '未检测到新版 APK 的 schema=5 / reservePolicy=ignored 标记，暂不要拔 USB。可能是旧 APK 或 QGC 未完成启动。' >&2
            echo '先执行 finish 导出启动日志；将本地 custom 改动同步到构建电脑、重新构建安装后再 start。' >&2
            exit 10
        fi
        sleep 1
        I=$((I + 1))
    done
    logcat -b main -b system -b crash -d -v threadtime -f "$CAP/app-launch-ring.txt" '*:V' 2> "$CAP/app-launch-ring-error.txt" || true
    printf 'READY_TO_UNPLUG uptime=%s wall=%s\n' "$(cut -d. -f1 /proc/uptime)" "$(date '+%Y-%m-%dT%H:%M:%S%z')" >> "$CAP/timeline.txt"
    echo "Device capture: $CAP"
else
    [ -n "$CAP" ] && [ -d "$CAP" ] || { echo 'No capture found on this controller.' >&2; exit 7; }
    if [ ! -f "$CAP/usb-return.txt" ]; then
        if [ "$PROFILE" = fpv ]; then log -p i -t QGC_FPV_CAPTURE 'USB_RETURN_FINISH' 2>/dev/null || true; fi
        { date '+%Y-%m-%dT%H:%M:%S%z'; cat /proc/uptime; } > "$CAP/usb-return.txt"
        printf 'USB_RETURN_FINISH uptime=%s wall=%s\n' "$(cut -d. -f1 /proc/uptime)" "$(date '+%Y-%m-%dT%H:%M:%S%z')" >> "$CAP/timeline.txt"
    fi
    touch "$CAP/stop"
    I=0
    while same_process recorder && [ "$I" -lt 40 ]; do sleep 1; I=$((I + 1)); done
    if same_process recorder; then
        echo 'Recorder is still finalizing. Run finish again shortly; evidence is preserved.' >&2; exit 8
    fi
    # Recover a logger orphaned by a dead recorder, without killing another tool.
    if same_process logger; then
        kill -TERM "$(cat "$CAP/logger.pid")" 2>/dev/null || true
        sleep 2
        same_process logger && { echo 'Logger is still stopping. Retry finish.' >&2; exit 8; }
    fi
    if [ ! -f "$CAP/recorder.done" ]; then
        echo 'WARNING: recorder did not finalize normally; exporting partial evidence.' >&2
        printf 'missing recorder.done; inspect boot IDs, heartbeat and recorder stderr\n' > "$CAP/incomplete-capture.txt"
    fi
    snapshot finish
    logcat -b main -b system -b crash -b events -d -v threadtime -f "$CAP/logcat-ring-after.txt" '*:V' 2> "$CAP/ring-error.txt" || true
    logcat -g > "$CAP/logd-finish.txt" 2>&1 || true
fi
ANDROID

CAP=$("${ADB[@]}" shell cat "$REMOTE_ROOT/current" | tr -d '\r\n')
[[ $CAP =~ ^/sdcard/Download/QGC_Rouke_Diagnostics/session_[0-9]{8}_[0-9]{6}_[0-9]+$ ]] || exit 7
if [[ $MODE == status ]]; then exit 0; fi
if [[ $MODE == start ]]; then
    # Verify after the original ADB shell exits, using a separate connection.
    "${ADB[@]}" shell sh -s -- "$CAP" <<'VERIFY'
set -eu
CAP=$1
[ "$(cat /proc/sys/kernel/random/boot_id)" = "$(cat "$CAP/boot-id.txt")" ]
for KIND in recorder logger; do
    PID=$(cat "$CAP/$KIND.pid")
    case "$PID" in ''|*[!0-9]*) exit 1 ;; esac
    [ "$PID" -gt 1 ] && kill -0 "$PID"
    [ "$(sed 's/.*) //' "/proc/$PID/stat" | awk '{print $20}')" = "$(cat "$CAP/$KIND.ticks")" ]
    if [ "$KIND" = recorder ]; then TOKEN="$CAP/recorder.sh"; else TOKEN="$CAP/logcat.txt"; fi
    tr '\000' '\n' < "/proc/$PID/cmdline" | grep -Fqx "$TOKEN"
done
[ -s "$CAP/logcat.txt" ]
pidof org.mavlink.qgroundcontrol >/dev/null
VERIFY
    printf '\n采集已启动并通过独立 ADB 会话检查。现在拔掉 USB，再等链路恢复后测试。\n'
    if [[ $PROFILE == fpv ]]; then
        printf '保持 QGC 前台和设备供电。local 下观察 A8 Mini 约 30 秒，切到 4G 保持 90 秒（黑屏时也等待），切回 local 再观察 30 秒。\n'
        printf '采集上限 %s 秒。最后接回 USB，运行 bash "%s" finish\n' "$DURATION" "$0"
        exit 0
    fi
    printf '无人机和机载电脑保持供电，QGC 保持前台；本命令只重启了 QGC。载荷按本轮测试保持断开或接入。\n'
    printf '校时测试：载荷断开/接入分别采集一组；观察自动校时，再手动同步一次，记录界面结果和机载电脑实际 date。\n'
    printf '机载电脑 SSH 采集应在本命令之前启动；SSH 日志包与本次 QGC 包一起提交。\n'
    printf '采集上限 %s 秒，从启动计时。USB 插着时无画面不作为视频故障证据。\n' "$DURATION"
    printf '测试完成再接回 USB，执行：bash "%s" finish\n' "$0"
    exit 0
fi

OUTPUT_ROOT=${ROUKE_CAPTURE_OUTPUT_DIR:-$HOME}
mkdir -p "$OUTPUT_ROOT"
LOCAL=$(mktemp -d "$OUTPUT_ROOT/rouke-diagnostics-$(date +%Y%m%d-%H%M%S)-XXXXXX")
printf '%s\n' "$SERIAL" > "$LOCAL/adb-serial.txt"
{ date '+%Y-%m-%dT%H:%M:%S%z'; date -u; adb version; } > "$LOCAL/host.txt"
printf '%s\n' "$CAP" > "$LOCAL/remote-path.txt"
"${ADB[@]}" pull "$CAP" "$LOCAL/device"
if [[ -f $LOCAL/device/fpv-profile.txt ]]; then
    if ! fpv_report "$LOCAL"; then
        printf 'FPV 摘要生成失败，原始日志仍会打包。可安装 Python 3 后运行 fpv-report 重建。\n' >&2
    fi
else
cat > "$LOCAL/observation.txt" <<'NOTES'
请保留原始日志，填写此表后重新打包整个目录：
APK/代码提交：
遥控器型号/Android版本：
无人机和机载电脑是否全程持续供电：
本轮载荷状态（整机断电/通信断开/仅相机未就绪/正常连接）：
启动顺序、冷启动未连接或启动后断开（说明实际操作）：
机载电脑/载荷 SSH 日志包文件名：
QGC 本机时间和时区、机载电脑校时前 date（含时区）：
自动校时：出现的时间、目标设备、界面结果：
手动校时：点击时间、目标设备、本机提交时间、等待后的完整结果文字：
如重复点击：每次时间和结果（包括未收到回执/设备拒绝/已确认）：
SSH 查看机载电脑 date 的时间、实际输出、稍后是否又变回：
拔 USB 时间 / 重新插 USB 时间（注明使用手机还是遥控器时钟）：
拔线后链路恢复时间 / 始终未恢复：
视频状态（A8/Rouke是否拉流，是否中途切换）：
如同时测试视频：无视频/开Rouke/关Rouke各阶段时间、首帧及异常表现：
如同时测试相机参数：读取/应用时间、原值、目标值、结果：
如同时测试遥控：CH11/12/14操作时间、通道值、实际转动/回中表现：
是否切后台/录屏/改IP或视频设置/重启QGC：
商家同期日志或抓包（若有，注明对应设备与时间）：
NOTES
shopt -s nullglob
LOGS=()
declare -A SEEN_LOGS=()
for file in "$LOCAL"/device/logcat.txt* "$LOCAL"/device/*-logcat.txt "$LOCAL"/device/*-ring.txt "$LOCAL"/device/logcat-tail.txt "$LOCAL"/device/logcat-ring-after.txt "$LOCAL"/device/app-diagnostic-readiness.txt; do
    if [[ -f $file && -z ${SEEN_LOGS[$file]:-} ]]; then
        LOGS+=("$file")
        SEEN_LOGS[$file]=1
    fi
done
INDEX_NOTE='索引保留文件名/行号；轮转文件编号不是时间顺序，ring/tail 可能与原日志重叠。未命中不等于设备无事件。'
printf '%s\n' "$INDEX_NOTE" > "$LOCAL/index-readme.txt"
cat >> "$LOCAL/index-readme.txt" <<'FIELDS'

schema=5 / reservePolicy=ignored：接收 reserve 只记录、不作为拒绝条件，发送保持 0。
index-time-sync.txt 优先查看 ROUKE_TIME_SYNC 的 target/trigger/result/code/serial，
并对照 time_sync 请求中的六个时间字段与分片写入结果。pending 只表示本地提交；
ROUKE_RX 的 time_sync source=osdk/psdk 表示相应设备回执进入业务处理；
旧版 result=uncertain 可能遮盖 code=0 或 code=1，务必保留同一行 code。
code=0 表示设备报告成功，实际 Linux 时钟是否更新需同时看 SSH 包的
clock-samples.txt/snapshot-finish.txt。每台设备按自身 boot+uptime 排序，
跨设备结合共同请求/回执和操作记录对应，不能直接相减两台设备的 uptime。
SSH 包中的 MISSING/权限错误表示该项未采到，不表示没有报文或没有进程。

ROUKE_RX_CONFIG 记录 session、端点及本地端口；同 session/report 的
ROUKE_RX_SNAPSHOT / TRANSPORT / INNER 为一次周期或超时快照。
ROUKE_RX_RELAY_FIRST 表示配置端点第一次送来 CRC 通过的 MAVLink 2 / 53022，
此时还未检查 relay 字段和内层。ROUKE_RX cmd 表示完整内层通过方向/地址检查，
命令是否成功仍看 ack/accepted/pendingMatch 及 ROUKE_RX_RESULT success。
SNAPSHOT 的 ageMs/gapMs/last*Ms 单位为毫秒；last*Ms=-1 表示从未发生。
gapMs 是距上次任意快照（含 configured/timeout）的间隔；周期日志缺失或变长
不等于零收包，需结合日志覆盖、进程存活及 CPU/事件循环调度判断。
TRANSPORT 的 udp/bytes/peer/rejectAddress/rejectPort/badCrc/incomplete/other/relay/
invalidRelay 等是会话累计；bytes 单位为字节，relay 在内层检查前累计。
INNER 的 valid/matched/rejectRoute/rejectPayload 等是累计；pending 为当前重组流数。
valid 为完整合法信封，matched 为进一步通过方向/地址检查；都不等于参数请求成功。
日志索引可重复包含 ring/tail；coverage 的命中行数只是覆盖情况，不是网络报文数。

index-53022-raw.txt 为 QGC 入口观察，不是网卡 pcap：
ROUKE_WIRE_RX 记录通过 MAVLink CRC 的 53022 字段，lane=payload 是独立控制 UDP
socket（在远端来源及内层业务过滤前观察）；lane=native 是原生 MAVLink 已解析入口。
payload 的 peer/localPort/peerMatch 定位回到哪个 socket，native 的 channel/linkType/
udpConfiguredLocalPort/logReplay 定位原生链路；native 不提供已验证的远端 UDP 源地址。
native 的 WIRE_TOTAL 带 liveOnly=1，按观察会话汇总所有非回放原生链路，不是逐 link 计数；
旧 ROUKE_NATIVE_RX 仍可能含 logReplay=1，仅其非回放记录可作为实时证据。
sys/comp/seq/len/checksum 是外层信息；payload/reserve/dataLen 是 53022 字段，reserve 为十六进制。
ROUKE_WIRE_DATA 按 offset 拼接有效 data；独立 socket 的 ROUKE_WIRE_FRAME 直接取
已收 UDP 数据报内的真实 MAVLink 帧字节（representation=udp-bytes），不含以太网/IP/UDP头。
原生入口只有解码消息，representation=decoded，ROUKE_WIRE_PAYLOAD 输出外层 payload，
不伪称线上完整帧。每行最多 48 字节 HEX，用 lane/session/sample 关联，再按 offset 排序。
ROUKE_WIRE_TOTAL 每秒输出 valid53022/reserveA1/reserveC1/a1Heartbeat/c1AckTail/
peerRejected/emitted/suppressed/cap，累计量按同进程、同 lane/session 比较阶段增量。
reserveA1/reserveC1 只统计该 reserve；sampleMatch 与 a1Heartbeat/c1AckTail 要求
payload_addr=0、reserve、data_len 和完整 data 字节都与商家样例相同，不只是长度相同。
C1 尾片必须与同源首片重组成完整内层帧，才能确认命令并进入 ACK 匹配。
payload 样例命中说明该报文已到独立 socket，不能把这一报文归因为视频拥塞丢失；
native 命中只证明原生链路收到，不证明独立控制 socket 收到。
decision=outer-pass 只表示通过初步外层检查，后续业务结果看 INNER/ROUKE_RX_RESULT。
两个 lane 可能观察同一网络流量的副本，不能相加当作唯一网卡报文总数。
详细样本按 reserve 分类限速，每入口最多 4 个/秒、总上限 240；超过限额仍累计 TOTAL，
因此缺少某一时刻的 HEX 不等于未收到，不能用 RX 命中行数代替 TOTAL 计数。
合法的 A1 heartbeat 内层帧可刷新在线状态，但不是参数 ACK；raw 样例命中不等于参数请求成功。
坏 CRC、未到 QGC socket 或日志覆盖范围外的字节不能由这些记录证明，需要网卡抓包补证。

index-network.txt 汇集下列原始采样及 qgc.comms.udplink / UDP Adding target 日志（文件名/行号保留）：
原生 UDP 日志记录本地绑定端口和自动学习目标，只说明 QGC 端配置/目标发现，不证明 AI 盒子已改变回程路由。
network-stats.txt：约每 5 秒；NET_SAMPLE 的 uptime/elapsed 单位为秒，wall 为设备时钟。
/proc/net/dev：每个网卡 RX/TX bytes/packets/errs/drop 等累计计数，按标题列读取。
/proc/net/snmp：Udp 标题与下一行数值对应，关注 InDatagrams/OutDatagrams/InErrors/
RcvbufErrors/SndbufErrors/NoPorts；这些是网络命名空间累计值，不是 QGC 专属丢包。
/proc/stat 的 cpu：全机 CPU 累计 tick；/proc/PID/stat 的 utime/stime 为进程 CPU tick，
starttime 可区分 PID 重用；同 PID、同 starttime 的样本才可计算增量。
/proc/net/softnet_stat：每 CPU 一行十六进制，前三列为 processed/dropped/time_squeeze；
属于内核收包处理累计统计，不直接证明链路哪端丢了 53022。
socket-queues.txt：约每 15 秒；/proc/net/udp{,6} 的 tx_queue:rx_queue 是十六进制队列，
尾列 drops 为该 socket 的累计丢弃，结合 local_address、uid、inode 及本次 QGC localPort 关联。
Android 可能禁止读取以上文件；PROC_UNAVAILABLE 表示不可取得，不能解释为零。
network-progress/start/finish：地址和路由快照。USB 连接期间路由与正式测试阶段可能不同。
分析时按 uptime 与 observation 的开/关视频阶段比较增量，不直接比较累计总量；
接口重建、设备重启或计数下降需重新取基线。默认不输出 AMC 逐帧日志，详细模式由 capture-profile.txt 标识。
FIELDS
NETWORK_LOGS=("$LOCAL"/device/network-stats.txt "$LOCAL"/device/socket-queues.txt "$LOCAL"/device/network-progress.txt "$LOCAL"/device/network-start.txt "$LOCAL"/device/network-finish.txt)
: > "$LOCAL/index-network.txt"
for file in "${NETWORK_LOGS[@]}"; do
    [[ ! -f $file ]] || grep -nH '^' "$file" >> "$LOCAL/index-network.txt" || true
done
coverage() { printf '%s\n' "$*" | tee -a "$LOCAL/coverage.txt"; }
coverage '这是日志覆盖提示，不是自动诊断或零断流结论。'
if [[ -f $LOCAL/device/diagnostics-schema.txt ]] && grep -Fq 'schema=5 reservePolicy=ignored verified' "$LOCAL/device/diagnostics-schema.txt"; then
    coverage 'FOUND Rouke schema=5 reservePolicy=ignored（本次启动已确认入口诊断及reserve接收策略；不代表三链路已通过）'
else
    coverage 'WARNING: 启动时未验证新版 APK 诊断能力；检查 app-diagnostic-readiness.txt，不能据缺少明细推断控制未发送。'
fi
if (( ${#LOGS[@]} )); then
    grep -nHEi 'qgc\.comms\.udplink|UDP Adding target:' "${LOGS[@]}" >> "$LOCAL/index-network.txt" || true
    grep -nHEi 'videomanager|gcs\.custom\.video|pulledvideoresolution|192\.168\.144\.100|secondaryVideoContent|Secondary |androidh265|androidvideodecoder|Negotiated compressed video|source frame|decoder.*frame|sink.*frame|amcvid|MediaCodec|CCodec|ACodec|qml6|qt6gl|rtspsrc|not-negotiated' "${LOGS[@]}" > "$LOCAL/index-video.txt" || true
    grep -nHEi 'rouke\.(payload|trace|raw|native)|ROUKE_(TX|RX|WIRE|NATIVE_RX|TIME_SYNC)|Rouke UDP|Rouke command|53022|lr1_|get_sdcard_capacity|gimbal_speed_ctrl|payloadAddress' "${LOGS[@]}" > "$LOCAL/index-payload.txt" || true
    grep -nHEi 'ROUKE_TIME_SYNC|time_sync|get_version|ROUKE_RX_CONFIG|ROUKE_DIAGNOSTICS' "${LOGS[@]}" > "$LOCAL/index-time-sync.txt" || true
    grep -nHE 'ROUKE_WIRE_(RX|DATA|FRAME|PAYLOAD|TOTAL)|ROUKE_RX_CONFIG|ROUKE_DIAGNOSTICS' "${LOGS[@]}" > "$LOCAL/index-53022-raw.txt" || true
    grep -nHEi 'unirc|rouke\.channels|ROUKE_RC|CH11|CH12|CH14|gimbal_speed_ctrl|gimbal_center|UART2|SDK_ROUTE' "${LOGS[@]}" > "$LOCAL/index-rc.txt" || true
    for marker in 'Negotiated compressed video source caps' 'gcs.custom.gimbal.rouke.payload' 'gcs.custom.android.unircchannel' 'ROUKE_TX' 'ROUKE_TIME_SYNC' 'ROUKE_WIRE_TOTAL' 'ROUKE_WIRE_RX' 'ROUKE_RX_RELAY_FIRST' 'ROUKE_RX_TRANSPORT' 'ROUKE_RX_INNER' 'ROUKE_RX cmd ' 'ROUKE_RX_RESULT' 'ROUKE_RC'; do
        if grep -Eql "$marker" "${LOGS[@]}"; then coverage "FOUND $marker"
        else coverage "MISSING $marker（可能未操作、日志未启用、旧 APK、链路未到该阶段或日志被覆盖）"; fi
    done
    for marker in 'ROUKE_RX_RELAY_FIRST' 'ROUKE_RX cmd '; do
        COUNT=$(awk -v marker="$marker" 'index($0, marker) {n++} END {print n+0}' "${LOGS[@]}")
        coverage "INDEX_LINES $marker=$COUNT（可能含重复快照，仅表示日志覆盖；报文累计量看 TRANSPORT/INNER）"
    done
    coverage '默认关闭 AMC/GL 逐帧 debug；视频判断结合 QGC codec、decoder/sink 首帧和错误。'
    coverage '53022 HEX 有限采样；A/B/C阶段样例接收数量看同lane/session的WIRE_TOTAL增量，日志索引行数不是包数。'
else
    coverage 'WARNING: 没有 logcat 文件，只能检查采集器/启动错误。'
fi
for file in network-stats.txt socket-queues.txt; do
    if [[ -s $LOCAL/device/$file ]]; then coverage "FOUND $file（不可读项保留 PROC_UNAVAILABLE）"
    else coverage "MISSING $file（本次未取得该阶段采样）"; fi
done
[[ ! -f $LOCAL/device/logcat.txt.31 ]] || coverage 'WARNING: 已达到轮转容量，采集开头可能被覆盖；检查 startup/launch ring 与 timeline。'
[[ -f $LOCAL/device/recorder.done ]] || coverage 'WARNING: 缺少正常结束标记，本次是部分证据。'
fi
tar -czf "$LOCAL.tar.gz" -C "$(dirname "$LOCAL")" "$(basename "$LOCAL")"
tar -tzf "$LOCAL.tar.gz" >/dev/null
printf '\n日志压缩包：%s.tar.gz\n原始目录：%s\n遥控器原件保留：%s\n' "$LOCAL" "$LOCAL" "$CAP"
# A failed pull/archive must not unlock the next start and orphan this capture.
if ! "${ADB[@]}" shell sh -s -- "$CAP" <<'EXPORTED'
set -eu
CAP=$1
[ "$(cat /sdcard/Download/QGC_Rouke_Diagnostics/current)" = "$CAP" ]
printf 'archive exported successfully\n' > "$CAP/exported.txt"
EXPORTED
then
    printf '本地压缩包已生成，但遥控器导出标记未写入。接好 USB 后再次 finish 即可；原件保留。\n' >&2
    exit 9
fi
if [[ -f $LOCAL/device/fpv-profile.txt ]]; then
    printf '请提供本次 tar.gz，并说明 local、4G、切回 local 三个阶段的画面情况。\n'
else
    printf '请填写 observation.txt；更新后重新打包目录，再提供整个压缩包。\n'
fi
