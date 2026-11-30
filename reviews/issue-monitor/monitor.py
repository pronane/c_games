"""Read-only daily GitHub issue census. Python standard library + authenticated gh CLI."""
import argparse
import csv
import json
import re
import subprocess
from collections import Counter, defaultdict
from datetime import datetime, timezone
from pathlib import Path

SEED_REPO = "pronane/c_games"
SEED = Path(__file__).resolve().parents[1] / "2026-11-29/issue-inventory-2021.csv"
SEED_TIME = "2026-11-29T20:21:56Z"
PROJECTS = {
    "proj:arena-fc": "Arena FC", "proj:shared-engine": "Shared Sports Engine",
    "proj:sprite-forge": "Sprite Forge", "proj:aussie-rules": "Aussie Rules 3D",
}
INVENTORY = "number project area kind parent_for_report state state_reason project_labels title url".split()
METRICS = "issues open_issues epics done left duplicates other_closed".split()
HISTORY = ["captured_at", "scope", "project", "area", *METRICS]
CHANGES = "number change before after project area title url".split()

ISSUES = """query($owner:String!, $name:String!, $endCursor:String) {
  repository(owner:$owner, name:$name) {
    defaultBranchRef { name target { oid } }
    issues(first:100, after:$endCursor, orderBy:{field:CREATED_AT,direction:ASC}) {
      totalCount pageInfo { hasNextPage endCursor }
      nodes { number title url state stateReason labels(first:100) { nodes { name } }
              parent { number repository { nameWithOwner } } }
    }
  }
}"""
PRS = """query($owner:String!, $name:String!, $branch:String!, $endCursor:String) {
  repository(owner:$owner, name:$name) {
    pullRequests(baseRefName:$branch, states:[OPEN,MERGED], first:100, after:$endCursor,
                 orderBy:{field:CREATED_AT,direction:ASC}) {
      pageInfo { hasNextPage endCursor } nodes { number title url state mergedAt isDraft }
    }
  }
}"""


def pages(repo, query, **variables):
    owner, name = repo.split("/")
    cmd = ["gh", "api", "graphql", "--paginate", "-f", "query=" + query]
    for key, val in dict(owner=owner, name=name, **variables).items():
        cmd += ["-f", f"{key}={val}"]
    data = subprocess.check_output(cmd + ["--jq", ".data.repository | @json"], text=True)
    return [json.loads(line) for line in data.splitlines()]


def read_csv(path):
    with path.open(newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


def csv_cell(value):
    # Contributor-supplied text must not become a spreadsheet formula.
    return "'" + str(value) if str(value).lstrip().startswith(("=", "+", "-", "@")) else value


def write_csv(path, fields, rows):
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        for row in rows:
            writer.writerow({k: csv_cell(v) for k, v in row.items()})


def classify(nodes, seed, repo):
    """The reviewed census supplies manual area assignments; live native parents take precedence."""
    by_id = {str(n["number"]): n for n in nodes}
    reviewed = {r["number"]: r for r in seed}
    areas = defaultdict(set)
    for r in seed:
        # Only infer a phase where it identifies a single reviewed area (e.g. Arena FC M3).
        match = re.match(r"^(M\d+):", r["area"])
        if r["kind"] == "task" and match:
            areas[r["project"], match[1]].add((r["area"], r["parent_for_report"]))
    result = {}

    def visit(key, ancestors):
        if key in result:
            return result[key]
        if key in ancestors:
            raise ValueError(f"Cyclic GitHub issue hierarchy at #{key}")
        n = by_id[key]
        labels = {l["name"] for l in n["labels"]["nodes"]}
        tags = sorted(l for l in labels if l.startswith("proj:"))
        native = n["parent"]
        parent = None
        if native and native["repository"]["nameWithOwner"].lower() == repo.lower():
            pid = str(native["number"])
            if pid in by_id:
                parent = visit(pid, ancestors | {key})
        old = reviewed.get(key, {})
        tag = "proj:shared-engine" if "proj:shared-engine" in tags else next(iter(tags), None)
        if tag:
            project = PROJECTS.get(tag, tag)
        elif n["title"].lower().startswith("gaelic:"):
            project = "Gaelic Football 3D"
        else:
            project = parent["project"] if parent else "Unclassified"
        kind = "task"
        if "epic" in labels:
            kind = "programme" if old.get("kind") == "programme" or "programme:" in n["title"].lower() else "epic"
        parent_id = parent["number"] if parent else ""
        if kind == "programme":
            area = "Programme overview"
        elif kind == "task" and parent and parent["kind"] == "epic" and parent["project"] == project:
            area = parent["area"]
        elif old.get("project") == project and old["kind"] == kind:
            area, parent_id = old["area"], parent_id or old["parent_for_report"]
        elif kind == "epic":
            area = csv_cell(n["title"])
        else:
            phase = re.match(r"^(M\d+):", n["title"])
            choices = areas[project, phase[1]] if phase else set()
            area = "Untriaged"
            if len(choices) == 1:
                area, inferred = next(iter(choices))
                parent_id = parent_id or inferred
        row = dict(number=key, project=project, area=area, kind=kind, parent_for_report=parent_id,
                   state=n["state"].lower(), state_reason=(n["stateReason"] or "").lower(),
                   project_labels="; ".join(tags), title=n["title"], url=n["url"])
        result[key] = row
        return row

    return [visit(key, set()) for key in sorted(by_id, key=int)]


def status(row):
    if row["kind"] != "task":
        return row["state"] + " " + row["kind"]
    return "open" if row["state"] == "open" else (row["state_reason"] or "closed (unspecified)")


def counts(rows):
    states = Counter(status(r) for r in rows if r["kind"] == "task")
    return dict(issues=len(rows), open_issues=sum(r["state"] == "open" for r in rows),
                epics=len(rows) - states.total(), done=states["completed"], left=states["open"],
                duplicates=states["duplicate"], other_closed=states.total()-states["open"]-states["completed"]-states["duplicate"])


def samples(rows, when):
    groups = {("repository", "", ""): rows}
    for r in rows:
        groups.setdefault(("project", r["project"], ""), []).append(r)
        if r["kind"] == "task":
            groups.setdefault(("area", r["project"], r["area"]), []).append(r)
    return [dict(captured_at=when, scope=s, project=p, area=a, **counts(group))
            for (s, p, a), group in sorted(groups.items())]


def daily_history(history, rows, when):
    # A manual rerun and the scheduled run on the same UTC day contribute only one sample.
    return [r for r in history if r["captured_at"][:10] != when[:10]] + samples(rows, when)


def changes(previous, current):
    old = {r["number"]: r for r in previous}
    new = {r["number"]: r for r in current}
    for n in sorted(old.keys() | new.keys(), key=int):
        a, b = old.get(n), new.get(n)
        if not a:
            change = "New"
        elif not b:
            change = "No longer listed"
        elif status(a) != status(b):
            change = "Reopened" if a["state"] == "closed" and b["state"] == "open" else "Status changed"
        elif any(a[k] != b[k] for k in ("project", "area", "parent_for_report")):
            change = "Reclassified"
        else:
            continue
        r = b or a
        def description(item):
            if not item:
                return "—"
            if change == "Reclassified":
                parent = item['parent_for_report'] or 'none'
                return f"{item['project']} / {item['area']} (parent {parent})"
            return status(item)
        yield {**{k: r[k] for k in ("number", "project", "area", "title", "url")},
               "change": change, "before": description(a), "after": description(b)}


def md(text):
    # Treat issue titles and project labels as text, not Markdown/HTML in the run summary.
    return re.sub(r"([\\`*_\[\]|])", r"\\\1", " ".join(str(text).split()).replace("<", "&lt;"))


def report(repo, branch, sha, now, since, note, previous, current, history, delta, prs):
    before, after = counts(previous), counts(current)
    def completion(c):
        denom = c['done'] + c['left']
        return f"{100*c['done']/denom:.1f}%" if denom else '—'
    lines = [f"# Daily issue progress · {now[:10]}", "", f"{now} · [{md(repo)} @ {sha[:7]}](https://github.com/{repo}/commit/{sha})",
             "", f"**{after['done']} completed · {after['left']} open tasks · {completion(after)} complete.** "
             f"{after['issues']} issues in all ({after['open_issues']} open, {after['issues']-after['open_issues']} closed).",
             f"Since {since}: completed **{after['done']-before['done']:+d}**, open tasks **{after['left']-before['left']:+d}**. {note}",
             "", "## By project", "", "| Project | Issues | Epics | Done | Open tasks | Δ open tasks | Duplicates | Other closed tasks | Done % |",
             "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
    old_open = Counter(r['project'] for r in previous if status(r) == 'open')
    for c in samples(current, now):
        if c['scope'] == 'project':
            lines.append(f"| {md(c['project'])} | {c['issues']} | {c['epics']} | {c['done']} | {c['left']} | "
                         f"{c['left']-old_open[c['project']]:+d} | {c['duplicates']} | {c['other_closed']} | {completion(c)} |")
    lines += ["", "## Recent daily history", "", "| UTC day | Issues | Done tasks | Open tasks |", "|---|---:|---:|---:|"]
    for c in [r for r in history if r['scope'] == 'repository'][-14:]:
        lines.append(f"| {c['captured_at'][:10]} | {c['issues']} | {c['done']} | {c['left']} |")
    lines += ["", f"## Issue changes since the comparison ({len(delta)})", ""]
    for r in delta[:50]:
        lines.append(f"- [#{r['number']}]({r['url']}) {md(r['title'])} — {md(r['change'])}: {md(r['before'])} → {md(r['after'])} ({md(r['project'])}).")
    if not delta:
        lines.append("No issue additions, removals, state changes or workstream moves.")
    if len(delta) > 50:
        lines.append("Full list in `changes.csv`.")
    merged = sorted((r for r in prs if r['mergedAt'] and since < r['mergedAt'] <= now), key=lambda r:r['mergedAt'])
    opened = [r for r in prs if r['state'] == 'OPEN']
    for title, group in ((f"Merged to {md(branch)} since comparison", merged), ("Open PRs targeting the default branch", opened)):
        lines += ["", f"### {title} ({len(group)})", ""]
        for pr in group[:30]:
            lines.append(f"- [#{pr['number']}]({pr['url']}) {md(pr['title'])}" + (" (draft)" if pr['isDraft'] else ""))
        if not group:
            lines.append("None.")
        if len(group) > 30:
            lines.append("Showing the first 30.")
    lines += ["", "## By work area", "", "| Project | Area | Done | Open tasks |", "|---|---|---:|---:|"]
    for c in samples(current, now):
        if c['scope'] == 'area':
            lines.append(f"| {md(c['project'])} | {md(c['area'])} | {c['done']} | {c['left']} |")
    lines += ["", "Done = a task closed as completed. Epics, duplicates and other closures are excluded from done ÷ (done + open tasks). "
              "Merged PRs are evidence of activity, not automatic issue closures. Download the artifact for the full inventory, changes and daily history."]
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', default=SEED_REPO)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--previous', type=Path, help='Directory of the previous successful report artifact')
    args = parser.parse_args()
    repo = args.repo
    now = datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    seed = read_csv(SEED) if repo.lower() == SEED_REPO else []
    if args.previous:
        meta = json.loads((args.previous/'snapshot.json').read_text())
        if meta['repo'] != repo or meta['captured_at'] > now:
            raise ValueError('Predecessor belongs to another repo or is newer than this capture')
        previous = read_csv(args.previous/'issue-inventory.csv')
        history = read_csv(args.previous/'history.csv')
        since = meta['captured_at']
        note = "Compared with the previous successful report."
    else:
        previous = seed
        since = SEED_TIME if seed else now
        history = samples(seed, since) if seed else []
        note = ("No previous artifact loaded; using the reviewed 29 November baseline (any intervening days are not sampled)."
                if seed else "First observation; no earlier inventory available.")
    issue_pages = pages(repo, ISSUES)
    nodes = [n for page in issue_pages for n in page['issues']['nodes']]
    if len({n['number'] for n in nodes}) != len(nodes) or len(nodes) != issue_pages[-1]['issues']['totalCount']:
        raise ValueError('Inconsistent paginated issue list; rerun rather than publish an incomplete snapshot')
    ref = issue_pages[-1]['defaultBranchRef']
    sha, branch = ref['target']['oid'], ref['name']
    current = classify(nodes, seed, repo)
    prs = [n for page in pages(repo, PRS, branch=branch) for n in page['pullRequests']['nodes']]
    delta = list(changes(previous, current))
    history = daily_history(history, current, now)
    args.out.mkdir(parents=True, exist_ok=True)
    write_csv(args.out/'issue-inventory.csv', INVENTORY, current)
    write_csv(args.out/'changes.csv', CHANGES, delta)
    write_csv(args.out/'history.csv', HISTORY, history)
    (args.out/'snapshot.json').write_text(json.dumps(dict(repo=repo, captured_at=now, branch=branch, sha=sha), indent=2)+'\n')
    (args.out/'report.md').write_text(report(repo, branch, sha, now, since, note, previous, current, history, delta, prs))
    print(f"{len(current)} issues; {len(delta)} changed since {since}. Report: {args.out/'report.md'}")


if __name__ == '__main__':
    main()
