#!/usr/bin/env python3
"""Downloads a CEF (Chromium Embedded Framework) binary distribution from the official
Spotify CDN and extracts it, after checking its SHA-1.

  python3 tools/fetch_cef.py --platform windows64|macosarm64|macosx64|linux64 --out third_party/cef
                             [--version 143.] [--type minimal|standard]

--version picks the newest *stable* build whose CEF version starts with that prefix
(default: the value in tools/cef_version.txt, or the newest stable build when that file is empty).
"""
import argparse
import hashlib
import json
import os
import shutil
import sys
import tarfile
import urllib.request

CDN = "https://cef-builds.spotifycdn.com/"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--platform", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--version", default=None)
    ap.add_argument("--type", default="minimal")
    args = ap.parse_args()

    prefix = args.version
    if prefix is None:
        pin = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cef_version.txt")
        prefix = open(pin).read().strip() if os.path.exists(pin) else ""

    print("reading", CDN + "index.json")
    with urllib.request.urlopen(CDN + "index.json", timeout=120) as r:
        index = json.load(r)
    versions = index[args.platform]["versions"]
    chosen = None
    for v in versions:  # newest first
        if v.get("channel") != "stable":
            continue
        if prefix and not v["cef_version"].startswith(prefix):
            continue
        files = {f["type"]: f for f in v["files"]}
        f = files.get(args.type) or files.get("standard")
        if f:
            chosen = (v, f)
            break
    if not chosen:
        sys.exit("no stable CEF build for %s matching '%s'" % (args.platform, prefix))
    v, f = chosen
    print("CEF", v["cef_version"], "Chromium", v.get("chromium_version", "?"), "->", f["name"], "(%.0f MB)" % (f["size"] / 1e6))

    os.makedirs("third_party", exist_ok=True)
    archive = os.path.join("third_party", f["name"])
    if not os.path.exists(archive) or sha1(archive) != f["sha1"]:
        url = CDN + urllib.request.quote(f["name"])
        print("downloading", url)
        with urllib.request.urlopen(url, timeout=600) as r, open(archive, "wb") as out:
            shutil.copyfileobj(r, out, 1 << 20)
    if sha1(archive) != f["sha1"]:
        sys.exit("SHA-1 mismatch for " + archive)

    if os.path.exists(args.out):
        shutil.rmtree(args.out)
    tmp = args.out + ".tmp"
    if os.path.exists(tmp):
        shutil.rmtree(tmp)
    print("extracting")
    with tarfile.open(archive, "r:bz2") as t:
        if hasattr(tarfile, "data_filter"):
            t.extractall(tmp, filter="data")
        else:
            t.extractall(tmp)
    inner = [d for d in os.listdir(tmp) if d.startswith("cef_binary_")]
    if len(inner) != 1:
        sys.exit("unexpected archive layout")
    shutil.move(os.path.join(tmp, inner[0]), args.out)
    shutil.rmtree(tmp)
    with open(os.path.join(args.out, "BROWSER_ARENA_CEF_VERSION"), "w") as out:
        out.write(v["cef_version"] + "\n")
    gh = os.environ.get("GITHUB_OUTPUT")
    if gh:
        with open(gh, "a") as out:
            out.write("cef_version=%s\n" % v["cef_version"])
    print("CEF ready in", args.out)


def sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


if __name__ == "__main__":
    main()
