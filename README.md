# Unflash - Boot Stick Safety for Unraid

Checks the Unraid boot stick for silent damage and keeps verified backups of it, on this server and on other computers.

USB sticks fail quietly: a file changes on the stick, its date stays the same, and nothing reports an error. Unraid runs on with a damaged system file until something crashes or the server doesn't boot any more. Unflash notices such a change when it happens, says which file it is and what to do, and keeps backups made only from a stick without damage - so the backup you restore from is one you can trust.

<p align="center">
  <img src="images/header.png" alt="Unflash banner" />
</p>

<p align="center">
  <a href="https://github.com/kaedinger/unflash/releases/latest"><img src="https://img.shields.io/github/v/release/kaedinger/unflash?style=flat-square" alt="Latest Release"></a>
  <a href="https://github.com/kaedinger/unflash/releases"><img src="https://img.shields.io/github/release-date/kaedinger/unflash?style=flat-square" alt="Release Date"></a>
  <a href="https://github.com/kaedinger/unflash/releases"><img src="https://img.shields.io/github/v/release/kaedinger/unflash?include_prereleases&sort=date&label=beta&color=orange&style=flat-square" alt="Latest Beta"></a>
  <a href="https://github.com/kaedinger/unflash/releases"><img src="https://img.shields.io/github/release-date-pre/kaedinger/unflash?label=beta%20release%20date&style=flat-square" alt="Beta Release Date"></a>
  <br>
  <a href="https://unraid.net/"><img src="https://img.shields.io/badge/Unraid-tested%20with%207.4.1-white?logo=unraid&logoColor=white&labelColor=orange" alt="Tested with Unraid 7.4.1"></a>
  <a href="https://forums.unraid.net/topic/201788-plugin-unflash-boot-stick-safety-for-unraid/"><img src="https://img.shields.io/badge/Support-Unraid%20Forum-F15A2C?style=flat-square&color=orange" alt="Support Thread"></a>
  <a href="https://github.com/kaedinger/unflash/issues"><img src="https://img.shields.io/github/issues/kaedinger/unflash?style=flat-square" alt="Open Issues"></a>
</p>

---

## How It Works

The stick holds Unraid itself (`bzimage`, `bzroot`, `bzmodules`, `bzfirmware`), the license key and every setting. Linux reads most of it at boot and keeps it in memory, so a stick that starts to fail is rarely noticed while the server runs: reading a file usually returns the copy in memory, not what's on the stick. The damage shows at the next boot, or when a part of Unraid that is read from the stick later (`bzmodules`, `bzfirmware`) hits a damaged spot.

Unflash reads the stick itself, past Linux's memory, and compares what it finds with what should be there.

| Check | When (default) | What it finds |
|---|---|---|
| Quick check | hourly | changed dates and sizes, stick errors in the kernel log (squashfs, FAT, I/O errors, USB resets), a stick that Linux switched to read-only |
| Full check | daily 04:30, after each boot, with every backup | every file read from the stick and compared with the snapshot of the last good state; the `bz*` files also with their `.sha256`, plugin packages with the checksum in their `.plg` |
| Read speed | every full check | a stick that reads at less than half its usual speed, a common sign before it fails |

**What counts as damage.** A program that writes a file gives it a new date. A file whose content changed while its date stayed the same was changed by the stick, not by a program: that's damage. So is a `bz*` file that doesn't match its `.sha256`, or a plugin package that doesn't match its `.plg`. Damage comes as an Unraid alert right away, and again once a day while it lasts. A file written while the check reads it is a change, not damage.

**Backups.** A backup is made only after a full check without damage, and from that check's own read: the backup holds exactly the bytes that were checked. It's a zip like Unraid's own flash backup (the same files left out), so the Unraid USB Creator writes it onto a new stick. After writing, the backup is read back from the target and compared, over the network too, before it counts. Verify reads every kept backup again on its own schedule; a damaged one is marked and never offered for restoring. While the stick has damage, no backups are made and none are deleted, and the last good one is kept until you release it.

**Restoring.** A single damaged file is put back from its alarm: from the newest backup that holds its good version, or, for the `bz*` files, from the official Unraid release of the installed version, checked against Unraid's published checksum. The damaged file is kept as `NAME.corrupt`. For a whole new stick, the page's *Restore* section offers the newest backup that can make one, with the steps.

### Backups to other computers

Besides shares and pools on this server, Unflash backs up over **SMB**, **WebDAV** (Nextcloud, ownCloud, any WebDAV server) and **SFTP**; experienced users can paste their own [rclone](https://rclone.org) remote for anything else rclone supports. Unflash brings rclone along (the official release, checked against its checksum and kept on the stick), so nothing else has to be installed.

**Encrypted by default.** Backups to another computer hold the license key and every setting, so they are encrypted with rclone's `crypt`. Unflash makes the password and shows it once, when the target is made; the settings can only be saved after it was copied. Without it, these backups can't be restored. Once set, it can't be changed or switched off for that target.

**Downloading and restoring without this server.** *Download* on the settings page gives a backup decrypted, ready for the USB Creator. If the server is gone, rclone restores it on any computer: a `crypt` remote over the target's folder with that password (standard file name encryption, no second password).

**Traffic.** Each backup is uploaded once and downloaded once to read it back; every verify downloads every kept backup again. Leaving out the `bz*` files (about 1.2 GB with Unraid 7.4) makes a backup about a tenth of the size, but such a backup can't make a new stick on its own.

### Missed backups

A backup that was scheduled but didn't run at all - the server was off at that time, or cron didn't start it - is shown at its target and notified. An hourly check also makes sure Unflash's schedules are active in cron, and loads them again if they aren't. Backups due at the same time run one after another.

### Its own data

Unflash keeps its snapshot, state and log on the stick it watches, so it protects them from that stick:

- Each is kept twice, each copy with its own checksum; a new version always replaces the older copy. A damaged copy is noticed and rewritten from the other, and a damaged snapshot never causes a false alarm.
- Every write to the stick is read back from the device before it replaces the old file.
- The settings are saved with a checksum and a copy; with both damaged, checks go on and backups pause.
- Few writes: the snapshot only when files changed, the log once a day and when the array stops.

## Features

- **Finds silent damage** - every file read from the stick itself and compared with the last good state, the `bz*` files with their `.sha256`, plugin packages with their `.plg`
- **Warns early** - stick errors in the kernel log, a read-only stick, a stick that gets much slower
- **Backups you can trust** - made only from a checked stick, read back after writing, verified again on a schedule
- **Many targets, own schedules** - shares and pools on this server, SMB, WebDAV, SFTP or any rclone remote, as many as you like
- **Encrypted off the server** - by default for every backup to another computer; downloads come decrypted
- **Restore from the page** - a single damaged file from a backup or the official Unraid release; the newest backup for a new stick, with the steps
- **Also after changes** - optionally a backup when files changed since the newest one (a new plugin, changed settings)
- **Missed backups noticed** - a scheduled backup that didn't run is shown and notified
- **Gentle** - full checks and backups run at the lowest CPU and I/O priority; the quick check reads almost nothing
- **Custom Tabs** - a Custom Tabs tab showing the Unflash page gets Unflash's icon in the azure and gray themes, if its icon field is empty

---

## Installation

### Via Community Applications (recommended)

1. Install the **Community Applications** plugin
2. Search for **Unflash**
3. Click Install

### Manual

On the Plugins page, tab *Install Plugin*, paste this URL and click Install:

```
https://github.com/kaedinger/unflash/releases/latest/download/unflash.plg
```

Or on the command line:

```bash
plugin install https://github.com/kaedinger/unflash/releases/latest/download/unflash.plg
```

The Plugins page then offers updates as for any other plugin.

Settings under *Settings → Utilities → Unflash*. Every setting has a help text: click its name. The first full check takes the snapshot; add a backup target, and its first backup follows on its schedule, or right away with *Back up now*.

### Stable and beta channel

New features come out as betas first; every stable fix reaches the beta channel too. The switch at the bottom right of the settings page shows the newest version on each channel. Unflash doesn't install anything itself: you switch on the Plugins page, tab *Install Plugin*, with the channel's URL.

- **To beta:** `https://raw.githubusercontent.com/kaedinger/unflash/channel/unflash.plg`
- **Back to stable:** `https://github.com/kaedinger/unflash/releases/latest/download/unflash.plg`. Tick *Force Install* if your beta is newer than the stable release or the same version (it usually is).

The settings page's *Switch* button shows this with the URL ready to copy, and opens that tab. *Update* opens the Plugins page, where Unraid offers the update. From then on, the Plugins page offers updates from that channel. Settings stay across a switch; going back to stable drops those that only exist in the beta.

- **Community Applications:** on the beta channel, CA doesn't list Unflash under *Installed Apps*, because CA only recognizes the stable version. Unflash keeps working and updating as usual; manage it on the Plugins page.
- **Fix Common Problems** warns on the beta channel that Unflash is not known to Community Applications. Same reason: CA only knows the stable version. Nothing is wrong; you can ignore that warning.

On the command line (`forced` installs the same or an older version):

```bash
plugin install https://raw.githubusercontent.com/kaedinger/unflash/channel/unflash.plg
plugin install https://github.com/kaedinger/unflash/releases/latest/download/unflash.plg forced
```

---

## Configuration Reference

The settings page writes `/boot/config/plugins/unflash/unflash.cfg`. Schedules are `off`, `hourly`, `every 2h` ... `every 12h`, `daily HH:MM`, `weekly DAY HH:MM` or `monthly D HH:MM`.

| Key | Default | Description |
|---|---|---|
| `QUICK_CHECK` | `hourly` | Schedule of the quick check |
| `FULL_CHECK` | `daily 04:30` | Schedule of the full check (it also runs after each boot and with every backup) |
| `NOTIFY_WARNINGS` | `yes` | Notify warnings: a failed, damaged or missed backup, a slower stick, no full check for too long. Damage on the stick is always notified |
| `NOTIFY_BACKUPS` | `no` | Notify every backup made |
| `LOG_LEVEL` | `info` | `info` or `debug` |
| `CHANGE_IGNORE` | `config/random-seed config/drift config/forcesync logs/*` | For backups after changes: files that change on their own and make no backup due, relative to the stick; `*` matches within a folder |
| `TARGET_n_NAME` | | Shown on the page and in notifications |
| `TARGET_n_TYPE` | `local` | `local`, `smb`, `webdav`, `sftp` or `custom` |
| `TARGET_n_PATH` | | `local`: a folder below `/mnt`; `smb`: share/folder; `webdav`, `sftp`: the folder there |
| `TARGET_n_HOST`, `_PORT`, `_USER`, `_URL`, `_VENDOR`, `_HOSTKEY` | | Where and how to log in, depending on the type. Passwords, keys and pasted remotes aren't kept here but in Unflash's own secret store on the stick |
| `TARGET_n_ENCRYPT` | `yes` off the server | Encrypt with rclone's `crypt` (see *Backups to other computers*) |
| `TARGET_n_ENABLED` | `yes` | `no` pauses the target's schedules |
| `TARGET_n_BACKUP` | `daily 05:00` | Backup schedule |
| `TARGET_n_VERIFY` | `monthly 1 05:30` | Verify schedule |
| `TARGET_n_AFTER_CHANGE` | `no` | Also back up when the quick check finds changed files, 10 minutes after the last change |
| `TARGET_n_KEEP` | `7` | Newest backups kept |
| `TARGET_n_MONTHLY` | `6` | Plus the newest of each month for this many months |
| `TARGET_n_SKIP_BZ` | `no` | Leave out the `bz*` files (such a backup can't make a new stick on its own) |

---

## Command Line

```bash
unflash check --quick | --full          # a check now
unflash backup --target N | --all       # back up now (--all: every enabled target, one after another)
unflash verify --target N               # read every kept backup of a target again
unflash restore PATH --from backup      # put back a damaged file from the newest backup that holds its good version
unflash restore PATH --from official    # a bz* file from the official Unraid release
unflash accept PATH                     # take a file's current content as good (changed on purpose, old date kept)
unflash download NAME --target N > NAME # a backup, decrypted
unflash status                          # everything the page shows, as JSON
unflash --version
```

The log is `/var/log/unflash.log`; its last 200 KB are kept on the stick and come back after a reboot.

---

## Screenshots

Status, schedules and backup targets:

<img src="images/scr_main.png" alt="Screenshot: status, schedules and backup targets" />

---

## Requirements

- Unraid 7.2.0 or newer (tested with 7.4.1)
- About 35 MB free on the stick for rclone (backups to other computers); rclone runs from RAM and is deleted after each run
- Internet access when installing or updating, to download rclone from rclone.org

---

## Building

`make` builds `unflash` (a static binary) and the package; `make test` runs `tests/run.sh`. Releases are built by CI from tags `YYYY.MM.DD.SECS` (stable, on `main`) and `YYYY.MM.DD.SECS-beta` (on `beta`). CI runs the tests on every push: a fake stick in a temporary folder, a real vfat image for the reads past the page cache, and rclone's own WebDAV and SFTP servers plus Samba as network targets.

### Checking a release

Every release's package and `unflash` carry a build provenance attestation, signed by GitHub: it says which workflow run built them, from which commit. To check a downloaded package (needs the GitHub CLI):

```bash
gh attestation verify unflash-VERSION-x86_64-1.txz --repo kaedinger/unflash
```

The commit it names is the source to read. Stable releases ship `unflash` stripped and without test hooks (`TEST_HOOKS=0`); their debug info is the release asset `unflash-VERSION.debug`. Betas keep the debug info and the test hooks in the binary.

---

## License

GPLv2. Contributions welcome - open an issue or PR on GitHub. Questions and help: the [support thread](https://forums.unraid.net/topic/201788-plugin-unflash-boot-stick-safety-for-unraid/) in the Unraid forum.

## History

Unflash started with a boot stick that went bad without telling anyone: for days, SMB shares on the author's server failed now and then. The cause was one system file on the stick that had silently changed; Samba crashed whenever it used the damaged part, and nothing on the server pointed to the stick. Unflash was written so that this shows up within the hour, with a backup from before it at hand. It was designed and written with Claude Code, and tested on the author's own server.
