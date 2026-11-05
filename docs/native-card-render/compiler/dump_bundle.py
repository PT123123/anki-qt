#!/usr/bin/env python3
"""rslib -> RenderBundle.

Exports one card's rendered HTML fragments + CSS + the media assets that the
templates actually reference, into a self-contained bundle directory that
compile_card.mjs can consume. This is the ONLY step that needs the Anki Python
backend; the compiler itself is pure Node/Playwright.

Usage (Python from anki-desktop/out/pyenv):
    out/pyenv/Scripts/python.exe docs/native-card-render/compiler/dump_bundle.py \
        --collection <path/to/collection.anki21b> \
        --out       <bundle-dir> \
        --notetype  JLPT-NEW \
        [--colpkg   <path/to/collection-20261105.colpkg>] \
        [--card-id  <id>] \
        [--assets-dir <dir-with-already-unpacked-assets>] \
        [--variants light@800x1,dark@800x1]

New-format colpkg notes: `media` and every media file are zstd-compressed;
`meta` and the notetype/template configs are protobuf. Python here has no
zstandard module, so zstd work is delegated to zstd_batch.mjs (Node 22 builtin).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import os
import re
import shutil
import subprocess
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent


def _find_workspace_root(start: pathlib.Path) -> pathlib.Path:
    """Walk up until anki-desktop/package.json shows up.

    The compiler tree lives in anki-qt/docs/native-card-render/compiler and may
    be moved again, so the depth to the workspace root must not be hard-coded.
    """
    marker = pathlib.Path("anki-desktop") / "package.json"
    for candidate in [start, *start.parents]:
        if (candidate / marker).exists():
            return candidate
    raise SystemExit(
        f"cannot locate the workspace root: no {marker} found above {start}"
    )


WORKSPACE = _find_workspace_root(HERE)
ANKI_DESKTOP = WORKSPACE / "anki-desktop"

sys.path.insert(0, str(ANKI_DESKTOP / "out" / "pylib"))
sys.path.insert(0, str(ANKI_DESKTOP / "pylib"))

ASSET_EXT_KIND = {
    ".css": "css", ".js": "script", ".svg": "svg",
    ".otf": "font", ".ttf": "font", ".woff": "font", ".woff2": "font",
    ".jpg": "image", ".jpeg": "image", ".png": "image", ".webp": "image",
    ".gif": "image", ".mp3": "audio", ".ogg": "audio", ".wav": "audio",
    ".m4a": "audio", ".mp4": "audio",
}


def pb_fields(buf: bytes):
    """Minimal protobuf wire reader: yields (field_number, value)."""
    i, out = 0, []
    while i < len(buf):
        key, shift = 0, 0
        while True:
            b = buf[i]
            i += 1
            key |= (b & 0x7F) << shift
            shift += 7
            if not b & 0x80:
                break
        field, wire = key >> 3, key & 7
        if wire == 0:
            v, shift = 0, 0
            while True:
                b = buf[i]
                i += 1
                v |= (b & 0x7F) << shift
                shift += 7
                if not b & 0x80:
                    break
            out.append((field, v))
        elif wire == 2:
            ln, shift = 0, 0
            while True:
                b = buf[i]
                i += 1
                ln |= (b & 0x7F) << shift
                shift += 7
                if not b & 0x80:
                    break
            out.append((field, buf[i:i + ln]))
            i += ln
        elif wire == 5:
            i += 4
        elif wire == 1:
            i += 8
        else:
            break
    return out


def zstd_batch(bundle: pathlib.Path, jobs: list[tuple[str, str]]) -> None:
    """Run zstd_batch.mjs once for a list of (srcRel, dstRel) jobs."""
    if not jobs:
        return
    (bundle / "_zstd_jobs.json").write_text(json.dumps(jobs), encoding="utf-8")
    subprocess.run(
        ["node", str(HERE / "zstd_batch.mjs"), str(bundle)],
        check=True,
    )
    (bundle / "_zstd_jobs.json").unlink(missing_ok=True)


def media_names_from_colpkg(colpkg: pathlib.Path, bundle: pathlib.Path) -> list[str]:
    """Read the new-format `media` protobuf map; order == numeric zip entry name."""
    raw_dir = bundle / "_raw"
    raw_dir.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(colpkg) as z:
        (raw_dir / "media.zst").write_bytes(z.read("media"))
    zstd_batch(bundle, [("_raw/media.zst", "_raw/media.bin")])
    data = (bundle / "_raw/media.bin").read_bytes()
    names = []
    for field, value in pb_fields(data):
        if field != 1 or not isinstance(value, bytes):
            continue
        for sub_field, sub_value in pb_fields(value):
            if sub_field == 1 and isinstance(sub_value, bytes):
                names.append(sub_value.decode("utf-8", "replace"))
                break
    return names


def collect_refs(css: str, question: str, answer: str) -> set[str]:
    text = css + "\n" + question + "\n" + answer
    refs: set[str] = set()
    for m in re.findall(r"url\(\s*['\"]?([^'\")]+)", css, re.I):
        refs.add(m.strip())
    for m in re.findall(r"(?:src|href)\s*=\s*['\"]([^'\"]+)", question + answer, re.I):
        refs.add(m.strip())
    for m in re.findall(r"\[sound:([^\]]+)", question + answer, re.I):
        refs.add(m.strip())
    return {
        r for r in refs
        if not r.startswith(("http://", "https://", "data:", "#", "//"))
    }


def extract_media(
    colpkg: pathlib.Path,
    bundle: pathlib.Path,
    names: list[str],
    refs: set[str],
    media: pathlib.Path,
) -> list[dict]:
    """Extract referenced assets + all fonts/CSS/JS into a (possibly shared) media dir.

    A shared dir lets a batch decompress the 50+ MB of custom fonts exactly once;
    files already present are reused. dstRel is relative to the bundle so that
    zstd_batch.mjs can address a directory outside the bundle via ../.
    """
    always_kinds = {"css", "script", "font"}
    by_name = {pathlib.Path(n).name: (i, n) for i, n in enumerate(names)}
    wanted: dict[str, tuple[int, str]] = {}
    for i, name in enumerate(names):
        kind = ASSET_EXT_KIND.get(pathlib.Path(name).suffix.lower(), "other")
        if kind in always_kinds:
            wanted[name] = (i, name)
    for ref in refs:
        key = pathlib.Path(ref).name
        if key in by_name:
            i, name = by_name[key]
            wanted[name] = (i, name)

    media.mkdir(parents=True, exist_ok=True)
    jobs, assets = [], []
    with zipfile.ZipFile(colpkg) as z:
        present = set(z.namelist())
        for name, (idx, _) in sorted(wanted.items(), key=lambda kv: kv[1][0]):
            key = str(idx)
            if key not in present:
                continue
            safe = pathlib.Path(name).name
            dst = media / safe
            kind = ASSET_EXT_KIND.get(pathlib.Path(safe).suffix.lower(), "other")
            assets.append({"name": safe, "kind": kind})
            if dst.exists():
                continue  # shared cache hit: no re-decompression
            src_rel = f"_raw/{idx}.zst"
            (bundle / src_rel).write_bytes(z.read(key))
            jobs.append((src_rel, os.path.relpath(dst, bundle).replace(chr(92), "/")))
    zstd_batch(bundle, jobs)
    for a in assets:
        p = media / a["name"]
        a["bytes"] = p.stat().st_size if p.exists() else 0
    return assets


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--collection", required=True, help="already-unpacked collection.anki21b")
    ap.add_argument("--out", required=True, help="bundle output directory")
    ap.add_argument("--notetype", default="JLPT-NEW")
    ap.add_argument("--card-id", type=int, default=None)
    ap.add_argument("--colpkg", default=None, help="optional colpkg to extract media from")
    ap.add_argument("--assets-dir", default=None, help="copy already-unpacked assets instead")
    ap.add_argument("--media-dir", default=None,
                    help="shared output dir for media assets (batch: decompress fonts once)")
    ap.add_argument("--variants", default="light@800x1,dark@800x1")
    args = ap.parse_args()

    from anki.collection import Collection  # noqa: E402  (sys.path set above)

    bundle = pathlib.Path(args.out).resolve()
    bundle.mkdir(parents=True, exist_ok=True)
    media = pathlib.Path(args.media_dir).resolve() if args.media_dir else bundle / "media"
    media.mkdir(parents=True, exist_ok=True)
    media_rel = os.path.relpath(media, bundle).replace(chr(92), "/")

    # Work on a copy: opening a Collection writes WAL/SHM and may upgrade the DB.
    db = bundle / "_collection.anki21b"
    src_db = pathlib.Path(args.collection)
    if not db.exists() or db.stat().st_mtime < src_db.stat().st_mtime:
        shutil.copy2(src_db, db)

    col = Collection(str(db))
    if args.card_id is not None:
        card_id = args.card_id
        notetype = col.db.scalar(
            "select nt.name from cards c join notes n on n.id=c.nid "
            "join notetypes nt on nt.id=n.mid where c.id=?", card_id
        ) or "unknown"
    else:
        row = col.db.first(
            "select c.id, nt.name from cards c join notes n on n.id=c.nid "
            "join notetypes nt on nt.id=n.mid where nt.name=? order by c.id limit 1",
            args.notetype,
        )
        if not row:
            print(f"notetype {args.notetype!r} not found", file=sys.stderr)
            return 1
        card_id, notetype = row

    out = col._backend.render_existing_card(
        card_id=card_id, browser=False, partial_render=False
    )
    question = "\n".join(
        str(v) for n in out.question_nodes for _, v in n.ListFields()
    )
    answer = "\n".join(
        str(v) for n in out.answer_nodes for _, v in n.ListFields()
    )
    css = out.css
    col.close()

    (bundle / "q.html").write_text(question, encoding="utf-8")
    (bundle / "a.html").write_text(answer, encoding="utf-8")
    (bundle / "style.css").write_text(css, encoding="utf-8")

    refs = collect_refs(css, question, answer)
    assets: list[dict] = []
    if args.colpkg:
        names = media_names_from_colpkg(pathlib.Path(args.colpkg), bundle)
        assets = extract_media(pathlib.Path(args.colpkg), bundle, names, refs, media)
        shutil.rmtree(bundle / "_raw", ignore_errors=True)
    elif args.assets_dir:
        for p in sorted(pathlib.Path(args.assets_dir).iterdir()):
            if not p.is_file():
                continue
            name = p.name
            if name.startswith("dec_"):
                name = name[4:]
            shutil.copy2(p, media / name)
            assets.append({
                "name": name,
                "kind": ASSET_EXT_KIND.get(pathlib.Path(name).suffix.lower(), "other"),
                "bytes": p.stat().st_size,
            })

    manifest = {
        "bundle_version": "0.1.0",
        "card_id": str(card_id),
        "notetype": notetype,
        "question": "q.html",
        "answer": "a.html",
        "css": "style.css",
        "media_dir": media_rel,
        "assets": assets,
        "unresolved_refs": sorted(
            r for r in refs if pathlib.Path(r).name not in {a["name"] for a in assets}
        ),
        "variants": [v.strip() for v in args.variants.split(",") if v.strip()],
        "template_sha256": hashlib.sha256((question + answer).encode()).hexdigest(),
        "css_sha256": hashlib.sha256(css.encode()).hexdigest(),
        "collection": str(pathlib.Path(args.collection).resolve()),
    }
    (bundle / "bundle.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    print(json.dumps({
        "bundle": str(bundle),
        "card_id": card_id,
        "notetype": notetype,
        "question_bytes": len(question),
        "answer_bytes": len(answer),
        "css_bytes": len(css),
        "assets": len(assets),
        "unresolved_refs": len(manifest["unresolved_refs"]),
        "variants": manifest["variants"],
    }, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
