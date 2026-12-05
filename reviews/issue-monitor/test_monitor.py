import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import monitor as m


def issue(n, title, labels=(), state='OPEN', reason=None, parent=None):
    return dict(number=n, title=title, url=f'https://github.com/{m.SEED_REPO}/issues/{n}',
                labels={'nodes': [{'name': x} for x in labels]}, state=state, stateReason=reason,
                parent={'number': parent, 'repository': {'nameWithOwner': m.SEED_REPO}} if parent else None)


class MonitorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.archived = dict(m.reviewed_captures(m.SEED_REPO))
        cls.seed = cls.archived['2026-11-29T20:21:56Z']

    def test_seed_census_and_native_hierarchy(self):
        # Rebuild the full reviewed snapshot as API-shaped nodes. Explicit workstream
        # parents for SF and Aussie; other links in this seed are editorial, not native.
        nodes = []
        for r in self.seed:
            tags = list(filter(None, r['project_labels'].split('; ')))
            if r['kind'] != 'task':
                tags.append('epic')
            parent = int(r['parent_for_report']) if r['project'] in {'Sprite Forge', 'Aussie Rules 3D'} and r['parent_for_report'] else None
            nodes.append(issue(int(r['number']), r['title'], tags, r['state'].upper(), r['state_reason'].upper() or None, parent))
        rows = m.classify(list(reversed(nodes)), self.seed, m.SEED_REPO)
        self.assertEqual(rows, self.seed)
        self.assertEqual(m.counts(rows), dict(issues=214, open_issues=199, epics=24, done=10, left=175, duplicates=5, other_closed=0))

    def test_unseen_tasks_are_included_and_not_double_counted(self):
        nodes = [issue(900, 'First item', ['proj:new-project', 'epic']),
                 issue(901, 'Child', parent=900), issue(902, 'Unknown'),
                 issue(903, 'Gaelic: next action'),
                 issue(904, 'M2: new mechanics work', ['proj:arena-fc']),
                 issue(905, 'Shared item', ['proj:sprite-forge', 'proj:shared-engine']),
                 issue(906, 'Transferred label', ['proj:other'], parent=900)]
        rows = m.classify(nodes, self.seed, m.SEED_REPO)
        self.assertEqual(len(rows), 7)
        self.assertEqual((rows[1]['project'], rows[1]['area'], rows[1]['parent_for_report']), ('proj:new-project', 'First item', '900'))
        self.assertEqual((rows[2]['project'], rows[2]['area']), ('Unclassified', 'Untriaged'))
        self.assertEqual(rows[3]['project'], 'Gaelic Football 3D')
        self.assertEqual((rows[4]['area'], rows[4]['parent_for_report']), ('M2: Football mechanics', '332'))
        self.assertEqual(rows[5]['project'], 'Shared Sports Engine')
        self.assertEqual(rows[6]['project'], 'proj:other')

    def test_gaa_project_labels_and_native_epic(self):
        nodes = [issue(1, 'Gaelic: existing ticket'), issue(2, 'New game task', ['proj:gaelic-football']),
                 issue(3, 'Hurling task', ['proj:hurling']), issue(4, 'Graphics', ['proj:shared-gaa','epic'], 'CLOSED','COMPLETED'),
                 issue(5, 'Child of graphics', state='CLOSED', reason='COMPLETED', parent=4),
                 issue(6, 'Gaelic Football 3D: mentions the game; no owner label')]
        rows = m.classify(nodes, [], m.SEED_REPO)
        self.assertEqual([r['project'] for r in rows], ['Gaelic Football 3D', 'Gaelic Football 3D', 'Hurling 3D',
                         'Shared GAA (Gaelic & Hurling)', 'Shared GAA (Gaelic & Hurling)', 'Unclassified'])
        self.assertEqual((rows[4]['parent_for_report'], rows[4]['area']), ('4','Graphics'))
        self.assertEqual((m.counts(rows)['done'], m.counts(rows)['epics']), (1,1))

    def test_bridge_separates_relabelling_from_real_closures(self):
        nodes = [issue(1,'Tracker',state='CLOSED',reason='COMPLETED'), issue(2,'Client task'), issue(3,'Budget')]
        old = m.classify(nodes, [], m.SEED_REPO)
        new = m.classify([issue(1,'Tracker',['epic','proj:shared-gaa'],'CLOSED','COMPLETED'),
                          issue(2,'Client task',['proj:gaelic-football'],'CLOSED','COMPLETED'), nodes[2],
                          issue(4,'New task',['proj:hurling'])], [], m.SEED_REPO)
        changes = {r['number']:r['change'] for r in m.changes(old,new)}
        self.assertEqual(changes, {'1':'Reclassified','2':'Status changed','4':'New'})
        bridge = {p:[(c['done'],c['left']) for c in stages] for p,*stages in m.classification_bridge(old,new)}
        self.assertEqual(bridge[None], [(1,2),(0,2),(1,2)])  # total includes the new Hurling work
        self.assertEqual(bridge['Gaelic Football 3D'], [(0,0),(0,1),(1,0)])
        self.assertEqual((old[0]['kind'],old[1]['project'],old[1]['state']), ('task','Unclassified','open'))
        table = '\n'.join(m.correction_table(old,new))
        self.assertIn('| **Total** | **1/3 · 33.33%** | **0/2 · 0.00%** | **1/3 · 33.33%** | **-33.33** | **+33.33** |',table)
        self.assertEqual(m.correction_table(new,new), [])

    def test_closures_and_movements(self):
        nodes = [issue(1, 'parent', ['epic'], 'CLOSED', 'COMPLETED'), issue(2, 'active'),
                 issue(3, 'dup', state='CLOSED', reason='DUPLICATE'), issue(4, 'skip', state='CLOSED', reason='NOT_PLANNED'),
                 issue(5, 'old unspecified reason', state='CLOSED'), issue(6, 'finished', state='CLOSED', reason='COMPLETED')]
        rows = m.classify(nodes, [], m.SEED_REPO)
        self.assertEqual(m.counts(rows), dict(issues=6, open_issues=1, epics=1, done=1, left=1, duplicates=1, other_closed=2))
        after = [dict(r) for r in rows if r['number'] != '4']
        after[1].update(state='closed', state_reason='completed')
        after[2].update(state='open', state_reason='reopened')
        after[3].update(area='Quality')
        after.append(dict(rows[1], number='7'))
        changes = {r['number']:r['change'] for r in m.changes(rows, after)}
        self.assertEqual(changes, {'2':'Status changed', '3':'Reopened', '4':'No longer listed', '5':'Reclassified', '7':'New'})

    def test_history_replaces_same_day_without_filling_missing_days(self):
        history = m.daily_history([], self.seed, '2026-11-29T23:00:00Z')
        history = m.daily_history(history, self.seed, '2026-12-01T08:17:00Z')
        history = m.daily_history(history, self.seed[:-1], '2026-12-01T12:00:00Z')
        totals = [r for r in history if r['scope']=='repository']
        self.assertEqual([(r['captured_at'], r['issues']) for r in totals], [('2026-11-29T23:00:00Z',214),('2026-12-01T12:00:00Z',213)])
        self.assertEqual(len({(r['captured_at'][:10], r['scope'], r['project'], r['area']) for r in history}), len(history))

    def test_reviewed_percentages_and_weighted_total(self):
        ledger = m.progress_history(*(m.samples(rows, t) for t, rows in self.archived.items()))
        by_time = {r['captured_at']:r for r in ledger if r['scope']=='repository'}
        self.assertEqual([by_time[t]['completion_pct'] for t in ('2026-11-29T14:51:00Z', '2026-11-29T15:50:00Z',
                         '2026-11-29T20:21:56Z', '2026-11-30T10:18:45Z')], [4.37, 4.86, 5.41, 8.42])
        current = {r['project']:r for r in ledger if r['captured_at']=='2026-11-30T10:18:45Z'}
        self.assertEqual(list(current)[-1], 'Total')
        for project, want in [('Arena FC', (19.30, 3.23, 6.34)), ('Shared Sports Engine', (6.78, 6.78, 6.78)),
                              ('Sprite Forge', (2.04, -0.04, -0.04)), ('Total', (8.42, 3.02, 4.05))]:
            self.assertEqual(tuple(current[project][k] for k in ('completion_pct','change_pp','since_first_pp')), want)
        self.assertEqual((current['Total']['done'], current['Total']['left']), (16,174))
        self.assertIsNone(current['Shared Sports Engine']['relative_change_pct'])  # 0% → 6.78%
        self.assertEqual(current['Total']['relative_change_pct'], 55.79)
        self.assertEqual(current['Sprite Forge']['relative_change_pct'], -2.04)
        self.assertEqual(m.reviewed_captures('another/repository'), [])

    def test_reviewed_unlabelled_issues_yield_to_new_attribution(self):
        seed = self.archived['2026-11-30T10:18:45Z']
        rows = m.classify([issue(535, 'Still unlabelled'), issue(546, 'No native parent'),
                           issue(547, 'Moved', ['proj:aussie-rules']), issue(548, 'New native parent', parent=546),
                           issue(279, 'Project label removed')], seed, m.SEED_REPO)
        self.assertEqual({r['number']:r['project'] for r in rows}, {'535':'Shared Sports Engine','546':'Sprite Forge',
                         '547':'Aussie Rules 3D','548':'Sprite Forge','279':'Unclassified'})

    def test_empty_new_and_disappearing_projects_and_unchanged_reruns(self):
        a, b, c, d = [f'2026-12-01T08:17:00.{i}Z' for i in (101,102,103,104)]
        def snap(t, nodes):
            return m.samples(m.classify(nodes, [], m.SEED_REPO), t)
        epic = issue(1, 'epic', ['proj:arena-fc','epic'], 'CLOSED','COMPLETED')
        dup = issue(2, 'duplicate', ['proj:arena-fc'], 'CLOSED','DUPLICATE')
        done = issue(3, 'done', ['proj:arena-fc'], 'CLOSED','COMPLETED')
        added = issue(4, 'new', ['proj:aussie-rules'])
        start = snap(a,[epic,dup]); later = snap(b,[epic,dup,done,added])
        ledger = m.progress_history(start, later, snap(c,[added]), snap(d,[epic,dup,done,added]))
        def get(t, k):
            return next(r for r in ledger if r['captured_at']==t and r['project']==k)
        self.assertIsNone(get(a,'Total')['completion_pct'])  # only an epic and a duplicate
        self.assertIsNone(get(b,'Arena FC')['change_pp'])
        self.assertIsNone(get(b,'Aussie Rules 3D')['change_pp'])  # no prior observation
        self.assertEqual(get(b,'Total')['completion_pct'], 50.0)
        self.assertEqual(get(c,'Total')['change_pp'], -50.0)
        self.assertIsNone(get(d,'Arena FC')['change_pp'])  # absent in the preceding observation
        self.assertEqual(get(d,'Aussie Rules 3D')['change_pp'], 0.0)
        self.assertEqual(get(d,'Total')['since_first_pp'], 0.0)
        self.assertEqual(len([r for r in ledger if r['scope']=='repository']), 4)
        # Reimporting the same timestamp must not duplicate it or retain a removed project.
        replaced = m.progress_history(ledger, snap(d,[]))
        self.assertEqual([r['project'] for r in replaced if r['captured_at']==d], ['Total'])
        self.assertEqual(m.progress_history(ledger), ledger)
        with self.assertRaisesRegex(ValueError, 'do not reconcile'):
            m.progress_history([r for r in ledger if r['project'] != 'Aussie Rules 3D'])

    def test_legacy_alignment_uses_only_reviews_known_at_capture(self):
        reviewed = list(self.archived.items())
        when, latest = next(pair for pair in reviewed if pair[0]=='2026-11-30T10:18:45Z')
        raw = [dict(r, project='Unclassified') if r['number'] in ('535','538','546','547','548') else r for r in latest]
        native = m.samples(raw, when)
        aligned = m.legacy_progress(native, when, raw, reviewed)
        expected = m.progress_history(m.samples(latest, when))
        self.assertEqual(aligned, expected)
        self.assertIn('Unclassified', {r['project'] for r in native})
        before = '2026-11-30T10:17:00Z'
        earlier = m.legacy_progress([], before, raw, reviewed)
        self.assertIn('Unclassified', {r['project'] for r in earlier})

    def test_legacy_artifact_and_same_directory_rerun(self):
        # Only the v1 daily counts exist. Carry the actual observation, do not invent
        # missing samples; changes must be computed from counts even after a CSV round trip.
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp); when = '2026-01-01T08:17:00Z'; repo = 'example/test'
            raw = [issue(1,'task',['proj:arena-fc'],'CLOSED','COMPLETED')]
            old = m.classify(raw, [], repo)
            m.write_csv(dest/'issue-inventory.csv', m.INVENTORY, old)
            m.write_csv(dest/'history.csv', m.HISTORY, m.samples(old, when))
            (dest/'snapshot.json').write_text(json.dumps({'repo':repo,'captured_at':when}))
            api_rows = raw + [issue(2,'added scope',['proj:arena-fc'])]
            def pages(repo, query, **kwargs):
                if query == m.ISSUES:
                    return [{'issues':{'nodes':api_rows,'totalCount':len(api_rows)},
                             'defaultBranchRef':{'name':'main','target':{'oid':'abc1234'}}}]
                return [{'pullRequests':{'nodes':[]}}]
            with patch.object(sys, 'argv', ['monitor','--repo',repo,'--out',tmp]), patch.object(m, 'pages', pages):
                m.main(); m.main()
            totals = [r for r in m.read_csv(dest/'progress.csv') if r['scope']=='repository']
            self.assertEqual([(r['completion_pct'], r['change_pp']) for r in totals],
                             [('100.0',''),('50.0','-50.0'),('50.0','0.0')])
            self.assertEqual(totals[-1]['since_first_pp'], '-50.0')
            self.assertEqual(len(m.read_csv(dest/'issue-inventory.csv')),2)
            summary = (dest/'report.md').read_text()
            self.assertIn('Δ vs previous (pp)',summary)
            self.assertIn('| **Total** | **2** | **0** | **1** | **1** | **+0** | **0** | **0** | **50.00%** | **0.00** | **0.00** | **-50.00** |',summary)

    def test_issue_titles_are_inert_in_csv_and_markdown(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d)/'test.csv'
            m.write_csv(p, ['title'], [{'title':'=1+2'}, {'title':'names, with "quotes"'}])
            self.assertEqual([r['title'] for r in m.read_csv(p)], ["'=1+2", 'names, with "quotes"'])
        self.assertEqual(m.md('| [x] <b>'), r'\| \[x\] &lt;b>')


if __name__ == '__main__':
    unittest.main()
