#!/usr/bin/env python3
"""
atelier — where complications are built.

Packs a complication directory (app.js + manifest.json) into a .comp
package and optionally pushes it to a device running the Kaliber sync
endpoint. Designed to slot into an existing release.sh pipeline.

Usage:
    atelier.py pack  <appdir> [-o out.comp]
    atelier.py push  <pkg.comp> --host watchy.local [--port 8080] --key hexkey
    atelier.py import-oapps <app.oapps | dir> -o <appdir>

manifest.json may list "include": [paths relative to the app dir] - those
files are concatenated in front of app.js before compiling (shared code
such as examples/system/_kit/kit.js; there is no runtime module system).

import-oapps turns an openWatchOS app (hellowatch3, development/js/
APP-FORMAT.md) into a Complication source dir: app.json -> manifest.json,
i18n/*.json -> a generated meta block, app.js wrapped unchanged behind
tools/atelier/oapps_shim.js. Pack it like any other app afterwards.

Package format (tar, no compression — LittleFS-friendly):
    manifest.json
    app.qjb          QuickJS bytecode   (if qjsc available / requested)
    app.mqb          MQuickJS bytecode  (if mqjs compiler available)
    sig              "<scheme>:<key-id>:<hex-signature>", added by `push`

`pack` never signs (docs/design/package-signing.md): a .comp it produces
is a plain, unsigned, freely distributable artifact - the same file
works for any target device. Signing happens at `push` time, over
*this* device's key, which is what actually decides "may this be
installed here" (a device-key HMAC answers only that question, not
"who built this package" - see the design doc for why that distinction
matters and what a real provenance check would need instead). --key is
read off the target device's own sync screen (docs/design/
package-signing.md's pairing flow) - the same key `push`'s own /install
call already implicitly trusted before this split, just made explicit
now instead of baked into the package ahead of time.

Compilers are located via $QJSC and $MQJSC or PATH. ABI version below must
match KB_APP_ABI_VERSION in app_store.h — bump both together.
"""
import argparse
import calendar
import hashlib
import hmac
import re
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request

ABI_VERSION = 1
REQUIRED_MANIFEST = ("id", "version", "type")
# Every name the firmware maps to a module (app_store.c). An unknown name
# is a typo that would silently leave the module missing at runtime.
KNOWN_PERMISSIONS = {"net", "storage", "sensors", "device", "phone",
                     "alarm", "chrono", "notify", "health", "settings", "weather"}
SYSTEM_PREFIX = "kaliber.system."
HERE = os.path.dirname(os.path.abspath(__file__))


def die(msg: str) -> "NoReturn":
    print(f"atelier: {msg}", file=sys.stderr)
    sys.exit(1)


def find_compiler(env: str, names: list[str]) -> str | None:
    if os.environ.get(env):
        return os.environ[env]
    for n in names:
        if shutil.which(n):
            return n
    return None


def compile_quickjs(src: str, out: str) -> bool:
    """-s -b emits raw bytecode directly - the same invocation used
    throughout the project (see main/hello_bytecode.h's header comment).
    An earlier version of this function went via 'qjsc -c' (emit a .c
    file, parse the byte array back out) - that flag doesn't exist on the
    quickjs-ng qjsc this project actually builds (third_party/quickjs,
    v0.16.2); 'qjsc -c ...' just printed usage and exited 1. Found by
    actually running this against kb_store_install(), not assumed."""
    qjsc = find_compiler("QJSC", ["qjsc"])
    if not qjsc:
        return False
    subprocess.run([qjsc, "-s", "-b", "-o", out, src], check=True)
    return True


def compile_mquickjs(src: str, out: str) -> bool:
    mqjsc = find_compiler("MQJSC", ["mqjsc", "mqjs-compile"])
    if not mqjsc:
        return False
    subprocess.run([mqjsc, "-o", out, src], check=True)
    return True


def load_manifest(appdir: str) -> dict:
    path = os.path.join(appdir, "manifest.json")
    if not os.path.exists(path):
        die(f"no manifest.json in {appdir}")
    mf = json.load(open(path))
    for k in REQUIRED_MANIFEST:
        if k not in mf:
            die(f"manifest missing '{k}'")
    unknown = set(mf.get("permissions", [])) - KNOWN_PERMISSIONS
    if unknown:
        die(f"unknown permission(s): {', '.join(sorted(unknown))}")
    if mf["id"].startswith(SYSTEM_PREFIX):
        print(f"atelier: note: {mf['id']} is in the system namespace - it gets "
              "system-only functions (settings.set, notify.list, ...)", file=sys.stderr)
    mf["abi"] = ABI_VERSION
    return mf


def combined_source(appdir: str, mf: dict, out_path: str) -> str:
    """app.js plus the manifest's "include" files in front of it, written
    to out_path. Returns out_path (or the plain app.js if nothing to add)."""
    src = os.path.join(appdir, "app.js")
    includes = mf.get("include", [])
    if not includes:
        return src
    parts = []
    for rel in includes:
        path = os.path.normpath(os.path.join(appdir, rel))
        if not os.path.isfile(path):
            die(f"include not found: {rel}")
        parts.append(f"/* --- {rel} --- */\n" + open(path, encoding="utf-8").read())
    parts.append("/* --- app.js --- */\n" + open(src, encoding="utf-8").read())
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(parts))
    return out_path


def cmd_pack(args: argparse.Namespace) -> None:
    appdir = args.appdir
    src = os.path.join(appdir, "app.js")
    if not os.path.exists(src):
        die(f"no app.js in {appdir}")

    mf = load_manifest(appdir)
    out = args.output or f"{mf['id']}-{mf['version']}.comp"

    with tempfile.TemporaryDirectory() as tmp:
        src = combined_source(appdir, mf, os.path.join(tmp, "app.full.js"))
        mf.pop("include", None)    # build-time only, not part of the package
        entries: dict[str, str] = {}
        qjb = os.path.join(tmp, "app.qjb")
        mqb = os.path.join(tmp, "app.mqb")
        if compile_quickjs(src, qjb):
            entries["quickjs"] = "app.qjb"
        if compile_mquickjs(src, mqb):
            entries["mquickjs"] = "app.mqb"
        if not entries:
            die("no engine compiler found (set $QJSC and/or $MQJSC)")
        mf["entries"] = entries

        # Phone part (bruecke-protocol.md §8): travels in the package as
        # companion.js; KaliberLink runs it, the watch ignores the entry
        # (it is still covered by the signature like every other entry).
        extra = []
        comp = mf.get("companion")
        if comp:
            cpath = os.path.join(appdir, comp.get("main", "CompanionActivity.js"))
            if not os.path.exists(cpath):
                die(f"companion.main {cpath} not found")
            if os.path.getsize(cpath) > 64 * 1024:
                die("companion script over 64 KB")
            for h in comp.get("hosts", []):
                if not re.fullmatch(r"[a-z0-9-]+(\.[a-z0-9-]+)+", h):
                    die(f"companion.hosts: '{h}' is not a plain host name")
            shutil.copy(cpath, os.path.join(tmp, "companion.js"))
            extra.append("companion.js")

        mpath = os.path.join(tmp, "manifest.json")
        json.dump(mf, open(mpath, "w"), indent=2)

        with tarfile.open(out, "w") as tar:
            for name in ["manifest.json", *sorted([*entries.values(), *extra])]:
                tar.add(os.path.join(tmp, name), arcname=name)

    engines = "+".join(sorted(entries))
    print(f"packed {out} ({engines}, abi {ABI_VERSION}) - unsigned, sign at push time")


def sign_package(package_path: str, key_hex: str) -> bytes:
    """Reads an unsigned .comp, signs manifest.json + bytecode entries
    (sorted by name, same order install_impl() on the device verifies
    in) with the given device key, and returns a new tar's bytes with a
    "sig" entry appended - the actual push-time signing step
    docs/design/package-signing.md moved here from `pack`. Rejects (does
    not silently re-sign) a package that already has a `sig` entry -
    that would mean pushing something someone else already signed for a
    *different* device, almost certainly not what was intended."""
    key = bytes.fromhex(key_hex)
    with tarfile.open(package_path, "r") as tar:
        names = tar.getnames()
        if "sig" in names:
            die(f"{package_path} is already signed - pack produces unsigned "
                f".comp files, sign exactly once, at push time, per device")
        if "manifest.json" not in names:
            die(f"{package_path}: no manifest.json - not a valid .comp")
        entries = {n: tar.extractfile(n).read() for n in names}

    payload = entries["manifest.json"]
    bytecode_names = sorted(n for n in entries if n != "manifest.json")
    for n in bytecode_names:
        payload += entries[n]
    sig_hex = hmac.new(key, payload, hashlib.sha256).hexdigest()
    sig_field = f"hmac-sha256:default:{sig_hex}".encode()

    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tar:
        for name in ["manifest.json", *bytecode_names]:
            info = tarfile.TarInfo(name)
            info.size = len(entries[name])
            tar.addfile(info, io.BytesIO(entries[name]))
        info = tarfile.TarInfo("sig")
        info.size = len(sig_field)
        tar.addfile(info, io.BytesIO(sig_field))
    return buf.getvalue()


def cmd_push(args: argparse.Namespace) -> None:
    data = sign_package(args.package, args.key)
    url = f"http://{args.host}:{args.port}/install"
    req = urllib.request.Request(
        url, data=data, method="POST",
        headers={"Content-Type": "application/x-kaliber-comp"},
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        print(f"push: {resp.status} {resp.read().decode().strip()}")

    # Piggybacks the pushing host's own clock onto every push (project
    # chat 2026-09-05) - watchy_v3 has no RTC chip and nothing else sets
    # the device's clock yet (no SNTP), so without this every push would
    # leave the watch showing "--:--" (cadran/providers.c's time_set
    # check) even though it's sitting right next to a computer that knows
    # the time perfectly well. Best-effort: a device that's otherwise
    # working shouldn't fail the whole push over this alone.
    #
    # calendar.timegm(time.localtime()), not time.time(): nothing in this
    # firmware ever calls tzset()/setenv("TZ", ...), so the device's own
    # localtime_r() treats whatever epoch it's given as UTC directly -
    # sending the real UTC epoch would show UTC wall-clock time on the
    # panel, off by the host's own UTC offset (e.g. 2h for CEST). This
    # reinterprets the host's local broken-down time *as if* it were UTC,
    # producing the epoch that makes the device's no-timezone arithmetic
    # land on the same digits the host's own clock shows - the standard
    # trick for a device with no timezone database at all.
    time_url = f"http://{args.host}:{args.port}/time"
    time_req = urllib.request.Request(
        time_url, data=str(calendar.timegm(time.localtime())).encode(), method="POST",
    )
    try:
        with urllib.request.urlopen(time_req, timeout=10) as resp:
            print(f"time: {resp.status} {resp.read().decode().strip()}")
    except OSError as e:
        print(f"atelier: warning: could not set device time: {e}", file=sys.stderr)


# openWatchOS permission -> KaliberOS permission (None: nothing needed,
# the shim covers it without a module). Anything not listed is rejected.
OAPPS_PERMISSIONS = {
    "time": None, "timer": None, "storage": None, "keepawake": None,
    "phone.message": "phone",       # jw.phone over the Brücke (KaliberLink)
    "vibrate": "device", "battery": "sensors",
    "sensor.steps": "health", "sensor.heart": "health", "notify": "notify",
}
OAPPS_UNSUPPORTED = {"microphone": "no microphone API yet (wave D)",
                     "debug": "reads M78 memory addresses - meaningless here",
                     "boot": "runs JieLi machine code - meaningless here"}


def cmd_import_oapps(args: argparse.Namespace) -> None:
    files: dict[str, bytes] = {}
    if os.path.isdir(args.source):
        for root, _, names in os.walk(args.source):
            for n in names:
                p = os.path.join(root, n)
                files[os.path.relpath(p, args.source).replace(os.sep, "/")] = open(p, "rb").read()
    else:
        with tarfile.open(args.source, "r:") as tar:
            for m in tar.getmembers():
                # Only regular files with plain relative names - same rule
                # as openWatchOS's own packer (APP-FORMAT.md §6).
                if not m.isfile() or m.name.startswith("/") or ".." in m.name.split("/"):
                    continue
                files[m.name] = tar.extractfile(m).read()
    if "app.json" not in files:
        die("no app.json - not an .oapps app")
    app = json.loads(files["app.json"])
    if app.get("type", "app") != "app":
        die(f"type '{app.get('type')}' can't be imported (only apps; language packs "
            "use 585 positional strings, KaliberOS packs use named keys)")
    main_js = app.get("main", "app.js")
    if main_js not in files:
        die(f"{main_js} missing")

    perms: set[str] = set()
    for p in app.get("permissions", []):
        if p in OAPPS_UNSUPPORTED and not args.force:
            die(f"permission '{p}': {OAPPS_UNSUPPORTED[p]} (use --force to import anyway)")
        if p not in OAPPS_PERMISSIONS and p not in OAPPS_UNSUPPORTED:
            die(f"unknown openWatchOS permission '{p}'")
        if OAPPS_PERMISSIONS.get(p):
            perms.add(OAPPS_PERMISSIONS[p])

    i18n = {}
    for name, data in files.items():
        if name.startswith("i18n/") and name.endswith(".json"):
            i18n[name[5:-5]] = json.loads(data)
    meta = {
        "id": app["id"], "version": app.get("version", "1.0.0"),
        "name": app.get("name", app["id"]),
        "defaultLanguage": app.get("defaultLanguage", "en"), "i18n": i18n,
    }
    os.makedirs(args.output, exist_ok=True)
    with open(os.path.join(args.output, "oapps_meta.js"), "w", encoding="utf-8") as f:
        f.write("/* generated by atelier import-oapps - do not edit */\n")
        f.write("var __OAPPS = " + json.dumps(meta, ensure_ascii=False) + ";\n")
    shutil.copy(os.path.join(HERE, "oapps_shim.js"), os.path.join(args.output, "oapps_shim.js"))
    body = files[main_js].decode("utf-8")
    with open(os.path.join(args.output, "app.js"), "w", encoding="utf-8") as f:
        f.write(f"/* {app['id']} {meta['version']} - imported from openWatchOS, code unchanged */\n")
        f.write("function __oapps_main() {\n")
        f.write(body)
        f.write("\nreturn { draw: typeof draw === 'function' ? draw : null,\n"
                "         tap: typeof tap === 'function' ? tap : null,\n"
                "         tick: typeof tick === 'function' ? tick : null,\n"
                "         message: typeof message === 'function' ? message : null };\n}\n")
    manifest = {
        "id": app["id"], "version": meta["version"], "type": "app", "name": meta["name"],
        "permissions": sorted(perms), "include": ["oapps_meta.js", "oapps_shim.js"],
        "origin": "openWatchOS",
    }
    if app.get("companion"):
        # Kept for the future bridge (unification.md §6); inert today.
        manifest["companion"] = app["companion"]
        for name in files:
            if name == app["companion"].get("main", "CompanionActivity.js"):
                with open(os.path.join(args.output, name), "wb") as f:
                    f.write(files[name])
    with open(os.path.join(args.output, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print(f"imported {app['id']} -> {args.output} (permissions: {', '.join(sorted(perms)) or 'none'})")


def main() -> None:
    p = argparse.ArgumentParser(prog="atelier")
    sub = p.add_subparsers(dest="cmd", required=True)

    pk = sub.add_parser("pack", help="build an unsigned .comp package")
    pk.add_argument("appdir")
    pk.add_argument("-o", "--output")
    pk.set_defaults(func=cmd_pack)

    ps = sub.add_parser("push", help="sign for the target device and upload")
    ps.add_argument("package")
    ps.add_argument("--host", required=True)
    ps.add_argument("--port", type=int, default=8080)
    ps.add_argument("--key", required=True,
                     help="hex device key, read off the target's sync screen")
    ps.set_defaults(func=cmd_push)

    im = sub.add_parser("import-oapps", help="convert an openWatchOS .oapps app to a Complication source dir")
    im.add_argument("source", help=".oapps file or unpacked app directory")
    im.add_argument("-o", "--output", required=True)
    im.add_argument("--force", action="store_true", help="import despite unsupported permissions")
    im.set_defaults(func=cmd_import_oapps)

    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
