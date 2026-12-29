# Maintaining the IC-705 LIVE card tool

## Source layout

| Path | Contents |
| --- | --- |
| `web/` | Simplified Chinese UI, input validation, ZIP generation and keyboard reference |
| `patch/profile.json` | International E1.41 identity, upstream revision, output sizes and SHA-256 digests |
| `patch/installer.json` | First-install delta limited to the shared bootstrap and its section checksum, plus expected hashes |
| `patch/operations.json` | Source-relative program and default-setting operations plus compressed project and third-party components |
| `firmware/adapter/` | SD application loader and checks for the active bank, shared resources and card |
| `firmware/native/` | Settings service, SD I/O, channel and keyboard support |
| `firmware/include/` | Fixed E1.41 layout, glyph index and shared build identities |
| `firmware/src/`, `firmware/third_party/` | Runtime helpers and the adapted Open705 FAT reader |
| `tools/`, `tests/` | Static build, native comparisons and regression tests |

The reviewed operations file contains the Open705 SD stage, the LIVE
adapter, the executable part of the storage service, a metrics helper and
font resources. The browser reads firmware spans from the user's verified
DAT and constructs the first-use configuration locally. The page build
does not consume radio dumps, channel lists or complete firmware images.

## Integrity and scope

Keep the English component list in `NOTICE.md` and the shared Chinese
summary in `web/attribution.html` aligned with the reviewed upstream pins.
Distinguish shipped components from host tools and separately licensed SD
Apps. Preserve upstream license text in `web/credits.html` and compare it
against the pinned sources before updating `LICENSES` in `tools/build.py`.
All three pages must carry the full notices even when opened offline.

The profile pins the operations and output digests. The builder checks
the profile, third-party notices and each compressed component. Each page
uses inline styles and scripts authorized by content hashes. Any update to
the profile requires independent review of the component provenance and
output hashes. Never update a digest just to silence a mismatch.

The internal Open705 hook lives outside the two application slots. The
adapter tests the selected bank and its required resources. No browser
or adapter check certifies the other bank. Keep the explicit confirmation
that both slots contain original Icom firmware in every download workflow.

The installer and the card maker are separate offline pages. The installer
applies its delta to a copy of the verified original DAT, leaving all
bytes outside the 64 KiB bootstrap and 16-byte checksum unchanged.
The card maker cannot generate a flashable installer. It rejects the
installer as input, even when renamed to match the original DAT.

## Native comparison

Use Linux with Python 3.12+, Git and GNU Arm Embedded GCC 14.2.1 with
binutils. Supply a trusted local Open705 checkout containing the revision
recorded in the profile. From the repository root, run

```sh
python3 -B tools/check_arm.py --open705 /path/to/Open705
```

This builds for little-endian Cortex-A9 ARM32, soft-float EABI. The test
compares the entire SD adapter and the service prefix byte for byte with
the packaged components. A same-size placeholder reserves the default
settings area at link time. No actual settings are embedded in that
prefix. Temporary objects are discarded. This comparison does not
rebuild the original firmware, the upstream bootstrap or the entire
localization pipeline. No firmware is installed.

## Browser verification

Build the pages first. Use Node.js 24, Chrome and Playwright Core
(tested with 1.66.0). Install the browser test dependency locally with
`npm install --no-save --package-lock=false playwright-core@1.66.0`.
Alternatively, set `PLAYWRIGHT_CORE` to a local package directory.
Set `CHROME_PATH` if Chrome is outside its standard installation.

```sh
node tests/lookup.mjs
node tests/browser.mjs /path/to/authorized/705E141.dat
node tests/install.mjs /path/to/authorized/705E141.dat
```

Both firmware tests require an authorized input outside the repository.
It exercises invalid inputs, both-slot acknowledgement, withdrawal of
consent during generation, configuration conflicts, both ZIP digests,
folder verification and a temporary loopback site. The target folders are
synthetic. These tests do not access a radio or prove hardware safety.

Set `LIVE_PAGES` to the deployed HTTPS root including the trailing slash
to run the last test against the site. It checks the served HTML against
the local build before selecting the input. For an independent comparison,
download the installer privately, then run this check with the native
toolchain and a trusted Open705 checkout.

```sh
python3 -B tools/check_installer.py --open705 /path/to/Open705 \
  --stock /path/to/authorized/705E141.dat --download /path/to/705SDB41.dat
```

The check rebuilds the pinned upstream hook and DAT in a temporary
directory. It compares the complete downloaded container, decoded boot
region, application and companion images with the expected artifacts.
The installation DAT and actual firmware are never inputs to CI.

## Distribution boundary

A release requires a rights review and hardware qualification for the
exact build. Test both a clean card and a settings-preserving upgrade,
including repeated cold starts, receive-only memory recall, saving,
normal shutdown and a comparison of the original system settings.

The Pages workflow builds and deploys only the three HTML files in
`dist/` after the release checks pass on main. Leave
all notices intact. Never publish the checkout as a web root. Keep
factory archives, DATs, output ZIPs, private configurations, logs and
dumps out of version control, issue attachments and release assets.
