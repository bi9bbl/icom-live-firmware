# IC-705 LIVE

**SD6.0-rc2 · International IC-705 · Receive-only testing**

[SD card maker](https://bi9bbl.github.io/icom-live-firmware/) ·
[First installation](https://bi9bbl.github.io/icom-live-firmware/install.html) ·
[Nine-key lookup](https://bi9bbl.github.io/icom-live-firmware/lookup.html)

IC-705 LIVE runs a Simplified Chinese and English environment from a FAT32
microSD card. A local browser builds the card files from a matching original
firmware file. The tool has no upload service and does not flash the radio.

> [!IMPORTANT]
> **Before writing anything, both internal application slots (A and B) must
> contain unmodified Icom factory firmware. The active slot must run E1.41.**
> Stop if either slot contains custom firmware, is empty, or has unknown
> contents. The displayed version, a successful boot and a valid DAT cannot
> establish what is in the other slot.
>
> **Do not generate an installer, fresh card or upgrade without a verified
> full backup of this radio and the independent ability to restore it.**

## Choose the correct path

| Radio state | Tool | Output |
| --- | --- | --- |
| Stock bootstrap, stock E1.41 active | [First installation](https://bi9bbl.github.io/icom-live-firmware/install.html) | `705SDB41.dat` for the radio updater. Open705 hook plus **original Icom E1.41 application**. |
| Matching Open705 hook, blank card | [Fresh card](https://bi9bbl.github.io/icom-live-firmware/index.html#fresh) | 136-file ZIP, including blank configuration files |
| Matching hook, working LIVE card | [Upgrade](https://bi9bbl.github.io/icom-live-firmware/) | Six-file ZIP, preserving existing settings when merged correctly |

The standard [Open705 hook](https://github.com/va3bpf/Open705/tree/a5ad4fc1a3c16fa8b28e3c82ca0fff778feecaa6/hook)
resides in the shared bootstrap, separate from both application slots.
The localized application runs from the SD card. A factory bootstrap cannot
start LIVE. Skip the internal update if the matching hook is already installed.

## Check compatibility first

| Check | Required condition |
| --- | --- |
| Radio | International IC-705 with both slots stock and E1.41 active |
| Boot path | Original bootstrap for first installation or standard Open705 `a5ad4fc` for SD boot |
| Input | Authorized, unmodified `705E141.dat` extracted from the original archive |
| Card | Healthy FAT32 microSD with a separate backup of its contents |
| Browser | Current desktop Chrome or Edge with JavaScript enabled |

Japanese models, IC-9700, custom A/B loaders, mixed firmware slots and
exFAT cards are unsupported. The browser requires a separate two-slot
confirmation. It cannot inspect the radio. The SD adapter checks the
active factory bank only. If you cannot establish both slots' provenance,
do not proceed.

**Permission matters.** [Icom's E1.41 download conditions](https://www.icomjapan.com/support/firmware_driver/4801/)
restrict modification, translation and redistribution. Only proceed with
the necessary separate authorization. Local processing and checkboxes
grant no rights. Do not redistribute the original files, generated ZIPs,
card contents or modified firmware.

## Backup and recovery prerequisites

Before every download, confirm both conditions separately.

1. Keep a verified full storage backup of this unit off the target card.
   Cover the bootstrap, both application slots, all shared resources including
   the entire font library, device configuration and calibration. A settings
   export, official DAT or SD card copy alone is insufficient.
2. Have the equipment and ability to restore and verify this unit's backup
   independently, even when neither internal slot can start. Holding POWER
   depends on a working bootstrap.

The pages require both confirmations for each generation attempt. They
cannot assess hardware recovery capability or validate the backup itself.
Do not upload or share private backups.

For background, see [Curium-3391's ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware),
the [E141 proposal](https://github.com/Curium-3391/ic705-backup-firmware/pull/10)
and its [qualification limits](https://github.com/bi9bbl/ic705-backup-firmware/blob/f294c7a5017e7bbc3d89c12c791a7f1c80eb3b00/docs_technical/E141_QUALIFICATION.md).
The experimental E141 backup firmware changes internal flash on installation.
Its IC704 dump captures the installed state and cannot establish that both
slots are stock. It does not provide a way to restore a non-booting radio.
Do not install backup firmware as a step in this guide.

## First installation from a stock radio

> [!WARNING]
> The updater rewrites the **shared 64 KiB bootstrap**. A power failure or
> boot fault can disable both slots and held-POWER startup. A settings
> export cannot repair this. Stop without verified flash, calibration and
> settings backups, reliable power and an independent hardware recovery plan.

1. Confirm both slots and shared resources are original and check a cold
   start with no card. Back up the entire card separately.
2. Open the first installation page, confirm the hardware and select
   `705E141.dat`. Review all warnings. The local download must be named
   `705SDB41.dat`. Its SHA-256 must match
   `735c9711f36d66e52e05740e17cb105b6c3d12f4a0644c9855106b3a247d2529`.
3. Use a separate FAT32 update card. Copy only the installer to
   `IC-705/705SDB41.dat`. Do not mix in other DATs or SD boot files.
   Safely eject, reconnect and use the installer page to verify the file
   on the card. Safely eject again before inserting with the radio off.
4. On the factory radio, open **MENU → SET → SD Card → Firmware Update**.
   Read the radio's prompts and select only `705SDB41.dat`. Stop on any
   mismatch. Do not rename a rejected file or interrupt the update.
5. The radio should restart into the original Icom application. Power down
   normally, remove the update card and confirm a cold factory start.
   Then prepare a separate LIVE card from the **original** `705E141.dat`.
   Verify the held-POWER factory path before using LIVE.

The installer preserves the stock application and companion images. The
updater may still rewrite the application, change the selected slot or
reset settings. A matching file hash does not verify the physical write.

## Prepare the LIVE card

1. Back up the radio settings, memories and entire card. Verify the factory
   cold-start path before changing anything. Use a fully charged battery.
2. Open the [card maker](https://bi9bbl.github.io/icom-live-firmware/) in a desktop browser. The interface is in
   Simplified Chinese. Select the matching device, confirm both slots and
   choose the original DAT. The page checks its size and SHA-256 locally.
3. Choose the operation below. Read the risks and confirm the backup,
   authorization and acceptance. For a fresh card, also confirm the
   overwrite risk and select the target folder for a read-only precheck.
   If the folder is empty, confirm the card and select it again.
4. Download the ZIP and check its destination before extraction. The
   browser cannot lock the target card. Do not copy the DAT to the card
   or use the radio's **Firmware Update** menu for this procedure.

| Operation | Use it for | How to extract |
| --- | --- | --- |
| Upgrade (default) | A working SD4, SD5 or SD6.0-rc1 installation that saves correctly | Merge the `IC-705` directory at the card root. Replace all six runtime files together. Keep every `SYSTEM/S705*.CFG` file, recording and other user file. |
| Fresh card | A dedicated blank FAT32 card | Extract all 136 files to the root. The 130 configuration files start with empty memories and independent defaults. **Never extract over an existing profile.** |

The six runtime files have this layout. Do not replace the entire
`SYSTEM` directory during an upgrade.

```text
IC-705/
├── APP.BIN
├── BOOT.BIN
└── SYSTEM/
    ├── HAN.BIN
    ├── LIVE.MAN
    ├── RES.BIN
    └── SYSTEM.BIN
```

Safely eject and reconnect the card. Use the page's folder check on the
`IC-705` directory. Select the matching layout. The check reads the six
runtime files and inspects configuration filenames or lengths without
opening their contents. It cannot verify the FAT copies, actual write
reliability or validity of saved settings. Stop if a check fails.

## Boot and return to the factory system

1. Safely eject the card. Disconnect USB and external DC power. With the
   radio fully off, insert the card. Briefly press and release **POWER**.
2. Look for **LIVE 1.41** during the startup animation. The label disappears
   on the main screen. Wait for the card indicator to settle before editing.
3. Check receive frequency, mode, channel names and settings. Shut down
   normally and cold-start again to confirm they persisted. A fresh card
   binds to the radio on its first successful save.
4. To start the internal application, power off fully and remove the card
   before switching on. With a working hook you can also hold **POWER**
   through the first half-second of a cold start. This selects the internal
   application for that boot and leaves the hook installed.

## Names and keyboard

The nine-key editor supports 6,766 Han characters, radio terminology and
mixed English and Chinese names for ordinary memories and groups. Each
name has a **16-byte UTF-8** limit. The companion `lookup.html` shows the
keys for a word, spelling or digit sequence.

- During composition, use the arrows beside the name to change spellings.
  Angle brackets mark a sequence with multiple spellings.
- Press **1** to select candidates, **0** to change pages and **1–3** to
  insert an item. **ENT** inserts the first item of the current page.
- Press **ENT** again after composition ends to save the field.

## Risks and limits

This is an unofficial release candidate. The operator reported successful
hardware acceptance of the RC2 runtime. That report does not qualify
every card, the new first-install page or interrupted flash writes.
Keep testing receive-only. There is no guarantee of operation, storage
isolation, automatic fallback or recovery.

- **Startup failure.** An incorrect loader, mismatched runtime or damaged
  shared bootstrap can prevent startup. Hardware repair may be necessary.
- **Data loss.** Power loss, removal during writes, a failing card or
  extracting the wrong ZIP can corrupt recordings, settings or the file
  system. Recovery may select an older valid configuration.
- **Unexpected behavior.** Freezes, missing text, incorrect memory values
  and unintended writes to internal storage remain possible. The internal
  application can save its own settings when started.
- **Stop on errors.** Stop editing after any SD alert, even a brief one,
  a `DIFF` message, missing text, a failed save or an unexpected frequency
  or mode. Shut down normally if possible. Keep the original card intact.
  Do not hot-swap, overwrite the evidence or force a FAT repair.

## Build and verify

From a clean checkout, use Python 3.12 or later. The static build needs
only the standard library. It does not need a DAT, card or radio.

```sh
python -B tools/build.py
python -B tools/build.py --check
python -B -m unittest discover -s tests
```

Open `dist/index.html` for card preparation, `dist/install.html` for first
installation or `dist/lookup.html` for the keyboard reference. All three
pages work offline. Keep them together for local navigation. See [maintenance and testing](docs/maintenance.md)
for the ARM comparison, browser tests and distribution boundary.

## Credits

- **VA3BPF and the Open705 authors** provided the [Open705](https://github.com/va3bpf/Open705/tree/a5ad4fc1a3c16fa8b28e3c82ca0fff778feecaa6)
  boot hook, SD boot stage, FAT reader and SD driver used or adapted by LIVE.
- **Dawid SQ6EMM** authored [icom-custom-firmware](https://github.com/sq6emm/icom-custom-firmware/tree/1c954fca97da861c015561cf878a70a260610f60)
  and the [ICAP SDK](https://github.com/sq6emm/icap-sdk/tree/a955722109900952f11ebec508f15b1052498057).
  LIVE inherits the v17 SD Apps loader interface (ABI 3). The optional
  [IC-705 E SD Apps](https://github.com/sq6emm/icom-custom-firmware/tree/1c954fca97da861c015561cf878a70a260610f60/docs/apps)
  are distributed separately under their respective licenses.
  `APP.BIN` is the LIVE startup adapter. Neither card package includes ICAP apps.
- **BI9BBL** provided the [Chinese localization](https://github.com/bi9bbl/icom-custom-firmware/tree/692deca093bd371ad8205d0b413358d901b26e45)
  used for the SD application, including translations, keyboard and font resources.
  LIVE uses the Open705 hook and omits the localization fork's A/B loader.

See [NOTICE.md](NOTICE.md) for the fonts, language data, decoder, build and
test tools. All three pages include [third-party license texts](web/credits.html)
for offline use. This project is independent of Icom.
