"""Compare the E141 first installer to the pinned Open705 build, offline."""

import argparse
import io
import json
import os
import subprocess
import sys
import tarfile
import tempfile
from hashlib import sha256
from pathlib import Path

REV = "a5ad4fc1a3c16fa8b28e3c82ca0fff778feecaa6"
STOCK = "707d40103806f15d757767c0859315200a58322b6f0e32a3e7c87d8467db74c6"
HOOK = "f7c28a7874bb2301db8b953545300398778e84e2f7ff9a6baab34ee442e7dcec"
FACTORY_BOOT = "8c55e7f49477985f994e79d83b111048ace533bfacce70a62ef80a6543d732db"
LIVE_BOOT = "35cacd0363343e76ca02d41ae1ce4d364cbeb3c53b23daab5ba73ac1826bf84b"
APPLICATION = "c6dcce4721b373bce1554abdc6a00d74726b4214f7d20e2e146577504b2692a9"
INSTALLER = "735c9711f36d66e52e05740e17cb105b6c3d12f4a0644c9855106b3a247d2529"


def require(ok, message):
    if not ok:
        raise SystemExit("FAIL " + message)


def check_bytes(data, digest, name):
    require(sha256(data).hexdigest() == digest, name + " SHA-256 mismatch")
    print("PASS", name, len(data), digest, flush=True)


def verify(tmp, args):
    env = dict(os.environ, DIAG="", PYTHONDONTWRITEBYTECODE="1", GIT_NO_LAZY_FETCH="1")
    stock = args.stock.read_bytes()
    check_bytes(stock, STOCK, "Original E1.41 DAT")
    original = tmp / "705E141.dat"
    original.write_bytes(stock)
    repo = subprocess.check_output(["git", "-C", args.open705, "archive", REV, "hook", "decoder"],
                                   env=env)
    with tarfile.open(fileobj=io.BytesIO(repo)) as src:
        src.extractall(tmp, filter="data")
    print("Open705", REV, flush=True)
    subprocess.run(["sh", "hook/build.sh"], check=True, cwd=tmp, env=env)
    hook = (tmp / "hook/hook.bin").read_bytes()
    check_bytes(hook, HOOK, "Rebuilt upstream hook")
    output = tmp / "705SDB41.dat"
    subprocess.run([sys.executable, "-B", "hook/make_dat.py", original.name, "hook/hook.bin",
                    output.name], check=True, cwd=tmp, env=env, stdout=subprocess.DEVNULL)
    ref = output.read_bytes()
    check_bytes(ref, INSTALLER, "Rebuilt first installer")
    require(args.download.read_bytes() == ref, "download differs from upstream output")
    print("PASS downloaded package exactly matches all", len(ref), "bytes", flush=True)
    require(len(ref) == len(stock) and ref[:100] == stock[:100], "unexpected container change")
    require(ref[0x9c0074:] == stock[0x9c0074:], "companion data changed")
    print("PASS container header and complete companion region identical")

    def decode(file, folder):
        subprocess.run([sys.executable, "-B", "decoder/ic705_decode.py", file.name, folder.name],
                       check=True, cwd=tmp, env=env, stdout=subprocess.DEVNULL)
        info = json.loads((folder / "manifest.json").read_bytes())
        checks = info["container_checks"]
        require(checks and all(v is True for v in checks.values()) and info["body_round_trip"],
                file.name + " failed decoder validation")
        return {a["file"] for a in info["artifacts"]}

    left, right = tmp / "original", tmp / "expected"
    names = decode(original, left)
    require(names == decode(output, right), "decoder artifact set changed")
    old = (left / "bootstrap.bin").read_bytes()
    new = (right / "bootstrap.bin").read_bytes()
    check_bytes(old, FACTORY_BOOT, "Factory bootstrap")
    check_bytes(new, LIVE_BOOT, "LIVE-compatible bootstrap")
    require(len(old) == len(new) == 65536 and new[0x5000:0x5000+len(hook)] == hook,
            "hook differs from rebuilt upstream hook")
    before, after = [(p / "main_body.clear.bin").read_bytes() for p in (left, right)]
    require(before[:65536] == old and after[:65536] == new and before[65536:] == after[65536:],
            "decoded body changed outside bootstrap")
    print("PASS decoded post-bootstrap bytes identical", len(before) - 65536)
    check_bytes((right / "main.application.bin").read_bytes(), APPLICATION, "Factory application")
    required = {"main.application.bin", "dsp.image.bin", "wlan.image.bin", "main.lzss.bin"}
    require(required <= names, "missing expected decoded outputs")
    # Open705 also exports a view of part of the bootstrap as loader.bin.
    for folder, bootstrap in ((left, old), (right, new)):
        require((folder / "loader.bin").read_bytes() == bootstrap[0x4000:0x49bc],
                "decoder's loader view does not match the corresponding bootstrap")
    compared = sorted(names - {"bootstrap.bin", "main_body.clear.bin", "bootstrap.elf",
                               "loader.elf", "loader.bin"})
    for filename in compared:
        require((left / filename).read_bytes() == (right / filename).read_bytes(), filename + " changed")
    print("PASS unchanged decoded artifacts", ", ".join(compared))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open705", type=Path, required=True)
    parser.add_argument("--stock", type=Path, required=True)
    parser.add_argument("--download", type=Path, required=True, help="Local browser-generated DAT to compare")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="verify-ic705-") as path:
        verify(Path(path), args)
    print("PASS temporary build and decoded outputs removed")
