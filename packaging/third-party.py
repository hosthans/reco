#!/usr/bin/env python3
"""Writes packaging/notices: for each system the file with all license texts that its installer
installs, and the short page that the installers of macOS and Windows show."""

import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "packaging" / "notices"
NAMES = ("license", "licence", "copying", "copyright", "notice", "unlicense", "ofl", "ufl")
LINE = "=" * 78

DISCLAIMER = """DISCLAIMER: NO WARRANTY, NO LIABILITY

reco and the software of others listed here are provided "as is", without
warranty of any kind. You use them at your own risk. The authors accept no
liability for any damage, data loss or security incident that results from
their use, as far as the law permits. The cryptography of reco has not been
independently reviewed."""

SODIUM = ("libsodium, built into reco", "ISC", "libsodium.txt")
FONTS = "Fonts of the window: Ubuntu, Noto Emoji, Hack and emoji-icon-font"

SYSTEMS = {
    "linux": {
        "name": "Linux",
        "targets": ["x86_64-unknown-linux-gnu"],
        "parts": [SODIUM],
        "more": "Libraries of your distribution, for example for the window, are installed by its\n"
                "package manager and are not part of reco.",
    },
    "macos": {
        "name": "macOS",
        "targets": ["aarch64-apple-darwin"],
        "parts": [SODIUM],
        "more": "",
    },
    "windows": {
        "name": "Windows",
        "targets": ["x86_64-pc-windows-msvc", "x86_64-pc-windows-gnu"],
        "parts": [SODIUM, ("mingw-w64 runtime, built into reco.exe", "ZPL 2.1 and others",
                           "mingw-w64.txt")],
        "more": "Wintun, the tunnel driver (wintun.dll), by WireGuard LLC: its own license,\n"
                "installed as wintun-license.txt. https://www.wintun.net/",
    },
}


def cargo(*arguments):
    return subprocess.run(["cargo", *arguments], cwd=ROOT / "rust", check=True,
                          capture_output=True, text=True).stdout


def shipped_crates(targets):
    found = set()
    for target in targets:
        tree = cargo("tree", "-p", "reco-gui", "-e", "normal", "--target", target,
                     "--prefix", "none", "--format", "{p}")
        for line in tree.splitlines():
            words = line.split()
            if len(words) > 1:
                found.add((words[0], words[1].lstrip("v")))
    return found


def is_license(path):
    name = path.name.lower()
    return path.is_file() and path.suffix != ".rs" and any(word in name for word in NAMES)


def read(path):
    return path.read_text(encoding="utf-8", errors="replace").strip()


def sections(key):
    parts = [("Protocol and tunnel", "written for reco, with Noise and CPace handshakes"),
             ("Cryptography", "libsodium (ISC license)"),
             ("Window", "Rust libraries and fonts under their own licenses")]
    if key == "windows":
        parts += [("Tunnel driver", "Wintun by WireGuard LLC, its own license"),
                  ("Runtime", "mingw-w64")]
    where = {"macos": "in reco.app, Contents/Resources", "windows": "in the folder of reco"}[key]
    return [("No warranty, no liability", [
                'reco is provided "as is". You use it at your own risk. The authors accept no '
                "liability for any damage, data loss or security incident, as far as the law permits.",
                "The cryptography has not been independently reviewed."], []),
            ("Built with", [], parts),
            ("License", [
                "reco: Apache License 2.0.",
                f"All license texts are installed with reco, {where}: LICENSE and THIRD-PARTY.txt."],
             [])]


def html_page(key):
    out = ["<!DOCTYPE html>", '<html><head><meta charset="utf-8"></head>',
           '<body style="font-family: -apple-system, Helvetica, sans-serif; font-size: 13px">']
    for heading, paragraphs, parts in sections(key):
        out.append(f"<h3>{heading}</h3>")
        out += [f"<p>{text}</p>" for text in paragraphs]
        if parts:
            out += ["<ul>"] + [f"<li><b>{name}:</b> {text}</li>" for name, text in parts] + ["</ul>"]
    return "\n".join(out + ["</body></html>"]) + "\n"


def rtf_page(key):
    out = [r"{\rtf1\ansi\deff0{\fonttbl{\f0\fswiss Segoe UI;}}\f0\fs18"]
    for heading, paragraphs, parts in sections(key):
        out.append(r"\pard\sb160\sa60{\b\fs22 %s}\par" % heading)
        out += [r"\pard\sa60 %s\par" % text for text in paragraphs]
        out += [r"\pard\li200\sa20{\b %s:} %s\par" % part for part in parts]
    return "\r\n".join(out + ["}"]) + "\r\n"


def write(name, lines, windows):
    text = "\n".join(lines) + "\n"
    if windows:
        text = "\ufeff" + text.replace("\r\n", "\n").replace("\n", "\r\n")
    (OUT / name).write_bytes(text.encode("utf-8"))


def notices(key, system, packages):
    wanted = shipped_crates(system["targets"])
    listed = []
    texts = {}
    for package in packages:
        if (package["name"], package["version"]) not in wanted or package["source"] is None:
            continue
        crate = f'{package["name"]} {package["version"]}: {package["license"]}'
        folder = pathlib.Path(package["manifest_path"]).parent
        files = sorted(path for path in folder.rglob("*") if is_license(path))
        if not files:
            authors = ", ".join(package["authors"]) or "the authors of the crate"
            crate += f'\n    no license file, Copyright {authors}, {package["repository"]}'
        listed.append(crate)
        for path in files:
            users = texts.setdefault(read(path), [])
            if crate not in users:
                users.append(crate)

    head = [DISCLAIMER, "", LINE, f'Software of others in reco for {system["name"]}', LINE, ""]
    head += [f"{name}: {license_}" for name, license_, _ in system["parts"]]
    head += [FONTS + ": their own licenses"]
    if system["more"]:
        head += ["", system["more"]]
    head += ["", f"Rust libraries of the window ({len(listed)}):", "", *listed]

    full = list(head)
    for name, _, file in system["parts"]:
        full += ["", LINE, name, LINE, "", read(ROOT / "packaging" / "licenses" / file)]
    for text, users in texts.items():
        full += ["", LINE, *users, LINE, "", text]

    windows = key == "windows"
    write(f"{key}.txt", full, windows)
    print(f"{key}: {len(listed)} crates, {len(texts)} license texts", file=sys.stderr)


def main():
    packages = json.loads(cargo("metadata", "--format-version", "1"))["packages"]
    packages.sort(key=lambda p: (p["name"], p["version"]))
    OUT.mkdir(exist_ok=True)
    for key, system in SYSTEMS.items():
        notices(key, system, packages)
    (OUT / "macos-page.html").write_bytes(html_page("macos").encode("ascii"))
    (OUT / "windows-page.rtf").write_bytes(rtf_page("windows").encode("ascii"))


if __name__ == "__main__":
    main()
