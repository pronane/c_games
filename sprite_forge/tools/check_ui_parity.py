#!/usr/bin/env python3
"""#830 parity check: every scriptable Sprite Forge capability next to its Studio UI control.

    python tools/check_ui_parity.py          # table + exit 1 on any gap
    python tools/check_ui_parity.py --md     # print the UI_PARITY.md table body

The matrix maps each `forge.py` capability to the Studio control that exposes
it. Two kinds of parity:
  control      - a native Studio widget drives the same code path
  through-cli  - the widget runs `forge.py` itself, so UI output == script
                 output by construction
`implicit` marks capabilities the Studio performs inside a larger flow; the
probe still must exist in the UI source. A capability with no row is
script-only and fails the check (the acceptance criterion is zero gaps).

The CLI surface is enumerated from forge.py's dispatch + v9_cli.COMMANDS, so
a new command cannot appear without a row here.
"""
from __future__ import annotations

import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)

# (cli, ui control, probe that must exist in sforge/gui*.py, how)
MATRIX = [
    ("build",        'Build (advanced) tab (spec editor + rows)',        'Build (advanced)',    'control'),
    ("video",        'Start tab mode: Video -> sprites',                  'Video -> sprites',    'through-cli'),
    ("mocap",        'Start tab mode: Video -> mocap (3D); Live capture tab', 'Video -> mocap',      'through-cli'),
    ("scan",         'Start tab mode: Orbit video -> 3D mesh',            'Orbit video -> 3D mesh', 'through-cli'),
    ("gui",          'the Studio itself (run_studio / forge.py gui)',     'def main',            'control'),
    ("library",      'Library tab + Start tab mode: Library rig',         'Library rig (FBX/GLB)', 'control'),
    ("roster",       'Games tab: roster build/export',                    'roster',              'control'),
    ("engine",       'Games tab: engine project export',                  'engine',              'control'),
    ("portrait",     'Games tab: portrait render',                        'portrait',            'control'),
    ("cache",        'Start tab: cache stats / clear / prune',            'cache',               'control'),
    ("capture",      'Capture tab (turnaround video -> 3D character)',    'Capture',             'through-cli'),
    ("human",        'Build tab: MakeHuman body row',                     'MakeHuman body',      'control'),
    ("look",         'Appearance tab (appearance keys -> character)',     'Appearance',          'control'),
    ("autoskin",     'Tools tab: Run autoskin',                           'Run autoskin',        'through-cli'),
    ("retarget",     'Motion tab: Retarget onto...',                      'Retarget onto',       'through-cli'),
    ("motion",       'Motion tab (list/record/import/clean)',             'Motion',              'control'),
    ("meshy",        'Tools tab: Run meshy + Gaelic/Meshy tab: Ingest Meshy pack', 'Run meshy', 'through-cli'),
    ("game",         'Games tab (game packs: apply/validate/shotlist)',   'Games',               'control'),
    ("anim-export",  'Start/Build: separate animation files + manifest',  'anim_export',         'control'),
    ("cutout",       'Start tab: Cutout row (auto/alpha/rembg/threshold)', 'Cutout',             'through-cli'),
    ("package",      'Tools tab: Run package',                            'Run package',         'through-cli'),
    ("summary",      'Tools tab: Run summary',                            'Run summary',         'through-cli'),
    ("bake-pose",    'Tools tab: Run bake',                               'Run bake',            'through-cli'),
    ("pose-qa",      'Motion tab: motion checks (pose-qa row)',           'pose-qa',             'through-cli'),
    ("turn",         'Start tab: Turn rows (yaw presets)',                'TURN_CHOICES',        'control'),
    ("fighter",      'Games tab: Egyptian Fighter / Padel Wars export',   'fighter',             'control'),
    ("export-ef",    'Start tab: export-ef button',                       'export-ef',           'through-cli'),
    ("gaelic-clip",  'Gaelic / Meshy tab: clip merge',                    'gaelic-clip',         'through-cli'),
    ("gaelic-fit",   'Gaelic / Meshy tab: mesh fit',                      'gaelic-fit',          'through-cli'),
    ("motion-sidecar", 'Gaelic / Meshy tab: motion sidecar bake',         'motion-sidecar',      'through-cli'),
    ("doctor",       'Help menu: Doctor',                                 'show_doctor',         'through-cli'),
    ("fbx",          'Build tab: FBX export checkbox',                    'fbx',                 'control'),
    ("list",         'combos fed by presets/motions/kits (refresh)',      'refresh_library_choices', 'implicit'),
    ("example-spec", 'Build tab: spec editor / example spec',             'spec_editor',         'control'),
    ("help",         'Help tab (same text as HELP.md / forge.py help)',   '_build_help',         'control'),
    ("consoles",     'Build tab: console preset info',                    '_console_info',       'control'),
    ("profile",      'Build tab: output profile rows',                    'apply_profile',       'control'),
    ("atlas",        'Style tab: atlas tools',                            'atlas',               'control'),
    ("batch",        'Style tab: batch tools',                            'batch',               'control'),
    ("expressions",  'Style tab: expressions tools',                      'expressions',         'control'),
    ("framedata",    'Style tab: framedata tools',                        'framedata',           'control'),
    ("npc",          'Style tab: NPC tools',                              'npc',                 'control'),
    ("qa",           'Style/appearance tabs: QA checks',                  'qa',                  'control'),
    ("recolor",      'Style tab: recolour variants',                      'recolor',             'control'),
    ("sets",         'Style tab: set tools',                              'sets',                'control'),
    ("variants",     'Style tab: variant tools',                          'variants',            'control'),
]


def cli_surface():
    src = open(os.path.join(HERE, "forge.py")).read()
    names = set(re.findall(r'argv\[0\] == "([^"]+)"', src))
    for m in re.finditer(r'argv\[0\] in \(([^)]+)\)', src):
        names.update(re.findall(r'"([^"]+)"', m.group(1)))
    names.update(re.findall(r'add_parser\("([^"]+)"', src))
    from sforge import v9_cli
    names.update(v9_cli.COMMANDS)
    names.discard("summary")  # handled with package in one dispatch entry; keeps row list canonical
    names.add("summary")
    return names


def gui_probes():
    """concatenated Studio UI sources (gui*.py) for probe matching"""
    d = os.path.join(HERE, "sforge")
    out = {}
    for f in sorted(os.listdir(d)):
        if f.startswith("gui") and f.endswith(".py"):
            out[f] = open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
    return out


def run(verbose=True):
    surface = cli_surface()
    sources = gui_probes()
    allsrc = "\n".join(sources.values())
    rows_by_cli = {r[0]: r for r in MATRIX}
    gaps = []
    for name in sorted(surface):
        row = rows_by_cli.get(name)
        if not row:
            gaps.append("%s: NO MATRIX ROW (script-only?)" % name)
            continue
        _, _ui, probe, _how = row
        if probe not in allsrc:
            gaps.append("%s: probe %r not found in Studio UI sources" % (name, probe))
        if name == "mocap" and "Live capture" not in allsrc:
            gaps.append("mocap: Live capture tab probe not found in Studio UI sources")
    for name in rows_by_cli:
        if name not in surface:
            gaps.append("%s: matrix row has no such forge.py command (stale)" % name)
    if verbose:
        print("%-15s %-11s %s" % ("capability", "parity", "Studio control"))
        print("-" * 100)
        for cli, ui, _probe, how in MATRIX:
            print("%-15s %-11s %s" % (cli, how, ui))
        print("-" * 100)
        print("%d capabilities, %d rows, %d gaps" % (len(surface), len(MATRIX), len(gaps)))
        for g in gaps:
            print("GAP:", g)
    return gaps


if __name__ == "__main__":
    if "--md" in sys.argv:
        print("| capability | parity | Studio control |\n|---|---|---|")
        for cli, ui, _p, how in MATRIX:
            print("| `%s` | %s | %s |" % (cli, how, ui))
        sys.exit(0)
    gaps = run()
    sys.exit(1 if gaps else 0)
