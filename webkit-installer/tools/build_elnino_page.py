#!/usr/bin/env python3
"""Stage the ElNino offline WebKit frontend (PS5 FW 14.00-14.42) for Vice Machine.

Fetches from build/upstream/elnino/frontend/elnino (clean-room build-time dep),
strips dev-only unstaged files, and rewires the elfldr handoff URI to
file:/data/vice_machine/vice_runner.elf so Vice Machine runs natively on 14.xx.
"""

import argparse
import os
import shutil

REQUIRED_FILES = (
    "index.html",
    "styles.css",
    "elfldr.elf",
    "src/main.js",
    "src/core.js",
    "src/native/boot.fast.min.js",
    "src/webkit/arw.js",
    "src/webkit/fontranges-entry.js",
    "src/firmware/supported.js",
    "src/firmware/impl.js",
)

UNSTAGED_FILES = (
    "src/native/boot.fast.js",
    "src/native/boot.original.js",
    "src/native/rop.js",
    "src/native/call.js",
    "src/native/arena.js",
    "src/userland.js",
)


def main():
    parser = argparse.ArgumentParser(description="Stage ElNino 14.xx page for Vice Machine")
    parser.add_argument("--source-dir", required=True)
    parser.add_argument("--output-dir", required=True)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()

    src = os.path.abspath(args.source_dir)
    dst = os.path.abspath(args.output_dir)

    if not os.path.isdir(src):
        raise SystemExit(f"ElNino source directory not found: {src}")

    for rel in REQUIRED_FILES:
        if not os.path.isfile(os.path.join(src, rel)):
            raise SystemExit(f"Missing required ElNino file: {rel}")

    if os.path.isdir(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst)

    for rel in UNSTAGED_FILES:
        stale = os.path.join(dst, rel)
        if os.path.isfile(stale):
            os.remove(stale)

    # Rewire elfldr handoff to Vice Machine's native vice_runner.elf
    main_js = os.path.join(dst, "src", "main.js")
    text = open(main_js, "r", encoding="utf-8").read()
    old_uri = "file:/data/elnino_autoloader/autoload.elf"
    new_uri = "file:/data/vice_machine/vice_runner.elf"
    if old_uri not in text:
        raise SystemExit(f"Expected handoff URI {old_uri!r} not found in ElNino src/main.js")
    text = text.replace(old_uri, new_uri)
    with open(main_js, "w", encoding="utf-8") as f:
        f.write(text)

    # Stamp Vice Machine 14.xx Beta title
    idx_html = os.path.join(dst, "index.html")
    html = open(idx_html, "r", encoding="utf-8").read()
    if "<title>" in html and "</title>" in html:
        a = html.index("<title>")
        b = html.index("</title>", a) + len("</title>")
        html = html[:a] + f"<title>Vice Machine 14.xx Beta v{args.version}</title>" + html[b:]
        with open(idx_html, "w", encoding="utf-8") as f:
            f.write(html)

    print(f"Staged ElNino 14.xx page into {dst} (handoff -> {new_uri})")


if __name__ == "__main__":
    main()
