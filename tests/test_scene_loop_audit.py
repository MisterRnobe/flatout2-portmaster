from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
from scene_loop_audit import check_projections, native_storage, summarize, two_pass_ranges


class LoopAuditTest(unittest.TestCase):
    def test_standalone_coverage(self):
        from scene_loop_audit import check_standalone
        scopes = {21: {3: 300}, 22: {10: 400, 13: 120}, 23: {26: 120}}
        report = dict(frames=120, declined=0, programs_by_scope=scopes,
                      dependencies=dict(detailBatches=30, billboard=120, overlayUploads=520,
                                        overlayQuads=600, overlayRaw=100, overlayRects=500,
                                        overlayInputs=520, flareInputs=120, flareVisible=120, flareDepth=0,
                                        flareDisabled=0, flareEmpty=0, flareDim=0, flareMismatch=0,
                                        mapRequests=0, mapMismatch=0, mapPaused=0,
                                        meshInputs=130, meshBegins=130, meshEnds=130, meshDraws=120,
                                        plannedBegins=130, plannedEnds=130, plannedDraws=120))
        self.assertTrue(check_standalone(report, 'stunt'))
        for key, value in (('meshInputs', 131), ('meshBegins', 129), ('meshEnds', 129), ('meshDraws', 119),
                           ('plannedBegins', 129), ('plannedEnds', 129), ('plannedDraws', 119),
                           ('overlayRaw', 99), ('overlayRects', 501), ('overlayInputs', 521), ('flareInputs', 119),
                           ('overlayUploads', 519), ('overlayQuads', 519), ('overlayQuads', 520 * 256 + 1)):
            broken = dict(report, dependencies={**report['dependencies'], key: value})
            self.assertFalse(check_standalone(broken, 'stunt'))
        self.assertFalse(check_standalone(report, 'derby'))
        scopes[23] = {12: 120}
        report['dependencies']['mapRequests'] = 120
        self.assertTrue(check_standalone(report, 'derby'))
        for slot, program in ((21, 3), (22, 13), (23, 12)):
            scopes[slot][program] -= 1
            self.assertFalse(check_standalone(report, 'derby'))
            scopes[slot][program] += 1
        scopes[21][10] = 1
        self.assertFalse(check_standalone(report, 'derby'))

    def test_visible_flares(self):
        from scene_loop_audit import check_standalone
        for count in (0, 34, 120):
            overlays = {10: 400}
            if count:
                overlays[13] = count
            scopes = {21: {3: 240}, 22: overlays, 23: {12: 120}}
            deps = dict(billboard=120, overlayUploads=400+count, overlayQuads=600,
                        overlayRaw=100, overlayRects=500, overlayInputs=400+count, flareInputs=count,
                        flareVisible=count, flareDepth=120-count, flareDisabled=0,
                        flareEmpty=0, flareDim=0, flareMismatch=0,
                        mapRequests=120, mapMismatch=0, mapPaused=0,
                        meshInputs=60, meshBegins=60, meshEnds=60, meshDraws=120,
                        plannedBegins=60, plannedEnds=60, plannedDraws=120)
            report = dict(frames=120, declined=0, programs_by_scope=scopes, dependencies=deps)
            self.assertTrue(check_standalone(report, 'impact'))
            self.assertEqual(check_standalone(report, 'rocket'), count > 0)
            for key in ('flareVisible', 'flareDepth', 'flareDisabled', 'flareEmpty', 'flareDim', 'flareMismatch'):
                broken = dict(report, dependencies={**deps, key: deps[key]+1})
                self.assertFalse(check_standalone(broken, 'impact'))
            if count < 120:
                dim = dict(deps, flareDepth=119-count, flareDim=1)
                for case in ('derby', 'impact', 'rocket'):
                    self.assertFalse(check_standalone(dict(report, dependencies=dim), case))
                    verified = dict(dim, flareDimVerified=1)
                    self.assertEqual(check_standalone(dict(report, dependencies=verified), case),
                                     case != 'rocket' or count > 0)
                    verified['flareMismatch'] = 1
                    self.assertFalse(check_standalone(dict(report, dependencies=verified), case))
            deps['flareInputs'] += 1
            self.assertFalse(check_standalone(report, 'impact'))

    def test_map_pause_coverage(self):
        from scene_loop_audit import check_standalone
        scopes = {21: {3: 240}, 22: {10: 400}, 23: {12: 94}}
        deps = dict(billboard=120, overlayUploads=400, overlayQuads=400,
                    overlayRaw=100, overlayRects=300, overlayInputs=400, flareInputs=0,
                    flareVisible=0, flareDepth=120, flareDisabled=0, flareEmpty=0,
                    flareDim=0, flareMismatch=0, meshInputs=94, meshBegins=94,
                    meshEnds=94, meshDraws=94, plannedBegins=94, plannedEnds=94,
                    plannedDraws=94, mapRequests=94, mapPaused=26, mapMismatch=0)
        report = dict(frames=120, declined=0, programs_by_scope=scopes, dependencies=deps)
        self.assertTrue(check_standalone(report, 'derby', pause=True))
        self.assertFalse(check_standalone(report, 'derby'))
        for key in ('mapRequests', 'mapPaused', 'mapMismatch'):
            broken = dict(report, dependencies={**deps, key: deps[key]+1})
            self.assertFalse(check_standalone(broken, 'derby', pause=True))

    def test_dependency_windows(self):
        entry = '[FO2 LOOP] va=00557060 slot=4 shader=15 family=0 blend=5 result=queued count=1\n'
        stats = '[FO2 DEPENDENCIES] window=1 detail=2 billboard=1 treeWords=40 methods=0 rtNodes=7\n'
        end = '[FO2 LOOP WINDOW] id=1 frames=120 calls=1 ranges=0\n'
        first = entry + stats + end
        second = first.replace('window=1', 'window=2').replace('id=1', 'id=2')
        self.assertIsNone(summarize(entry + end)['dependencies'])
        self.assertEqual(summarize(first + second + stats.replace('window=1', 'window=3'))['dependencies'],
                         dict(detail=4, billboard=2, treeWords=80, methods=0, rtNodes=14))
        native = (first + second).replace('rtNodes=7', 'rtNodes=7 quads=13')
        self.assertEqual(summarize(native)['dependencies']['quads'], 26)
        detail = native.replace('treeWords=40', 'detailRecords=69 detailQuads=420 detailBatches=3')
        self.assertEqual(summarize(detail)['dependencies'],
                         dict(detail=4, billboard=2, detailRecords=138, detailQuads=840,
                              detailBatches=6, methods=0, rtNodes=14, quads=26))
        groups = summarize(detail.replace('methods=0', 'guestGroups=3'))['dependencies']
        self.assertEqual(groups['guestGroups'], 6)
        self.assertNotIn('methods', groups)
        rt = detail.replace('quads=13', 'quads=13 rtLists=120 rtDraws=300')
        self.assertEqual(summarize(rt)['dependencies']['rtLists'], 240)
        self.assertEqual(summarize(rt)['dependencies']['rtDraws'], 600)
        hud = rt.replace('rtDraws=300', 'rtDraws=300 overlayUploads=10 overlayQuads=32')
        self.assertEqual(summarize(hud)['dependencies']['overlayUploads'], 20)
        self.assertEqual(summarize(hud)['dependencies']['overlayQuads'], 64)
        measured = hud.replace('overlayQuads=32', 'overlayQuads=32 overlayInputs=10 flareInputs=4')
        self.assertEqual(summarize(measured)['dependencies']['flareInputs'], 8)
        self.assertEqual(summarize(measured)['dependencies']['overlayInputs'], 20)
        batched = measured.replace('flareInputs=4', 'flareInputs=4 overlayRaw=7 overlayRects=25')
        self.assertEqual(summarize(batched)['dependencies']['overlayRaw'], 14)
        self.assertEqual(summarize(batched)['dependencies']['overlayRects'], 50)
        meshes = batched.replace('overlayRects=25', 'overlayRects=25 meshInputs=12 meshBegins=12 meshEnds=12 meshDraws=20')
        self.assertEqual(summarize(meshes)['dependencies']['meshBegins'], 24)
        self.assertEqual(summarize(meshes)['dependencies']['meshDraws'], 40)
        planned = meshes.replace('meshDraws=20', 'meshDraws=20 plannedBegins=12 plannedEnds=12 plannedDraws=20')
        self.assertEqual(summarize(planned)['dependencies']['plannedDraws'], 40)
        self.assertNotIn('plannedBegins', summarize(meshes)['dependencies'])
        self.assertNotIn('meshDraws', summarize(batched)['dependencies'])
        for bad in (stats + first, first + first, entry + end + second, first.replace('methods=', 'bad=')):
            with self.assertRaises(ValueError):
                summarize(bad)

    def test_native_storage(self):
        row = ('[FO2 STORAGE] textures=72 cubes=3 surfaces=23 programs=0 layouts=44 '
               'blocks=0 geometry=6 legacy=0\n')
        self.assertEqual(native_storage(row)['textures'], 72)
        self.assertIsNone(native_storage(''))
        self.assertIsNone(native_storage(row.replace('legacy=0', 'legacy=1') + row))
        self.assertIsNone(native_storage(row.replace('surfaces=23', 'surfaces=0')))
        self.assertIsNone(native_storage(row.replace('legacy=0', '')))

    def test_direct_surface_activity(self):
        from check_native_races import check_direct_uploads
        row = ('[FO2 STORAGE] textures=72 cubes=3 surfaces=0 layouts=44 geometry=6 legacy=0\n'
               '[FO2 SURFACES] levels=0 targets=0 targetPairs=120 mipTargets=960 cubeTargets=0\n')
        storage = native_storage(row)
        self.assertIsNotNone(storage)
        for key in ('targetPairs=120', 'mipTargets=960', 'surfaces=0'):
            self.assertIsNone(native_storage(row.replace(key, key.split('=')[0]+'=0' if key!='surfaces=0' else '')))
        trace = row + '[FO2 D3DX] native src=15 pitch=512 filter=5 dst=15 128x128 upload=mip\n'
        self.assertTrue(check_direct_uploads(trace, storage))
        self.assertFalse(check_direct_uploads(row, storage))
        self.assertFalse(check_direct_uploads(trace, dict(storage, surfaces=1)))
        self.assertFalse(check_direct_uploads(trace+trace.replace('upload=mip', 'upload=surface'), storage))

    def test_derby_and_impact_geometry_and_draws(self):
        from scene_loop_audit import paired_projectors
        def camera(view, empty_shadow=None):
            lines = []
            for node in range(8):
                data = ('0,2 filtered=-1 vertices=0,6' if node == empty_shadow
                        else '1,2 filtered=3 vertices=9,6')
                lines.append(f'[FO2 PROJECTOR] view={view} node={node+1:08x} queries={data} blend=5,6 paused=0')
            shadows = 8 if empty_shadow is None else 7
            lines.append(f'[FO2 PROJECTOR DRAWS] view={view} shadow={shadows} modulate=8')
            return '\n'.join(lines) + '\n'

        log = camera(1) + camera(2, empty_shadow=0)
        counts = paired_projectors(log, 2)
        self.assertEqual(counts, {1: 16, 2: 15})
        report = dict(frames=2, projectors=counts, projections=counts, group_routes={'4/native': 31},
                      programs_by_scope={4: dict(counts)})
        for case in ('impact', 'derby'):
            with self.subTest(case=case):
                self.assertTrue(check_projections(report, case))
                self.assertFalse(check_projections(dict(report, projectors=None), case))
                self.assertFalse(check_projections(dict(report, group_routes={'4/native': 30}), case))
                self.assertFalse(check_projections(dict(report, programs_by_scope={4: {1: 15, 2: 16}}), case))
        self.assertFalse(check_projections(report, 'rocket'))
        # Derby can have a valid shadow while the Modulate query returns no triangles.
        modulate = log.replace('0,2 filtered=-1 vertices=0,6', '1,0 filtered=3 vertices=9,0').replace(
            'shadow=7 modulate=8', 'shadow=8 modulate=7')
        self.assertEqual(paired_projectors(modulate, 2), {1: 15, 2: 16})
        self.assertIsNone(paired_projectors(modulate.replace('1,0 filtered', '1,2 filtered'), 2))
        self.assertIsNone(paired_projectors(modulate.replace('1,0 filtered', '1,-1 filtered'), 2))
        self.assertIsNone(paired_projectors(modulate.replace('shadow=8 modulate=7', 'shadow=8 modulate=8'), 2))
        for before, after in [('queries=0', 'queries=-1'), ('queries=0', 'queries=1'),
                              ('vertices=9', 'vertices=0'), ('shadow=7', 'shadow=8'),
                              ('node=00000002', 'node=00000001'), ('modulate=8', 'modulate=7')]:
            with self.subTest(before=before):
                self.assertIsNone(paired_projectors(log.replace(before, after, 1), 2))
        # Zero triangles on a second car must fail even with matching draw totals.
        self.assertIsNone(paired_projectors(log + camera(3, empty_shadow=1), 3))
        self.assertIsNone(paired_projectors(log, 3))

    def test_extra_projection_is_counted(self):
        log = """[FO2 LOOP] va=00557060 slot=4 shader=15 family=0 blend=5 result=queued count=1000
[FO2 LOOP] va=00557060 slot=4 shader=15 family=0 blend=6 result=queued count=960
[FO2 GROUP ROUTE] slot=4 route=native count=1960
[FO2 RANGE] scope=4 program=1 accepted=1 count=960
[FO2 RANGE] scope=4 program=2 accepted=1 count=1000
[FO2 LOOP WINDOW] id=1 frames=120 calls=1960 ranges=1960
"""
        report = summarize(log)
        self.assertTrue(check_projections(report, 'rocket'))
        report['programs_by_scope'][4][2] -= 1
        self.assertFalse(check_projections(report, 'rocket'))

    def test_two_pass_slots(self):
        log = """[FO2 LOOP] va=00557320 slot=6 shader=0 family=0 blend=1 result=queued count=120
[FO2 LOOP] va=00557320 slot=19 shader=0 family=0 blend=1 result=group count=2
[FO2 GROUP ROUTE] slot=6 route=native count=118
[FO2 GROUP ROUTE] slot=6 route=geometry count=2
[FO2 RANGE] scope=6 program=3 accepted=1 count=240
[FO2 RANGE] scope=19 program=3 accepted=1 count=20
[FO2 RANGE] scope=21 program=3 accepted=1 count=5
[FO2 LOOP WINDOW] id=1 frames=120 calls=122 ranges=265
"""
        report = summarize(log)
        self.assertEqual(report['loops']['two_pass'], {'queued': 120, 'guest': 2})
        self.assertEqual(two_pass_ranges(report), {3: 260})
        self.assertEqual(report['group_routes'], {'6/native': 118, '6/geometry': 2})

    def test_outside_callers(self):
        log = """[FO2 LOOP] va=00557060 slot=4 shader=15 family=0 blend=5 result=queued count=120
[FO2 CALLER] program=3 target=1 count=240 stack=123,456,0,0,0,0
[FO2 RANGE] scope=21 program=3 accepted=1 count=240
[FO2 LOOP WINDOW] id=1 frames=120 calls=120 ranges=240
"""
        names = {0x123: 'draw', 0x456: 'caller'}
        self.assertEqual(summarize(log, names.get)['callers'], {'3/1/draw/caller': 240})
        with self.assertRaises(ValueError):
            summarize(log.replace('count=240 stack', 'count=239 stack'))

    def test_producer_windows(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work)/'windows'
            source = r'''
#include "runtime/guest/scene_loop_audit.h"
#include <cassert>
int main() {
    fo2guest::SceneLoopAudit audit;
    for (unsigned i=0;i<241;++i) {
        audit.boundary(); // inactive
        audit.active=true;
        audit.paused=i%120<26;
        if (!audit.paused || i==0) audit.mapInputs=audit.mapQueued=1;
        if (i%2) audit.flareDecision(0,0,0,0,0);
        else audit.flareDecision(4,4,4,255,3);
        if (!(i%2)) {
            audit.flareQuads=3;
            ++audit.dependencies.flareInputs;
            ++audit.flareQueued;
        }
        ++audit.loops[{0x557060,7,10,7,7,"material"}];
        ++audit.loops[{0x557060,1,3,1,0,"culled"}];
        ++audit.loops[{0x557140,17,26,17,0,"queued"}];
        auto outer=audit.exchange(0,0);
        assert(audit.slot==20);
        audit.slot=7;
        auto inner=audit.exchange(0,8);
        audit.slot=4;
        assert((inner&0xffffu)==8);
        audit.exchange(inner,2);
        assert(audit.slot==7);
        audit.ranges[{audit.slot,8,true}]+=4;
        audit.exchange(outer,8);
        assert(audit.slot==21);
        ++audit.ranges[{audit.slot,6,false}];
        audit.boundary();
    }
    assert(!audit.dependencies.flareMismatch);
    assert(!audit.dependencies.mapMismatch && audit.dependencies.mapPaused==1);
    audit.paused=false;
    audit.mapInputs=1;
    // Same total inputs and draws, but shifted into the wrong camera.
    audit.active=true;
    audit.flareDecision(4,1,1,2,1);
    audit.boundary();
    audit.active=true;
    audit.mapQueued=1;
    audit.flareDecision(0,0,0,0,0);
    ++audit.dependencies.flareInputs;
    ++audit.flareQueued;
    audit.boundary();
    assert(audit.dependencies.flareMismatch==2);
    assert(audit.dependencies.mapMismatch==2);
    audit.mapInputs=audit.mapQueued=2;
    audit.active=true;
    audit.boundary();
    assert(audit.dependencies.flareMismatch==3);
    assert(audit.dependencies.mapMismatch==3);

    fo2guest::SceneLoopAudit dim;
    dim.active=true;
    dim.flareDecision(3,5,5,1,0);
    dim.boundary();
    assert(dim.dependencies.flareDimVerified==1 && !dim.dependencies.flareMismatch);
    dim.active=true;
    dim.flareDecision(3,5,4,0,0); // incomplete list
    dim.boundary();
    dim.active=true;
    dim.flareDecision(3,5,5,2,0); // value 2 must pass
    dim.boundary();
    dim.active=true;
    dim.flareDecision(4,5,5,2,2);
    ++dim.dependencies.flareInputs;
    ++dim.flareQueued;
    dim.flareQuads=1; // accepted batch missing a visible quad
    dim.boundary();
    assert(dim.dependencies.flareDimVerified==1 && dim.dependencies.flareMismatch==3);
}
'''
            subprocess.run(['c++', '-std=c++17', '-I', ROOT, '-x', 'c++', '-', '-o', exe],
                           input=source, text=True, check=True)
            log = subprocess.run([exe], capture_output=True, check=True, text=True).stderr
        result = summarize(log)
        self.assertEqual(result['dependencies']['mapPaused'], 51)
        self.assertEqual(result['dependencies']['mapRequests'], 189)
        self.assertEqual(result['dependencies']['mapMismatch'], 0)
        self.assertEqual(result['dependencies']['flareVisible'], 120)
        self.assertEqual(result['dependencies']['flareDepth'], 120)
        self.assertEqual(result['dependencies']['flareMismatch'], 0)
        self.assertEqual(result['frames'], 240)
        self.assertEqual(result['entries'], 720)
        self.assertEqual(result['outcomes'], dict(guest=240, queued=240, culled=240))
        self.assertEqual(result['guest'], {'material/7/10/7/7/material': 240})
        self.assertEqual(result['loops']['driver'], {'queued': 240})
        self.assertEqual(result['accepted_programs'], {8: 960})
        self.assertEqual(result['accepted_scopes'], {7: 960})
        self.assertEqual(result['programs_by_scope'], {7: {8: 960}})
        self.assertEqual(result['declined'], 240)
        self.assertEqual(result['ranges'], 1200)
        for bad in (log.replace('calls=360', 'calls=361'), log.replace('ranges=600', 'ranges=5'),
                    log.replace('id=2', 'id=4'), log.replace('00557140', '00557141'),
                    log+'Capture disabled after read failure', ''):
            with self.assertRaises(ValueError):
                summarize(bad)
