<?php
/* Unflash - actions from the settings page
 * Served at /plugins/unflash/include/exec.php: POST via $.post() from Unflash.php,
 * GET only for downloading a backup.
 */

require_once __DIR__ . '/cfg.php';

// unflash with arguments (no shell words from the page: every argument escaped)
function unflash($args, $stdin = null) {
    $cmd = UNFLASH_BIN . ' ' . implode(' ', array_map('escapeshellarg', $args)) . ' 2>&1';
    $p = proc_open($cmd, [0 => ['pipe', 'r'], 1 => ['pipe', 'w']], $pipes);
    if (!is_resource($p)) return [false, 'unflash did not start'];
    if ($stdin !== null) fwrite($pipes[0], $stdin);
    fclose($pipes[0]);
    $out = stream_get_contents($pipes[1]);
    fclose($pipes[1]);
    $rc = proc_close($p);
    return [$rc === 0, trim($out), $rc];
}

// a job that takes a while: started on its own, the page follows it through the status
function start($args) {
    $s = status();
    if (!empty($s['busy'])) return [false, 'Busy: ' . $s['busy']['what'] . ' is running.'];
    $pid = (int)exec('setsid ' . UNFLASH_BIN . ' ' . implode(' ', array_map('escapeshellarg', $args)) . ' --page > /dev/null 2>&1 < /dev/null & echo $!');
    // answer once the job has said it runs (or has ended), so the page shows it right away
    for ($i = 0; $i < 50 && !file_exists(UNFLASH_RUN . '/busy') && $pid > 0 && file_exists("/proc/$pid"); $i++) usleep(100000);
    return [true, ''];
}

function poll_result($cfg) { return ['status' => status(), 'log' => log_text($cfg)]; }

// ---- download: a backup from a target, by its name only (network: through rclone, decrypted) ----
if (($_GET['action'] ?? '') === 'download') {
    $s = status();
    $id = (int)($_GET['id'] ?? 0);
    $name = (string)($_GET['name'] ?? '');
    foreach ($s['targets'] as $t) {
        if ($t['id'] !== $id) continue;
        foreach ($t['versions'] as $v) {
            if ($v['name'] !== $name || $v['status'] === 'damaged' || !preg_match('/^unflash-[A-Za-z0-9._-]+-\d{8}-\d{6}\.zip$/', $name)) continue;
            $p = popen(UNFLASH_BIN . ' download ' . escapeshellarg($name) . ' --target ' . $id . ' 2>/dev/null', 'r');
            if (!$p) break 2;
            set_time_limit(0);
            while (ob_get_level()) ob_end_clean();
            header('Content-Type: application/zip');
            header('Content-Disposition: attachment; filename="' . $name . '"');
            header('Content-Length: ' . $v['size']);
            header('X-Accel-Buffering: no');
            fpassthru($p);
            pclose($p);
            exit;
        }
    }
    http_response_code(404);
    echo 'No such backup.';
    exit;
}

// the page's settings as unflash reads them: everything the page sends; targets not sent are
// removed; keys the page doesn't show (hand-edited) stay. Secrets come as TARGET_n_*_B64 (base64).
function settings_text() {
    $keep = array_filter(load_cfg(UNFLASH_CFG), fn($k) => !preg_match('/^TARGET_\d+_/', $k), ARRAY_FILTER_USE_KEY);
    $new = $keep;
    foreach ($_POST as $k => $v)
        if (preg_match('/^([A-Z_]+|TARGET_\d+_[A-Z0-9_]+)$/', $k) && $k !== 'action') $new[$k] = str_replace(['"', "\n", "\r", '\\'], '', trim((string)$v));
    $text = '';
    foreach ($new as $k => $v) $text .= "$k=\"$v\"\n";
    return $text;
}

// what a save changed, into Unflash's log: targets added, removed or changed at info level; every
// setting at debug level (passwords and keys only as "set", never their values)
function log_changes($was, $now, $post) {
    $tid = fn($k) => preg_match('/^TARGET_(\d+)_/', $k, $m) ? (int)$m[1] : 0;
    $label = function ($c, $id) {
        $p = "TARGET_{$id}_"; $n = $c[$p . 'NAME'] ?? ''; $type = $c[$p . 'TYPE'] ?? 'local';
        if ($n === '') {
            $where = $type === 'local' ? '' : ($type === 'webdav' ? ($c[$p . 'URL'] ?? '') : ($type === 'custom' ? 'custom remote' : ($c[$p . 'HOST'] ?? '')));
            $path = $c[$p . 'PATH'] ?? '';
            $n = $where === '' ? $path : ($path === '' ? $where : "$where/$path");
        }
        return "target $id" . ($n === '' ? '' : " ($n)");
    };
    $ids = fn($c) => array_unique(array_filter(array_map($tid, array_keys($c))));
    $idsWas = $ids($was); $idsNow = $ids($now);
    $changed = []; $other = false; $details = [];
    $keys = array_unique(array_merge(array_keys($was), array_keys($now)));
    sort($keys);
    foreach ($keys as $k) {
        $a = $was[$k] ?? ''; $b = $now[$k] ?? '';
        if ($a === $b || str_ends_with($k, '_B64')) continue;
        $i = $tid($k);
        if ($i && in_array($i, $idsWas) && in_array($i, $idsNow)) $changed[$i] = true;
        if (!$i) $other = true;
        $details[] = "$k: \"$a\" -> \"$b\"";
    }
    $names = ['PASS' => 'password', 'KEY' => 'key', 'CRYPT' => 'encryption password', 'CUSTOM' => 'rclone remote'];
    foreach ($post as $k => $v)
        if (preg_match('/^TARGET_(\d+)_(PASS|KEY|CRYPT|CUSTOM)_B64$/', $k, $m) && trim((string)$v) !== '') {
            if (in_array((int)$m[1], $idsWas) && in_array((int)$m[1], $idsNow)) $changed[(int)$m[1]] = true;
            $details[] = "TARGET_{$m[1]}: {$names[$m[2]]} set";
        }
    $lines = [];
    foreach ($idsNow as $i) if (!in_array($i, $idsWas)) $lines[] = ['INFO', 'Settings: ' . $label($now, $i) . ' added'];
    foreach ($idsWas as $i) if (!in_array($i, $idsNow)) $lines[] = ['INFO', 'Settings: ' . $label($was, $i) . ' removed; existing backups are kept'];
    ksort($changed);
    foreach (array_keys($changed) as $i) $lines[] = ['INFO', 'Settings: ' . $label($now, $i) . ' changed'];
    if ($other) $lines[] = ['INFO', 'Settings: general settings changed'];
    if (($now['LOG_LEVEL'] ?? '') === 'debug' || ($was['LOG_LEVEL'] ?? '') === 'debug')
        foreach ($details as $d) $lines[] = ['DEBUG', "  $d"];
    if (!$lines) return;
    $time = trim((string)exec('date "+%Y-%m-%d %H:%M:%S"'));   // local time, as Unflash's own lines (PHP's may be UTC)
    $text = '';
    foreach ($lines as [$lv, $m]) $text .= "$time $lv $m\n";
    @file_put_contents(UNFLASH_LOG, $text, FILE_APPEND | LOCK_EX);
}

header('Content-Type: application/json');
$action = $_POST['action'] ?? '';
$cfg    = settings();

switch ($action) {
case 'save':
    $text = settings_text();
    [$ok, $out] = unflash(['save-config'], $text);
    $pi = json_decode($out, true);
    if (!is_array($pi)) { echo json_encode(['ok' => false, 'message' => 'Settings not saved: ' . $out] + poll_result($cfg)); break; }
    $w = $pi['warnings'] ? ' (' . implode('; ', $pi['warnings']) . ')' : '';
    $was = $cfg;
    $cfg = settings();
    if ($ok) log_changes($was, $cfg, $_POST);
    echo json_encode(['ok' => $ok, 'message' => ($ok ? 'Settings saved.' : 'Settings not saved') . $w, 'cfg' => $cfg, 'secrets' => secrets()] + poll_result($cfg));
    break;

case 'test_target':
    // the target as it is on the page, saved or not
    [$ok, $out] = unflash(['test-target', '--target', (string)(int)($_POST['id'] ?? 0)], settings_text());
    $r = json_decode($out, true);
    echo json_encode(is_array($r) ? $r : ['ok' => false, 'message' => $out ?: 'The test did not run.']);
    break;

case 'new_password':
    [$ok, $out] = unflash(['new-password']);
    echo json_encode(['ok' => $ok && preg_match('/^[a-z2-9-]{29}$/', $out), 'password' => $out]);
    break;

case 'check':
    [$ok, $msg] = start(['check', ($_POST['depth'] ?? '') === 'quick' ? '--quick' : '--full']);
    echo json_encode(['ok' => $ok, 'message' => $ok ? 'Check started.' : $msg] + poll_result($cfg));
    break;

case 'backup_all':
    [$ok, $msg] = start(['backup', '--all']);
    echo json_encode(['ok' => $ok, 'message' => $ok ? 'Backups started.' : $msg] + poll_result($cfg));
    break;

case 'backup':
case 'verify':
    [$ok, $msg] = start([$action, '--target', (string)(int)($_POST['id'] ?? 0)]);
    echo json_encode(['ok' => $ok, 'message' => $ok ? ($action === 'backup' ? 'Backup started.' : 'Verify started.') : $msg] + poll_result($cfg));
    break;

case 'restore':
    $from = ($_POST['from'] ?? '') === 'official' ? 'official' : 'backup';
    [$ok, $msg] = start(['restore', (string)($_POST['path'] ?? ''), '--from', $from]);
    echo json_encode(['ok' => $ok, 'message' => $ok ? 'Restoring…' : $msg] + poll_result($cfg));
    break;

case 'accept':
    [$ok, $out] = unflash(['accept', (string)($_POST['path'] ?? ''), '--page']);
    echo json_encode(['ok' => $ok, 'message' => $ok ? 'Taken as good.' : ($out ?: 'Not taken.')] + poll_result($cfg));
    break;

case 'unpin':
    [$ok, $out] = unflash(['unpin', '--target', (string)(int)($_POST['id'] ?? 0), '--page']);
    echo json_encode(['ok' => $ok, 'message' => $ok ? 'Released: it is pruned like any other version.' : $out] + poll_result($cfg));
    break;

case 'poll':
    echo json_encode(['ok' => true] + poll_result($cfg));
    break;

case 'clear_log':
    @file_put_contents(UNFLASH_LOG, '');
    echo json_encode(['ok' => true, 'message' => 'Log cleared.']);
    break;

default:
    http_response_code(400);
    echo json_encode(['ok' => false, 'message' => 'unknown action']);
}
