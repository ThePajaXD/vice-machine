#!/usr/bin/env bash
# Fetch pinned build-time runtime dependencies for Vice Machine (VMCH00001).
# Dependencies are staged into build/ (gitignored) and never committed to git.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEPS_DIR="$ROOT/build/deps"
UPSTREAM_DIR="$ROOT/build/upstream"
mkdir -p "$DEPS_DIR" "$UPSTREAM_DIR"

LITEJB_REPO="https://github.com/Edigax/PS5-LiteJB.git"
LITEJB_COMMIT="${LITEJB_COMMIT:-f52241b35181157247d9b2dd622ab75551dc56f9}"
LOADER_DEST="$UPSTREAM_DIR/ps5-webkit-remote-loader"

ELFLDR_REPO="itsPLK/ps5-elfldr"
ELFLDR_TAG="${ELFLDR_TAG:-v0.28-8e1af35}"
ELFLDR_DEST="$DEPS_DIR/elfldr.elf"

ELNINO_REPO="https://github.com/eymenhuda/elnino-autoloader.git"
ELNINO_COMMIT="${ELNINO_COMMIT:-76772b1b83645966ad99feb68d6f69d6722901a4}"
ELNINO_DEST="$UPSTREAM_DIR/elnino"

# 0. Fetch pinned ElNino 14.00-14.42 offline frontend (build-time only)
if [ ! -f "$ELNINO_DEST/frontend/elnino/src/main.js" ]; then
    echo "Fetching pinned ElNino 14.xx frontend (${ELNINO_COMMIT:0:7})..."
    TMP_ELNINO="$(mktemp -d)"
    trap 'rm -rf "$TMP_ELNINO"' EXIT
    git init -q "$TMP_ELNINO"
    git -C "$TMP_ELNINO" remote add origin "$ELNINO_REPO"
    git -C "$TMP_ELNINO" fetch --depth 1 origin "$ELNINO_COMMIT"
    git -C "$TMP_ELNINO" checkout -q FETCH_HEAD
    rm -rf "$ELNINO_DEST"
    mkdir -p "$ELNINO_DEST/frontend"
    cp -R "$TMP_ELNINO/frontend/elnino" "$ELNINO_DEST/frontend/elnino"
    rm -rf "$TMP_ELNINO"
    trap - EXIT
else
    echo "ElNino frontend already staged at $ELNINO_DEST."
fi

# 1. Fetch pinned ps5-webkit-remote-loader + shared installer/common helpers
if [ ! -f "$LOADER_DEST/installer/common/common.mk" ]; then
    echo "Fetching pinned ps5-webkit-remote-loader (${LITEJB_COMMIT:0:7})..."
    TMP_LITEJB="$(mktemp -d)"
    trap 'rm -rf "$TMP_LITEJB"' EXIT
    git init -q "$TMP_LITEJB"
    git -C "$TMP_LITEJB" remote add origin "$LITEJB_REPO"
    git -C "$TMP_LITEJB" fetch --depth 1 origin "$LITEJB_COMMIT"
    git -C "$TMP_LITEJB" checkout -q FETCH_HEAD
    rm -rf "$LOADER_DEST"
    cp -R "$TMP_LITEJB/third_party/ps5-webkit-remote-loader" "$LOADER_DEST"
    mkdir -p "$UPSTREAM_DIR/payloads"
    cp "$TMP_LITEJB/payloads/autoloader.js" "$UPSTREAM_DIR/payloads/autoloader.js"
    cp "$TMP_LITEJB/payloads/autoload.js" "$UPSTREAM_DIR/payloads/autoload.js"
    rm -rf "$TMP_LITEJB"
    trap - EXIT
else
    echo "ps5-webkit-remote-loader already staged at $LOADER_DEST."
fi

# 2. Download SHA-256 verified elfldr.elf release asset
python3 - "$ELFLDR_REPO" "$ELFLDR_TAG" "$ELFLDR_DEST" <<'PY'
import gzip, hashlib, json, os, sys, time, urllib.request

repo, tag, dest = sys.argv[1], sys.argv[2], sys.argv[3]
sidecar = dest + ".sha256"

def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

if os.path.isfile(dest) and os.path.isfile(sidecar):
    parts = open(sidecar).read().split()
    if len(parts) == 2 and parts[0] == tag and sha256_of(dest) == parts[1]:
        print(f"elfldr.elf already present and verified ({tag}).")
        sys.exit(0)

def fetch(url, attempts=5):
    headers = {"User-Agent": "vice-machine-build", "Accept-Encoding": "gzip"}
    token = os.environ.get("GITHUB_TOKEN")
    if token and "api.github.com" in url:
        headers["Authorization"] = f"Bearer {token}"
    last = None
    for i in range(attempts):
        req = urllib.request.Request(url, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=60) as resp:
                data = resp.read()
                if resp.headers.get("Content-Encoding", "").lower() == "gzip":
                    data = gzip.decompress(data)
                return data
        except Exception as exc:
            last = exc
            time.sleep(1 + i)
    raise last

api_url = f"https://api.github.com/repos/{repo}/releases/tags/{tag}"
release = json.loads(fetch(api_url))
asset = next((a for a in release.get("assets", []) if a.get("name", "").endswith(".elf")), None)
if asset is None:
    raise SystemExit(f"No .elf asset in {repo}@{tag}")

digest = (asset.get("digest") or "").split(":", 1)[-1]
data = fetch(asset["browser_download_url"])
actual = hashlib.sha256(data).hexdigest()
if digest and actual != digest:
    raise SystemExit(f"SHA256 mismatch for elfldr.elf: {actual} != {digest}")

tmp = dest + ".tmp"
with open(tmp, "wb") as f:
    f.write(data)
os.replace(tmp, dest)
with open(sidecar, "w") as f:
    f.write(f"{tag} {actual}\n")
print(f"elfldr.elf ready ({tag}, sha256={actual[:16]}...).")
PY
