<?php
/* Unflash - shared helpers
 * Required by Unflash.php (page render), exec.php (actions) and channel.php.
 * The rules (what a valid setting is, what the stick's state is) live in the unflash program;
 * the page asks it (page-info, status) and never writes to the stick itself.
 */

const UNFLASH_CFG      = '/boot/config/plugins/unflash/unflash.cfg';
const UNFLASH_DEFAULTS = '/usr/local/emhttp/plugins/unflash/unflash.cfg.default';
const UNFLASH_LOG      = '/var/log/unflash.log';
const UNFLASH_RUN      = '/var/run/unflash';
const UNFLASH_BIN      = '/usr/local/sbin/unflash';
const UNFLASH_PLG      = '/boot/config/plugins/unflash.plg';

// release channels: the stable .plg is a release asset; releases are immutable, so the
// rolling beta .plg lives on the `channel` branch
const UNFLASH_REPO   = 'https://github.com/kaedinger/unflash';
const CHANNEL_URLS   = [
    'stable' => UNFLASH_REPO . '/releases/latest/download/unflash.plg',
    'beta'   => 'https://raw.githubusercontent.com/kaedinger/unflash/channel/unflash.plg',
];

function load_cfg($path) {
    $cfg = [];
    if (!file_exists($path)) return $cfg;
    foreach (file($path, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) as $line) {
        $line = trim($line);
        if ($line === '' || $line[0] === '#') continue;
        if (strpos($line, '=') !== false) {
            [$k, $v] = explode('=', $line, 2);
            $cfg[trim($k)] = trim($v, " \t\"'");
        }
    }
    return $cfg;
}

// what unflash makes of the saved settings: ok, warnings, settings (as in use)
function page_info() {
    $out = [];
    exec(UNFLASH_BIN . ' page-info 2>/dev/null', $out);
    $pi = json_decode(implode("\n", $out), true);
    return is_array($pi) ? $pi : null;
}

// which secrets each target has: {"3": ["CRYPT", "PASS"]}; never their values
function secrets() {
    $pi = page_info();
    return !empty($pi['secrets']) ? $pi['secrets'] : new stdClass();
}

function settings() {
    $pi = page_info();
    return !empty($pi['ok']) ? $pi['settings'] : [...load_cfg(UNFLASH_DEFAULTS), ...load_cfg(UNFLASH_CFG)];
}

// the stick's state, the alarms, the targets and their versions (unflash status: reads Unflash's
// own files only, never a target, so no disk is spun up)
function status() {
    $out = [];
    exec(UNFLASH_BIN . ' status 2>/dev/null', $out);
    $s = json_decode(implode("\n", $out), true);
    return is_array($s) ? $s : ['health' => 'unknown', 'alarms' => [], 'targets' => [], 'speeds' => [], 'error' => 'unflash did not answer'];
}

// settings as targets: [id => [NAME, PATH, ...]]
function targets_of($cfg) {
    $t = [];
    foreach ($cfg as $k => $v)
        if (preg_match('/^TARGET_(\d+)_([A-Z_]+)$/', $k, $m)) $t[(int)$m[1]][$m[2]] = $v;
    ksort($t);
    return $t;
}

// places a target can be in, from Unraid's settings (no disk is touched): shares and pools
function places() {
    $p = [];
    foreach (glob('/boot/config/shares/*.cfg') ?: [] as $f) $p[] = '/mnt/user/' . basename($f, '.cfg');
    foreach (glob('/boot/config/pools/*.cfg') ?: [] as $f) $p[] = '/mnt/' . basename($f, '.cfg');
    sort($p);
    return $p;
}

function plg_info($file) {
    if (!is_file($file)) return null;
    // internal entities (&version;, &pluginURL;) are expanded; external ones are never
    // loaded: a downloaded .plg can't pull a local file or a URL into what is shown
    $text = @file_get_contents($file);
    if ($text === false) return null;
    libxml_set_external_entity_loader(fn() => null);
    $xml = @simplexml_load_string($text, 'SimpleXMLElement', LIBXML_NOENT | LIBXML_NONET);
    libxml_set_external_entity_loader(null);
    if (!$xml || !isset($xml['version'])) return null;
    return [
        'version' => (string)$xml['version'],
        'url'     => (string)$xml['pluginURL'],
        'changes' => trim((string)$xml->CHANGES),
    ];
}

// installed version and channel (from the pluginURL in the installed .plg)
function installed() {
    $info = plg_info(UNFLASH_PLG);
    if (!$info) return ['version' => 'unknown', 'channel' => 'stable'];
    return ['version' => $info['version'], 'channel' => $info['url'] === CHANNEL_URLS['beta'] ? 'beta' : 'stable'];
}

function log_text($cfg) {
    $n = ($cfg['LOG_LEVEL'] ?? '') === 'debug' ? 1000 : 300;
    $out = [];
    if (is_file(UNFLASH_LOG)) exec('tail -n ' . $n . ' ' . escapeshellarg(UNFLASH_LOG), $out);
    return $out ? implode("\n", $out) : 'No log entries yet.';
}
