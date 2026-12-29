"""Offline checks using the reviewed release inputs only."""
from base64 import b64encode
from hashlib import sha256
from html import escape, unescape
import json
import re
import unittest
from unittest.mock import patch

from tools import build


class Package(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.meta, cls.ops, cls.parts = build.inputs()
        cls.pages = build.pages()

    def test_profile(self):
        self.assertEqual(self.meta["mode"], "patch")
        self.assertEqual(self.meta["length"], 12279020)
        self.assertEqual(self.meta["releases"]["fresh"]["count"], 136)
        entries = self.meta["releases"]["full"]["entries"]
        self.assertEqual(len(entries), 6)
        self.assertFalse(any(entry["path"].endswith(".CFG") for entry in entries))
        for item, key in [(entries[0], "boot"), (entries[4], "han"), (entries[5], "app")]:
            self.assertEqual(item["sha"], sha256(self.parts[key]).hexdigest())
        self.assertEqual(len(self.parts["service"]), 19512)
        self.assertEqual(set(json.loads(self.ops)), {"components", "program", "defaults"})

    def test_browser_integrity(self):
        self.assertEqual(set(self.pages), {"index.html", "install.html", "lookup.html"})
        for name, html in self.pages.items():
            for tag in (b"style", b"script"):
                block, = re.findall(b"<"+tag+b">(.*?)</"+tag+b">", html, re.S)
                self.assertIn(b"sha256-"+b64encode(sha256(block).digest()), html)
            self.assertIn(b"default-src 'none'", html)
            self.assertNotIn(b"unsafe-inline", html)
            self.assertNotRegex(html, rb"<(?:img|iframe|link|script)\b[^>]*(?:src|href)=")
            self.assertNotRegex(html, rb"@[A-Z_]+@|__DICTIONARIES__")
            self.assertEqual(html.count(self.ops), int(name == "index.html"))

    def test_mandatory_controls(self):
        html = self.pages["index.html"]
        for name in ("slots", "backup", "permission", "consent", "freshConsent"):
            self.assertIn(f'id="{name}" type="checkbox" autocomplete="off"'.encode(), html)
        self.assertIn(b'id="generate" type="button" disabled', html)
        self.assertIn(b"connect-src 'none'", html)

    def test_recovery_requirements(self):
        panel = build.source("web/recovery.html")
        self.assertIn(b"Curium-3391/ic705-backup-firmware/pull/10", panel)
        self.assertNotIn(b'type="file"', panel)
        for name in ("index.html", "install.html"):
            html = self.pages[name]
            self.assertEqual(html.count(panel), 1)
            self.assertLess(html.index(panel), html.index(b'id="generate"'))
            for key in ("fullBackup", "recovery"):
                self.assertEqual(html.count(f'id="{key}" type="checkbox" autocomplete="off"'.encode()), 1)
        self.assertNotIn(panel, self.pages["lookup.html"])

    def test_credits_on_every_page(self):
        notice = build.source("NOTICE.md").decode()
        credits = build.source("web/credits.html").decode()
        licenses = unescape(credits.removeprefix("<pre>").removesuffix("</pre>\n"))
        sources = build.source("web/attribution.html").decode()
        for project in ("va3bpf/Open705", "sq6emm/icom-custom-firmware",
                        "sq6emm/icap-sdk", "bi9bbl/icom-custom-firmware",
                        "BI1BIF/IC-705-Firmware"):
            self.assertIn("github.com/" + project + "/tree/", sources)
        for url in re.findall(r'href="([^"]+)"', sources):
            self.assertIn("](" + url + ")", notice)
        for text in ("Open705/LICENSE", "Open705/decoder/LICENSE", "icom-custom-firmware/LICENSE",
                     "icap-sdk/LICENSE", "FreeRTOS-Kernel/LICENSE.md", "licenses/OFL.txt",
                     "licenses/pypinyin.txt", "DejaVu Sans Mono Bold", "Unicode License"):
            self.assertIn(text, licenses)
        for name, page in self.pages.items():
            with self.subTest(name=name):
                self.assertEqual(page.count(b'<details class="credits">'), 1)
                self.assertEqual(page.count(escape(notice + "\n" + licenses).encode()), 1)
                self.assertIn(sources.split("<pre", 1)[0].encode(), page)

    def test_separate_installer(self):
        html = self.pages["install.html"]
        for name in ("slots", "backup", "permission", "consent"):
            self.assertIn(f'id="{name}" type="checkbox" autocomplete="off"'.encode(), html)
        self.assertIn(b'connect-src \'none\'', html)
        self.assertNotIn(b'705SDB41.dat', self.pages["index.html"])
        self.assertNotIn(b'id="operations"', html)
        spec = json.loads(build.source("patch/installer.json"))
        self.assertEqual(spec["file"], "705SDB41.dat")
        self.assertNotIn(spec["delta"].encode(), self.pages["index.html"])
        header = build.source("firmware/include/identity.h")
        identity = re.search(rb"bootstrap_digest\[32\] = \{([^}]+)", header)[1]
        self.assertEqual(bytes(int(x,16) for x in identity.split(b",")).hex(), spec["bootstrap"])

    def test_corrupted_inputs(self):
        read = build.source
        for name in ("patch/profile.json", "patch/operations.json", "patch/installer.json", "web/credits.html"):
            with self.subTest(name=name), patch.object(
                    build, "source", side_effect=lambda path: read(path) + (b"!" if path == name else b"")):
                with self.assertRaises(ValueError):
                    build.pages()

    def test_pinyin(self):
        rows = build.dictionary(self.parts["face"])
        self.assertEqual(len(rows), 1552)
        self.assertEqual(sum(len(words) for _, _, words in rows), 10615)
        self.assertEqual([key for key, digits, _ in rows if digits == "26"],
                         ["AN", "BO", "AO", "AM", "CN", "CM"])
        table = {key: words for key, _, words in rows}
        for row in build.source("firmware/native/radio_words.txt").splitlines():
            key, text = row.split()
            self.assertIn(text.decode("unicode_escape"), table[key.decode()])

    def test_output_allowlist(self):
        from tempfile import TemporaryDirectory
        from pathlib import Path
        with TemporaryDirectory() as tmp, patch.object(build, "DIST", Path(tmp)):
            (Path(tmp) / "unexpected").touch()
            with patch("sys.argv", ["build.py"]), self.assertRaises(ValueError):
                build.main()
