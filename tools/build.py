"""Build the static IC-705 pages using only reviewed repository inputs."""
import argparse
from base64 import b64decode, b64encode
import gzip
from hashlib import sha256
from html import escape, unescape
import json
from pathlib import Path
import re
from struct import unpack_from

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"
PROFILE = "1e38def14af0334a7d292e2bdcbeacd0c4c2404334982ba988344f16a90f2936"
LICENSES = "17f9985c292f799d36642e40eb103a8cdb2c49f8fe6c483afd7bdca5636eaaed"
INSTALLER = "ee2451c3bf0eeaa40cfe06f212e08af1b7a07b28599dcedba8d877b04a7340e6"
KEYPAD = str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "22233344455566677778889999")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def source(name):
    return (ROOT / name).read_bytes().replace(b"\r\n", b"\n")


def inputs():
    profile = source("patch/profile.json")
    require(sha256(profile).hexdigest() == PROFILE, "Unrecognized E141 profile")
    meta = json.loads(profile)
    raw = source("patch/operations.json").removesuffix(b"\n")
    manifest = meta["operations"]
    require(len(raw) == manifest["size"] and sha256(raw).hexdigest() == manifest["sha"]
            and b"<" not in raw, "Unexpected operations")
    operations = json.loads(raw)
    require(set(operations) == {"components", "defaults", "program"}, "Invalid patch layout")
    components = {}
    for name, item in operations["components"].items():
        data = gzip.decompress(b64decode(item["gzip"], validate=True))
        require(len(data) == item["size"] and sha256(data).hexdigest() == item["sha"],
                "Incorrect component " + name)
        components[name] = data
    require(set(components) == {"app", "boot", "face", "han", "metrics", "service"},
            "Invalid component set")
    return meta, raw, components


def dictionary(face):
    """Read ZHPY from the exact supplementary face used by the card maker."""
    count = unpack_from(">H", face, 4)[0]
    tables = [unpack_from(">4sIII", face, 12+16*i) for i in range(count)]
    (offset, size), = [(off, length) for tag, _, off, length in tables if tag == b"ZHPY"]
    table = face[offset:offset+size]
    alphabet = table[-1522*2:].decode("utf-16le")
    rows = []
    for index in range(unpack_from("<H", table)[0]):
        key, pos = unpack_from("<HH", table, 2+4*index)
        label = table[key:table.index(0, key)].decode("ascii")
        words = []
        while table[pos]:
            n = table[pos]
            codes = unpack_from(f"<{n}H", table, pos+1)
            words.append("".join(chr(c) if c >= 0x4e00 else alphabet[c-95] for c in codes))
            pos += 1+2*n
        rows.append([label, label.translate(KEYPAD), words])
    return rows


def integrity(data):
    return b64encode(sha256(data).digest()).decode("ascii")


def render(template, scripts, payload, attribution):
    html = source("web/" + template).decode()
    script = b'"use strict";\n' + b"\n".join(source("web/" + name + ".js") for name in scripts)
    script = b"".join(line for line in script.splitlines(keepends=True)
                      if not line.lstrip().startswith(b"//"))
    for tag, data in (("STYLE", source("web/style.css")), ("SCRIPT", script)):
        html = html.replace(f"@{tag}@", data.decode()).replace(f"@{tag}_SHA@", integrity(data))
    html = html.replace("@CREDITS@", attribution)
    html = html.replace("@RECOVERY@", source("web/recovery.html").decode())
    return html.replace("@PAYLOAD@", json.dumps(payload, separators=(",", ":")))


def pages():
    meta, ops, components = inputs()
    credits = source("web/credits.html").decode()
    text = unescape(credits.removeprefix("<pre>").removesuffix("</pre>\n"))
    require(sha256(text.encode()).hexdigest() == LICENSES and
            credits == "<pre>" + escape(text) + "</pre>\n", "Check third-party licensing notices")
    notice = escape(source("NOTICE.md").decode() + "\n" + text)
    attribution = source("web/attribution.html").decode().replace("@NOTICE@", notice)
    raw = source("patch/installer.json")
    require(sha256(raw).hexdigest() == INSTALLER, "Unexpected installer patch")
    patch = json.loads(raw)
    require(len(gzip.decompress(b64decode(patch["delta"], validate=True))) == 65552,
            "Incorrect installer patch size")
    installer = render("install.html", ("install",),
                       dict(patch, source=meta["source"], length=meta["length"]), attribution)
    html = render("index.html", ("defaults", "patch", "card"), meta, attribution)
    html = html.replace("@REVISION@", meta["version"].split()[-1])
    html = html.replace("@OPERATIONS@", '<script type="application/json" id="operations">'
                        + ops.decode("ascii") + "</script>\n")
    rows = json.dumps(dictionary(components["face"]), ensure_ascii=False, separators=(",", ":"))
    lookup = source("web/lookup.html").decode().replace("__DICTIONARIES__", rows.replace("<", "\\u003c"))
    lookup = lookup.replace("@CREDITS@", attribution)
    for tag in ("style", "script"):
        block, = re.findall(f"<{tag}>(.*?)</{tag}>", lookup, re.S)
        lookup = lookup.replace(f"{tag}-src 'unsafe-inline'", f"{tag}-src 'sha256-{integrity(block.encode())}'")
    return {"index.html": html.encode(), "install.html": installer.encode(),
            "lookup.html": lookup.encode()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare without writing")
    args = parser.parse_args()
    files = pages()
    require(not DIST.is_symlink() and not DIST.is_junction(), "Unsafe output directory")
    if not args.check:
        DIST.mkdir(exist_ok=True)
    require({p.name for p in DIST.iterdir()} <= files.keys(), "Unexpected files in dist")
    for name, data in files.items():
        target = DIST / name
        require(not target.is_symlink(), "Unsafe output file")
        if not args.check:
            target.write_bytes(data)
        require(target.read_bytes() == data, "Stale page " + name)
        print(sha256(data).hexdigest(), " dist/" + name)


if __name__ == "__main__":
    main()
