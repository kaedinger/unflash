#!/bin/bash
# tests/run.sh - unflash tests on a fake stick, without root and without Unraid.
# Usage: tests/run.sh <path to unflash>
# With passwordless sudo (CI), one more test runs on a real vfat image (O_DIRECT reads).
set -u

U=$(realpath "${1:?usage: $0 <unflash>}")
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
trap '[ -n "${KEEP:-}" ] && echo "kept $T" || rm -rf -- "$T"' EXIT
# killed by the CI's timeout: what was running, and the log
trap 'echo "--- killed; running:"; ps -eo pid,etime,args | grep -E "unflash|rclone" | grep -v grep; echo "--- log:"; tail -60 "$T/unflash.log"; exit 124' TERM

B=$T/boot; D=$B/config/plugins/unflash; MNT=$T/mnt; TGT=$MNT/user/backups
export UNFLASH_BOOT=$B UNFLASH_RUN=$T/run UNFLASH_LOG=$T/unflash.log UNFLASH_SYSLOG=$T/syslog UNFLASH_MOUNTS=$T/mounts
export UNFLASH_DEFAULTS=$ROOT/usr/local/emhttp/plugins/unflash/unflash.cfg.default
export UNFLASH_EXEC_DIR=$T/exec UNFLASH_NOTIFY=$T/notify UNFLASH_UPDATE_CRON=$T/update_cron UNFLASH_CRONTAB=$T/crontab UNFLASH_MNT=$MNT UNFLASH_OS_VERSION=$T/unraid-version
cat > "$T/notify" <<'STUB'
#!/bin/bash
while getopts "e:s:d:i:" o; do case $o in s) S=$OPTARG;; d) D=$OPTARG;; i) I=$OPTARG;; esac; done
echo "$I|$S|$D" >> "${0%/*}/notified"
STUB
# like Unraid's own (7.4.1): "#/bin/bash", no "!", so it only runs through a shell
printf '#/bin/bash\necho ran >> "${0%%/*}/cron_updated"\ncat "${0%%/*}"/boot/config/plugins/*/*.cron > "${0%%/*}/crontab"\n' > "$T/update_cron"
chmod +x "$T/notify" "$T/update_cron"
N=$T/notified

FAILS=0
ok()   { echo "ok   $1"; }
fail() { echo "FAIL $1"; FAILS=$((FAILS + 1)); return 1; }
check() { local t0=$SECONDS; if eval "$2"; then ok "$1"; else fail "$1"; fi; [ $((SECONDS - t0)) -gt 3 ] && { echo "     ($((SECONDS - t0)) s)"; [ -n "${CI:-}" ] && ps -eo pcpu,ni,etime,comm --sort=-pcpu | head -6; }; true; }
# a value from the status: st health, st targets.0.versions.0.status
st()   { "$U" status | python3 -c "
import sys, json
v = json.load(sys.stdin)
for k in sys.argv[1].split('.'): v = v[int(k)] if k.isdigit() else v[k]
print(v)" "$1"; }
alarms() { "$U" status | python3 -c 'import sys,json; d=json.load(sys.stdin); print(" ".join(sorted(a["kind"]+":"+a["path"] for a in d["alarms"])))'; }
corrupt() {   # change one byte, keep the date: what a failing stick does
    local f=$1 m; m=$(stat -c %Y "$f")
    printf '\x5a' | dd of="$f" bs=1 seek="${2:-10}" conv=notrunc 2>/dev/null
    touch -d "@$m" "$f"
}
mounts() { printf '/dev/sdz1 %s vfat %s 0 0\nshfs %s fuse.shfs rw 0 0\n' "$B" "${1:-rw,noatime}" "$MNT/user" > "$T/mounts"; }

# ---- a stick ---------------------------------------------------------------------------------
mkdir -p "$B/config/plugins/demo" "$B/previous" "$B/syslinux" "$TGT" "$T/run"
head -c 2000000 /dev/urandom > "$B/bzimage"; head -c 3000000 /dev/urandom > "$B/bzroot"
for f in bzimage bzroot; do sha256sum "$B/$f" | cut -c1-64 > "$B/$f.sha256"; done
echo 'NAME="Tower"' > "$B/config/ident.cfg"; echo super > "$B/config/super.dat"; echo key > "$B/config/Pro.key"
echo 'x=1' > "$B/config/disk.cfg"; echo old > "$B/previous/bzroot"; echo 'default menu' > "$B/syslinux/syslinux.cfg"
head -c 50000 /dev/urandom > "$B/config/plugins/demo/demo-1.0.txz"
SHA=$(sha256sum "$B/config/plugins/demo/demo-1.0.txz" | cut -c1-64)
cat > "$B/config/plugins/demo.plg" <<EOF
<?xml version='1.0' standalone='yes'?>
<!DOCTYPE PLUGIN [
  <!ENTITY name    "demo">
  <!ENTITY version "1.0">
  <!ENTITY pkg     "&name;-&version;.txz">
  <!ENTITY sha     "$SHA">
]>
<PLUGIN name="&name;">
<FILE Name="/boot/config/plugins/&name;/&pkg;" Run="upgradepkg --install-new">
<URL>https://example.invalid/&pkg;</URL>
<SHA256>&sha;</SHA256>
</FILE>
</PLUGIN>
EOF
echo 'version="7.4.1"' > "$T/unraid-version"
touch "$T/syslog"
mounts

find "$B" -exec touch -d "-1 hour" {} +   # written a while ago, as on a stick in use

# ---- settings ----------------------------------------------------------------------------------
check "--version" '"$U" --version | grep -q "^unflash "'
check "page-info: defaults are valid" '"$U" page-info | grep -q "\"ok\":true" && "$U" page-info | grep -q "\"FULL_CHECK\":\"daily 04:30\""'
echo 'FULL_CHECK="sometimes"' > "$T/c.cfg"
check "page-info: a bad schedule is reported, the default used" \
    '"$U" page-info --config "$T/c.cfg" | grep -q "FULL_CHECK=..sometimes.. is not a schedule" && "$U" page-info --config "$T/c.cfg" | grep -q "\"FULL_CHECK\":\"daily 04:30\""'
echo 'TARGET_1_PATH="/etc/x"' > "$T/c.cfg"
check "page-info: a target outside /mnt is refused" '"$U" page-info --config "$T/c.cfg" | grep -q "is not a folder below /mnt"'
printf 'QUICK_CHECK="every 6h"\nFULL_CHECK="weekly sun 03:15"\nTARGET_1_PATH="%s/"\nTARGET_1_NAME="Array"\nTARGET_1_KEEP="3"\nTARGET_1_MONTHLY="0"\n' "$TGT" > "$T/c.cfg"
check "save-config: saved with a copy" '"$U" save-config < "$T/c.cfg" | grep -q "\"ok\":true" && [ -f "$D/unflash.cfg" ] && [ -f "$D/unflash.cfg.bak" ]'
check "save-config: checksum line" 'grep -q "^# sha256=" "$D/unflash.cfg"'
check "save-config: trailing slash dropped" 'grep -q "TARGET_1_PATH=\"$TGT\"" "$D/unflash.cfg"'
check "cron: quick, full, backup, verify" \
    'grep -q "^17 \*/6 \* \* \* .*check --quick --cron" "$D/unflash.cron" && grep -q "^15 3 \* \* 0 .*check --full --cron" "$D/unflash.cron" &&
     grep -q "^0 5 \* \* \* .*backup --target 1 --cron" "$D/unflash.cron" && grep -q "^30 5 1 \* \* .*verify --target 1 --cron" "$D/unflash.cron"'
check "cron: update_cron ran" '[ -s "$T/cron_updated" ]'

# ---- the first full check ------------------------------------------------------------------------
check "first full check: no alarm" '"$U" check --full 2>/dev/null && [ "$(alarms)" = "" ]'
check "snapshot and state kept as self-checked files" 'head -1 "$D/snapshot.b" | grep -q "^UNFLASH snapshot gen=1 " && [ -f "$D/state.b" ]'
check "status: health ok, files counted" '[ "$(st health)" = ok ] && [ "$(st files)" -ge 10 ]'
check "Unflash's own files are not in the snapshot" '! "$U" status >/dev/null || ! grep -q "snapshot.b" <(sed 1d "$D/snapshot.b")'

# ---- normal writes and silent changes -------------------------------------------------------------------
echo 'x=2' > "$B/config/disk.cfg"; touch -d "-1 min" "$B/config/disk.cfg"
check "a file written normally (new date): no alarm" '"$U" check --full 2>/dev/null && [ "$(alarms)" = "" ]'
corrupt "$B/config/disk.cfg" 0
check "quick check can't see a same-size change" '"$U" check --quick 2>/dev/null; [ "$(alarms)" = "" ]'
check "full check: changed without a new date is damage" '! "$U" check --full 2>/dev/null; [ "$(alarms)" = "corrupt:config/disk.cfg" ]'
check "notified as an alert" 'grep -q "^alert|Unflash: the boot stick is damaged|config/disk.cfg changed without a new date" "$N"'
check "quick check keeps the alarm" '"$U" check --quick 2>/dev/null; [ "$(alarms)" = "corrupt:config/disk.cfg" ]'
check "not notified again within a day" '[ "$(grep -c "disk.cfg" "$N")" = 1 ]'
check "status: alarm, restore not offered without a backup" '[ "$(st health)" = alarm ] && [ "$(st alarms.0.from_backup)" = False ]'
check "backup refused while there is damage" '! "$U" backup --target 1 2>/dev/null; [ -z "$(ls "$TGT/Tower" 2>/dev/null | grep zip)" ]'
check "accept: the alarm goes" '"$U" accept config/disk.cfg 2>/dev/null && [ "$(alarms)" = "" ] && "$U" check --full 2>/dev/null'

# ---- a size change under the same date: the quick check sees it ----
m=$(stat -c %Y "$B/config/super.dat"); echo more >> "$B/config/super.dat"; touch -d "@$m" "$B/config/super.dat"
check "quick check: a size change without a new date is damage" '"$U" check --quick 2>/dev/null; [ "$(alarms)" = "corrupt:config/super.dat" ]'
"$U" accept config/super.dat 2>/dev/null

# ---- a file written twice within 2 s, a check between: the same date is no sign of damage (FAT: 2 s steps) ----
echo 'a=1' > "$B/config/fast.cfg"; "$U" check --full 2>/dev/null
m=$(stat -c %Y "$B/config/fast.cfg"); echo 'a=22' > "$B/config/fast.cfg"; touch -d "@$m" "$B/config/fast.cfg"
check "written again within 2 s: quick check, no alarm" '"$U" check --quick 2>/dev/null; [ "$(alarms)" = "" ]'
check "written again within 2 s: full check, no alarm" '"$U" check --full 2>/dev/null && [ "$(alarms)" = "" ]'

# ---- backups --------------------------------------------------------------------------------------------
check "backup: written, read back, named" '"$U" backup --target 1 2>/dev/null && ls "$TGT/Tower/" | grep -q "^unflash-Tower-[0-9]\{8\}-[0-9]\{6\}\.zip$"'
Z=$(ls "$TGT"/Tower/unflash-Tower-*.zip | head -1)
check "backup: checksum file matches" '[ "$(cut -c1-64 "$Z.sha256")" = "$(sha256sum "$Z" | cut -c1-64)" ]'
check "backup: a valid zip (unzip -t)" 'unzip -tq "$Z" >/dev/null'
check "backup: previous/ and Unflash's own files left out, manifest in" \
    '! unzip -l "$Z" | grep -q "previous/" && ! unzip -l "$Z" | grep -q "snapshot\.[ab]" && unzip -l "$Z" | grep -q "config/plugins/unflash/manifest.txt"'
check "backup: content identical (python zipfile)" 'python3 - "$Z" "$B" <<EOF
import sys, zipfile, hashlib, os
z = zipfile.ZipFile(sys.argv[1]); ok = True
for i in z.infolist():
    if i.filename.endswith("manifest.txt"): continue
    if hashlib.sha256(z.read(i)).digest() != hashlib.sha256(open(os.path.join(sys.argv[2], i.filename), "rb").read()).digest(): ok = False
sys.exit(0 if ok and z.testzip() is None else 1)
EOF'
check "status: the version listed as ok" '[ "$(st targets.0.versions.0.status)" = ok ]'
check "target not mounted: not backed up, warning notified" \
    'mv "$T/mounts" "$T/m"; printf "/dev/sdz1 %s vfat rw 0 0\n" "$B" > "$T/mounts"; ! "$U" backup --target 1 2>/dev/null; r=$?; mv "$T/m" "$T/mounts"; grep -q "^warning|Unflash: backup to Array failed|.*not mounted" "$N"'

# ---- damage and restoring from a backup ----------------------------------------------------------------
corrupt "$B/bzroot" 5000
check "bz file damaged: reported against its .sha256" '! "$U" check --full 2>/dev/null; [ "$(alarms)" = "bz:bzroot" ]'
check "status: restore from backup and from the release offered" '[ "$(st alarms.0.from_backup)" = True ] && [ "$(st alarms.0.from_official)" = True ]'
check "restore from backup: good again, the damaged one kept" \
    '"$U" restore bzroot --from backup 2>/dev/null | grep -q "Restored bzroot from" && [ "$(sha256sum "$B/bzroot" | cut -c1-64)" = "$(cat "$B/bzroot.sha256")" ] && [ -f "$B/bzroot.corrupt" ] && [ "$(alarms)" = "" ]'
check "after the restore: full check clean" '"$U" check --full 2>/dev/null && [ "$(alarms)" = "" ]'
rm -f "$B/bzroot.corrupt"

# ---- plugin packages ------------------------------------------------------------------------------------
sleep 1; head -c 50000 /dev/urandom > "$B/config/plugins/demo/demo-1.0.txz"
check "plugin package not matching its .plg (entities expanded)" '! "$U" check --full 2>/dev/null; [ "$(alarms)" = "plg:config/plugins/demo/demo-1.0.txz" ]'
check "accept a replaced package" '"$U" accept config/plugins/demo/demo-1.0.txz 2>/dev/null && "$U" check --full 2>/dev/null && [ "$(alarms)" = "" ]'

# ---- kernel log, mount, required files ----------------------------------------------------------------------
echo "Dec 28 09:24:46 NAS kernel: SQUASHFS error: zstd decompression failed, data probably corrupt" >> "$T/syslog"
check "kernel log: squashfs errors raise an alarm" '! "$U" check --quick 2>/dev/null; alarms | grep -q "^kernel:$"'
check "kernel alarm ends with a clean full check" '"$U" check --full 2>/dev/null; [ "$(alarms)" = "" ]'
echo "Dec 28 09:30:00 NAS kernel: FAT-fs (sdz1): error, fat_get_cluster: invalid cluster chain" >> "$T/syslog"
check "kernel log: FAT errors of the stick's device" '! "$U" check --quick 2>/dev/null; alarms | grep -q "^kernel:$"'
"$U" check --full >/dev/null 2>&1
mounts "ro,noatime"
check "stick mounted read-only: alarm" '! "$U" check --quick 2>/dev/null; alarms | grep -q "readonly:"'
mounts
"$U" check --quick >/dev/null 2>&1
mv "$B/config/super.dat" "$T/super.dat"
check "a required file missing: alarm" '! "$U" check --quick 2>/dev/null; [ "$(alarms)" = "missing:config/super.dat" ]'
mv "$T/super.dat" "$B/config/super.dat"
check "back: resolved" '"$U" check --quick 2>/dev/null; [ "$(alarms)" = "" ]'

# ---- time zone shift: every date moved by the same hours ----------------------------------------------
find "$B" -type f ! -path "*/unflash/*" -exec sh -c 'for f; do touch -d "@$(( $(stat -c %Y "$f") + 3600 ))" "$f"; done' _ {} +
corrupt "$B/syslinux/syslinux.cfg" 3
check "time zone shift allowed for, damage still found" '! "$U" check --full 2>/dev/null; [ "$(alarms)" = "corrupt:syslinux/syslinux.cfg" ]'
"$U" accept syslinux/syslinux.cfg >/dev/null 2>&1; "$U" check --full >/dev/null 2>&1

# ---- Unflash's own data -------------------------------------------------------------------------------
"$U" check --full >/dev/null 2>&1   # both snapshot copies exist now
for c in "$D"/snapshot.[ab]; do :; done
newest=$(for c in "$D"/snapshot.a "$D"/snapshot.b; do echo "$(head -1 "$c" | sed 's/.*gen=\([0-9]*\).*/\1/') $c"; done | sort -n | tail -1 | cut -d' ' -f2)
printf 'garbage' | dd of="$newest" bs=1 seek=200 conv=notrunc 2>/dev/null
check "snapshot: a damaged copy is detected, the other used, no false alarm" \
    '"$U" check --full 2>/dev/null && [ "$(alarms)" = "" ] && grep -q "was damaged and has been rewritten" "$T/unflash.log"'
for c in "$D"/snapshot.a "$D"/snapshot.b; do printf 'xx' | dd of="$c" bs=1 seek=100 conv=notrunc 2>/dev/null; done
corrupt "$B/config/disk.cfg" 1
check "snapshot: both copies damaged: no false alarm, a new one taken" \
    '"$U" check --full 2>/dev/null; [ "$(alarms)" = "" ] && grep -q "Both copies of the snapshot are damaged" "$T/unflash.log" && [ "$(st snapshot.present)" = True ]'
printf 'xx' | dd of="$D/unflash.cfg" bs=1 seek=60 conv=notrunc 2>/dev/null
check "settings damaged: the copy is used" '"$U" check --quick 2>&1 | grep -q "using its copy" && [ "$(st safe)" = False ] && [ "$(st targets.0.name)" = Array ]'
printf 'xx' | dd of="$D/unflash.cfg.bak" bs=1 seek=60 conv=notrunc 2>/dev/null
check "settings and copy damaged: safe mode, backups paused" '[ "$(st safe)" = True ] && ! "$U" backup --target 1 2>/dev/null'
"$U" save-config < "$T/c.cfg" >/dev/null
check "saved again: normal" '[ "$(st safe)" = False ]'

# ---- versions, verify, pruning ------------------------------------------------------------------------------
NOW=$(date +%s)
for i in 40 35 30 5 4 3; do UNFLASH_NOW=$((NOW - i * 86400)) "$U" backup --target 1 >/dev/null 2>&1; done
check "pruning: keep 3 newest (monthly 0)" '[ "$(ls "$TGT/Tower/" | grep -c "\.zip$")" = 3 ]'
printf 'TARGET_1_MONTHLY="2"\n' >> "$T/c.cfg"; "$U" save-config < "$T/c.cfg" >/dev/null
for i in 70 40 2; do UNFLASH_NOW=$((NOW - i * 86400)) "$U" backup --target 1 >/dev/null 2>&1; done
check "pruning: plus the newest of each of the last 2 months" '[ "$(ls "$TGT/Tower/" | grep -c "\.zip$")" -ge 4 ]'
V=$(ls "$TGT"/Tower/*.zip | tail -1)
printf 'Q' | dd of="$V" bs=1 seek=3000 conv=notrunc 2>/dev/null
check "verify: a damaged backup is marked and notified" '! "$U" verify --target 1 2>/dev/null; [ -f "$V.damaged" ] && grep -q "^warning|Unflash: a backup is damaged" "$N"'
check "status: listed as damaged" 'st targets.0.versions | grep -q damaged'
W=$(ls "$TGT"/Tower/*.zip | head -1); echo 0000 > "$W.sha256"
check "verify: a wrong checksum file over a good backup is rewritten" '"$U" verify --target 1 2>/dev/null; [ "$(cut -c1-64 "$W.sha256")" = "$(sha256sum "$W" | cut -c1-64)" ]'
printf '/dev/sdz1 %s vfat rw,noatime 0 0\n' "$B" > "$T/mounts"
lt=$(st targets.0.last_try)
check "verify: target not there: not verified, apart from the backup" '! "$U" verify --target 1 2>/dev/null; st targets.0.verify_result | grep -q "^Not verified" && [ "$(st targets.0.verify_ok)" = False ] && [ "$(st targets.0.ok)" = True ] && [ "$(st targets.0.last_try)" = "$lt" ]'
mounts
check "verify: the next one that gets through clears it" '"$U" verify --target 1 2>/dev/null; [ "$(st targets.0.verify_ok)" = True ] && [ -z "$(st targets.0.verify_result)" ]'

# ---- the page's "Back up to all" -----------------------------------------------------------------------------
sleep 1; v0=$(st targets.0.versions.0.name)
check "backup --all: a new backup on each enabled target" '"$U" backup --all 2>/dev/null && [ "$(st targets.0.versions.0.name)" != "$v0" ]'

# ---- leaving out bz* ---------------------------------------------------------------------------------------
printf 'TARGET_1_SKIP_BZ="yes"\n' >> "$T/c.cfg"; "$U" save-config < "$T/c.cfg" >/dev/null
"$U" backup --target 1 >/dev/null 2>&1
L=$(ls -t "$TGT"/Tower/*.zip | head -1)
check "skip bz: zip without bz*, manifest with them" '! unzip -l "$L" | grep -q " bzroot$" && unzip -p "$L" config/plugins/unflash/manifest.txt | grep -q "	bzroot$"'
check "skip bz: recorded as not whole, the older ones as whole" '[ "$(st targets.0.versions.0.full)" = False ] && [ "$(st targets.0.versions.1.full)" = True ]'
sed 's/TARGET_1_SKIP_BZ="yes"/TARGET_1_SKIP_BZ="no"/' "$T/c.cfg" > "$T/c3.cfg"; "$U" save-config < "$T/c3.cfg" >/dev/null
check "skip bz: what a backup holds stays when the setting changes" '[ "$(st targets.0.versions.0.full)" = False ]'
"$U" save-config < "$T/c.cfg" >/dev/null

# ---- a file written while the full check runs (slow uploads make that window minutes long) -----------------------
"$U" check --full >/dev/null 2>&1
check "written during the check: a change, not damage" \
    'UNFLASH_TEST_AFTER_WALK="echo rewritten > $B/config/disk.cfg" "$U" check --full 2>/dev/null && ! alarms | grep -q corrupt'
check "written during the check: the next check is clean" '"$U" check --full 2>/dev/null && [ -z "$(alarms)" ]'

# ---- backups after changes ------------------------------------------------------------------------------
made() { grep -c "Backed up and read back" "$T/unflash.log"; }
quick() { "$U" check --quick --cron 2>/dev/null; }
printf 'TARGET_1_AFTER_CHANGE="yes"\n' >> "$T/c.cfg"; "$U" save-config < "$T/c.cfg" >/dev/null
M0=$(made); quick
check "after changes: the settings just saved are a change, too fresh yet" '[ "$(made)" = "$M0" ]'
touch -d "-20 min" "$D/unflash.cfg" "$D/unflash.cfg.bak"; quick
check "after changes: then backed up" '[ "$(made)" = $((M0 + 1)) ] && grep -q "changed since its last backup" "$T/unflash.log"'
M0=$(made); quick
check "after changes: nothing changed, no backup" '[ "$(made)" = "$M0" ]'
touch "$B/config/disk.cfg"; quick
check "after changes: a new date with the same content is no change" '[ "$(made)" = "$M0" ]'
head -c 512 /dev/urandom > "$B/config/random-seed"; touch -d "-20 min" "$B/config/random-seed"; quick
check "after changes: an ignored file is no change" '[ "$(made)" = "$M0" ]'
echo 'x=changed' > "$B/config/disk.cfg"; quick
check "after changes: a change younger than 10 minutes waits" '[ "$(made)" = "$M0" ]'
touch -d "-20 min" "$B/config/disk.cfg"; quick
check "after changes: then backed up" '[ "$(made)" = $((M0 + 1)) ]'
quick
check "after changes: once" '[ "$(made)" = $((M0 + 1)) ]'
echo 'x=changed again' > "$B/config/disk.cfg"; touch -d "-15 min" "$B/config/disk.cfg"; "$U" check --full 2>/dev/null; quick
check "after changes: a change a full check took in is backed up too" '[ "$(made)" = $((M0 + 2)) ]'

# ---- one job at a time ------------------------------------------------------------------------------------
( flock 9; sleep 8 ) 9> "$T/run/lock" &
sleep 0.5
check "busy: a second job started by the page gives up" '"$U" check --quick --page; [ $? = 3 ]'
wait
# scheduled jobs wait as long as it takes; a second copy of the same job is dropped
( flock 9; sleep 6 ) 9> "$T/run/lock" &
sleep 0.5
"$U" check --quick --cron & W1=$!
sleep 1
check "busy: the same scheduled job already waiting: the second one is dropped" '"$U" check --quick --cron; [ $? = 3 ] && grep -q "Skipped check: the same job is still waiting" "$T/unflash.log"'
check "busy: the waiting scheduled job runs when the lock is free" 'wait $W1'
wait

# ---- the log on the stick -------------------------------------------------------------------------------------
"$U" persist-log
check "log persisted without debug lines" 'head -1 "$D"/log.? | grep -q "^UNFLASH log" '
mv "$T/unflash.log" "$T/unflash.log.old"
check "boot: the log comes back" '"$U" boot 2>/dev/null; grep -q "Full check" "$T/unflash.log"'

# ---- missed backups: a scheduled backup that didn't run at all ------------------------------------------------
check "cron: the watch is scheduled hourly" 'grep -q "^47 \* \* \* \* .*unflash watch --cron" "$D/unflash.cron"'
F=$(( $(date +%s) + 3 * 86400 ))   # three days on, no backup in between
check "missed: not while the schedule is kept" '"$U" watch && ! grep -q "missed" "$N"'
check "missed: notified" 'UNFLASH_NOW=$F "$U" watch && grep -q "^warning|Unflash: backup to Array missed|The backup due .* didn.t run" "$N"'
check "missed: not notified again within a day" 'UNFLASH_NOW=$((F + 3600)) "$U" watch && [ "$(grep -c "missed" "$N")" = 1 ]'
check "missed: shown at the target" 'UNFLASH_NOW=$F st targets.0.missed | grep -q "didn.t run"'
check "missed: the stick's health stays fine" '[ "$(UNFLASH_NOW=$F st health)" = ok ]'
check "missed: a backup ends it" 'UNFLASH_NOW=$F "$U" backup --target 1 2>/dev/null && UNFLASH_NOW=$((F + 60)) "$U" watch &&
    grep -q "Array: scheduled backups run again" "$T/unflash.log" && [ -z "$(UNFLASH_NOW=$((F + 60)) st targets.0.missed)" ]'
cp "$T/c.cfg" "$T/c2.cfg"; echo 'TARGET_1_BACKUP="weekly mon 05:00"' >> "$T/c2.cfg"
"$U" save-config < "$T/c2.cfg" >/dev/null
check "missed: a changed schedule counts from the change" 'UNFLASH_NOW=$((F + 9 * 86400)) "$U" watch && [ "$(grep -c "missed" "$N")" = 1 ] && [ -z "$(UNFLASH_NOW=$((F + 9 * 86400)) st targets.0.missed)" ]' ||
    UNFLASH_NOW=$((F + 9 * 86400)) st targets.0.missed
"$U" save-config < "$T/c.cfg" >/dev/null
# the schedules gone from the live cron table (update_cron failed, or something rewrote it): loaded again
: > "$T/crontab"; n0=$(wc -l < "$T/cron_updated")
check "watch: schedules missing in cron are loaded again" '"$U" watch && [ "$(wc -l < "$T/cron_updated")" -gt "$n0" ] && grep -q "unflash watch" "$T/crontab" && grep -q "schedules weren.t active" "$T/unflash.log"'
mv "$T/update_cron" "$T/uc"; printf '#/bin/bash\nexit 1\n' > "$T/update_cron"; : > "$T/crontab"
check "watch: schedules that can't be loaded: notified" '"$U" watch; grep -q "^warning|Unflash: schedules not active" "$N"'
mv "$T/uc" "$T/update_cron"; "$U" cron

# ---- network targets (rclone serve webdav / sftp on this machine) -----------------------------------------------
RCLONE=${UNFLASH_TEST_RCLONE:-$(command -v rclone || true)}
if [ -n "$RCLONE" ] && [ -x "$RCLONE" ]; then
    export UNFLASH_RCLONE=$RCLONE
    [ -n "${CI:-}" ] && printf 'LOG_LEVEL="debug"\n' >> "$T/c.cfg"
    port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }
    b64() { printf '%s' "$1" | base64 -w0; }
    DAV=$T/dav; SFTP=$T/sftp; mkdir -p "$DAV" "$SFTP"
    PD=$(port); PS=$(port)
    RCLONE_CACHE_DIR=$T/rc "$RCLONE" --config /dev/null serve webdav "$DAV" --dir-cache-time 1s --addr 127.0.0.1:$PD --user u --pass 'p"w\d' >/dev/null 2>&1 &
    S1=$!
    RCLONE_CACHE_DIR=$T/rc "$RCLONE" --config /dev/null serve sftp "$SFTP" --dir-cache-time 1s --addr 127.0.0.1:$PS --user u --pass 'p"w\d' >/dev/null 2>&1 &
    S2=$!
    for i in $(seq 50); do (exec 3<>/dev/tcp/127.0.0.1/$PD && exec 3<>/dev/tcp/127.0.0.1/$PS) 2>/dev/null && break; sleep 0.2; done
    # the local target away (array stopped): restores must come from the network
    printf '/dev/sdz1 %s vfat rw,noatime 0 0\n' "$B" > "$T/mounts"
    CPW=$("$U" new-password)
    check "new-password: 24 letters and digits in groups of 4" '[[ "$CPW" =~ ^([a-z2-9]{4}-){5}[a-z2-9]{4}$ ]]'
    grep -v '^TARGET_[23]_' "$T/c.cfg" > "$T/c2.cfg"; mv "$T/c2.cfg" "$T/c.cfg"
    printf 'TARGET_1_ENABLED="no"\nTARGET_2_TYPE="webdav"\nTARGET_2_URL="http://127.0.0.1:%s"\nTARGET_2_USER="u"\nTARGET_2_PATH="backups"\nTARGET_2_NAME="DAV"\nTARGET_2_KEEP="2"\nTARGET_2_MONTHLY="0"\n' "$PD" >> "$T/c.cfg"
    printf 'TARGET_3_TYPE="sftp"\nTARGET_3_HOST="127.0.0.1"\nTARGET_3_PORT="%s"\nTARGET_3_USER="u"\nTARGET_3_PATH="bk"\nTARGET_3_ENCRYPT="yes"\n' "$PS" >> "$T/c.cfg"
    SECRETS=$(printf 'TARGET_2_PASS_B64="%s"\nTARGET_3_PASS_B64="%s"\nTARGET_3_CRYPT_B64="%s"\n' "$(b64 'p"w\d')" "$(b64 'p"w\d')" "$(b64 "$CPW")")
    check "test-target: a wrong password is said plainly" \
        '{ cat "$T/c.cfg"; printf "TARGET_2_PASS_B64=\"%s\"\n" "$(b64 nope)"; } | "$U" test-target --target 2 | grep -q "Wrong user or password"'
    check "test-target: nothing listening: server not reachable" \
        '{ cat "$T/c.cfg"; echo "$SECRETS"; } | sed "s/:$PD/:1/" | "$U" test-target --target 2 | grep -q "Server not reachable"'
    check "test-target: unsaved settings connect" '{ cat "$T/c.cfg"; echo "$SECRETS"; } | "$U" test-target --target 2 | grep -q "\"ok\":true"'
    check "test-target: no secret kept by a test" '[ ! -e "$D/secrets.a" ] && [ ! -e "$D/secrets.b" ]'
    check "save-config: encryption without its password is refused" \
        '! { cat "$T/c.cfg"; printf "TARGET_2_PASS_B64=\"%s\"\n" "$(b64 x)"; } | "$U" save-config | grep -q "\"ok\":true"'
    { cat "$T/c.cfg"; echo "$SECRETS"; } | "$U" save-config > "$T/saved.json"
    check "save-config: network targets saved, passwords not in the settings" \
        'grep -q "\"ok\":true" "$T/saved.json" && grep -q "TARGET_3_ENCRYPT=\"yes\"" "$D/unflash.cfg" && ! grep -q "p\"w\|B64\|$CPW" "$D/unflash.cfg"'
    check "save-config: passwords kept obscured, not in clear" '! grep -qF "$CPW" "$D"/secrets.? && grep -q "CRYPT" "$D"/secrets.?'
    check "page-info: says which secrets there are, not their values" '"$U" page-info | grep -q "\"3\":\[\"CRYPT\",\"PASS\"\]"'
    check "test-target: saved target over SFTP, encrypted" '"$U" test-target --target 3 < "$T/c.cfg" | grep -q "\"ok\":true"'

    check "webdav: backed up and read back" '"$U" backup --target 2 2>/dev/null && ls "$DAV"/backups/Tower/unflash-Tower-*.zip >/dev/null'
    WZ=$(ls "$DAV"/backups/Tower/unflash-Tower-*.zip | head -1)
    check "webdav: a whole zip, nothing deflated, checksum file next to it" \
        'unzip -tq "$WZ" >/dev/null && ! unzip -v "$WZ" | grep -q Defl && [ "$(cut -c1-64 "$WZ.sha256")" = "$(sha256sum "$WZ" | cut -c1-64)" ]'
    check "webdav: no partial upload left" '! ls -a "$DAV"/backups/Tower | grep -q partial'
    echo junk > "$DAV/backups/Tower/.partial-unflash-Tower-20200101-000000.zip"; sleep 1.5   # past the test server's listing cache
    check "webdav: what an interrupted backup left is removed by the next" '"$U" backup --target 2 2>/dev/null && ! ls -a "$DAV"/backups/Tower | grep -q partial && grep -q "left by an interrupted backup" "$T/unflash.log"'
    check "webdav: listed with the target" 'st targets.1.versions.0.status | grep -q ok && st targets.1.where | grep -q "127.0.0.1:$PD/backups"'
    check "sftp: encrypted backup" '"$U" backup --target 3 2>/dev/null'
    check "sftp: nothing readable on the server" '[ -n "$(ls -A "$SFTP"/bk)" ] && ! find "$SFTP"/bk -name "*.zip" | grep -q . && ! grep -rqa "config/plugins/unflash/manifest.txt" "$SFTP"/bk'
    SZ=$(st targets.2.versions.0.name)
    check "sftp: download decrypts to the zip" '"$U" download "$SZ" --target 3 > "$T/dl.zip" && unzip -tq "$T/dl.zip" >/dev/null && unzip -p "$T/dl.zip" bzroot | cmp -s - "$B/bzroot"'
    check "verify: both fine" '"$U" verify --target 2 2>/dev/null && "$U" verify --target 3 2>/dev/null' || tail -6 "$T/unflash.log"
    sleep 1; "$U" backup --target 2 >/dev/null 2>&1; sleep 1; "$U" backup --target 2 >/dev/null 2>&1
    check "webdav: pruned to 2" '[ $(ls "$DAV"/backups/Tower/*.zip | wc -l) = 2 ] && [ $(ls "$DAV"/backups/Tower/*.sha256 | wc -l) = 2 ]'
    corrupt "$B/bzroot" 4000
    "$U" check --full >/dev/null 2>&1
    check "restore: bzroot from a network backup" '"$U" restore bzroot --from backup | grep -q "Restored bzroot from .* on http" && unzip -p "$T/dl.zip" bzroot | cmp -s - "$B/bzroot"'
    WZ=$(ls "$DAV"/backups/Tower/unflash-Tower-*.zip | head -1)
    printf 'Q' | dd of="$WZ" bs=1 seek=3000 conv=notrunc 2>/dev/null
    check "webdav: a damaged backup is marked on verify" '! "$U" verify --target 2 2>/dev/null; [ -f "$WZ.damaged" ]'
    OB=$("$RCLONE" obscure 'p"w\d')
    CUSTOM=$(printf '[mine]\ntype = webdav\nurl = http://127.0.0.1:%s\nuser = u\npass = %s\n' "$PD" "$OB")
    check "custom: a pasted rclone remote connects" \
        '{ cat "$T/c.cfg"; echo "$SECRETS"; printf "TARGET_4_TYPE=\"custom\"\nTARGET_4_PATH=\"own\"\nTARGET_4_CUSTOM_B64=\"%s\"\n" "$(b64 "$CUSTOM")"; } | "$U" test-target --target 4 | grep -q "\"ok\":true"'
    check "custom: without a pasted remote it's refused" \
        '{ cat "$T/c.cfg"; printf "TARGET_4_TYPE=\"custom\"\n"; } | "$U" test-target --target 4 | grep -q "needs a pasted rclone remote"'
    if [ -n "${UNFLASH_TEST_SMB:-}" ]; then
        read -r SH SP SS SU SW <<< "$UNFLASH_TEST_SMB"
        printf 'TARGET_5_TYPE="smb"\nTARGET_5_HOST="%s"\nTARGET_5_PORT="%s"\nTARGET_5_USER="%s"\nTARGET_5_PATH="%s/unflash"\nTARGET_5_ENCRYPT="no"\n' "$SH" "$SP" "$SU" "$SS" >> "$T/c.cfg"
        { cat "$T/c.cfg"; echo "$SECRETS"; printf 'TARGET_5_PASS_B64="%s"\n' "$(b64 "$SW")"; } | "$U" save-config > "$T/saved.json"
        check "smb: saved and connects" 'grep -q "\"ok\":true" "$T/saved.json" && "$U" test-target --target 5 < "$T/c.cfg" | grep -q "\"ok\":true"'
        check "smb: a wrong share is said plainly" \
            '{ sed "s#TARGET_5_PATH=.*#TARGET_5_PATH=\"nosuchshare\"#" "$T/c.cfg"; } | "$U" test-target --target 5 | tee "$T/smbmsg" | grep -q "Share doesn.t exist"' || cat "$T/smbmsg"
        check "smb: backed up, read back, verified" '"$U" backup --target 5 2>/dev/null && "$U" verify --target 5 2>/dev/null'
        SN=$(st targets.3.versions.0.name)
        check "smb: download is the zip" '"$U" download "$SN" --target 5 > "$T/smb.zip" && unzip -tq "$T/smb.zip" >/dev/null'
    fi
    if [ -n "${UNFLASH_TEST_RCLONE_ZIP:-}" ]; then
        # as on the box: rclone unpacked from its zip on the stick, checked, gone after the run
        cp "$UNFLASH_TEST_RCLONE_ZIP" "$D/rclone-v1.76.1-linux-amd64.zip"
        check "rclone from its zip on the stick, deleted after the run" \
            'env -u UNFLASH_RCLONE "$U" test-target --target 3 < "$T/c.cfg" | grep -q "\"ok\":true" && ! ls "$T/run" "$T/exec" | grep -q "^rclone"'
        printf 'x' | dd of="$D/rclone-v1.76.1-linux-amd64.zip" bs=1 seek=5000000 conv=notrunc 2>/dev/null
        check "rclone: a damaged zip is said plainly" 'env -u UNFLASH_RCLONE "$U" test-target --target 3 < "$T/c.cfg" | grep -q "reinstall Unflash"'
        rm -f "$D/rclone-v1.76.1-linux-amd64.zip"
    fi
    printf 'not a program' > "$T/notrclone"
    check "rclone that can't start: said so, not as the server's answer" \
        '{ cat "$T/c.cfg"; echo "$SECRETS"; } | UNFLASH_RCLONE=$T/notrclone "$U" test-target --target 2 | grep "can.t start rclone" | grep -vq "No permission"'
    check "no rclone files left in RAM" '! ls "$T/run" "$T/exec" 2>/dev/null | grep -q "^rclone\|^known_hosts"'
    kill $S1 $S2 2>/dev/null; wait $S1 $S2 2>/dev/null
    check "webdav: server gone: not verified, nothing marked" '! "$U" verify --target 2 2>/dev/null; st targets.1.verify_result | grep -q "Not verified: Server not reachable"; [ $(ls "$DAV"/backups/Tower/*.damaged | wc -l) = 1 ]'
    check "a failed target doesn't make the stick's health a warning" 'st targets.1.verify_ok | grep -q False && [ "$(st health)" = ok ]' || st health
    mounts
else
    echo "skip network targets (no rclone: set UNFLASH_TEST_RCLONE)"
fi

# ---- a real vfat stick: O_DIRECT ---------------------------------------------------------------------------
if sudo -n true 2>/dev/null && command -v mkfs.vfat >/dev/null; then
    IMG=$T/stick.img; V=$T/vfat
    truncate -s 64M "$IMG"; mkfs.vfat -n UNRAID "$IMG" >/dev/null; mkdir -p "$V"
    sudo mount -o loop,uid=$(id -u),gid=$(id -g),flush "$IMG" "$V"
    mkdir -p "$V/config"; head -c 8000000 /dev/urandom > "$V/bzimage"; sha256sum "$V/bzimage" | cut -c1-64 > "$V/bzimage.sha256"
    echo key > "$V/config/Pro.key"; touch -d "-1 hour" "$V/bzimage" "$V/bzimage.sha256" "$V/config/Pro.key"; sync
    printf '/dev/loop9 %s vfat rw,flush 0 0\n' "$V" > "$T/vmounts"
    check "vfat: full check clean" 'UNFLASH_BOOT=$V UNFLASH_MOUNTS=$T/vmounts "$U" check --full 2>/dev/null'
    # change the device under the page cache: only a read past the cache sees it
    OFF=$(python3 - "$IMG" "$V/bzimage" <<'EOF'
import sys
img = open(sys.argv[1], "rb").read(); f = open(sys.argv[2], "rb").read(4096)
print(img.find(f))
EOF
)
    cat "$V/bzimage" > /dev/null   # in the page cache now
    printf 'Z' | sudo dd of="$IMG" bs=1 seek=$((OFF + 100)) conv=notrunc 2>/dev/null
    check "vfat: damage under a cached file is found (O_DIRECT)" '! UNFLASH_BOOT=$V UNFLASH_MOUNTS=$T/vmounts "$U" check --full 2>/dev/null' ||
        { echo "offset $OFF"; tail -5 "$T/unflash.log"; }
    sudo umount "$V"
else
    echo "skip vfat O_DIRECT test (needs passwordless sudo and mkfs.vfat)"
fi

echo
[ $FAILS = 0 ] && echo "all tests passed" || echo "$FAILS FAILED"
[ $FAILS = 0 ]
