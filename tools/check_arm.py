"""Rebuild the two E141 ARM components and compare the shipped bytes."""
import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory

from build import ROOT, inputs, require

FLAGS = ["-mcpu=cortex-a9", "-marm", "-mlittle-endian", "-mfloat-abi=soft"]
COMMON = ["-ffreestanding", "-nostdlib", "-fno-strict-aliasing", "-Wall", "-Wextra", "-Werror"]


def run(*args):
    return subprocess.check_output(args, cwd=ROOT / "firmware")


def service(tmp, expected):
    # Preserve the link layout. Real first-use bytes are derived in the
    # browser and are deliberately absent from the distributed component.
    (tmp / "oobe.inc").write_text("[8626] = 0\n", encoding="ascii")
    entry = tmp / "entry.o"
    elf = tmp / "service.elf"
    raw = tmp / "service.bin"
    run("arm-none-eabi-gcc", *FLAGS, "-DMODEL=705", "-DLIVE_705",
        "-Dnotice=mounted_notice", "-c", "native/entry.S", "-o", entry)
    run("arm-none-eabi-gcc", *FLAGS, "-DMODEL=705", "-DLIVE_705", *COMMON, "-Os",
        "-std=c11", "-Tnative/storage.ld", "-I", tmp, "-Iinclude",
        "-Wl,--defsym,service=0x2078f000,--build-id=none,-z,noexecstack",
        entry, "native/radio_cue.c", "native/storage.c", "native/boot705.c", "-o", elf)
    run("arm-none-eabi-objcopy", "-O", "binary", elf, raw)
    symbols = {name: int(addr, 16) for addr, _, name in
               (line.split() for line in run("arm-none-eabi-nm", "--defined-only", elf).decode().splitlines())}
    size = symbols["oobe_seed"] - symbols["service"]
    require(size == len(expected) and raw.read_bytes()[:size] == expected, "Service differs")
    require(symbols["data_end"] <= 0x2079A000, "Service exceeds its RAM reservation")
    print("service", size, sha256(expected).hexdigest())


def adapter(tmp, upstream, revision, expected):
    archive = run("git", "-C", upstream, "archive", revision, "src/drivers/sd.c",
                  "src/drivers/sd.h", "src/include", "src/remote/remote.h", "tools/mkboot.py")
    with tarfile.open(fileobj=BytesIO(archive)) as files:
        files.extractall(tmp, filter="data")
    src = tmp / "src"
    elf, raw, app = tmp / "adapter.elf", tmp / "adapter.raw", tmp / "APP.BIN"
    run("arm-none-eabi-gcc", *FLAGS, *COMMON, "-mno-unaligned-access",
        "-fno-tree-loop-distribute-patterns", "-O2", "-ffunction-sections", "-fdata-sections",
        "-Wl,--gc-sections,--build-id=none", "-DLIVE_APPLICATION", "-DLIVE_READ32",
        "-DLIVE_PROGRESS", "-Wl,--wrap=sd_read", "-Iinclude", "-I", src / "include",
        "-I", src / "drivers", "-I", src / "remote", "-Ithird_party/open705",
        "-T", "adapter/adapter.ld", "adapter/entry.S", "adapter/factory.c", "src/sha256.c",
        "third_party/open705/fat.c", src / "drivers/sd.c", "-lgcc", "-o", elf)
    run("arm-none-eabi-objcopy", "-O", "binary", elf, raw)
    run(sys.executable, tmp / "tools/mkboot.py", raw, app, "--load", "0x20400000")
    require(app.read_bytes() == expected, "SD adapter differs")
    print("adapter", len(expected), sha256(expected).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open705", type=Path, required=True, help="Local Open705 Git checkout")
    args = parser.parse_args()
    profile, _, components = inputs()
    print(run("arm-none-eabi-gcc", "--version").decode().splitlines()[0])
    with TemporaryDirectory() as directory:
        service(Path(directory), components["service"])
        adapter(Path(directory), args.open705.resolve(), profile["upstream"], components["app"])
