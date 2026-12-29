#!/usr/bin/env python3
"""Build the FO3WithMe release archives and notes (used by .github/workflows/release.yml).

  release.py version  [--tag vX.Y.Z]   print the version; fail if the tag or the version files disagree
  release.py package  --version X.Y.Z --win-bin DIR --linux-bin DIR --out DIR
  release.py notes    --version X.Y.Z --dist DIR --out FILE [--ref REF]

Release notes come from docs/releases/vX.Y.Z.md when it exists, otherwise from the commit
subjects since the previous tag. The heading, protocol note and SHA-256 table are added here.
"""
import argparse
import hashlib
import os
import re
import subprocess
import sys
import tarfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO_URL = "https://github.com/Marcm2003/FO3WithMe"
DISCORD_URL = "https://discord.gg/5G4QwWjXgS"

# Runtime files shipped in both archives, at the same path as in the repo.
ASSETS = [
    "assets/menus/FO3Coop/hud_dialogue.xml",
    "assets/menus/FO3Coop/pipboy_online.xml",
    "assets/menus/FO3Coop/start_menu_badge.xml",
    "assets/textures/Interface/Loading/fo3coop_slide.dds",
    "assets/textures/Interface/Main/fo3coop_logo.dds",
    "visuals/FO3Coop-Remaster.ini",
    "visuals/ReShade.ini",
]


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8-sig") as f:
        return f.read()


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, check=True, capture_output=True, text=True).stdout.strip()


def warn(msg):
    print(f"::warning::{msg}" if os.environ.get("GITHUB_ACTIONS") else f"warning: {msg}", file=sys.stderr)


def fail(msg):
    sys.exit(f"::error::{msg}" if os.environ.get("GITHUB_ACTIONS") else f"error: {msg}")


def project_version():
    m = re.search(r"project\(fo3coop VERSION (\d+\.\d+\.\d+)", read("CMakeLists.txt"))
    if not m:
        fail("no project(fo3coop VERSION x.y.z) in CMakeLists.txt")
    return m.group(1)


def protocol_version(ref=None):
    path = "shared/include/fo3coop/version.h"
    text = git("show", f"{ref}:{path}") if ref else read(path)
    m = re.search(r"kProtocolVersion\s*=\s*(\d+)", text)
    return int(m.group(1)) if m else None


def cmd_version(args):
    ver = project_version()
    if args.tag and args.tag != f"v{ver}":
        fail(f"tag {args.tag} does not match CMakeLists.txt version {ver}")
    commas = ver.replace(".", ",") + ",0"
    required = {
        "assets/fomod/info.xml": [f"<Version>{ver}</Version>"],
        "launcher/resources/app.rc": [
            f"FILEVERSION {commas}",
            f"PRODUCTVERSION {commas}",
            f'"FileVersion", "{ver}.0"',
            f'"ProductVersion", "{ver}"',
        ],
    }
    for rel, needles in required.items():
        text = read(rel)
        for needle in needles:
            if needle not in text:
                fail(f"{rel} is not at version {ver} (missing {needle!r})")
    for rel in ("README.md", "docs/LINUX.md"):
        if f"FO3WithMe-{ver}-" not in read(rel):
            warn(f"{rel} does not mention FO3WithMe-{ver}-*: update its download names")
    print(ver)


def cmd_package(args):
    ver = args.version
    win = [
        (os.path.join(args.win_bin, "FO3WithMe-Launcher.exe"), "FO3WithMe-Launcher.exe"),
        (os.path.join(args.win_bin, "fo3coop.exe"), "fo3coop.exe"),
        (os.path.join(args.win_bin, "fo3coop-server.exe"), "fo3coop-server.exe"),
        (os.path.join(args.win_bin, "fo3coop_fose.dll"), "fo3coop_fose.dll"),
        (os.path.join(ROOT, "README.md"), "README.md"),
        (os.path.join(ROOT, "LICENSE"), "LICENSE"),
        (os.path.join(ROOT, "assets/fomod/info.xml"), "fomod/info.xml"),
        (os.path.join(ROOT, "assets/fomod/ModuleConfig.xml"), "fomod/ModuleConfig.xml"),
        (os.path.join(ROOT, "assets/media/banner.jpg"), "fomod/banner.jpg"),
        (os.path.join(ROOT, "docs/LINUX.md"), "docs/LINUX.md"),
        (os.path.join(ROOT, "scripts/setup-game.ps1"), "scripts/setup-game.ps1"),
        (os.path.join(ROOT, "scripts/setup-visuals.ps1"), "scripts/setup-visuals.ps1"),
        (os.path.join(ROOT, "scripts/setup-linux.sh"), "scripts/setup-linux.sh"),
        (os.path.join(ROOT, "scripts/play-linux.sh"), "scripts/play-linux.sh"),
    ] + [(os.path.join(ROOT, a), a) for a in ASSETS]

    # (source, path inside FO3WithMe-<ver>-linux/, mode)
    linux = [
        (os.path.join(ROOT, "scripts/setup-linux.sh"), "setup-linux.sh", 0o755),
        (os.path.join(ROOT, "scripts/play-linux.sh"), "play-linux.sh", 0o755),
        (os.path.join(args.linux_bin, "fo3coop-server"), "fo3coop-server", 0o755),
        (os.path.join(args.linux_bin, "fo3coop-bot"), "fo3coop-bot", 0o755),
        (os.path.join(args.win_bin, "fo3coop_fose.dll"), "fo3coop_fose.dll", 0o644),
        (os.path.join(args.win_bin, "FO3WithMe-Launcher.exe"), "FO3WithMe-Launcher.exe", 0o644),  # what ./play-linux.sh opens
        (os.path.join(args.win_bin, "fo3coop.exe"), "fo3coop.exe", 0o644),
        (os.path.join(args.win_bin, "fo3coop-server.exe"), "fo3coop-server.exe", 0o644),
        (os.path.join(ROOT, "README.md"), "README.md", 0o644),
        (os.path.join(ROOT, "LICENSE"), "LICENSE", 0o644),
        (os.path.join(ROOT, "docs/LINUX.md"), "docs/LINUX.md", 0o644),
    ] + [(os.path.join(ROOT, a), a, 0o644) for a in ASSETS]

    missing = [p for p, *_ in win + linux if not os.path.isfile(p)]
    if missing:
        fail("missing release inputs:\n  " + "\n  ".join(missing))

    os.makedirs(args.out, exist_ok=True)
    zip_path = os.path.join(args.out, f"FO3WithMe-{ver}-win32.zip")
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for src, arc in win:
            z.write(src, arc)

    top = f"FO3WithMe-{ver}-linux"
    tar_path = os.path.join(args.out, f"FO3WithMe-{ver}-linux-x86_64.tar.gz")
    with tarfile.open(tar_path, "w:gz", compresslevel=9) as t:
        for src, arc, mode in linux:
            info = t.gettarinfo(src, f"{top}/{arc}")
            info.mode = mode
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            with open(src, "rb") as f:
                t.addfile(info, f)

    print(zip_path)
    print(tar_path)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest().upper()


def previous_tag(ref):
    try:
        return git("describe", "--tags", "--abbrev=0", "--match", "v[0-9]*", f"{ref}^")
    except subprocess.CalledProcessError:
        return None


def cmd_notes(args):
    ver, tag = args.version, f"v{args.version}"
    proto = protocol_version()
    prev = previous_tag(args.ref)

    custom = f"docs/releases/{tag}.md"
    if os.path.isfile(os.path.join(ROOT, custom)):
        body = read(custom).strip()
    else:
        span = f"{prev}..{args.ref}" if prev else args.ref
        subjects = [s for s in git("log", "--no-merges", "--format=%s", span).splitlines()
                    if s and not s.lower().startswith("bump version")]
        body = "\n".join(f"- {s}" for s in subjects) or "- Maintenance release."
        warn(f"{custom} not found: release notes list the commits since {prev or 'the start'}")

    prev_proto = protocol_version(prev) if prev else None
    if prev_proto is not None and prev_proto == proto:
        note = (f"> **Note:** Protocol stays at **v{proto}** (compatible with `{prev}`), "
                f"but all players and dedicated servers should update to `{tag}`.")
    else:
        note = f"> **Note:** Protocol bumped to **v{proto}** — all players and dedicated servers must update to `{tag}`."

    win_zip = f"FO3WithMe-{ver}-win32.zip"
    linux_tar = f"FO3WithMe-{ver}-linux-x86_64.tar.gz"
    text = f"""## What's New in {tag} (Protocol v{proto})

{body}

{note}

---

### Downloads & SHA-256
| Platform | Archive | SHA-256 |
| :--- | :--- | :--- |
| **Windows 10 / 11 (Manual or Vortex / MO2)** | `{win_zip}` | `{sha256(os.path.join(args.dist, win_zip))}` |
| **Linux / Steam Deck (Proton + Native Server)** | `{linux_tar}` | `{sha256(os.path.join(args.dist, linux_tar))}` |

- **Linux & Steam Deck Guide:** [docs/LINUX.md]({REPO_URL}/blob/{tag}/docs/LINUX.md)
- **Community Discord:** {DISCORD_URL}
"""
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(args.out)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)

    v = sub.add_parser("version")
    v.add_argument("--tag")
    v.set_defaults(func=cmd_version)

    k = sub.add_parser("package")
    k.add_argument("--version", required=True)
    k.add_argument("--win-bin", required=True)
    k.add_argument("--linux-bin", required=True)
    k.add_argument("--out", required=True)
    k.set_defaults(func=cmd_package)

    n = sub.add_parser("notes")
    n.add_argument("--version", required=True)
    n.add_argument("--dist", required=True)
    n.add_argument("--out", required=True)
    n.add_argument("--ref", default="HEAD")
    n.set_defaults(func=cmd_notes)

    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
