<?php
/* Unflash - Settings page for Unraid
 * Included by Unflash.page. All POST actions go to include/exec.php via $.post().
 * Look and feel follow Unspin, Unwake and Unlog.
 */

require_once __DIR__ . '/include/cfg.php';
require_once __DIR__ . '/include/customtab-icon.php';

customtab_icon(__DIR__ . '/Unflash.page');   // a Custom Tabs tab of this page gets Unflash's icon

$defaults  = load_cfg(UNFLASH_DEFAULTS);
$c         = settings();
$installed = installed();
$version   = $installed['version'];
$st        = status();
$log_lines = log_text($c);
?>

<style>
.uf-spinner {
  display: inline-block; width: 11px; height: 11px;
  border: 2px solid currentColor; border-top-color: transparent; border-radius: 50%;
  opacity: 0.7; animation: uf-spin 0.7s linear infinite; vertical-align: middle; margin-right: 5px;
}
@keyframes uf-spin { to { transform: rotate(360deg); } }

/* Width of the settings column, as Unraid's form elements; status colors */
:root { --uf-col: 400px; --uf-ok: #4ade80; --uf-warn: #facc15; --uf-bad: #f87171; }

.uf-muted { color: #888; }
dt.uf-has-help { cursor: help; user-select: none; }

/* Help text panels - hidden by default */
.uf-help {
  overflow: hidden; max-height: 0; max-width: var(--uf-col); opacity: 0;
  transition: max-height 0.25s ease, opacity 0.2s ease, padding 0.2s ease, margin-top 0.2s ease, border-color 0.2s ease;
  background: #fff; color: #111; font-size: 0.9em; line-height: 1.5;
  border-radius: 4px; border: 1px solid transparent; padding: 0 10px; margin-top: 0; box-sizing: border-box;
}
.uf-help.open { max-height: 600px; opacity: 1; padding: 7px 10px; margin-top: 5px; border-color: #ccc; }

#uf-check-btn, #uf-apply-btn { width: var(--uf-col) !important; }
.uf-line { width: var(--uf-col); max-width: 100%; }
.uf-line + .uf-line { margin-top: 2px; }
.uf-short { width: 5em !important; min-width: 0 !important; }
.uf-pwbox { margin: 4px 0; padding: 6px 8px; border: 1px solid var(--uf-warn); border-radius: 4px; }
.uf-pw { font-size: 1.1em; user-select: all; }
.uf-t-testmsg { margin-left: 6px; }

/* Alarms: the text, then what can be done */
dt.uf-row-name { text-align: right; font-weight: normal; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.uf-alarm { width: var(--uf-col); max-width: 100%; }
.uf-alarm .uf-text { color: var(--uf-bad); }
.uf-alarm.uf-warning .uf-text { color: var(--uf-warn); }
.uf-actions { display: flex; flex-wrap: wrap; gap: 6px; margin-top: 4px; }
.uf-actions button, .uf-small { margin: 0 !important; padding: 0 1em !important; min-width: 0 !important; height: auto !important; line-height: 1.8 !important; font-size: .9em !important; }

/* Read speed: a small chart of the full checks */
.uf-speed svg { display: block; width: var(--uf-col); max-width: 100%; margin-top: 2px; }
.uf-speed polyline { fill: none; stroke: var(--uf-ok); stroke-width: 1.5; }
.uf-speed .uf-med { stroke: #888; stroke-dasharray: 3 3; stroke-width: 1; }

/* Schedules: kind, then day / time */
.uf-sched { display: inline-flex; gap: 6px; align-items: center; flex-wrap: wrap; }
.uf-sched select { min-width: 0; width: auto; }
.uf-s-time, .uf-s-mday { white-space: nowrap; }
/* no arrow (Unraid draws one on every select): the schedules read as a sentence */
.uf-sched select { background-image: none; padding-right: .5rem; }

/* Targets: a fold per target */
/* the whole target, labels included, within the settings column; nothing sticks out */
.uf-target { width: var(--uf-col); max-width: 100%; box-sizing: border-box; }
.uf-target summary { cursor: pointer; user-select: none; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.uf-t-state { margin: 6px 0 4px; }
.uf-t-settings { margin: 6px 0 2px; }
.uf-steps { margin: 4px 0 4px 1.2em; padding: 0; }
#uf-restore { width: var(--uf-col); max-width: 100%; }
.uf-restore-dl { margin: 8px 0; }
.uf-t-settings > summary, .uf-more > summary { cursor: pointer; user-select: none; opacity: .8; }
.uf-hint { font-size: .9em; opacity: .7; margin-top: 4px; }
.uf-grid { display: grid; grid-template-columns: 6.5em minmax(0, 1fr); row-gap: 5px; column-gap: 8px; align-items: center; margin: 6px 0 6px 1em; }
.uf-grid input[type=text] { width: 100%; min-width: 0; box-sizing: border-box; }
.uf-grid input[type=number] { width: calc(3ch + 14px); min-width: 0; }   /* 3 digits */
.uf-grid input[type=checkbox] { width: auto; margin: 0 .3em 0 0; vertical-align: middle; }
.uf-grid select { min-width: 0; max-width: 100%; }
.uf-grid .uf-top { align-self: start; padding-top: 3px; }
.uf-hostline { display: flex; gap: 6px; align-items: center; white-space: nowrap; }
.uf-grid .uf-hostline input.uf-t-host { flex: 1 1 auto; width: auto; min-width: 0; }
.uf-folder { display: flex; gap: 4px; align-items: center; }
.uf-folder select { flex: 0 1 auto; }
.uf-folder input { flex: 1 1 auto; font-family: monospace; }
.uf-versions { width: 100%; border-collapse: collapse; font-size: .9em; margin-top: 4px; table-layout: fixed; }
.uf-versions td { padding: 1px 0 1px 8px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.uf-versions td:first-child { padding-left: 0; }
.uf-versions col.uf-c-size { width: 5em; }
.uf-versions col.uf-c-st { width: 6em; }
.uf-versions col.uf-c-dl { width: 7em; }
.uf-versions td:last-child { text-align: right; }
.uf-versions tr.uf-damaged td { color: var(--uf-bad); }
/* target settings: groups with a gap between them; Advanced folds */
.uf-grid .uf-gap-after { margin-bottom: 16px; }
.uf-grid .uf-gap-before { margin-top: 16px; }
.uf-grid .uf-bottom { grid-column: 1 / -1; display: flex; gap: 6px; }
.uf-target .uf-adv > summary { cursor: pointer; user-select: none; opacity: .8; white-space: normal; }
.uf-adv-body > div { margin-top: 5px; }
.uf-adv-label { cursor: pointer; user-select: none; }
#uf-add-btn { width: fit-content !important; min-width: 0 !important; padding-left: 1.5em; padding-right: 1.5em; }
/* a target to be deleted: until Apply */
.uf-target.uf-deleting { padding: 4px 8px; border-radius: 4px; background: color-mix(in srgb, var(--uf-bad) 12%, transparent); }
.uf-deleting .uf-bottom { display: flex; gap: 6px; margin: 6px 0 2px; }
dt.uf-deleting code { text-decoration: line-through; opacity: .7; }
/* a new target: highlighted until Apply */
.uf-target.uf-new { padding: 4px 8px; border-radius: 4px;
  background: color-mix(in srgb, var(--uf-warn) 12%, transparent); }
.uf-grid textarea, .uf-grid .uf-line { width: 100% !important; min-width: 0; box-sizing: border-box; }

.uf-bordered { border: 1px solid rgba(128,128,128,0.35); border-radius: 4px; }

/* Author footer */
.uf-footer { display: flex; align-items: center; flex-wrap: wrap; gap: 8px; margin-top: 12px; font-size: 0.85em; }
.uf-footer-avatar { width: 28px; height: 28px; border-radius: 50%; }
.uf-footer-sep { opacity: 0.35; }
/* Release channel switch, bottom right */
#uf-channel { margin-left: auto; display: flex; align-items: center; gap: .6em; flex-wrap: wrap; }
#uf-channel .uf-ch-v { opacity: .6; }
#uf-channel .uf-ch-v.red-text { opacity: 1; }
#uf-channel .fa-info-circle { cursor: pointer; }
/* the URL in the channel dialog: one line, fit_one_line() sizes it in the browser when the dialog opens */
.sweet-alert .uf-ch-url { display: inline-block; white-space: nowrap; user-select: all; }
#uf-channel .switch-button-label { white-space: nowrap; font-size: inherit; }
#uf-channel #uf-ch-go { margin: 0; padding: 0 1em; height: auto; min-width: 0; line-height: 1.8; font-size: .9em; }
</style>

<div id="uf-message" style="min-height:1.4em;margin-bottom:4px;"></div>

<dl>
  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Boot stick</dt>
  <dd id="uf-status-dd">
    <div class="uf-line"><strong id="uf-health"></strong> <span id="uf-busy" class="uf-muted"></span></div>
    <div class="uf-help">Unflash reads every file from the stick and compares it with a valid snapshot. A file that changed without a new date was changed by the stick, not by a program: the stick is failing. <code>bz*</code> files are also compared with their <code>.sha256</code>, plugin packages with the checksum in their <code>.plg</code>, and the kernel log is watched for read errors.</div>
  </dd>
  <dt id="uf-alarms-end" style="display:none"></dt>

  <dt>Last checks</dt>
  <dd><div class="uf-line" id="uf-last-full"></div><div class="uf-line uf-muted" id="uf-last-quick"></div></dd>

  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Read speed</dt>
  <dd>
    <div class="uf-speed" id="uf-speed"></div>
    <div class="uf-help">How fast the stick reads during the full checks. A stick that gets slower over weeks is often about to fail; Unflash warns when a check reads at less than half the usual speed.</div>
  </dd>

  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Snapshot</dt>
  <dd>
    <div class="uf-line" id="uf-snapshot"></div>
    <div class="uf-help">The size, date and checksum of every file at the last good check. Kept twice on the stick, each copy with its own checksum, so a damaged copy is noticed and the other one used. The newest one is also in every backup.</div>
  </dd>

  <dt>&nbsp;</dt>
  <dd><button type="button" id="uf-check-btn" class="uf-job" data-job="check" onclick="ufCheck()">Check now</button></dd>

  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Quick check</dt>
  <dd>
    <span class="uf-sched" data-key="QUICK_CHECK" data-hourly="1"></span>
    <div class="uf-help">Dates and sizes of all files, the kernel log, how the stick is mounted. Reads almost nothing from the stick. <strong>Default: <?= htmlspecialchars($defaults['QUICK_CHECK'] ?? '') ?>.</strong></div>
  </dd>

  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Full check</dt>
  <dd>
    <span class="uf-sched" data-key="FULL_CHECK" data-hourly="1"></span>
    <div class="uf-help">Every byte of the stick read and compared, a few minutes per GB. Also runs after each boot and as part of every backup. <strong>Default: <?= htmlspecialchars($defaults['FULL_CHECK'] ?? '') ?>.</strong></div>
  </dd>

  <dt class="uf-has-help" data-help="uf-targets-help" onclick="ufToggleHelp(this)">Backup targets</dt>
  <dd id="uf-targets-head">
    <span class="uf-muted" id="uf-targets-summary"></span>
    <div class="uf-actions" id="uf-targets-actions">
      <button type="button" class="uf-small uf-job" data-job="backup all" onclick="ufBackupAll()">Back up to all</button>
      <button type="button" class="uf-small" onclick="ufGoRestore()">Restore</button>
    </div>
    <div class="uf-help" id="uf-targets-help">Where backups go: a share or pool on this server, or another computer over SMB, WebDAV (Nextcloud, ownCloud, ...) or SFTP; experienced users can paste their own <code>rclone</code> remote. Backups to another computer are encrypted by default: the password is shown once when the target is made, and without it they can't be restored. <em>Download</em> on this page gives them decrypted. A backup is made only after a full check without damage, while the check reads the stick, so it holds exactly what was checked; it is read back from the target before it is deemed valid. Each is a zip the Unraid USB Creator writes onto a new stick (<em>Restore Backup</em>, <em>Local Zip</em>). Backups hold the license key and settings: if not encrypted, keep them on a share only trusted users can read. <br><strong>Keep</strong>: the newest backups kept, plus the newest of each month for this many months. While the stick has damage, nothing is deleted. <strong>Also after changes</strong>: a backup as well when the hourly quick check finds that files changed since the newest backup (a new plugin, changed settings), 10 minutes after the last change. A file only rewritten with the same content is no change. <strong>Verify</strong> (under <em>Advanced</em>): every stored backup read again and checked. Over the network, that read-back and each verify download the backups again: that is the traffic.</div>
  </dd>

  <dt id="uf-targets-end" class="uf-add-row">&nbsp;</dt>
  <dd class="uf-add-row"><button type="button" id="uf-add-btn" onclick="ufAddTarget()">Add target</button></dd>

  <dt id="uf-restore-dt" class="uf-has-help" onclick="ufToggleHelp(this)">Restore</dt>
  <dd>
    <details id="uf-restore" class="uf-more"><summary id="uf-restore-sum"></summary><div id="uf-restore-body"></div></details>
    <div class="uf-help">The newest backup that can make a new stick: one that holds the system files (<code>bz*</code>), from any target. No backups are made while the stick has damage, so it is from before the damage. It opens by itself while the stick has damage. A single damaged file is put back from its alarm at the top instead: from the newest backup that holds its good version, or, for <code>bz*</code>, from the official Unraid release.</div>
  </dd>

  <dt class="uf-has-help uf-ignore-row" onclick="ufToggleHelp(this)">Ignored changes</dt>
  <dd class="uf-ignore-row">
    <input type="text" id="uf_CHANGE_IGNORE" class="uf-line" style="font-family:monospace" spellcheck="false" value="<?= htmlspecialchars($c['CHANGE_IGNORE'] ?? '') ?>">
    <div class="uf-help">For backups after changes: files that change on their own and are no reason for a backup, separated by spaces, relative to the stick; <code>*</code> matches within a folder, <code>folder/*</code> everything below it. They are still checked and backed up. <strong>Default: <code><?= htmlspecialchars($defaults['CHANGE_IGNORE'] ?? '') ?></code>.</strong></div>
  </dd>

  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Notifications</dt>
  <dd>
    <div class="uf-line"><label><input type="checkbox" id="uf_NOTIFY_WARNINGS" name="NOTIFY_WARNINGS"<?= ($c['NOTIFY_WARNINGS'] ?? '') === 'yes' ? ' checked' : '' ?>> warnings</label>
    &nbsp; <label><input type="checkbox" id="uf_NOTIFY_BACKUPS" name="NOTIFY_BACKUPS"<?= ($c['NOTIFY_BACKUPS'] ?? '') === 'yes' ? ' checked' : '' ?>> every backup made</label></div>
    <div class="uf-help">Unraid notifications. Damage on the stick is always sent, and again once a day while it lasts. <strong>Warnings</strong>: a failed or damaged backup, a slower stick, no full check for too long. <strong>Default: warnings yes, every backup no.</strong></div>
  </dd>

  <dt class="uf-has-help" onclick="ufToggleHelp(this)">Log level</dt>
  <dd>
    <select id="uf_LOG_LEVEL" name="LOG_LEVEL">
      <option value="info"<?= ($c['LOG_LEVEL'] ?? '') === 'info' ? ' selected' : '' ?>>Info</option>
      <option value="debug"<?= ($c['LOG_LEVEL'] ?? '') === 'debug' ? ' selected' : '' ?>>Debug (verbose)</option>
    </select>
    <div class="uf-help">Unflash's log, <code>/var/log/unflash.log</code>. Its last 200 KB (without debug lines) are kept on the stick once a day and when the array stops, and come back after a reboot. <strong>Default: Info.</strong></div>
  </dd>

  <dt>&nbsp;</dt>
  <dd><button type="button" id="uf-apply-btn" onclick="ufSave()" disabled>Apply</button></dd>
</dl>

<br>

<div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:6px;">
  <strong style="margin-bottom: -26px;">Activity Log</strong>
  <input type="button" value="Clear Log" onclick="ufClearLog()">
</div>
<textarea id="log-box" class="uf-bordered" readonly rows="18"
  style="width:100%;font-family:monospace;font-size:0.8em;resize:vertical;box-sizing:border-box;appearance:none;-webkit-appearance:none;"><?= htmlspecialchars($log_lines) ?></textarea>

<div class="uf-footer">
  Made with ♥ by
  <img src="https://github.com/kaedinger.png" alt="kaedinger" class="uf-footer-avatar">
  <a href="https://kaedinger.de" target="_blank" rel="noopener">kaedinger</a>
  <span class="uf-footer-sep">·</span>
  <a href="<?= UNFLASH_REPO ?>" target="_blank" rel="noopener">GitHub / Issues</a>
  <span class="uf-footer-sep">·</span>
  <a href="https://forums.unraid.net/topic/201788-plugin-unflash-boot-stick-safety-for-unraid/" target="_blank" rel="noopener">Support forum</a>
  <span class="uf-footer-sep">·</span>
  <a href="https://github.com/sponsors/kaedinger" target="_blank" rel="noopener">Sponsor ♥ - THANK YOU</a>
  <span class="uf-footer-sep">·</span>
  <a href="https://www.paypal.com/donate/?hosted_button_id=RXSB6F6YAR9T6" target="_blank" rel="noopener">Donate ♥ - THANK YOU</a>
  <div id="uf-channel" title="Installed: Unflash v<?= htmlspecialchars($version) ?>">
    <input type="checkbox" id="uf-ch-switch">
    <button type="button" id="uf-ch-go" disabled>Switch</button>
  </div>
</div>

<link type="text/css" rel="stylesheet" href="<?autov('/webGui/styles/jquery.switchbutton.css')?>">
<script src="<?autov('/webGui/javascript/jquery.switchbutton.js')?>"></script>
<script>
// Release channel switch: STABLE vX (i) [switch] BETA vY (i) [Switch/Update] - as in Unwake.
// It installs nothing itself (CA review, issue #2): Switch tells how to install the other channel on the
// Plugins page (Install Plugin tab), Update opens the Plugins page, where Unraid offers the update.
(function () {
  var CH  = '/plugins/unflash/include/channel.php';
  var DOC = <?= json_encode(UNFLASH_REPO . '#stable-and-beta-channel') ?>;
  var ins = <?= json_encode($installed) ?>;
  var dat = null;
  var sw  = $('#uf-ch-switch'), go = $('#uf-ch-go');

  function esc(t) { return $('<i>').text(t).html(); }   // text from a .plg, for HTML
  function base(v) { return String(v).replace(/-beta$/, ''); }
  function newer(ch) { return !!(dat && dat[ch]) && base(dat[ch].version) > base(ins.version); }
  function label(name, ch) {
    var v = (dat && dat[ch]) ? dat[ch].version : (ch === ins.channel ? ins.version : 'unknown');
    var info = (dat && dat[ch])
      ? " <i class='fa fa-info-circle fa-fw blue-text' title='Release Notes' onclick=\"event.stopPropagation();openChanges('showchanges " + dat[ch].notes + "','Release Notes')\"></i>"
      : '';
    return name + " <span class='uf-ch-v" + (newer(ch) ? " red-text" : "") + "'>v" + esc(v) + "</span>" + info;
  }
  function target() { return sw.is(':checked') ? 'beta' : 'stable'; }
  function render() {
    sw.switchButton('option', 'off_label', label('STABLE', 'stable'));
    sw.switchButton('option', 'on_label',  label('BETA', 'beta'));
    var t = target(), own = t === ins.channel, upd = own && newer(t);
    go.text(upd ? 'Update' : 'Switch').prop('disabled', !dat || !dat[t] || (own && !upd))
      .attr('title', upd ? 'Opens the Plugins page, where Unraid offers the update' : '');
  }
  function load(refresh) {
    $.get(CH, { action: 'versions', refresh: refresh ? 1 : 0 }, function (d) {
      dat = d; ins = d.installed; render();
    }, 'json').fail(function () { dat = null; render(); });
  }
  // Unraid's tabbed pages open the tab named in the 'one' cookie (path /); Install Plugin is the Plugins page's 2nd tab
  function plugins(tab) { $.cookie('one', tab); location.href = '/Plugins'; }
  // copy to the clipboard; execCommand also works over plain http, navigator.clipboard only over https
  function copy(text) {
    var ta = $('<textarea readonly>').val(text).css({ position: 'fixed', top: 0, left: 0, opacity: 0 }).appendTo('body');
    ta[0].select();
    var ok = false;
    try { ok = document.execCommand('copy'); } catch (e) {}
    ta.remove();
    if (!ok && navigator.clipboard && window.isSecureContext) { navigator.clipboard.writeText(text); ok = true; }
    return ok;
  }
  // measured live in the browser, as the dialog shows it: shrink el's font in 0.5 px steps until it fits
  // its parent's width on one line; below min_px let it wrap instead. Any element, font or window width.
  function fit_one_line(el, min_px) {
    if (!el || !el.offsetParent) return;                     // not shown (yet)
    var w = el.parentNode.clientWidth, px = parseFloat(getComputedStyle(el).fontSize);
    while (el.offsetWidth > w && px > min_px) el.style.fontSize = (px -= 0.5) + 'px';
    if (el.offsetWidth > w) { el.style.whiteSpace = 'normal'; el.style.wordBreak = 'break-all'; }
  }
  function fit_url() {
    var u = $('.sweet-alert .uf-ch-url')[0];
    fit_one_line(u, 10);
    requestAnimationFrame(function () { fit_one_line(u, 10); });   // again once the dialog is laid out
  }
  window.ufChannelCopy = function (el) {
    var ok = copy(dat[target()].url);
    $(el).html(ok ? "<i class='fa fa-check'></i> Copied" : "Select the URL and copy it");
    return false;
  };
  function note(t) {
    var s = dat.stable.version, b = dat.beta.version, v = t === 'beta' ? b : s;
    var how = "Unflash doesn't install other versions itself. Install <em>v" + esc(v) + "</em> on the Plugins page, " +
      "tab <em>Install Plugin</em>, with this URL:<br><br>" +
      "<code class='uf-ch-url'>" + esc(dat[t].url) + "</code><br>" +
      "<a href='#' onclick='return ufChannelCopy(this)'><i class='fa fa-clipboard'></i> Copy URL</a><br><br>";
    var more = "<a href='" + DOC + "' target='_blank' rel='noopener'>More in the README</a>";
    if (t === 'beta') {
      return how +
        "From then on, the Plugins page offers you beta versions as updates. " +
        "Betas get new features first, but are tested less than stable releases; every stable fix reaches the beta channel too.<br><br>" +
        "Your settings stay as they are. " + more;
    }
    var down = base(ins.version) > s, same = base(ins.version) === s;
    return how +
      (down || same ? "Your v" + esc(ins.version) + " is " + (down ? "newer than" : "the same version as") +
        " this stable release:<br>tick <em>Force Install</em> next to the URL.<br><br>" : "") +
      "From then on, the Plugins page only offers you stable releases as updates.<br><br>" +
      (down ? "<em>This is a downgrade.</em> Settings that only exist in the beta are dropped " +
              "the next time you save, and come back with their defaults if you switch to beta again.<br><br>" : "") +
      more;
  }
  go.click(function () {
    var t = target();
    if (!dat || !dat[t]) return;
    if (t === ins.channel) {
      if (newer(t)) plugins('tab1');
      return;
    }
    swal({ title: 'Switch to the ' + t + ' channel', text: note(t), html: true, type: 'info',
           showCancelButton: true, confirmButtonText: 'Open Install Plugin', cancelButtonText: 'Close' }, function (ok) {
      if (!ok) return;
      copy(dat[t].url);   // ready to paste there
      plugins('tab2');
    });
    fit_url();
  });
  sw.switchButton({ labels_placement: 'both', checked: ins.channel === 'beta', clear: false,
                    off_label: label('STABLE', 'stable'), on_label: label('BETA', 'beta') });
  sw.change(render);
  load(0);
})();
</script>

<script>
(function () {
  var EXEC = '/plugins/unflash/include/exec.php';
  var DEF = <?= json_encode($defaults) ?>;
  var cfg = <?= json_encode($c) ?>;
  var status = <?= json_encode($st) ?>;
  var places = <?= json_encode(places()) ?>;
  var secrets = <?= json_encode(secrets()) ?>;   // which secrets each target has, not their values
  var applyBtn = document.getElementById('uf-apply-btn');
  var msgEl = document.getElementById('uf-message');
  var lb = document.getElementById('log-box');
  if (lb) lb.scrollTop = lb.scrollHeight;

  function esc(t) { return $('<i>').text(t == null ? '' : String(t)).html(); }
  // dirty: changes other than to new targets, so cancelling a new target leaves Apply as it was
  var dirty = false;
  var NOT_SAVED = '<span style="color:var(--uf-warn)">not saved yet - don\'t forget to click Apply</span>';
  function changed(src) {
    src = src && src.target ? src.target : src;
    if (!src || !$(src).closest('dd.uf-new').length) dirty = true;
    applyBtn.disabled = false;
    // a saved target changed: its top line says so until Apply
    var row = src && $(src).closest('dd.uf-target-row').not('.uf-new, .uf-del-row');
    if (row && row.length) {
      var t = targets.filter(function (x) { return x.id === +row.data('id'); })[0];
      if (t) { t._edited = true; row.find('.uf-t-summary').html(NOT_SAVED); }
    }
  }
  function showMsg(text, ok) {
    msgEl.innerHTML = text ? '<span style="color:var(' + (ok ? '--uf-ok' : '--uf-bad') + ')">' + esc(text) + '</span>' : '';
  }
  function post(data, cb) {
    $.post(EXEC, data, cb, 'json').fail(function (xhr) { showMsg('Error: ' + xhr.statusText, false); });
  }
  function setBusy(btn, text) {
    if (!btn.dataset.label) btn.dataset.label = btn.textContent;
    btn.disabled = true; btn.innerHTML = '<span class="uf-spinner"></span>' + text;
  }
  function setIdle(btn) { if (btn.dataset.label) btn.textContent = btn.dataset.label; delete btn.dataset.label; btn.disabled = false; }

  // ---- times ----
  function when(t) {
    if (!t) return 'never';
    var d = new Date(t * 1000), now = Date.now() / 1000, s = now - t;
    var p = function (n) { return (n < 10 ? '0' : '') + n; };
    var day = d.getFullYear() + '-' + p(d.getMonth() + 1) + '-' + p(d.getDate()) + ' ' + p(d.getHours()) + ':' + p(d.getMinutes());
    var ago = s < 90 ? 'just now' : s < 5400 ? Math.round(s / 60) + ' min ago' : s < 172800 ? Math.round(s / 3600) + ' h ago' : Math.round(s / 86400) + ' days ago';
    return day + ' (' + ago + ')';
  }
  function ago(t) { return when(t).replace(/^.*\((.*)\)$/, '$1'); }
  function bytes(n) {
    var u = ['B', 'KB', 'MB', 'GB', 'TB'], i = 0;
    while (n >= 1024 && i < u.length - 1) { n /= 1024; i++; }
    return (i ? n.toFixed(n < 10 ? 1 : 0) : n) + ' ' + u[i];
  }

  // ---- schedules: off | hourly | every Nh | daily HH:MM | weekly DAY HH:MM | monthly D HH:MM ----
  var DAYS = { mon: 'Monday', tue: 'Tuesday', wed: 'Wednesday', thu: 'Thursday', fri: 'Friday', sat: 'Saturday', sun: 'Sunday' };
  function schedHtml(value, hourly) {
    var w = String(value || 'off').split(/\s+/), kind = w[0];
    var kinds = hourly ? ['off', 'hourly', 'every', 'daily', 'weekly', 'monthly'] : ['off', 'daily', 'weekly', 'monthly'];
    var names = { off: 'Off', hourly: 'Hourly', every: 'Every', daily: 'Daily', weekly: 'Weekly', monthly: 'Monthly' };
    var h = '<select class="uf-s-kind">' + kinds.map(function (k) { return '<option value="' + k + '"' + (k === kind ? ' selected' : '') + '>' + names[k] + '</option>'; }).join('') + '</select>';
    var every = kind === 'every' ? parseInt(w[1]) : 6;
    h += '<select class="uf-s-every">' + [2, 3, 4, 6, 8, 12].map(function (n) { return '<option value="' + n + '"' + (n === every ? ' selected' : '') + '>' + n + ' hours</option>'; }).join('') + '</select>';
    var day = kind === 'weekly' ? w[1] : 'sun';
    h += '<select class="uf-s-day">' + Object.keys(DAYS).map(function (d) { return '<option value="' + d + '"' + (d === day ? ' selected' : '') + '>' + DAYS[d] + '</option>'; }).join('') + '</select>';
    var mday = kind === 'monthly' ? parseInt(w[1]) || 1 : 1;
    h += '<span class="uf-s-mday">day ' + opts('uf-s-md', 1, 28, 1, mday, String) + '</span>';
    // selects, not <input type=time>: the Unraid themes don't style that one
    var hm = /^(\d{1,2}):(\d{2})$/.exec(w[w.length - 1]) || [0, 4, 30];
    h += '<span class="uf-s-time">at ' + opts('uf-s-hh', 0, 23, 1, +hm[1], pad2) + ':' + opts('uf-s-mm', 0, 55, 5, +hm[2], pad2) + '</span>';
    return h;
  }
  function pad2(n) { return (n < 10 ? '0' : '') + n; }
  function opts(cls, from, to, step, cur, fmt) {
    var v = [];
    for (var i = from; i <= to; i += step) v.push(i);
    if (v.indexOf(cur) < 0) { v.push(cur); v.sort(function (a, b) { return a - b; }); }   // a minute set by hand stays
    return '<select class="' + cls + '">' + v.map(function (n) { return '<option value="' + n + '"' + (n === cur ? ' selected' : '') + '>' + fmt(n) + '</option>'; }).join('') + '</select>';
  }
  function schedShow(el) {
    var k = $(el).find('.uf-s-kind').val();
    $(el).find('.uf-s-every').toggle(k === 'every');
    $(el).find('.uf-s-day').toggle(k === 'weekly');
    $(el).find('.uf-s-mday').toggle(k === 'monthly');
    $(el).find('.uf-s-time').toggle(k === 'daily' || k === 'weekly' || k === 'monthly');
  }
  function schedVal(el) {
    var e = $(el), k = e.find('.uf-s-kind').val(), t = pad2(+e.find('.uf-s-hh').val()) + ':' + pad2(+e.find('.uf-s-mm').val());
    if (k === 'every') return 'every ' + e.find('.uf-s-every').val() + 'h';
    if (k === 'daily') return 'daily ' + t;
    if (k === 'weekly') return 'weekly ' + e.find('.uf-s-day').val() + ' ' + t;
    if (k === 'monthly') return 'monthly ' + e.find('.uf-s-md').val() + ' ' + t;
    return k;
  }
  function schedInit(el, value, hourly) { $(el).html(schedHtml(value, hourly)); schedShow(el); }
  $(document).on('change input', '.uf-sched select, .uf-sched input', function () { schedShow($(this).closest('.uf-sched')); changed(this); });
  $('.uf-sched[data-key]').each(function () { schedInit(this, cfg[this.dataset.key], this.dataset.hourly === '1'); });
  $('#uf_NOTIFY_WARNINGS, #uf_NOTIFY_BACKUPS, #uf_LOG_LEVEL').on('change', changed);

  // ---- status ----
  var HEALTH = {
    ok:      ['Fine', 'var(--uf-ok)'],
    warning: ['Fine, with warnings', 'var(--uf-warn)'],
    alarm:   ['Damaged', 'var(--uf-bad)'],
    unknown: ['Not checked yet', '#888']
  };
  var KIND = { corrupt: 'Changed on its own', bz: 'System file', plg: 'Plugin package', unreadable: 'Unreadable', missing: 'Missing',
               kernel: 'Kernel log', readonly: 'Read-only', speed: 'Read speed', overdue: 'Checks', write: 'Unflash data' };
  function renderStatus(s) {
    status = s;
    var h = HEALTH[s.health] || HEALTH.unknown;
    $('#uf-health').text(s.safe ? 'Settings damaged' : h[0]).css('color', s.safe ? 'var(--uf-bad)' : h[1]);
    var b = s.busy;
    if (b) starting = null;
    // next to the stick's health only what reads or writes the stick; backups and verifies show at their target
    if (b && /^(check|restore)/.test(b.what)) $('#uf-busy').html('<span class="uf-spinner"></span>' + esc(jobText(b.what)) + pct(b));
    else if (s.health === 'alarm') $('#uf-busy').html('<a href="#uf-restore-dt" onclick="return ufGoRestore()">Go to Restore</a> to restore the stick');
    else $('#uf-busy').text(s.safe ? s.safe_reason : '');
    renderRestore(s);

    // alarms, each with what can be done
    $('.uf-alarm-row').remove();
    var rows = (s.alarms || []).map(function (a) {
      var act = '';
      if (a.from_backup) act += '<button type="button" class="uf-job" onclick="ufRestore(\'' + esc(a.path) + '\',\'backup\')">Restore from backup</button>';
      if (a.from_official) act += '<button type="button" class="uf-job" onclick="ufRestore(\'' + esc(a.path) + '\',\'official\')">Restore from the Unraid release</button>';
      if (a.accept) act += '<button type="button" onclick="ufAccept(\'' + esc(a.path) + '\')" title="The file was changed on purpose: take its current content as good">Accept as good</button>';
      return '<dt class="uf-alarm-row uf-row-name" title="since ' + esc(when(a.first)) + '">' + esc(KIND[a.kind] || a.kind) + '</dt>' +
        '<dd class="uf-alarm-row"><div class="uf-alarm' + (a.warning ? ' uf-warning' : '') + '"><span class="uf-text">' + esc(a.text) + '</span>' +
        (act ? '<div class="uf-actions">' + act + '</div>' : '') + '</div></dd>';
    }).join('');
    $(rows).insertBefore('#uf-alarms-end');

    $('#uf-last-full').html('Full: ' + esc(when(s.last_full)) + (s.last_full_result ? '<br><span class="uf-muted">' + esc(s.last_full_result) + '</span>' : ''));
    var q = s.quick;
    $('#uf-last-quick').text('Quick: ' + when(s.last_quick) + (q ? ' - ' + q.changed + ' changed, ' + q.added + ' new, ' + q.removed + ' gone since the snapshot' : ''));
    var sn = s.snapshot || {};
    $('#uf-snapshot').html(sn.present ? esc(sn.files + ' files, ' + sn.copies + ' of 2 copies whole') + (sn.note ? '<br><span style="color:var(--uf-warn)">' + esc(sn.note) + '</span>' : '') +
                           (s.stick ? '<br><span class="uf-muted">' + esc(bytes(s.stick.free) + ' free of ' + bytes(s.stick.size) + ' on the stick') + '</span>' : '')
                         : '<span class="uf-muted">none yet: taken by the first full check without damage</span>');
    renderSpeed(s.speeds || []);
    renderTargetStatus();
    markJobs();
  }

  // while a job runs (or was just started), no other one can be: the running one's button says what it does
  var starting = null;   // {job, until}: clicked, not yet seen running
  function jobText(what) {
    return /^check/.test(what) ? 'checking' : /^backup/.test(what) ? 'backing up' : /^verify/.test(what) ? 'verifying' : /^restore/.test(what) ? 'restoring' : what;
  }
  function pct(b) { return b && b.total ? ' ' + Math.floor(100 * b.done / b.total) + ' %' : ''; }
  // what's running, for the tooltip of the buttons it disables: "Backing up to NAME, 42 %, since 05:00"
  function jobTitle(job, b) {
    var m = /^(\w+)(?: (\d+))?/.exec(job) || [], t = m[2] && (status.targets || []).filter(function (x) { return x.id === +m[2]; })[0];
    var name = t ? (t.name || t.where) : '', what = jobText(job);
    what = job === 'backup all' ? 'backing up to all targets' :
           what === 'backing up' && name ? 'backing up to ' + name : what === 'verifying' && name ? 'verifying the backups on ' + name : what;
    var since = b && b.started ? ', since ' + new Date(b.started * 1000).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }) : '';
    return 'Unflash is ' + what + (b ? pct(b).replace(/^ /, ', ') : '') + since + '.';
  }
  // ---- Restore: the newest good backup that holds a whole stick (bz* included), and how to use it ----
  var restoreOpened = false;
  function renderRestore(s) {
    var best = null, newer = null;
    (s.targets || []).forEach(function (t) {
      (t.versions || []).forEach(function (v) {
        if (v.status !== 'ok') return;
        var c = { t: t, v: v };
        if (v.full) { if (!best || v.time > best.v.time) best = c; }
        else if (!newer || v.time > newer.v.time) newer = c;
      });
    });
    var damaged = s.health === 'alarm', sum, body;
    if (best) {
      var tn = best.t.name || best.t.where;
      sum = 'Newest complete backup: ' + when(best.v.time).replace(/ \(.*/, '') + ' on ' + tn;
      body = '<div><a href="' + EXEC + '?action=download&id=' + best.t.id + '&name=' + encodeURIComponent(best.v.name) + '">Download ' + esc(best.v.name) + '</a>' +
             ' <span class="uf-muted">' + esc(bytes(best.v.size)) + '</span></div>';
      if (newer && newer.v.time > best.v.time)
        body += '<div class="uf-muted">Newer backups leave out the system files (bz*), so they can\'t make a stick on their own.</div>';
    } else {
      sum = 'No complete backup yet';
      body = '<div class="uf-muted">' + ((s.targets || []).length
        ? 'None of the backups holds the system files (bz*), so none can make a stick on its own. Back up to a target with “leave out bz*” off.'
        : 'Add a backup target above; its first backup can make a new stick.') + '</div>';
    }
    body = '<div class="uf-restore-dl">' + body + '</div>';   // the download and its notes, set apart from the steps
    body += '<ol class="uf-steps"><li>' + (best && best.t.encrypt ? 'Download and decrypt the backup.' : 'Download the backup.') + '</li>' +
            '<li>Write it onto a new stick with the <a href="https://unraid.net/getting-started" target="_blank" rel="noopener">Unraid USB Creator</a>: <em>Restore Backup</em>, <em>Local Zip</em>.</li>' +
            '<li>Boot from the new stick. The license belongs to the old stick: Unraid offers to move it to the new one (<em>Tools → Registration</em>).</li></ol>';
    $('#uf-restore-sum').text(sum);
    $('#uf-restore-body').html(body);
    // damage: open on each visit (it can be closed while on the page), and pointed to from the stick's line
    if (damaged && !restoreOpened) { $('#uf-restore').prop('open', true); restoreOpened = true; }
    if (!damaged) restoreOpened = false;
  }
  // open or closed as left last time (this browser)
  try { if (localStorage.getItem('unflash.restoreOpen') === '1') $('#uf-restore').prop('open', true); } catch (e) {}
  $('#uf-restore').on('toggle', function () { try { localStorage.setItem('unflash.restoreOpen', this.open ? '1' : '0'); } catch (e) {} });
  window.ufBackupAll = function () {
    if (!applyBtn.disabled) { showMsg('Apply the changes first.', false); return; }
    startJob('backup all'); act({ action: 'backup_all' }, null, true);
  };
  window.ufGoRestore = function () {
    $('#uf-restore').prop('open', true);
    document.getElementById('uf-restore-dt').scrollIntoView({ behavior: 'smooth', block: 'start' });
    return false;
  };

  // a restore started here: its result into the message line when it ends
  var restoreSince = 0;
  function restoreDone() {
    var r = status.last_restore;
    if (!restoreSince || status.busy || !r || r.time < restoreSince) return;
    restoreSince = 0;
    showMsg(r.text, r.ok);
  }
  function markJobs() {
    restoreDone();
    var b = status.busy, job = b ? b.what : starting && Date.now() < starting.until ? starting.job : null;
    $('button.uf-job').each(function () {
      if (job) {
        if (!this.dataset.label) { this.dataset.label = this.textContent; this.dataset.was = this.disabled ? '1' : ''; }
        if (this.dataset.title === undefined) this.dataset.title = this.title || '';
        this.disabled = true;
        this.title = jobTitle(job, b);
        if (this.dataset.job === job) {
          var t = jobText(job);
          this.innerHTML = '<span class="uf-spinner"></span>' + esc(t.charAt(0).toUpperCase() + t.slice(1)) + (b ? pct(b) : '…');
        }
      } else if (this.dataset.label) {
        this.textContent = this.dataset.label; this.disabled = this.dataset.was === '1';
        this.title = this.dataset.title || '';
        delete this.dataset.label; delete this.dataset.was; delete this.dataset.title;
      }
    });
  }
  function startJob(job) {
    starting = { job: job, until: Date.now() + 10000 };
    markJobs();
  }

  // a small chart of the read speed over the full checks, with the median dashed
  function renderSpeed(sp) {
    var el = $('#uf-speed');
    if (!sp.length) { el.html('<span class="uf-muted">measured by the full checks</span>'); return; }
    var v = sp.map(function (x) { return x[1]; }), max = Math.max.apply(null, v) * 1.1 || 1;
    var sorted = v.slice().sort(function (a, b) { return a - b; }), med = sorted[Math.floor(sorted.length / 2)];
    // the scale as in a 36 px chart from 0 to the top value; then as much room above or below as it takes
    // to put the usual speed (the dashed line) in the vertical middle
    var W = 400, H0 = 36, n = v.length, yOf = function (y) { return H0 - 2 - (H0 - 4) * y / max; };
    var m0 = yOf(med), half = Math.max(m0, H0 - m0), off = half - m0, H = Math.round(2 * half);
    var pts = v.map(function (y, i) { return (n === 1 ? W : i * W / (n - 1)).toFixed(1) + ',' + (yOf(y) + off).toFixed(1); }).join(' ');
    var my = (m0 + off).toFixed(1);
    var last = sp[sp.length - 1];
    el.html('<div><span>' + last[1].toFixed(1) + ' MB/s at the last full check</span> <span class="uf-muted">· usually ' + med.toFixed(1) + ' MB/s</span></div>' +
            '<svg viewBox="0 0 ' + W + ' ' + H + '" style="height:' + H + 'px" preserveAspectRatio="none"><line class="uf-med" x1="0" x2="' + W + '" y1="' + my + '" y2="' + my + '"/>' +
            '<polyline points="' + pts + '"><title>' + esc(n + ' full checks') + '</title></polyline></svg>');
  }

  // ---- targets: from the settings (TARGET_n_*), with their state from the status ----
  var targets = [];
  function readTargets() {
    var t = {};
    Object.keys(cfg).forEach(function (k) {
      var m = k.match(/^TARGET_(\d+)_([A-Z_]+)$/);
      if (m) (t[m[1]] = t[m[1]] || { id: +m[1] })[m[2]] = cfg[k];
    });
    targets = Object.keys(t).map(function (k) { return t[k]; }).sort(function (a, b) { return a.id - b.id; });
  }
  function placeOf(path) {
    var best = '';
    places.forEach(function (p) { if ((path === p || path.indexOf(p + '/') === 0) && p.length > best.length) best = p; });
    return best;
  }
  var openTargets = JSON.parse(localStorage.getItem('ufOpenTargets') || '{}');
  var TYPES = { local: 'Share or pool on this server', smb: 'SMB share (another computer or NAS)', webdav: 'WebDAV (Nextcloud, ownCloud, ...)',
                sftp: 'SFTP (SSH)', custom: 'Custom rclone remote (advanced)' };
  function has(id, f) { return (secrets[id] || []).indexOf(f) >= 0; }
  function tlabel(t) {
    if (t.NAME) return t.NAME;
    if ((t.TYPE || 'local') === 'local') return t.PATH || 'new target';
    var w = t.TYPE === 'webdav' ? t.URL : t.TYPE === 'custom' ? 'custom remote' : t.HOST;
    return w ? w + (t.PATH ? '/' + t.PATH : '') : 'new target';
  }
  // a row of the settings grid, shown for these types only ('' = all)
  function frow(types, label, field, cls) {
    var c = 'uf-f' + (cls ? ' ' + cls : '');
    return '<span class="' + c + '" data-types="' + types + '">' + label + '</span><span class="' + c + '" data-types="' + types + '">' + field + '</span>';
  }
  function pw(cls, id, f, hint) {
    return '<input type="password" class="' + cls + '" autocomplete="new-password" spellcheck="false" placeholder="' +
           (has(id, f) ? 'kept; type to change' : hint) + '">';
  }
  function showType(el) {
    var type = el.find('.uf-t-type').val();
    el.find('.uf-f').each(function () { var ts = this.dataset.types; $(this).toggle(!ts || ts.split(' ').indexOf(type) >= 0); });
  }
  function cryptHtml(t) {
    if (has(t.id, 'CRYPT')) return '<span class="uf-muted"><i class="fa fa-lock"></i> encrypted</span>';
    var on = t.ENCRYPT !== 'no';
    var h = '<label><input type="checkbox" class="uf-t-encrypt"' + (on ? ' checked' : '') + '> encrypt the backups</label>';
    if (on && t._pw) h += '<div class="uf-pwbox"><div>Encryption password: <code class="uf-pw">' + esc(t._pw) + '</code> ' +
        '<button type="button" class="uf-small uf-copy">' + (t._copied ? 'Copied' : 'Copy') + '</button></div>' +
        '<div class="uf-hint">Without this password, these backups can\'t be restored. Keep it somewhere other than this server ' +
        '(a password manager). It is shown only now; Apply works once it was copied.</div></div>';
    return h;
  }
  function renderTargets() {
    $('.uf-target-row').remove();
    var html = targets.map(function (t) {
      if (t._del) return '<dt class="uf-target-row uf-row-name uf-deleting"><code title="' + esc(tlabel(t)) + '">' + esc(tlabel(t)) + '</code></dt>' +
        '<dd class="uf-target-row uf-del-row" data-id="' + t.id + '"><div class="uf-target uf-deleting">' +
        '<div style="color:var(--uf-bad)">deleted with Apply - existing backups are kept</div><div class="uf-bottom">' +
        '<button type="button" class="uf-small" onclick="ufSave()" title="The same as Apply below">Apply</button><button type="button" class="uf-small uf-undo">Undo</button></div></div></dd>';
      var type = t.TYPE || 'local', saved = isSaved(t);
      var path = type === 'local' ? t.PATH || '' : '', place = placeOf(path), sub = place ? path.slice(place.length).replace(/^\//, '') : path;
      var opts = places.map(function (p) { return '<option' + (p === place ? ' selected' : '') + '>' + esc(p) + '</option>'; }).join('');
      if (!place) opts = '<option value="" selected>' + (path ? 'other:' : 'choose') + '</option>' + opts;
      var tsel = '<select class="uf-t-type"' + (saved ? ' disabled title="For another place, add a new target"' : '') + '>' +
        Object.keys(TYPES).map(function (k) { return '<option value="' + k + '"' + (k === type ? ' selected' : '') + '>' + TYPES[k] + '</option>'; }).join('') + '</select>';
      var net = 'smb webdav sftp custom', v = function (f) { return esc(t[f] || ''); };
      var inp = function (cls, f, ph, extra) { return '<input type="text" class="' + cls + '" value="' + v(f) + '" placeholder="' + ph + '" spellcheck="false"' + (extra || '') + '>'; };
      return '<dt class="uf-target-row uf-row-name"><code title="' + esc(tlabel(t)) + '">' + esc(tlabel(t)) + '</code></dt>' +
        '<dd class="uf-target-row' + (saved ? '' : ' uf-new') + '" data-id="' + t.id + '"><details class="uf-target' + (saved ? '' : ' uf-new') + '"' + (openTargets[t.id] || !saved ? ' open' : '') + '>' +
        '<summary><span class="uf-t-summary"></span></summary><div class="uf-t-state"></div>' +
        '<details class="uf-t-settings"' + (setOpen[t.id] || !saved ? ' open' : '') + '><summary>Settings</summary><div class="uf-grid">' +
        frow('', 'Enabled', '<input type="checkbox" class="uf-t-on"' + (t.ENABLED !== 'no' ? ' checked' : '') + '>') +
        frow('', 'Name', '<input type="text" class="uf-t-name" value="' + esc(t.NAME || '') + '" placeholder="optional" spellcheck="false">') +
        frow('', 'Type', tsel, 'uf-gap-after') +
        frow('local', 'Folder', '<span class="uf-folder"><select class="uf-t-place">' + opts + '</select>/<input type="text" class="uf-t-sub" value="' + esc(sub) + '" placeholder="subfolder" spellcheck="false"></span>') +
        frow('smb sftp', 'Server', '<span class="uf-hostline">' + inp('uf-t-host', 'HOST', 'name or IP address') + '<span class="uf-f" data-types="sftp">port ' + inp('uf-t-port uf-short', 'PORT', '22') + '</span></span>') +
        frow('webdav', 'Address', inp('uf-t-url uf-line', 'URL', 'https://cloud.example.com/remote.php/dav/files/USER')) +
        frow('webdav', 'Server kind', '<select class="uf-t-vendor">' + [['nextcloud', 'Nextcloud'], ['owncloud', 'ownCloud'], ['other', 'other']].map(function (o) {
          return '<option value="' + o[0] + '"' + ((t.VENDOR || 'nextcloud') === o[0] ? ' selected' : '') + '>' + o[1] + '</option>'; }).join('') + '</select>') +
        frow('smb', 'Share', inp('uf-t-share', 'PATH', 'share or share/folder')) +
        frow('webdav sftp custom', 'Folder', inp('uf-t-folder', 'PATH', 'optional')) +
        frow('smb webdav sftp', 'User', inp('uf-t-user', 'USER', '')) +
        frow('smb webdav sftp', 'Password', pw('uf-t-pass', t.id, 'PASS', type === 'sftp' ? 'or a key below' : '')) +
        frow('sftp', 'Key', '<textarea class="uf-t-key uf-line" rows="2" spellcheck="false" placeholder="' + (has(t.id, 'KEY') ? 'kept; paste to change' : 'optional: a private key (PEM), instead of the password') + '"></textarea>') +
        frow('sftp', 'Host key', inp('uf-t-hostkey uf-line', 'HOSTKEY', 'optional: ssh-ed25519 AAAA... (then no other server is accepted)')) +
        frow('custom', 'rclone remote', '<textarea class="uf-t-custom uf-line" rows="4" spellcheck="false" placeholder="' +
          (has(t.id, 'CUSTOM') ? 'kept; paste to change' : '[name]&#10;type = ...&#10;(a section from rclone.conf)') + '"></textarea>') +
        frow(net, 'Encryption', '<span class="uf-t-crypt">' + cryptHtml(t) + '</span>') +
        frow(net, '', '<button type="button" class="uf-small uf-test">Test connection</button> <span class="uf-t-testmsg"></span>') +
        frow('', 'Schedule', '<span class="uf-sched uf-t-backup"></span>', 'uf-gap-before') +
        frow('', '', '<label><input type="checkbox" class="uf-t-after"' + (t.AFTER_CHANGE === 'yes' ? ' checked' : '') + '> also after changes</label>') +
        frow('', 'Keep', '<input type="number" min="1" max="365" class="uf-t-keep" value="' + esc(t.KEEP || DEF.TARGET_KEEP) + '"> newest') +
        frow('', '', '<input type="number" min="0" max="120" class="uf-t-monthly" value="' + esc(t.MONTHLY || DEF.TARGET_MONTHLY) + '"> months, the newest of each') +
        frow('', '<span class="uf-adv-label">Advanced</span>', '<details class="uf-adv"' + (advOpen[t.id] ? ' open' : '') + '><summary class="uf-adv-sum"></summary><div class="uf-adv-body">' +
          '<div>Verify <span class="uf-sched uf-t-verify"></span></div><div>' + '<label title="The zip then lacks bzimage, bzroot, bzmodules, ... (about 1.3 GB). Restoring needs the official Unraid zip of the same version as well; the backup notes which."><input type="checkbox" class="uf-t-skipbz"' + (t.SKIP_BZ === 'yes' ? ' checked' : '') + '> leave out the system files (bz*)</label>' + '</div></div></details>', 'uf-gap-before uf-top') +
        '<div class="uf-f uf-bottom uf-gap-before">' + (saved ? '<button type="button" class="uf-small uf-delete" title="Existing backups are kept">Delete target</button>'
          : '<button type="button" class="uf-small" onclick="ufSave()" title="The same as Apply below">Apply</button><button type="button" class="uf-small uf-cancel">Discard</button>') + '</div>' +
        '</div></details></details></dd>';
    }).join('');
    $(html).insertBefore('#uf-targets-end');
    $('dd.uf-target-row').not('.uf-del-row').each(function () {
      var t = targets.filter(function (x) { return x.id === +this.dataset.id; }, this)[0];
      schedInit($(this).find('.uf-t-backup'), t.BACKUP || DEF.TARGET_BACKUP, false);
      schedInit($(this).find('.uf-t-verify'), t.VERIFY || DEF.TARGET_VERIFY, false);
      showType($(this)); advSummary($(this));
    });
    showIgnore();
    $('#uf-targets-summary').text(targets.length ? targets.length + ' target' + (targets.length === 1 ? '' : 's') : 'none yet: no backups are made');
    $('.uf-add-row').toggle(targets.every(isSaved));   // back once the new one is applied or discarded
    $('#uf-targets-actions').toggle(targets.length > 0);
    renderTargetStatus();
  }
  // the folded Advanced settings in a few words
  function advSummary(el) {
    var k = schedVal(el.find('.uf-t-verify')).split(' ')[0];
    var ver = k === 'off' ? 'no verify' : 'verify ' + k;
    el.find('.uf-adv-sum').text('system files ' + (el.find('.uf-t-skipbz').prop('checked') ? 'excluded' : 'included') + ', ' + ver);
  }
  $(document).on('change', 'dd.uf-target-row .uf-adv input, dd.uf-target-row .uf-adv select', function () { advSummary($(this).closest('dd')); });
  $(document).on('click', 'dd.uf-target-row .uf-adv-label', function () { var d = $(this).closest('dd').find('.uf-adv')[0]; d.open = !d.open; });
  function target(id) { return targets.filter(function (x) { return x.id === id; })[0]; }
  function isSaved(t) { return !!cfg['TARGET_' + t.id + '_TYPE'] || !!cfg['TARGET_' + t.id + '_PATH']; }
  // encryption on for a new network target: a password made on the server, shown once
  function needPassword(t, el) {
    if ((t.TYPE || 'local') === 'local' || t.ENCRYPT === 'no' || has(t.id, 'CRYPT') || t._pw) return;
    $.post(EXEC, { action: 'new_password' }, function (r) {
      if (!r.ok) { showMsg('Can\'t make an encryption password.', false); return; }
      t._pw = r.password; t._copied = false;
      el.find('.uf-t-crypt').html(cryptHtml(t));
    }, 'json');
  }
  $(document).on('change', 'dd.uf-target-row .uf-t-type', function () {
    var el = $(this).closest('dd'), t = target(+el.data('id'));
    t.TYPE = this.value; showType(el); needPassword(t, el);
  });
  $(document).on('change', 'dd.uf-target-row .uf-t-encrypt', function () {
    var el = $(this).closest('dd'), t = target(+el.data('id'));
    t.ENCRYPT = this.checked ? 'yes' : 'no';
    if (!this.checked) { t._pw = null; }
    el.find('.uf-t-crypt').html(cryptHtml(t)); needPassword(t, el);
  });
  $(document).on('click', 'dd.uf-target-row .uf-copy', function () {
    var el = $(this).closest('dd'), t = target(+el.data('id')), btn = this;
    var done = function () { t._copied = true; btn.textContent = 'Copied'; changed(btn); };
    if (navigator.clipboard && window.isSecureContext) navigator.clipboard.writeText(t._pw).then(done, function () { selectPw(el); });
    else { selectPw(el); try { if (document.execCommand('copy')) done(); } catch (e) {} }
  });
  function selectPw(el) { var r = document.createRange(); r.selectNodeContents(el.find('.uf-pw')[0]); var s = window.getSelection(); s.removeAllRanges(); s.addRange(r); }
  $(document).on('click', 'dd.uf-target-row .uf-test', function () {
    var el = $(this).closest('dd'), id = +el.data('id'), btn = this, msg = el.find('.uf-t-testmsg');
    var data = collect(true);
    if (!data) return;
    data.action = 'test_target'; data.id = id;
    setBusy(btn, 'Testing…'); msg.text('');
    $.post(EXEC, data, function (r) {
      setIdle(btn);
      msg.css('color', r.ok ? 'var(--uf-ok)' : 'var(--uf-bad)').text(r.message);
    }, 'json').fail(function (x) { setIdle(btn); msg.css('color', 'var(--uf-bad)').text('Error: ' + x.statusText); });
  });
  function renderTargetStatus() {
    $('dd.uf-target-row').not('.uf-del-row').each(function () {
      var id = +this.dataset.id, s = (status.targets || []).filter(function (x) { return x.id === id; })[0], el = $(this);
      var t = targets.filter(function (x) { return x.id === id; })[0] || {};
      var ok = s && s.versions ? s.versions.filter(function (v) { return v.status === 'ok'; }) : [];
      el.find('.uf-t-summary').html(!s || t._edited ? NOT_SAVED
        : (t.ENABLED === 'no' ? '<span class="uf-muted">off</span> · ' : '') + esc(ok.length ? ok.length + ' backup' + (ok.length === 1 ? '' : 's') + ', newest ' + ago(ok[0].time) : 'no backup yet') +
          (!s.ok ? ' · <span style="color:var(--uf-bad)">last try failed</span>' : s.verify_ok === false ? ' · <span style="color:var(--uf-bad)">last verify failed</span>' : !s.available ? ' · <span style="color:var(--uf-warn)">' + esc(s.why) + '</span>' : '') +
          (s.missed ? ' · <span style="color:var(--uf-warn)">backup missed</span>' : ''));
      if (!s) { el.find('.uf-t-state').html(''); return; }
      var more = el.find('.uf-more').prop('open');
      // only what went wrong: a backup that worked is the newest row of the list
      var h = (s.result && !s.ok ? '<div style="color:var(--uf-bad)">' + esc(s.result) + '</div>' : '') +
              (s.verify_ok === false && s.verify_result ? '<div style="color:var(--uf-bad)">' + esc(s.verify_result) + '</div>' : '');
      if (s.missed) h = '<div style="color:var(--uf-warn)">' + esc(s.missed) + '</div>' + h;
      // fine: read back when made; verified with the target's last verify, if it came after
      // a fine backup: by the target's last verify if that came after it, else by the read-back right after the backup
      var fine = function (v) {
        return s.last_verify && s.last_verify >= v.time ? 'Verified ' + when(s.last_verify).replace(/ \(.*/, '') : 'Verified ' + when(v.time).replace(/ \(.*/, '') + ' after backup';
      };
      var row = function (v) {
        var dl = v.status !== 'damaged' ? '<a href="' + EXEC + '?action=download&id=' + id + '&name=' + encodeURIComponent(v.name) + '" title="' + esc(v.name) + '">Download</a>' : '';
        var tip = v.status === 'ok' ? ' title="' + esc(fine(v)) + '"' : '';   // on the row but Download (that has its own)
        return '<tr class="' + (v.status === 'damaged' ? 'uf-damaged' : '') + '"><td' + tip + '>' + esc(when(v.time).replace(/ \(.*/, '')) +
               (v.name === s.pinned ? ' <i class="fa fa-thumb-tack" title="last good before the damage"></i>' : '') +
               '</td><td' + tip + '>' + esc(bytes(v.size)) + '</td><td' + tip + '>' + (v.status === 'ok' ? '<span style="color:var(--uf-ok)">fine</span>' : esc(v.status)) + '</td><td>' + dl + '</td></tr>';
      };
      var table = function (vs) { return '<table class="uf-versions"><colgroup><col><col class="uf-c-size"><col class="uf-c-st"><col class="uf-c-dl"></colgroup>' + vs.map(row).join('') + '</table>'; };
      if (s.versions.length) {
        h += table(s.versions.slice(0, 3));
        if (s.versions.length > 3) h += '<details class="uf-more"' + (more ? ' open' : '') + '><summary>' + (s.versions.length - 3) + ' older</summary>' + table(s.versions.slice(3)) + '</details>';
      }
      h += '<div class="uf-actions"><button type="button" class="uf-job" data-job="backup ' + id + '" onclick="ufRun(\'backup\',' + id + ')">Back up now</button>' +
           '<button type="button" class="uf-job" data-job="verify ' + id + '" onclick="ufRun(\'verify\',' + id + ')"' + (s.versions.length ? '' : ' disabled title="No backup here to verify yet"') + '>Verify now</button></div>';
      var pin = s.pinned && s.versions.filter(function (v) { return v.name === s.pinned; })[0];
      if (s.pinned) h += '<div class="uf-hint" style="display:flex;gap:8px;align-items:center;flex-wrap:wrap"><span><i class="fa fa-thumb-tack"></i> ' +
                          esc(pin ? when(pin.time).replace(/ \(.*/, '') : s.pinned) + ' is kept as the last good one before the damage</span>' +
                          '<button type="button" class="uf-small" onclick="ufUnpin(' + id + ')" title="Let it go when the normal rules say so">Release</button></div>';
      el.find('.uf-t-state').html(h);
    });
  }
  var setOpen = {}, advOpen = {};
  // 'toggle' doesn't bubble: caught on the way down
  document.addEventListener('toggle', function (e) {
    var d = e.target, id = d.closest && $(d).closest('dd.uf-target-row').data('id');
    if (!id) return;
    if (d.classList.contains('uf-t-settings')) setOpen[id] = d.open;
    else if (d.classList.contains('uf-adv')) advOpen[id] = d.open;
    else if (d.classList.contains('uf-target')) {
      openTargets[id] = d.open ? 1 : 0;
      localStorage.setItem('ufOpenTargets', JSON.stringify(openTargets));
    }
  }, true);
  $(document).on('change input', 'dd.uf-target-row input, dd.uf-target-row select', changed);
  $(document).on('change', '.uf-t-after', showIgnore);
  $('#uf_CHANGE_IGNORE').on('input', changed);
  // the ignore list only matters with backups after changes
  function showIgnore() { $('.uf-ignore-row').toggle($('.uf-t-after:checked').length > 0); }
  // Apply as it was, apart from new and deleted targets: so Discard and Undo leave it as before
  function applyState() { applyBtn.disabled = !dirty && targets.every(function (t) { return isSaved(t) && !t._del; }); }
  // deleted only with Apply: until then the row says so, with Undo
  $(document).on('click', 'dd.uf-target-row .uf-delete', function () {
    fromRows();
    target(+$(this).closest('dd').data('id'))._del = true;
    renderTargets(); applyState();
  });
  $(document).on('click', 'dd.uf-target-row .uf-undo', function () {
    target(+$(this).closest('dd').data('id'))._del = false;
    renderTargets(); applyState();
  });
  $(document).on('click', 'dd.uf-target-row .uf-cancel', function () {
    var id = +$(this).closest('dd').data('id');
    fromRows();
    targets = targets.filter(function (t) { return t.id !== id; });
    renderTargets(); applyState();
  });
  function fromRows() {
    $('dd.uf-target-row').not('.uf-del-row').each(function () {
      var id = +this.dataset.id, e = $(this), t = target(id);
      var val = function (c) { return (e.find(c).val() || '').trim(); };
      t.TYPE = e.find('.uf-t-type').val();
      if (t.TYPE === 'local') {
        var place = e.find('.uf-t-place').val(), sub = val('.uf-t-sub').replace(/^\/+|\/+$/g, '');
        t.PATH = place ? place + (sub ? '/' + sub : '') : (sub ? '/' + sub : '');
      } else {
        t.PATH = val(t.TYPE === 'smb' ? '.uf-t-share' : '.uf-t-folder').replace(/\/+$/, '');
        t.HOST = val('.uf-t-host'); t.PORT = val('.uf-t-port'); t.URL = val('.uf-t-url'); t.VENDOR = e.find('.uf-t-vendor').val();
        t.USER = val('.uf-t-user'); t.HOSTKEY = val('.uf-t-hostkey');
        t._pass = e.find('.uf-t-pass').val(); t._key = e.find('.uf-t-key').val(); t._custom = e.find('.uf-t-custom').val();
        t.ENCRYPT = has(id, 'CRYPT') ? 'yes' : (e.find('.uf-t-encrypt').prop('checked') ? 'yes' : 'no');
      }
      t.NAME = val('.uf-t-name');
      t.ENABLED = e.find('.uf-t-on').prop('checked') ? 'yes' : 'no';
      t.SKIP_BZ = e.find('.uf-t-skipbz').prop('checked') ? 'yes' : 'no';
      t.AFTER_CHANGE = e.find('.uf-t-after').prop('checked') ? 'yes' : 'no';
      t.BACKUP = schedVal(e.find('.uf-t-backup'));
      t.VERIFY = schedVal(e.find('.uf-t-verify'));
      t.KEEP = e.find('.uf-t-keep').val();
      t.MONTHLY = e.find('.uf-t-monthly').val();
    });
  }
  function b64(s) { return btoa(unescape(encodeURIComponent(s))); }
  // everything to save (or test), or null with a message
  function collect(test) {
    fromRows();
    var kept = targets.filter(function (t) { return !t._del; });   // a deleted one: left out, so the save removes it
    var bad = kept.filter(function (t) { return t.TYPE === 'local' && !t.PATH; });
    if (bad.length) { showMsg('Choose a share or pool for every target (or discard the empty one).', false); return null; }
    var nocopy = kept.filter(function (t) { return t._pw && t.ENCRYPT === 'yes' && !t._copied; });
    if (nocopy.length && !test) { showMsg('Copy the encryption password first (and keep it somewhere safe).', false); return null; }
    var data = { NOTIFY_WARNINGS: $('#uf_NOTIFY_WARNINGS').prop('checked') ? 'yes' : 'no',
                 NOTIFY_BACKUPS: $('#uf_NOTIFY_BACKUPS').prop('checked') ? 'yes' : 'no', LOG_LEVEL: $('#uf_LOG_LEVEL').val(),
                 CHANGE_IGNORE: $('#uf_CHANGE_IGNORE').val().trim().replace(/\s+/g, ' ') };
    $('.uf-sched[data-key]').each(function () { data[this.dataset.key] = schedVal(this); });
    kept.forEach(function (t) {
      var p = 'TARGET_' + t.id + '_';   // a target keeps its number: its backups and state are filed under it
      ['TYPE', 'NAME', 'PATH', 'ENABLED', 'BACKUP', 'VERIFY', 'KEEP', 'MONTHLY', 'SKIP_BZ', 'AFTER_CHANGE'].forEach(function (f) { data[p + f] = t[f] || ''; });
      if (t.TYPE !== 'local') {
        ['HOST', 'PORT', 'URL', 'VENDOR', 'USER', 'HOSTKEY', 'ENCRYPT'].forEach(function (f) { data[p + f] = t[f] || ''; });
        if (t._pass) data[p + 'PASS_B64'] = b64(t._pass);
        if (t._key && t._key.trim()) data[p + 'KEY_B64'] = b64(t._key.trim() + '\n');
        if (t._custom && t._custom.trim()) data[p + 'CUSTOM_B64'] = b64(t._custom.trim() + '\n');
        if (t._pw && t.ENCRYPT === 'yes') data[p + 'CRYPT_B64'] = b64(t._pw);
      }
    });
    return data;
  }
  window.ufAddTarget = function () {
    fromRows();
    var id = 1;   // the lowest free number (16 at most)
    while (targets.some(function (t) { return t.id === id; })) id++;
    if (id > 16) { showMsg('16 targets at most.', false); return; }
    targets.push({ id: id, PATH: '', TYPE: 'local', ENABLED: 'yes', ENCRYPT: 'yes', BACKUP: DEF.TARGET_BACKUP, VERIFY: DEF.TARGET_VERIFY, KEEP: DEF.TARGET_KEEP, MONTHLY: DEF.TARGET_MONTHLY });
    renderTargets(); applyBtn.disabled = false;
    // only the new one open
    var row = $('dd.uf-target-row[data-id="' + id + '"]');
    $('dd.uf-target-row').not(row).find('details.uf-target[open]').prop('open', false);
    // Apply in view, but not at the cost of the new target's top
    var top = row[0].getBoundingClientRect().top, bottom = applyBtn.getBoundingClientRect().bottom;
    if (bottom - top < window.innerHeight - 20) applyBtn.scrollIntoView({ behavior: 'smooth', block: 'nearest' });
    else row[0].scrollIntoView({ behavior: 'smooth', block: 'start' });
  };

  // ---- actions ----
  window.ufSave = function () {
    if (applyBtn.disabled) return;   // nothing to apply, or applying: the small Apply buttons too
    var data = collect();
    if (!data) return;
    data.action = 'save';
    setBusy(applyBtn, 'Applying…');
    post(data, function (r) {
      showMsg(r.message, r.ok);
      setIdle(applyBtn); applyBtn.disabled = r.ok; if (r.ok) dirty = false;
      if (r.secrets) secrets = r.secrets;
      if (r.ok && r.cfg) { cfg = r.cfg; readTargets(); renderTargets(); $('.uf-sched[data-key]').each(function () { schedInit(this, cfg[this.dataset.key], true); }); }
      apply(r);
    });
  };
  function apply(r) {
    if (r.status) renderStatus(r.status);
    if (lb && r.log !== undefined) {
      var atBottom = lb.scrollTop + lb.clientHeight >= lb.scrollHeight - 10;
      lb.value = r.log;
      if (atBottom) lb.scrollTop = lb.scrollHeight;
    }
  }
  function act(data, confirmText, job) {
    if (confirmText && !confirm(confirmText)) return false;
    post(data, function (r) {
      if (r.message) showMsg(r.message, r.ok);
      if (job) starting = null;   // the answer comes once the job runs (or failed to start): its status says the rest
      apply(r); schedulePoll(1500);
    });
    return true;
  }
  window.ufCheck = function () { startJob('check'); act({ action: 'check', depth: 'full' }, null, true); };
  window.ufRun = function (what, id) {
    if (!applyBtn.disabled) { showMsg('Apply the changes first.', false); return; }
    startJob(what + ' ' + id); act({ action: what, id: id }, null, true);
  };
  window.ufRestore = function (path, from) {
    if (!confirm(from === 'official'
      ? 'Download the official Unraid release (about 1.3 GB) and put back ' + path + ' from it? The damaged file is kept as ' + path + '.corrupt.'
      : 'Put back ' + path + ' from the newest backup that has its good version? The damaged file is kept as ' + path + '.corrupt.')) return;
    restoreSince = status.now || Math.floor(Date.now() / 1000);
    startJob('restore'); act({ action: 'restore', path: path, from: from }, null, true);
  };
  window.ufAccept = function (path) {
    act({ action: 'accept', path: path }, 'Take the current content of ' + path + ' as good? Do this only if it was changed on purpose (by you or a tool that kept the old date).');
  };
  window.ufUnpin = function (id) { act({ action: 'unpin', id: id }); };
  window.ufClearLog = function () { post({ action: 'clear_log' }, function (r) { showMsg(r.message, r.ok); if (lb) lb.value = ''; }); };
  window.ufToggleHelp = function (dt) {
    var dd = dt.nextElementSibling;
    while (dd && dd.tagName !== 'DD') dd = dd.nextElementSibling;
    var help = dt.dataset.help ? document.getElementById(dt.dataset.help) : dd && dd.querySelector('.uf-help');
    if (help) help.classList.toggle('open');
  };

  // ---- polling: often while a job runs, else every 15 s ----
  var pollTimer = null;
  function schedulePoll(ms) {
    clearTimeout(pollTimer);
    pollTimer = setTimeout(function () {
      post({ action: 'poll' }, function (r) { apply(r); schedulePoll(r.status && r.status.busy ? 2000 : 15000); });
    }, ms);
  }

  readTargets();
  renderTargets();
  renderStatus(status);
  schedulePoll(status.busy ? 2000 : 15000);
}());
</script>
