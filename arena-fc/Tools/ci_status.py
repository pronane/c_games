#!/usr/bin/env python3
"""CI as the build and test oracle, for agents without Godot or .NET (#382).

Reads GitHub Actions for a commit using only the Python standard library and the
REST API. It lists the workflow runs and jobs, shows failing steps with their
annotations, can wait for everything to finish, prints the per-job results JSON
(the ci-result-* artifacts), and downloads artifacts such as captures.

    python3 Tools/ci_status.py <sha | branch | #PR>          # status of every run
    python3 Tools/ci_status.py my-branch --wait               # block until all runs finish
    python3 Tools/ci_status.py '#469' --results               # the ci-result-* JSON of each job
    python3 Tools/ci_status.py <sha> --download 'arena-fc-rendered-captures' --out caps/
    python3 Tools/ci_status.py <sha> --download 'arena-fc-graphics-*' --out shots/
    python3 Tools/ci_status.py <sha> --json                   # everything as JSON (for scripts)
    python3 Tools/ci_status.py --dispatch arena-fc-quality.yml --ref my-branch \\
        --input match_seed=2031 --input camera=2               # re-run a workflow on demand

Token: GH_TOKEN or GITHUB_TOKEN (read access is enough for status; artifact
downloads and dispatch need a token). The repo defaults to pronane/c_games or
--repo / $GITHUB_REPOSITORY.

Exit code: 0 every job succeeded, 1 a job failed or was cancelled, 2 still running
(no --wait), 3 nothing found for that commit.
"""
from __future__ import annotations

import argparse
import fnmatch
import io
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

API = "https://api.github.com"
FAILED = {"failure", "cancelled", "timed_out", "startup_failure", "action_required"}


class NoRedirect(urllib.request.HTTPRedirectHandler):
    """Artifact downloads redirect to signed blob URLs that must not get our token."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):  # noqa: D401
        return None


class GitHub:
    def __init__(self, repo: str, token: str | None):
        self.repo = repo
        self.token = token
        self._plain = urllib.request.build_opener()
        self._noredir = urllib.request.build_opener(NoRedirect)

    def _req(self, url: str, method: str = "GET", body: dict | None = None, accept: str = "application/vnd.github+json"):
        headers = {"Accept": accept, "User-Agent": "arena-fc-ci-status", "X-GitHub-Api-Version": "2022-11-28"}
        if self.token:
            headers["Authorization"] = "Bearer " + self.token
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json"
        return urllib.request.Request(url if url.startswith("http") else API + url, data=data, headers=headers, method=method)

    def get(self, path: str, **params):
        if params:
            path += ("&" if "?" in path else "?") + urllib.parse.urlencode(params)
        for attempt in range(4):
            try:
                with self._plain.open(self._req(path), timeout=60) as r:
                    return json.load(r)
            except urllib.error.HTTPError as e:
                if e.code in (502, 503, 504) and attempt < 3:
                    time.sleep(2 + 3 * attempt)
                    continue
                raise SystemExit(f"GitHub API {e.code} for {path}: {e.read()[:300].decode(errors='replace')}")
            except urllib.error.URLError as e:
                if attempt < 3:
                    time.sleep(2 + 3 * attempt)
                    continue
                raise SystemExit(f"cannot reach GitHub ({e.reason})")

    def post(self, path: str, body: dict) -> int:
        try:
            with self._plain.open(self._req(path, "POST", body), timeout=60) as r:
                return r.status
        except urllib.error.HTTPError as e:
            raise SystemExit(f"GitHub API {e.code} for {path}: {e.read()[:300].decode(errors='replace')}")

    def download(self, url: str) -> bytes:
        """Follow the artifact redirect by hand, without sending the token to the blob store."""
        try:
            with self._noredir.open(self._req(url, accept="application/vnd.github+json"), timeout=120) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code in (301, 302, 303, 307, 308) and e.headers.get("Location"):
                with urllib.request.urlopen(e.headers["Location"], timeout=300) as r:
                    return r.read()
            if e.code in (401, 403):
                raise SystemExit("artifact download needs a token: set GH_TOKEN (or GITHUB_TOKEN)")
            raise SystemExit(f"download failed: HTTP {e.code}")


def resolve(gh: GitHub, target: str) -> str:
    if re.fullmatch(r"[0-9a-f]{40}", target):
        return target
    m = re.fullmatch(r"(?:#|pr:|pr/)?(\d+)", target)
    if m and not re.fullmatch(r"[0-9a-f]{7,39}", target):
        return gh.get(f"/repos/{gh.repo}/pulls/{m.group(1)}")["head"]["sha"]
    if re.fullmatch(r"[0-9a-f]{7,39}", target):
        return gh.get(f"/repos/{gh.repo}/commits/{target}")["sha"]
    return gh.get(f"/repos/{gh.repo}/branches/{urllib.parse.quote(target, safe='')}")["commit"]["sha"]


def collect(gh: GitHub, sha: str) -> list[dict]:
    runs = gh.get(f"/repos/{gh.repo}/actions/runs", head_sha=sha, per_page=100).get("workflow_runs", [])
    # Keep the newest attempt of each workflow (a re-run replaces the old one).
    newest: dict[str, dict] = {}
    for r in runs:
        key = r["name"]
        if key not in newest or r["created_at"] > newest[key]["created_at"]:
            newest[key] = r
    out = []
    for r in sorted(newest.values(), key=lambda r: r["name"]):
        jobs = gh.get(f"/repos/{gh.repo}/actions/runs/{r['id']}/jobs", per_page=100).get("jobs", [])
        jl = []
        for j in jobs:
            dur = None
            if j.get("started_at") and j.get("completed_at"):
                dur = round(_ts(j["completed_at"]) - _ts(j["started_at"]))
            failed_steps = [s["name"] for s in j.get("steps", []) if s.get("conclusion") == "failure"]
            jl.append({"id": j["id"], "name": j["name"], "status": j["status"], "conclusion": j["conclusion"],
                       "seconds": dur, "failed_steps": failed_steps, "url": j["html_url"]})
        out.append({"workflow": r["name"], "run_id": r["id"], "event": r["event"], "status": r["status"],
                    "conclusion": r["conclusion"], "url": r["html_url"], "jobs": jl})
    return out


def annotations(gh: GitHub, job_id: int, limit: int = 8) -> list[str]:
    try:
        ann = gh.get(f"/repos/{gh.repo}/check-runs/{job_id}/annotations", per_page=50)
    except SystemExit:
        return []
    msgs = []
    noise = ("Node.js 20 is deprecated", "failed with exit code 128")   # runner chatter, not the failure
    ann = sorted(ann, key=lambda a: a.get("annotation_level") != "failure")
    for a in ann:
        if any(n in (a.get("message") or "") for n in noise):
            continue
        if a.get("annotation_level") in ("failure", "warning"):
            where = f"{a.get('path')}:{a.get('start_line')}" if a.get("path") and a.get("path") != ".github" else ""
            title = (a.get("title") or "").strip()
            msg = " ".join((a.get("message") or "").split())
            msgs.append(f"[{a['annotation_level']}] {title + ': ' if title else ''}{msg[:300]}{'  (' + where + ')' if where else ''}")
    return msgs[:limit]


def _ts(s: str) -> float:
    return time.mktime(time.strptime(s, "%Y-%m-%dT%H:%M:%SZ"))


def artifacts(gh: GitHub, runs: list[dict]) -> list[dict]:
    arts = []
    for r in runs:
        for a in gh.get(f"/repos/{gh.repo}/actions/runs/{r['run_id']}/artifacts", per_page=100).get("artifacts", []):
            if not a.get("expired"):
                arts.append({"id": a["id"], "name": a["name"], "bytes": a["size_in_bytes"], "workflow": r["workflow"],
                             "url": a["archive_download_url"]})
    return arts


def save_artifact(gh: GitHub, art: dict, out: str) -> list[str]:
    data = gh.download(art["url"])
    os.makedirs(out, exist_ok=True)
    if data[:2] == b"PK":
        dest = os.path.join(out, art["name"])
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            z.extractall(dest)
            return [os.path.join(dest, n) for n in z.namelist() if not n.endswith("/")]
    # An unarchived (single-file) artifact comes back as the file itself.
    dest = os.path.join(out, art["name"])
    with open(dest, "wb") as f:
        f.write(data)
    return [dest]


def results(gh: GitHub, arts: list[dict]) -> list[dict]:
    rows = []
    for a in arts:
        if not a["name"].startswith("ci-result-"):
            continue
        data = gh.download(a["url"])
        try:
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                for n in z.namelist():
                    if n.endswith(".json"):
                        rows.append(json.loads(z.read(n)))
        except zipfile.BadZipFile:
            rows.append(json.loads(data))
    return sorted(rows, key=lambda r: (r.get("workflow", ""), r.get("check", "")))


def summary(runs: list[dict]) -> int:
    jobs = [j for r in runs for j in r["jobs"]]
    if not runs:
        return 3
    if any(r["status"] != "completed" for r in runs) or any(j["status"] != "completed" for j in jobs):
        return 2
    return 1 if any(j["conclusion"] in FAILED for j in jobs) or any(r["conclusion"] in FAILED for r in runs) else 0


def print_runs(gh: GitHub, sha: str, runs: list[dict]) -> None:
    print(f"{gh.repo} @ {sha[:12]}")
    if not runs:
        print("  no workflow runs for this commit (yet)")
    for r in runs:
        state = r["conclusion"] or r["status"]
        print(f"\n{r['workflow']}  [{state}]  {r['url']}")
        for j in r["jobs"]:
            mark = {"success": "ok  ", "skipped": "skip"}.get(j["conclusion"] or "", "FAIL" if j["conclusion"] in FAILED else "... ")
            secs = f"{j['seconds'] // 60}m{j['seconds'] % 60:02d}s" if j["seconds"] is not None else ""
            print(f"  {mark} {j['name']:<58} {secs:>7}")
            if j["conclusion"] in FAILED:
                for s in j["failed_steps"]:
                    print(f"         failed step: {s}")
                for msg in annotations(gh, j["id"]):
                    print(f"         {msg}")
                print(f"         log: {j['url']}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("target", nargs="?", help="commit SHA, branch name, or #PR")
    ap.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", "pronane/c_games"))
    ap.add_argument("--wait", action="store_true", help="poll until every run has finished")
    ap.add_argument("--timeout", type=int, default=90, help="minutes to wait at most (default 90)")
    ap.add_argument("--results", action="store_true", help="print the ci-result-* JSON of every job")
    ap.add_argument("--artifacts", action="store_true", help="list the artifacts")
    ap.add_argument("--download", action="append", default=[], metavar="GLOB", help="download artifacts whose name matches")
    ap.add_argument("--out", default="ci-artifacts", help="download directory (default ci-artifacts/)")
    ap.add_argument("--json", action="store_true", help="print everything as one JSON document")
    ap.add_argument("--dispatch", metavar="WORKFLOW_FILE", help="trigger workflow_dispatch for a workflow file")
    ap.add_argument("--ref", help="branch for --dispatch")
    ap.add_argument("--input", action="append", default=[], metavar="KEY=VALUE", help="workflow_dispatch input")
    a = ap.parse_args(argv)
    gh = GitHub(a.repo, os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN"))

    if a.dispatch:
        if not a.ref:
            ap.error("--dispatch needs --ref BRANCH")
        inputs = dict(kv.split("=", 1) for kv in a.input)
        code = gh.post(f"/repos/{gh.repo}/actions/workflows/{a.dispatch}/dispatches", {"ref": a.ref, "inputs": inputs})
        print(f"dispatched {a.dispatch} on {a.ref} (HTTP {code}); follow it with: ci_status.py {a.ref} --wait")
        return 0
    if not a.target:
        ap.error("give a commit SHA, branch or #PR")

    sha = resolve(gh, a.target)
    deadline = time.time() + a.timeout * 60
    runs = collect(gh, sha)
    while a.wait and summary(runs) in (2, 3) and time.time() < deadline:
        done = sum(1 for r in runs for j in r["jobs"] if j["status"] == "completed")
        total = sum(len(r["jobs"]) for r in runs)
        print(f"waiting: {done}/{total} jobs finished across {len(runs)} runs ...", file=sys.stderr, flush=True)
        time.sleep(30)
        runs = collect(gh, sha)
    code = summary(runs)

    need_arts = a.results or a.artifacts or a.download or a.json
    arts = artifacts(gh, runs) if need_arts else []
    res = results(gh, arts) if (a.results or a.json) else []
    if a.json:
        print(json.dumps({"repo": gh.repo, "sha": sha, "exit": code, "runs": runs,
                          "artifacts": [{k: v for k, v in x.items() if k != "url"} for x in arts], "results": res}, indent=1))
    else:
        print_runs(gh, sha, runs)
        if a.artifacts:
            print("\nartifacts:")
            for x in arts:
                print(f"  {x['name']:<60} {x['bytes'] / 1e6:8.2f} MB  ({x['workflow']})")
        if a.results:
            print("\nresults (ci-result-*):")
            if not res:
                print("  none uploaded for this commit")
            for r in res:
                m = r.get("metrics") or {}
                ms = ", ".join(f"{k}={v}" for k, v in list(m.items())[:6] if not isinstance(v, (dict, list)))
                print(f"  {'PASS' if r.get('pass') else 'FAIL'} {r.get('workflow', '')} / {r.get('check', '')}  {ms}")
    for pattern in a.download:
        hits = [x for x in arts if fnmatch.fnmatch(x["name"], pattern)]
        if not hits:
            print(f"no artifact matches {pattern!r}", file=sys.stderr)
            code = max(code, 1)
        for x in hits:
            files = save_artifact(gh, x, a.out)
            print(f"downloaded {x['name']} -> {len(files)} file(s) in {a.out}/", file=sys.stderr)
    if code == 2:
        print("\nstill running: add --wait to block until it finishes", file=sys.stderr)
    return code


if __name__ == "__main__":
    sys.exit(main())
