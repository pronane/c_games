import tempfile
import unittest
from pathlib import Path

import monitor as m


def issue(n, title, labels=(), state='OPEN', reason=None, parent=None):
    return dict(number=n, title=title, url=f'https://github.com/{m.SEED_REPO}/issues/{n}',
                labels={'nodes': [{'name': x} for x in labels]}, state=state, stateReason=reason,
                parent={'number': parent, 'repository': {'nameWithOwner': m.SEED_REPO}} if parent else None)


class MonitorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.seed = m.read_csv(m.SEED)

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

    def test_issue_titles_are_inert_in_csv_and_markdown(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d)/'test.csv'
            m.write_csv(p, ['title'], [{'title':'=1+2'}, {'title':'names, with "quotes"'}])
            self.assertEqual([r['title'] for r in m.read_csv(p)], ["'=1+2", 'names, with "quotes"'])
        self.assertEqual(m.md('| [x] <b>'), r'\| \[x\] &lt;b>')


if __name__ == '__main__':
    unittest.main()
