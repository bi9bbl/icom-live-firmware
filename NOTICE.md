# IC-705 LIVE · SD6.0-rc2

Independent, unofficial software for receive-only testing. No warranty.
The user must have permission to process the original firmware. This tool
grants no rights to Icom material. Do not redistribute the DAT or output.

## Boot and application

- [Open705](https://github.com/va3bpf/Open705/tree/a5ad4fc1a3c16fa8b28e3c82ca0fff778feecaa6)
  by VA3BPF and the Open705 authors (MIT). The installer uses the boot hook.
  The card uses the BOOT.BIN stage and adaptations of the FAT reader and
  SDHI driver. The full Open705 radio application and DSP are excluded.
- [icom-custom-firmware](https://github.com/sq6emm/icom-custom-firmware/tree/1c954fca97da861c015561cf878a70a260610f60)
  by Dawid SQ6EMM (MIT). The IC-705 E 20261204v17 application patches and
  ICAP loader are the upstream basis of the localized application.
- [BI9BBL's Chinese localization](https://github.com/bi9bbl/icom-custom-firmware/tree/692deca093bd371ad8205d0b413358d901b26e45)
  supplied the translated interface, keyboard and base glyph and Pinyin
  tables. Its manual A/B loader is excluded. The first-install DAT keeps
  the original Icom E1.41 application. Localization runs from the SD card.

## SD Apps

[ICAP SDK](https://github.com/sq6emm/icap-sdk/tree/a955722109900952f11ebec508f15b1052498057)
by Dawid SQ6EMM defines the ABI 3 interface. The SDK header and documentation
are MIT licensed. Individual applications have their own licenses.
The [upstream SD Apps bundle](https://github.com/sq6emm/icom-custom-firmware/tree/1c954fca97da861c015561cf878a70a260610f60/docs/apps)
for IC-705 E 20261204v17 supplied APRS, FT8, JT4, PI4, Q65 and WSPR for
loader and relocation checks only. These checks did not execute the apps.
LIVE packages include neither the SDK nor the optional .APP files.
APP.BIN is the LIVE startup adapter.

## Fonts and language data

- [Noto Sans SC](https://github.com/notofonts/noto-cjk) by Adobe, version
  2.004 (SIL OFL 1.1). Adapted outlines, metrics and glyph mapping for
  resident and on-demand glyphs. Reserved Font Name 'Source'.
- [DejaVu Sans Mono Bold](https://dejavu-fonts.github.io/) from Open705's
  8x16 ASCII boot font. Bitstream Vera license and public-domain changes.
- [pypinyin 0.55.0](https://github.com/mozillazg/python-pinyin) and
  [pinyin-data](https://github.com/mozillazg/pinyin-data) by mozillazg (MIT)
  provided single-character readings for the nine-key dictionary.
- The localization used normalized, deduplicated name frequencies from
  [nbsetsail](https://github.com/nbsetsail/real-china-division/tree/d85883abd9cc0d0677fcb741142ab54fefa4502b)
  under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), with
  [modood](https://github.com/modood/Administrative-divisions-of-China/blob/c49d495b40ac73eb1a66f6eeae5f8fd10696f035/dist/HK-MO-TW.json)
  (WTFPL) and [Unicode 17.0 Unihan](https://www.unicode.org/Public/17.0.0/ucd/Unihan.zip)
  (Unicode License v3) for character selection. Source datasets are excluded.

## Build and verification

- Open705 uses a subset of [SQ6EMM's firmware decoder](https://github.com/sq6emm/ic705-ic9700-ic905-bring-your-own-firmware/tree/a91231f64e8afbe34353994786e8276a3b54f1a9)
  (MIT). The offline installer comparison uses that subset.
- The Open705 boot build used headers from [FreeRTOS-Kernel V11.1.0](https://github.com/FreeRTOS/FreeRTOS-Kernel/tree/dbf70559b27d39c1fdb68dfb9a32140b6a6777a0)
  (MIT). It does not start a FreeRTOS kernel.
- [FontTools](https://github.com/fonttools/fonttools) supported glyph
  processing. [Unicorn](https://github.com/unicorn-engine/unicorn) and
  [BI1BIF's IC-705-Firmware](https://github.com/BI1BIF/IC-705-Firmware/tree/adc467157671e00de6e7b55d7c4f634bfd4c9344)
  software OpenVG renderer supported host-side emulation. These tools are
  separate from the radio runtime.
- [Curium-3391's ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware)
  and [E141 proposal #10](https://github.com/Curium-3391/ic705-backup-firmware/pull/10)
  are backup references only. LIVE includes no backup firmware or recovery tool.

All three generated pages include this notice and the third-party texts.
Quoted upstream notices describe their own projects and versions. They do
not specify LIVE's supported input, included features or installation steps.
