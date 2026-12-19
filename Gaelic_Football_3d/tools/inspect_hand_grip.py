#!/usr/bin/env python3
"""Screen selected CPU-skinned finger surfaces after scripted ball cradling.

Derives bind rotations from GLB node transforms, verifies inverse binds, and
runs the frontend's raylib 5.5 headless cradle on hand-picked clip phases.
This is not live gameplay, a complete mesh test, or rendered ball validation.
"""
import argparse
import json
import math
import subprocess
import tempfile
import sys
from pathlib import Path
from inspect_shorts_skin import load_glb, accessor
from inspect_shorts_motion import mul, trs
from inspect_hand_mesh import measure
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'shared/arena_motion'))
from mesh_diagnostics import joint_span_ratio


def qmul(a,b):
    x,y,z,w=a; X,Y,Z,W=b
    return (w*X+x*W+y*Z-z*Y,w*Y-x*Z+y*W+z*X,w*Z+x*Y-y*X+z*W,w*W-x*X-y*Y-z*Z)


def bind_rotations(doc,blob):
    nodes=doc['nodes']; joints=doc['skins'][0]['joints']; parents={}
    for i,n in enumerate(nodes):
        if 'matrix' in n: raise ValueError('matrix nodes unsupported')
        scale=n.get('scale',(1,1,1))
        if any(not math.isfinite(x) or x<=0 for x in scale) or max(scale)-min(scale)>1e-5:
            raise ValueError('nonuniform or invalid bind scale')
        for child in n.get('children',[]):
            if child in parents: raise ValueError('multiple parents')
            parents[child]=i
    cache={}; active=set()
    def world(i):
        if i in cache: return cache[i]
        if i in active: raise ValueError('cyclic hierarchy')
        active.add(i); n=nodes[i]; q=n.get('rotation',(0,0,0,1)); size=math.sqrt(sum(x*x for x in q))
        if not math.isfinite(size) or size<1e-9: raise ValueError('invalid quaternion')
        q=tuple(x/size for x in q)
        m=trs(n.get('translation',(0,0,0)),q,n.get('scale',(1,1,1)))
        if i in parents:
            pm,pq=world(parents[i]); m=mul(pm,m); q=qmul(pq,q)
        active.remove(i); cache[i]=(m,q); return cache[i]
    ibm=accessor(doc,blob,doc['skins'][0]['inverseBindMatrices'])
    if len(ibm)!=len(joints): raise ValueError('invalid inverse binds')
    lines=[]; names=set()
    for idx,j in enumerate(joints):
        name=nodes[j].get('name',''); m,q=world(j)
        if not name or any(c.isspace() for c in name) or name in names: raise ValueError('invalid bone name')
        names.add(name); inv=[[ibm[idx][c*4+r] for c in range(4)] for r in range(4)]; product=mul(m,inv)
        if any(abs(product[r][c]-(1 if r==c else 0))>.001 for r in range(4) for c in range(4)):
            raise ValueError('GLB bind mismatch')
        lines.append(name+' '+' '.join(f'{x:.9g}' for x in q))
    return '\n'.join(lines)+'\n'


def compare_renderer_bind(expected, actual):
    a=expected.strip().splitlines(); b=actual.strip().splitlines()
    if len(a)!=len(b) or not a: raise ValueError('renderer bone count differs')
    maximum=0.0
    for x,y in zip(a,b):
        x=x.split(); y=y.split()
        if len(x)!=5 or len(y)!=5 or x[0]!=y[0]: raise ValueError('renderer bone order differs')
        q=[float(v) for v in x[1:]]; r=[float(v) for v in y[1:]]
        n=math.sqrt(sum(v*v for v in q)); m=math.sqrt(sum(v*v for v in r))
        if not math.isfinite(n) or not math.isfinite(m) or min(n,m)<.99: raise ValueError('invalid bind quaternion')
        angle=2*math.acos(min(1.,abs(sum(a*b for a,b in zip(q,r))/(n*m))))
        maximum=max(maximum,angle)
    if maximum>.001: raise ValueError(f'renderer bind rotation differs by {maximum:.6f} rad')
    return maximum


def joint_spans(doc,data):
    """Compare model-space bone-origin spans with GLB bind, not skin strain."""
    nodes=doc['nodes']; parents={child:i for i,n in enumerate(nodes) for child in n.get('children',[])}
    joints=doc['skins'][0]['joints']; names={nodes[i].get('name'):i for i in joints}
    exported={name:i for i,name in enumerate(data['bones'])}; cache={}
    def world(i):
        if i not in cache:
            n=nodes[i]; m=trs(n.get('translation',(0,0,0)),n.get('rotation',(0,0,0,1)),n.get('scale',(1,1,1)))
            cache[i]=mul(world(parents[i]),m) if i in parents else m
        return cache[i]
    def bind(name):
        m=world(names[name]); return [m[i][3] for i in range(3)]
    results={}
    for frame in data['frames']:
        sides={}
        for side in ('l','r'):
            rows=frame['raw']
            def span(a,b):
                current,ratio=joint_span_ratio(rows[exported[a]][:3],rows[exported[b]][:3],bind(a),bind(b))
                return {'length_m':current,'bind_ratio':ratio}
            wrist=f'hand_{side}'
            sides[side]={'wrist_to_finger_roots':{f:span(wrist,f'{f}_01_{side}') for f in ('index','middle','ring','pinky','thumb')},
                         'upper_arm':span(f'upperarm_{side}',f'lowerarm_{side}'),
                         'forearm':span(f'lowerarm_{side}',wrist)}
        results[frame['state']]=sides
    return results


def compare(model,tool,clearance=None,sprint_offset=None,finger_follow=0,finger_replant=False,coherent=False,curl_strength=0):
    doc,blob=load_glb(model)
    with tempfile.TemporaryDirectory(prefix='hand-grip-') as tmp:
        tmp=Path(tmp); bind=tmp/'bind.txt'; out=tmp/'poses.json'
        bind.write_text(bind_rotations(doc,blob))
        command=[str(Path(tool).resolve()),'--export-grip-poses',str(Path(model).resolve()),str(out),str(bind)]
        if sprint_offset is not None and clearance is None: raise ValueError('sprint offset requires explicit clearance')
        if finger_follow and sprint_offset is None: raise ValueError('finger follow requires sprint offset')
        if curl_strength and not coherent: raise ValueError('curl requires coherent pose')
        if coherent and (sprint_offset is None or finger_follow or finger_replant): raise ValueError('coherent pose requires offset and excludes follow/replant')
        if finger_replant and finger_follow<=0: raise ValueError('finger replant requires positive follow')
        if clearance is not None: command.append(str(clearance))
        if sprint_offset is not None: command.extend(str(x) for x in sprint_offset); command.append(str(finger_follow)); command.append('1' if finger_replant else '0'); command.append('1' if coherent else '0'); command.append(str(curl_strength))
        proc=subprocess.run(command,capture_output=True,text=True,check=True)
        data=json.loads(out.read_text(encoding="utf-8"))
    if data.get('scenario')!='scripted-grip' or len(data['frames'])!=12: raise ValueError('invalid grip export')
    for f in data['frames']:
        if f['raw']!=f['adjusted']: raise ValueError('guarded correction changed grip')
    report=measure(doc,blob,data,surface=True)
    spans=joint_spans(doc,data)
    for state in report['sampled_surface_by_state']:
        state['joint_spans']=spans[state['state']]
    return {'limitation':'12 synthetic sampled CPU poses, selected finger surfaces, approximate ball sphere; no gameplay, full mesh, rendered or continuous collision validation',
            'samples':report['surface_samples'], 'clearance_m':data['clearance_m'], 'sprint_offset_m':sprint_offset or [0,0,0], 'finger_follow':finger_follow, 'finger_replant':finger_replant, 'coherent':coherent, 'curl_strength':curl_strength, 'pose_export':proc.stdout.strip(),
            'triangle_counts':report['selected_surface_triangles'], 'palm_surface_triangles':report['palm_surface_triangles'], 'hand_surface_triangles':report['hand_surface_triangles'], 'states':report['sampled_surface_by_state'],
            'ball_available':[f['state'] for f in data['frames'] if f['ball_center'] is not None],
            'cradle_weights':{f['state']:f['cradle_weight'] for f in data['frames']}}


def main():
    p=argparse.ArgumentParser(description=__doc__); p.add_argument('model'); p.add_argument('--tool'); p.add_argument('--check-renderer-bind'); p.add_argument('--clearance',type=float); p.add_argument('--sprint-offset',type=float,nargs=3,metavar=('X','Y','Z')); p.add_argument('--finger-follow',type=float,default=0); p.add_argument('--finger-replant',action='store_true'); p.add_argument('--coherent',action='store_true'); p.add_argument('--curl-strength',type=float,default=0)
    a=p.parse_args()
    if a.check_renderer_bind:
        d,b=load_glb(a.model); print('renderer_bind_max_rad',compare_renderer_bind(bind_rotations(d,b),Path(a.check_renderer_bind).read_text(encoding="utf-8")))
    elif a.tool: print(json.dumps(compare(a.model,a.tool,a.clearance,a.sprint_offset,a.finger_follow,a.finger_replant,a.coherent,a.curl_strength),indent=2))
    else: p.error('--tool or --check-renderer-bind required')
if __name__=='__main__': main()
