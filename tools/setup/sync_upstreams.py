#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Track and inspect upstream repositories and NVN-HLE releases for this personal fork.

Usage:
    python tools/setup/sync_upstreams.py [--init-remotes] [--fetch] [--status]
    python tools/setup/sync_upstreams.py --mark <remote-name> [<sha>]
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONFIG_PATH = ROOT / "config" / "upstreams.json"


def load_config(path: Path = CONFIG_PATH) -> dict:
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data.get("upstreams"), list) or not data["upstreams"]:
        raise ValueError("config/upstreams.json must define a non-empty 'upstreams' list")
    for entry in data["upstreams"]:
        for req in ("name", "repo", "url", "branch", "synced_commit"):
            if not isinstance(entry.get(req), str) or not entry[req].strip():
                raise ValueError(f"upstream entry missing non-empty '{req}': {entry!r}")
    return data


def save_config(data: dict, path: Path = CONFIG_PATH) -> None:
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")


def run_git(args: list[str], cwd: Path = ROOT, check: bool = True) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["git", *args],
        cwd=str(cwd),
        text=True,
        encoding="utf-8",
        errors="replace",
        capture_output=True,
        check=check,
    )


def ensure_remotes(data: dict, cwd: Path = ROOT) -> None:
    existing = set(run_git(["remote"], cwd=cwd).stdout.splitlines())
    for u in data["upstreams"]:
        name = u["name"]
        url = u["url"]
        if name in existing:
            cur_url = run_git(["remote", "get-url", name], cwd=cwd, check=False).stdout.strip()
            if cur_url != url:
                run_git(["remote", "set-url", name, url], cwd=cwd)
        else:
            run_git(["remote", "add", name, url], cwd=cwd)
        if u.get("no_tags"):
            run_git(["config", f"remote.{name}.tagOpt", "--no-tags"], cwd=cwd)


def fetch_remotes(data: dict, cwd: Path = ROOT) -> list[str]:
    errors: list[str] = []
    for u in data["upstreams"]:
        name = u["name"]
        branch = u["branch"]
        res = run_git(["fetch", name, branch], cwd=cwd, check=False)
        if res.returncode != 0:
            errors.append(f"{name}: {res.stderr.strip() or res.stdout.strip()}")
    return errors


def resolve_commit(ref: str, cwd: Path = ROOT) -> str | None:
    res = run_git(["rev-parse", "--verify", f"{ref}^{{commit}}"], cwd=cwd, check=False)
    return res.stdout.strip() if res.returncode == 0 else None


def list_new_commits(base_sha: str, head_ref: str, paths: list[str] | None = None,
                     cwd: Path = ROOT, limit: int = 25) -> tuple[int, list[str]]:
    if not resolve_commit(base_sha, cwd=cwd):
        return (-1, [])
    if not resolve_commit(head_ref, cwd=cwd):
        return (-1, [])
    base_args = ["rev-list", "--count", f"{base_sha}..{head_ref}"]
    log_args = ["log", "--oneline", "-n", str(limit), f"{base_sha}..{head_ref}"]
    if paths:
        base_args += ["--", *paths]
        log_args += ["--", *paths]
    count_res = run_git(base_args, cwd=cwd, check=False)
    if count_res.returncode != 0:
        return (-1, [])
    total = int(count_res.stdout.strip() or "0")
    lines = [l for l in run_git(log_args, cwd=cwd, check=False).stdout.splitlines() if l.strip()]
    return (total, lines)


def fetch_latest_nvnhle_release(repo: str, timeout: int = 10) -> dict | None:
    url = f"https://api.github.com/repos/{repo}/releases?per_page=15"
    headers = {"User-Agent": "xcde-ns2-recomp-sync", "Accept": "application/vnd.github+json"}
    token = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN")
    if token:
        headers["Authorization"] = f"Bearer {token}"
    req = urllib.request.Request(url, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            releases = json.loads(resp.read().decode("utf-8", errors="replace"))
    except (OSError, urllib.error.URLError, json.JSONDecodeError):
        return None
    for rel in releases:
        tag = rel.get("tag_name") or ""
        if tag.startswith("nvnhle-"):
            return {
                "tag": tag,
                "name": rel.get("name") or tag,
                "published_at": rel.get("published_at") or "",
                "url": rel.get("html_url") or "",
            }
    return None


def format_status_markdown(data: dict, cwd: Path = ROOT, check_releases: bool = True) -> str:
    lines = ["# Upstream Sync Status", ""]
    lines.append(f"Fork: `{data.get('fork', '')}`")
    nv = data.get("nvnhle", {})
    if nv:
        lines.append(f"Pinned NVN-HLE: `{nv.get('version', '?')}` (`{nv.get('release_repo', '')}` tag `{nv.get('tag', '')}`)")
        if check_releases and nv.get("release_repo"):
            latest = fetch_latest_nvnhle_release(nv["release_repo"])
            if latest:
                same = latest["tag"] == nv.get("tag")
                lines.append(
                    f"Latest NVN-HLE release on `{nv['release_repo']}`: `{latest['tag']}` "
                    f"({'up to date' if same else 'UPDATE AVAILABLE: ' + latest['url']})"
                )
    lines.append("")
    for u in data["upstreams"]:
        name = u["name"]
        ref = f"{name}/{u['branch']}"
        head = resolve_commit(ref, cwd=cwd)
        synced = u["synced_commit"]
        paths = u.get("paths") or []
        lines.append(f"## {name} (`{u['repo']}` @ `{u['branch']}`)")
        lines.append(f"- Role: {u.get('role', '')}")
        lines.append(f"- Synced baseline: `{synced[:12]}`")
        lines.append(f"- Remote HEAD: `{head[:12] if head else 'unfetched'}`")
        if not head:
            lines.append("- Status: remote branch not fetched locally")
            lines.append("")
            continue
        total, commits = list_new_commits(synced, ref, paths=paths, cwd=cwd)
        if total < 0:
            lines.append(f"- Status: baseline commit `{synced[:12]}` not found in local git history")
        elif total == 0:
            lines.append("- Status: **up to date** (0 new commits)")
        else:
            scope = f" touching `{', '.join(paths)}`" if paths else ""
            lines.append(f"- Status: **{total} new commit(s)**{scope}")
            for c in commits:
                lines.append(f"  - `{c}`")
            if total > len(commits):
                lines.append(f"  - ... and {total - len(commits)} more")
        lines.append("")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Inspect and track upstream commits for this fork.")
    ap.add_argument("--init-remotes", action="store_true", help="Configure git remotes from config/upstreams.json")
    ap.add_argument("--fetch", action="store_true", help="Fetch all configured upstream remotes")
    ap.add_argument("--no-fetch", action="store_true", help="Skip fetching during --status")
    ap.add_argument("--status", action="store_true", help="Print upstream commit delta summary (default action)")
    ap.add_argument("--no-release-check", action="store_true", help="Skip GitHub API check for NVN-HLE releases")
    ap.add_argument("--mark", metavar="NAME", help="Update synced_commit for upstream NAME in config/upstreams.json")
    ap.add_argument("sha", nargs="?", default="", help="Optional commit SHA for --mark (defaults to remote HEAD)")
    args = ap.parse_args(argv)

    data = load_config()
    if args.init_remotes:
        ensure_remotes(data)
        print("Configured upstream remotes.")

    if args.mark:
        entry = next((u for u in data["upstreams"] if u["name"] == args.mark), None)
        if not entry:
            print(f"error: unknown upstream '{args.mark}'", file=sys.stderr)
            return 2
        target_ref = args.sha or f"{entry['name']}/{entry['branch']}"
        sha = resolve_commit(target_ref)
        if not sha:
            print(f"error: cannot resolve '{target_ref}' to a commit", file=sys.stderr)
            return 2
        entry["synced_commit"] = sha
        save_config(data)
        print(f"Marked {entry['name']} synced_commit = {sha}")
        return 0

    do_status = args.status or (not args.init_remotes and not args.fetch)
    if args.fetch or (do_status and not args.no_fetch):
        errs = fetch_remotes(data)
        for e in errs:
            print(f"warning: fetch failed: {e}", file=sys.stderr)

    if do_status:
        print(format_status_markdown(data, check_releases=not args.no_release_check))
    return 0


if __name__ == "__main__":
    sys.exit(main())
