"""Read-only GitHub issue census and per-analysis progress ledger. Python standard library + authenticated gh CLI."""
import argparse
import csv
import json
import re
import subprocess
from collections import Counter, defaultdict
from datetime import datetime, timezone
from pathlib import Path

SEED_REPO = "pronane/c_games"
ROOT = Path(__file__).resolve().parents[2]
REVIEWED = Path(__file__).with_name("reviewed.csv")
PROJECTS = {
    "proj:arena-fc": "Arena FC", "proj:shared-engine": "Shared Sports Engine",
    "proj:sprite-forge": "Sprite Forge", "proj:aussie-rules": "Aussie Rules 3D",
    "proj:gaelic-football": "Gaelic Football 3D", "proj:hurling": "Hurling 3D",
    "proj:shared-gaa": "Shared GAA (Gaelic & Hurling)",
}
INVENTORY = "number project area kind parent_for_report state state_reason project_labels title url".split()
METRICS = "issues open_issues epics done left duplicates other_closed".split()
HISTORY = ["captured_at", "scope", "project", "area", *METRICS]
CHANGES = "number change before after project area title url".split()
PROGRESS = "captured_at scope project done left completion_pct change_pp relative_change_pct since_first_pp".split()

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
    return "'" + value if isinstance(value, str) and value.lstrip().startswith(("=", "+", "-", "@")) else value


def write_csv(path, fields, rows):
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        for row in rows:
            writer.writerow({k: csv_cell(v) for k, v in row.items()})


def instant(stamp):
    # Accept the whole-second stamps in older artifacts and fractional seconds on new runs.
    return datetime.fromisoformat(stamp.replace('Z', '+00:00'))


def reviewed_captures(repo):
    if repo.lower() != SEED_REPO:
        return []
    # A reviewed CSV can have additional audit columns; keep just the inventory schema.
    return sorted(((entry['captured_at'], [{k: r[k] for k in INVENTORY} for r in read_csv(ROOT/entry['inventory'])])
                   for entry in read_csv(REVIEWED)), key=lambda capture: instant(capture[0]))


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
        elif parent:
            project = parent["project"]
        else:
            # Only carry an explicitly reviewed *unlabelled* assignment; removing a live
            # project label must not silently preserve the old label's attribution.
            project = old.get("project", "Unclassified") if not old.get("project_labels") else "Unclassified"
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
    # Day-end view only. The separate progress ledger retains every run.
    return [r for r in history if r["captured_at"][:10] != when[:10]] + samples(rows, when)


def point_change(rate, reference):
    if rate is None or reference is None:
        return None
    return round(rate - reference, 2) or 0.0  # avoid displaying negative zero


def progress_history(*sources):
    """One project row and a weighted total per observation. Also accepts v1 history.csv.

    Sources are complete observations. On a timestamp collision replace the whole
    capture (not individual rows), so a removed project cannot be counted twice.
    """
    captures = {}
    for source in sources:
        batch = defaultdict(dict)
        for r in source:
            scope = r['scope']
            if scope in ('project', 'repository'):
                name = r['project'] if scope == 'project' else 'Total'
                batch[r['captured_at']][scope, name] = (int(r['done']), int(r['left']))
        captures.update(batch)
    result, previous, first = [], {}, {}
    for when in sorted(captures, key=instant):
        groups = captures[when]
        projects = [v for (scope, _), v in groups.items() if scope == 'project']
        if groups.get(('repository', 'Total')) != (sum(d for d, _ in projects), sum(o for _, o in projects)):
            raise ValueError(f'Project counts do not reconcile with the repository total at {when}')
        rates = {}
        for (scope, name), (done, left) in sorted(groups.items()):  # total last
            key = scope, name
            rate = 100 * done / (done + left) if done + left else None
            rates[key] = rate
            if rate is not None:
                first.setdefault(key, rate)
            prior = previous.get(key)
            relative = (round(100 * (rate - prior) / prior, 2) or 0.0) if rate is not None and prior else None
            result.append(dict(captured_at=when, scope=scope, project=name, done=done, left=left,
                               completion_pct=round(rate, 2) if rate is not None else None,
                               change_pp=point_change(rate, prior), relative_change_pct=relative,
                               since_first_pp=point_change(rate, first.get(key))))
        previous = rates  # no fabricated zero or prior rate for a new/absent project
    return result


def legacy_progress(history, when, inventory, archived):
    # v1 sometimes left reviewed, unlabelled issues under Unclassified. For its
    # last run we have the actual inventory: use only attributions known *then*,
    # without changing a single issue state or the original daily history.
    reviewed = next((rows for t, rows in reversed(archived) if instant(t) <= instant(when)), [])
    known = {r['number']: r['project'] for r in reviewed if not r['project_labels']}
    aligned = [dict(r, project=known.get(r['number'], 'Unclassified'))
               if r['project'] == 'Unclassified' and not r['project_labels'] else r for r in inventory]
    return progress_history(history, samples(aligned, when))


def pct(value):
    return '—' if value is None else f'{value:.2f}%'


def signed(value):
    return '—' if value is None else (f'{value:+.2f}' if value else '0.00')


def trend_table(progress, limit=5):
    """Compact view of per-analysis rates; progress.csv keeps every timestamp."""
    times = [r['captured_at'] for r in progress if r['scope'] == 'repository'][-limit:]
    by_key = defaultdict(dict)
    for r in progress:
        if r['captured_at'] in times:
            by_key[r['scope'], r['project']][r['captured_at']] = r['completion_pct']
    # Use minute labels unless two observations share a minute; the CSV keeps exact UTC stamps.
    labels = [t[:16] if sum(v[:16] == t[:16] for v in times) == 1 else t.removesuffix('Z') for t in times]
    lines = ['| Project | ' + ' | '.join(label.replace('T', ' ') for label in labels) + ' |',
             '|---|' + '---:|' * len(times)]
    for (scope, name), values in sorted(by_key.items()):
        cells = [md(name), *(pct(values.get(t)) for t in times)]
        if scope == 'repository':
            cells = [f'**{v}**' for v in cells]
        lines.append('| ' + ' | '.join(cells) + ' |')
    return '\n'.join(lines)


def changes(previous, current):
    old = {r["number"]: r for r in previous}
    new = {r["number"]: r for r in current}
    for n in sorted(old.keys() | new.keys(), key=int):
        a, b = old.get(n), new.get(n)
        if not a:
            change = "New"
        elif not b:
            change = "No longer listed"
        elif a['state'] != b['state'] or (a['state'] == 'closed' and a['state_reason'] != b['state_reason']):
            change = "Reopened" if a["state"] == "closed" and b["state"] == "open" else "Status changed"
        elif any(a[k] != b[k] for k in ("project", "kind", "area", "parent_for_report")):
            change = "Reclassified"
        else:
            continue
        r = b or a
        def description(item):
            if not item:
                return "—"
            if change == "Reclassified":
                parent = item['parent_for_report'] or 'none'
                return f"{item['project']} / {item['area']} ({item['kind']}; parent {parent})"
            return status(item)
        yield {**{k: r[k] for k in ("number", "project", "area", "title", "url")},
               "change": change, "before": description(a), "after": description(b)}


def classification_bridge(previous, current):
    """Restate only the old project and kind, never the old issue population or states."""
    latest = {r['number']: r for r in current}
    comparable, affected = [], set()
    for old in previous:
        new = latest.get(old['number'], old)
        if (old['project'], old['kind']) != (new['project'], new['kind']):
            affected.update((old['project'], new['project']))
        comparable.append(dict(old, project=new['project'], kind=new['kind']))
    if not affected:
        return []
    def grouped(rows):
        result = defaultdict(list)
        for r in rows:
            result[r['project']].append(r)
        result[None] = rows  # pooled repository total, including unaffected projects
        return result
    stages = [grouped(rows) for rows in (previous, comparable, current)]
    return [(name, *(counts(stage[name]) for stage in stages)) for name in [*sorted(affected), None]]


def correction_table(previous, current):
    bridge = classification_bridge(previous, current)
    if not bridge:
        return []
    lines = ['', '## Classification correction', '',
             'The middle column keeps the previous issues and states, but uses today’s owners and task/epic classification. '
             'The last change column therefore measures issue activity, not relabelling. Recorded history is unchanged.', '',
             '| Project | Previous (done/tracked) | Previous on current labels | Now | Labels/kind (pp) | Issue activity (pp) |',
             '|---|---:|---:|---:|---:|---:|']
    for name, *stages in bridge:
        rates, values = [], []
        for c in stages:
            n = c['done'] + c['left']
            rates.append(100 * c['done'] / n if n else None)
            values.append(f"{c['done']}/{n} · {pct(rates[-1])}" if n else '—')
        cells = [md(name) if name is not None else 'Total', *values,
                 signed(point_change(rates[1], rates[0])), signed(point_change(rates[2], rates[1]))]
        lines.append('| ' + ' | '.join(cells if name is not None else [f'**{v}**' for v in cells]) + ' |')
    return lines


def md(text):
    # Treat issue titles and project labels as text, not Markdown/HTML in the run summary.
    return re.sub(r"([\\`*_\[\]|])", r"\\\1", " ".join(str(text).split()).replace("<", "&lt;"))


def report(repo, branch, sha, now, since, note, previous, current, history, progress, delta, prs):
    before, after = counts(previous), counts(current)
    current_progress = [r for r in progress if r['captured_at'] == now]
    current_samples = samples(current, now)
    current_counts = {c['project']: c for c in current_samples if c['scope'] == 'project'}
    totals = [r for r in progress if r['scope'] == 'repository']
    total = totals[-1]
    lines = [f"# Daily issue progress · {now[:10]}", "", f"{now} · [{md(repo)} @ {sha[:7]}](https://github.com/{repo}/commit/{sha})",
             "", f"**{after['done']} completed · {after['left']} open tasks · {pct(total['completion_pct'])} complete.** "
             f"{after['issues']} issues in all ({after['open_issues']} open, {after['issues']-after['open_issues']} closed).",
             f"Net change in counts since {since}: completed tasks **{after['done']-before['done']:+d}**, open tasks **{after['left']-before['left']:+d}**. {note}",
             "", "## By project", "", "| Project | Issues | Epics | Done | Open tasks | Δ open tasks | Duplicates | Other closed tasks | Complete | Δ vs previous (pp) | Relative change (%) | Δ since first (pp) |",
             "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|"]
    old_open = Counter(r['project'] for r in previous if status(r) == 'open')
    for r in current_progress:
        name = r['project']
        is_total = r['scope'] == 'repository'
        c = after if is_total else current_counts[name]
        old = before['left'] if is_total else old_open[name]
        cells = [md(name), c['issues'], c['epics'], c['done'], c['left'], f"{c['left']-old:+d}", c['duplicates'],
                 c['other_closed'], pct(r['completion_pct']), signed(r['change_pp']), signed(r['relative_change_pct']), signed(r['since_first_pp'])]
        lines.append('| ' + ' | '.join(f'**{v}**' if is_total else str(v) for v in cells) + ' |')
    lines += ["", "Completion uses all completed and open tasks at that analysis. The point change (pp) is the difference in rates; relative change (%) divides that difference by the previous rate (undefined if zero). "
              "New tasks and project reassignments can change a rate without a closure. The total uses pooled task counts, not an average of project rates."]
    lines += correction_table(previous, current)
    lines += ["", "## Running completion · latest five analyses (UTC)", "", trend_table(progress), "",
              f"Repository baseline: {totals[0]['captured_at']}. Δ since first compares each project to its own first defined rate. "
              "`progress.csv` includes every available observation, even multiple analyses on one day. A dash means no comparable rate."]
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
    merged = sorted((r for r in prs if r['mergedAt'] and instant(since) < instant(r['mergedAt']) <= instant(now)), key=lambda r:r['mergedAt'])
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
    for c in current_samples:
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
    now = datetime.now(timezone.utc).isoformat(timespec='microseconds').replace('+00:00', 'Z')
    archived = [(t, rows) for t, rows in reviewed_captures(repo) if instant(t) <= instant(now)]
    seed_time, seed = archived[-1] if archived else (now, [])
    previous, since = seed, seed_time
    reviewed_history = [c for t, rows in archived for c in samples(rows, t)]
    history, carried = [], []
    for t, rows in archived:
        history = daily_history(history, rows, t)
    note = ("No previous artifact loaded; using the latest reviewed inventory. Unobserved runs are not inferred."
            if archived else "First observation; no earlier inventory available.")
    predecessor = args.previous or (args.out if (args.out/'snapshot.json').is_file() else None)
    if predecessor:
        meta = json.loads((predecessor/'snapshot.json').read_text())
        if meta['repo'].lower() != repo.lower() or instant(meta['captured_at']) > instant(now):
            raise ValueError('Predecessor belongs to another repo or is newer than this capture')
        history = read_csv(predecessor/'history.csv')
        # Older artifacts stored one count snapshot per UTC day, with no rate columns.
        prior = read_csv(predecessor/'issue-inventory.csv')
        old_time = meta['captured_at']
        carried = (read_csv(predecessor/'progress.csv') if (predecessor/'progress.csv').is_file()
                   else legacy_progress(history, old_time, prior, archived))
        if not archived or instant(old_time) > instant(seed_time):
            previous, since = prior, old_time
            note = "Compared with the previous successful report."
        else:
            note = "Compared with the latest reviewed inventory; earlier artifact history is retained."
    issue_pages = pages(repo, ISSUES)
    nodes = [n for page in issue_pages for n in page['issues']['nodes']]
    if len({n['number'] for n in nodes}) != len(nodes) or len(nodes) != issue_pages[-1]['issues']['totalCount']:
        raise ValueError('Inconsistent paginated issue list; rerun rather than publish an incomplete snapshot')
    ref = issue_pages[-1]['defaultBranchRef']
    sha, branch = ref['target']['oid'], ref['name']
    current = classify(nodes, seed, repo)
    prs = [n for page in pages(repo, PRS, branch=branch) for n in page['pullRequests']['nodes']]
    delta = list(changes(previous, current))
    progress = progress_history(carried, reviewed_history, samples(current, now))
    history = daily_history(history, current, now)
    args.out.mkdir(parents=True, exist_ok=True)
    write_csv(args.out/'issue-inventory.csv', INVENTORY, current)
    write_csv(args.out/'changes.csv', CHANGES, delta)
    write_csv(args.out/'progress.csv', PROGRESS, progress)
    write_csv(args.out/'history.csv', HISTORY, history)
    (args.out/'snapshot.json').write_text(json.dumps(dict(repo=repo, captured_at=now, branch=branch, sha=sha), indent=2)+'\n')
    (args.out/'report.md').write_text(report(repo, branch, sha, now, since, note, previous, current, history, progress, delta, prs))
    print(f"{len(current)} issues; {len(delta)} changed since {since}. Report: {args.out/'report.md'}")


if __name__ == '__main__':
    main()
