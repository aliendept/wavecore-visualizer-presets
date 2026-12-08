#!/usr/bin/env python3
"""Render and catalog the pinned Cream of the Crop pack."""
import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass
import fcntl
from hashlib import sha1
import json
import os
from pathlib import Path
from random import Random
import re
import subprocess
from time import monotonic
import unicodedata

ROOT = Path(__file__).resolve().parents[2]
VENDOR = ROOT / "vendor"
PACK = VENDOR / "pack"
PREVIEWS = ROOT / "previews"
WORKER = VENDOR / "build-renderer/preview-renderer"
PROJECTM_TAG = "v4.1.8"
PACK_TOTAL = 9795
TIMEOUT = 20
SOLO_TIMEOUT = 90
RULES_VERSION = 2
RECHECK_REASONS = {"black", "white", "uniform", "timeout"}
REASONS = {10: "load_failed", 11: "black", 12: "white", 13: "uniform"}
CATEGORIES = {
    "! Transition", "Dancer", "Drawing", "Fractal", "Geometric", "Hypnotic",
    "Particles", "Reaction", "Sparkle", "Supernova", "Waveform",
}
TEXTURE_SUFFIXES = {".bmp", ".dds", ".gif", ".jpg", ".jpeg", ".png", ".tga", ".tif", ".tiff"}


@dataclass(frozen=True)
class Preset:
    id: str
    relpath: str
    source: Path

    @property
    def output(self):
        return PREVIEWS / f"{self.id}.webp"


def inventory(use_tree):
    tree = VENDOR / "verified-preset-tree.json"
    paths = (
        [PACK / entry["path"] for entry in json.loads(tree.read_text())]
        if use_tree and tree.exists()
        else [path for path in PACK.rglob("*") if path.is_file()]
    )
    presets = []
    for source in paths:
        if source.suffix.lower() == ".milk":
            relpath = unicodedata.normalize("NFC", source.relative_to(PACK).as_posix())
            preset_id = sha1(relpath.encode("utf-8")).hexdigest()[:16]
            presets.append(Preset(preset_id, relpath, source))
    categories = {preset.relpath.split("/")[0] for preset in presets}
    if len(presets) != PACK_TOTAL or categories != CATEGORIES:
        raise RuntimeError(f"Expected {PACK_TOTAL:,} presets in 11 categories, found {len(presets):,} in {sorted(categories)}")
    if len({preset.id for preset in presets}) != len(presets):
        raise RuntimeError("The normalized pack contains a duplicate preset ID")
    return sorted(presets, key=lambda preset: preset.relpath)


def pilot_sample(presets):
    groups = defaultdict(list)
    for preset in presets:
        groups[preset.relpath.split("/")[0]].append(preset)
    rng = Random(418)
    selected = []
    for index, category in enumerate(sorted(groups)):
        selected.extend(rng.sample(groups[category], 3 if index < 8 else 2))
    return selected


def existing_cards(presets, mode="--check"):
    paths = [str(preset.output) for preset in presets if preset.output.is_file()]
    if not paths:
        return set()
    result = subprocess.run(
        [WORKER, mode], input="\n".join(paths) + "\n",
        text=True, stdout=subprocess.PIPE, check=True,
    )
    return set(result.stdout.splitlines())


def diagnostic_lines(output):
    return list(dict.fromkeys((output or b"").decode("utf-8", errors="replace").strip().splitlines()))


def render(preset, texture_paths, timeout, lock_fd):
    preset.output.unlink(missing_ok=True)
    temp = preset.output.with_suffix(".webp.part")
    keep_temp = False
    try:
        result = subprocess.run(
            [WORKER, preset.source, temp, *texture_paths],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout,
            pass_fds=(lock_fd,),
        )
        warnings = diagnostic_lines(result.stdout)
        if result.returncode == 0:
            keep_temp = True
            return None, warnings
        if result.returncode in REASONS:
            return REASONS[result.returncode], warnings
        if result.returncode < 0:
            return "crash", [*warnings, f"signal {-result.returncode}"]
        raise RuntimeError(f"{preset.relpath}: renderer exited {result.returncode}: {warnings}")
    except subprocess.TimeoutExpired as error:
        return "timeout", diagnostic_lines(error.output)
    finally:
        if not keep_temp:
            temp.unlink(missing_ok=True)


def read_journal(log):
    legacy, current = {}, {}
    recheck = set()
    log.seek(0)
    while True:
        offset = log.tell()
        line = log.readline()
        if not line:
            break
        if not line.endswith("\n"):
            # An interrupted append can leave a partial final record.
            log.seek(offset)
            log.truncate()
            break
        row = json.loads(line)
        if row.get("rules") == RULES_VERSION:
            current[row["id"]] = row
        elif "rules" not in row:
            legacy[row["id"]] = row
            if row["reason"] in RECHECK_REASONS:
                recheck.add(row["id"])
    return legacy, current, recheck


def warnings_field(row):
    return {"warnings": row["warnings"]} if row and row.get("warnings") else {}


def save(path, payload):
    temporary = path.with_suffix(".json.part")
    temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    temporary.replace(path)


def main(pilot, workers, lock_fd):
    start = monotonic()
    pack_commit = (VENDOR / "pack.commit").read_text().strip()
    if not re.fullmatch(r"[0-9a-f]{40}", pack_commit):
        raise RuntimeError("Invalid pack commit in vendor/pack.commit")
    presets = inventory(pilot)
    if pilot:
        presets = pilot_sample(presets)
    missing = [preset.relpath for preset in presets if not preset.source.is_file()]
    if missing:
        raise RuntimeError(f"{len(missing)} sampled source files are still missing")
    texture_paths = sorted({
        path.parent
        for texture_root in (PACK, VENDOR / "textures")
        for path in texture_root.rglob("*")
        if path.is_file() and path.suffix.lower() in TEXTURE_SUFFIXES
    })
    if not texture_paths:
        raise RuntimeError("MilkDrop texture pack is missing")

    good, excluded, timed_out = {}, {}, []
    prefix = "pilot-render" if pilot else "render"
    log_path = VENDOR / f"{prefix}-{pack_commit}.jsonl"
    with log_path.open("a+", encoding="utf-8", errors="surrogateescape", buffering=1) as log:
        legacy, current, recheck = read_journal(log)
        new_cards = [preset for preset in presets if current.get(preset.id, {}).get("status") == "rendered"]
        new_ids = {preset.id for preset in new_cards}
        known_good = existing_cards(preset for preset in presets if preset.id not in new_ids)
        known_good.update(existing_cards(new_cards, "--check-visible"))
        queue = []
        for preset in presets:
            row = current.get(preset.id)
            old = legacy.get(preset.id)
            if str(preset.output) in known_good:
                good[preset.id] = row
            elif row and row["status"] == "retry":
                timed_out.append(preset)
            elif row and row["status"] == "excluded":
                excluded[preset.id] = row
            elif old and preset.id not in recheck:
                excluded[preset.id] = old
            else:
                queue.append(preset)

        def record(preset, reason, warnings, solo):
            previous = current.get(preset.id, {})
            row = {
                "rules": RULES_VERSION, "id": preset.id, "relpath": preset.relpath,
                "warnings": list(dict.fromkeys([*previous.get("warnings", []), *warnings])),
            }
            if reason:
                row["reason"] = reason
                row["status"] = "retry" if reason == "timeout" and not solo else "excluded"
            else:
                row["status"] = "rendered"
            log.write(json.dumps(row, ensure_ascii=False) + "\n")
            current[preset.id] = row
            if row["status"] == "retry":
                timed_out.append(preset)
            elif reason:
                excluded[preset.id] = row
            else:
                preset.output.with_suffix(".webp.part").replace(preset.output)
                good[preset.id] = row

        def progress():
            done = len(good) + len(excluded) + len(timed_out)
            print(f"{done:,}/{len(presets):,}  {len(good):,} rendered  "
                  f"{len(excluded):,} excluded  {len(timed_out):,} awaiting retry", flush=True)

        print(f"{len(presets):,} presets, {len(good):,} resumed cards, {len(excluded):,} resumed exclusions, "
              f"{len(timed_out):,} queued serial retries, {workers} workers", flush=True)
        queue.sort(key=lambda preset: preset.id not in recheck)
        with ThreadPoolExecutor(max_workers=workers) as pool:
            pending = {pool.submit(render, preset, texture_paths, TIMEOUT, lock_fd): preset for preset in queue}
            try:
                for index, future in enumerate(as_completed(pending), start=1):
                    reason, warnings = future.result()
                    record(pending[future], reason, warnings, solo=False)
                    if pilot or index % 100 == 0 or index == len(pending):
                        progress()
            finally:
                for future in pending:
                    future.cancel()

        if timed_out:
            print(f"Retrying {len(timed_out):,} timeouts individually with a {SOLO_TIMEOUT}s limit", flush=True)
        for index, preset in enumerate(timed_out, start=1):
            reason, warnings = render(preset, texture_paths, SOLO_TIMEOUT, lock_fd)
            record(preset, reason, warnings, solo=True)
            if pilot or index % 25 == 0 or index == len(timed_out):
                print(f"Retried {index:,}/{len(timed_out):,}  {len(good):,} rendered  "
                      f"{len(excluded):,} excluded", flush=True)

    if set(good) & set(excluded) or set(good) | set(excluded) != {preset.id for preset in presets}:
        raise RuntimeError("Each preset must be rendered or excluded exactly once")

    presets.sort(key=lambda preset: preset.relpath)
    result = {
        "projectmTag": PROJECTM_TAG, "packCommit": pack_commit,
        "width": 600, "height": 750, "format": "webp",
        "presets": [
            {
                "id": preset.id, "relpath": preset.relpath, "category": preset.relpath.split("/")[0],
                "file": f"previews/{preset.output.name}", "bytes": preset.output.stat().st_size,
                **warnings_field(good[preset.id]),
            }
            for preset in presets if preset.id in good
        ],
    }
    excluded_rows = [
        {
            "id": preset.id, "relpath": preset.relpath, "reason": excluded[preset.id]["reason"],
            **warnings_field(excluded[preset.id]),
        }
        for preset in presets if preset.id in excluded
    ]
    if pilot:
        save(VENDOR / "pilot-index.json", result)
        save(VENDOR / "pilot-excluded.json", excluded_rows)
    else:
        save(PREVIEWS / "index.json", result)
        save(PREVIEWS / "excluded.json", excluded_rows)
    total_bytes = sum(row["bytes"] for row in result["presets"])
    print(json.dumps({
        "rendered": len(good), "excluded": Counter(row["reason"] for row in excluded_rows),
        "webpBytes": total_bytes, "meanWebPBytes": round(total_bytes / max(1, len(good))),
        "elapsedSeconds": round(monotonic() - start, 1),
        "excludedExamples": [row["relpath"] for row in excluded_rows[:10]],
    }, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pilot", action="store_true", help="Render 30 sampled presets across all 11 categories")
    parser.add_argument("--workers", type=int, default=max(1, ((os.cpu_count() or 1) - 2) // 2))
    args = parser.parse_args()
    if args.workers < 1:
        parser.error("--workers must be at least 1")
    PREVIEWS.mkdir(exist_ok=True)
    with (VENDOR / "render.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        main(args.pilot, args.workers, lock.fileno())
