## Unflash - Boot Stick Safety for Unraid

Unflash checks your Unraid boot stick for silent damage and keeps verified backups of it, on the server and on other computers. When the stick starts to fail, you know within the hour - which file, what to do - and you have a backup from before the damage at hand.

### Why

USB sticks fail quietly. A file changes on the stick, its date stays the same, and nothing reports an error. Linux reads most of the stick at boot and keeps it in memory, so the server runs on as if nothing happened - until a part of Unraid that is read from the stick later (`bzmodules`, `bzfirmware`) hits the damaged spot, or the server doesn't boot any more.

That's what happened to me: for days, SMB shares on my server failed now and then. The cause was one system file on the stick that had silently changed; Samba crashed whenever it used the damaged part, and nothing on the server pointed to the stick. Unraid's own flash backup would happily have backed up the damaged file.

### How It Works

Unflash reads the stick itself, past Linux's memory, and compares what it finds with what should be there:

- **Quick check** (hourly by default): dates and sizes of all files, stick errors in the kernel log (squashfs, FAT, I/O errors, USB resets), and whether Linux switched the stick to read-only. It reads almost nothing from the stick.
- **Full check** (daily, after each boot, and with every backup): every file read from the stick and compared with the snapshot of the last good state; the `bz*` files also with their `.sha256`, plugin packages with the checksum in their `.plg`.
- **Read speed** of every full check, as a trend: a stick that suddenly reads at less than half its usual speed is often about to fail.

**What counts as damage.** A program that writes a file gives it a new date. A file whose content changed while its date stayed the same was changed by the stick, not by a program. So is a `bz*` file that doesn't match its `.sha256`. Damage comes as an Unraid alert right away, and again once a day while it lasts.

**Backups you can trust.** A backup is made only after a full check without damage, and from that check's own read: it holds exactly the bytes that were checked. It's a zip like Unraid's own flash backup, so the Unraid USB Creator writes it onto a new stick. After writing, it's read back from the target and compared, over the network too, before it counts, and every kept backup is verified again on a schedule.

**Backups to other computers.** Besides shares and pools on the server: SMB, WebDAV (Nextcloud, ownCloud, ...) and SFTP, or your own pasted rclone remote for anything else rclone supports. Unflash brings rclone along, nothing else to install. These backups hold your license key and settings, so they're **encrypted by default**: Unflash makes the password and shows it once, and you can only save after you copied it. *Download* on the settings page gives a backup decrypted, ready for the USB Creator.

**Restoring.** A single damaged file is put back from its alarm: from the newest backup that holds its good version, or, for the `bz*` files, from the official Unraid release of your version, checked against Unraid's published checksum - without stopping or rebooting anything. For a whole new stick, the *Restore* section on the settings page offers the newest backup that can make one, with the steps.

#### Safe by design

- **No backup from a damaged stick.** While the stick has damage, no backups are made and none are deleted, and the last good one is kept until you release it.
- **Its own data is protected from the stick it watches.** Snapshot, state and log are kept twice on the stick, each copy with its own checksum, and every write is read back from the device before it replaces the old file. A damaged copy is noticed and rewritten from the other; a damaged snapshot never causes a false alarm.
- **Few writes.** The snapshot only when files changed, the log once a day and when the array stops.
- **Gentle.** Full checks and backups run at the lowest CPU and I/O priority.
- **Missed backups are noticed.** A scheduled backup that didn't run at all (the server was off, cron didn't start it) is shown and notified.

### Features

- **Finds silent damage** - every file read from the stick itself, `bz*` against their `.sha256`, plugin packages against their `.plg`
- **Warns early** - kernel log errors, a read-only stick, a stick that gets much slower
- **Many targets, own schedules** - shares and pools, SMB, WebDAV, SFTP or any rclone remote, as many as you like
- **Encrypted off the server** - by default; downloads come decrypted
- **Restore from the page** - a damaged file from a backup or the official Unraid release; the newest backup for a new stick
- **Also after changes** - optionally a backup when files changed since the newest one (a new plugin, changed settings)
- **Versions** - the newest few plus one per month
- **Custom Tabs** - a Custom Tabs tab showing the Unflash page gets Unflash's icon
- **Stable and beta channel** - the settings page shows the newest version on each and how to switch

### Screenshots

Status, schedules and backup targets:

![Status, schedules and backup targets](https://raw.githubusercontent.com/kaedinger/unflash/main/images/scr_main.png)

### Installation

**Via Community Applications (recommended):** search for **Unflash** and click Install.

**Manual:**

```
plugin install https://github.com/kaedinger/unflash/releases/latest/download/unflash.plg
```

Then open *Settings → Utilities → Unflash*. The first full check takes the snapshot; add a backup target, and its first backup follows on its schedule, or right away with *Back up now*.

**Stable and beta channel.** New features come out as betas first; every stable release reaches the beta channel too. The switch at the bottom right of the settings page shows the newest version on each channel. Unflash doesn't install anything itself: *Switch* shows the channel's URL, ready to copy, and opens *Plugins → Install Plugin*, where you install it. Settings stay when you switch; going back to stable, tick *Force Install* (your beta is usually newer). On the beta channel, Community Applications doesn't list Unflash under *Installed Apps*; it keeps working and updating as usual, manage it on the Plugins page.

### Requirements

- Unraid 7.2.0 or newer (tested with 7.4.1)
- About 35 MB free on the stick for rclone (backups to other computers)
- Internet access when installing or updating, to download rclone from rclone.org

### Links

- **GitHub:** https://github.com/kaedinger/unflash
- **Issues / feature requests:** https://github.com/kaedinger/unflash/issues
- **License:** GPLv2

### AI disclaimer / History

Unflash came out of the failing stick described above: once the cause was found, it was clear that nothing on the server would have caught it early. Unflash was designed and written with Claude Code, and tested on my own server - including real damage to a test file and to `bzimage`, restored from an encrypted network backup and from the official Unraid release.

<sub>Current stable version when this post was written: 2026.12.31.49842</sub>
