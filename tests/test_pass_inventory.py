import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from pass_inventory import capture_lines, check_buffers, check_phase, dependencies, frames, summarize, verify_geometry_windows, verify_object_graph, verify_opaque_order, verify_live_graph, verify_plans


class PassInventoryTest(unittest.TestCase):
    def test_hud_inputs(self):
        events = ['atmosphere-copy|1,||3,|graph-atmosphere-copy,',
                  'draw|3,2,||1,|graph-atmosphere,atmosphere,',
                  'pre-hud|1,||4,|graph-pre-hud,',
                  'draw|5,|1,|1,|hud,graph-screen,graph-hud,',
                  'draw|4,||6,|graph-trace,', 'draw|4,6,||7,|graph-composite,']
        def check(records):
            line = f'[FO2 PASS INVENTORY] frame=1 race=1 count={len(records)} ' + ';'.join(records)
            summarize([line], require_geometry=True)
        check(events)
        check(events[2:])
        check(events[:2]+[events[3]])
        for i, old, new in [(1, '3,2,', '3,'), (1, '3,2,', '2,'), (2, 'graph-pre-hud,', ''),
                            (3, 'graph-screen,', ''), (3, '|1,|1,', '|2,|1,'), (4, '4,', '1,'),
                            (5, '4,6,', '6,')]:
            with self.subTest(i=i, new=new), self.assertRaises(ValueError):
                check(events[:i]+[events[i].replace(old,new)]+events[i+1:])
        with self.assertRaises(ValueError):
            check(events[:2]+[events[3],events[2]]+events[4:])

    def test_effect_graph_inputs(self):
        trace = ('[FO2 PASS INVENTORY] frame=1 race=1 count=6 '
                 'hdr|||21,22,|graph-sprite,sprites,graph-additive,blend,graph-transparent,graph-pool,water,;'
                 'water-z|22,||192,|graph-water-copy,;draw||191,192,|191,192,|graph-water-surface,;'
                 'water-color|21,||194,|graph-water-copy,;'
                 'draw|191,192,||4,|graph-water-trace,graph-trace,;'
                 'draw|191,192,194,||5,|graph-water-composite,graph-composite,')
        summarize([trace], require_geometry=True)
        for removed in ('blend,', 'graph-water-copy,', 'graph-water-surface,', 'graph-trace,',
                        '191,192,194,', 'draw|191,192,||4,'):
            with self.subTest(removed=removed), self.assertRaises(ValueError):
                summarize([trace.replace(removed, 'draw|191,||4,' if removed.startswith('draw') else '')],
                          require_geometry=True)

    def test_in_place_and_repeated_versions(self):
        # The second blur consumes the first and replaces the highlights.
        trace = ('[FO2 PASS INVENTORY] frame=33 race=1 count=5 '
                 'extract|9,||1,|;blur-x|1,||2,|;blur-y|2,||1,|;'
                 'overlay||1,|1,|blend,hud,;present|1,|||')
        number, phase, passes = next(frames([trace]))
        self.assertEqual((number, phase), (33, 'race'))
        self.assertCountEqual(dependencies(passes), [
            ('RAW', -1, 0, 9), ('RAW', 0, 1, 1), ('RAW', 1, 2, 2),
            ('WAW', 0, 2, 1), ('WAR', 1, 2, 1),
            ('RAW', 2, 3, 1), ('WAW', 2, 3, 1), ('RAW', 3, 4, 1)])
        self.assertEqual(summarize([trace])['race']['tags'], {'blend': 1, 'hud': 1})

    def test_frame_local_ids_and_wait_boundaries(self):
        report = summarize([
            'unrelated message',
            '[FO2 PASS INVENTORY] frame=1 race=0 count=1 clear|||1,|',
            '[FO2 PASS INVENTORY] frame=2 race=1 count=4 read|1,|||;wait||||;copy|1,|||;clear|||1,|'])
        self.assertEqual(report['race']['hazards'], {'WAR': 2})
        self.assertEqual(report['race']['imports'], {'read': 1, 'copy': 1})
        self.assertEqual(report['frontend']['passes'], {'clear': 1})

    def test_requested_mode_must_run(self):
        report = summarize([
            '[FO2 PASS INVENTORY] frame=1 race=1 count=6 '
            'hdr|||1,|;camera-motion|||2,|;resolve|1,||3,|;taa|2,3,||4,|;'
            'draw|4,||5,|hud,;present|5,|||'])['race']
        self.assertTrue(check_phase(report, 'taa'))
        self.assertFalse(check_phase(report, 'ssr'))
        self.assertFalse(check_phase(report, 'standard'))
        del report['edges']['resolve -> taa (RAW)']
        self.assertFalse(check_phase(report, 'taa'))

    def test_frame_plan_must_match_every_version_and_pass(self):
        inventory = ('[FO2 PASS INVENTORY] frame=12 race=1 count=3 '
                     'sample|2,|||;clear|||2,|;overlay||2,|2,|')
        graph = ('[FO2 FRAME PLAN] frame=12 count=3 edges='
                 'R-,0,2,0;A0,1,2,0;R1,2,2,1;W1,2,2,1;')
        self.assertEqual(verify_plans([inventory, graph]), {'frames': 1, 'edges': 4})
        for bad in ([inventory], [graph], [inventory, inventory, graph],
                    [inventory, graph.replace('count=3', 'count=2')],
                    [inventory, graph.replace('frame=12', 'frame=13')],
                    [inventory, graph.replace('R1,2,2,1', 'R1,2,2,0')],
                    [inventory, graph.replace('A0,1,2,0;', '')]):
            with self.assertRaises(ValueError):
                verify_plans(bad)

    def test_only_intentional_stop_can_drop_a_partial_tail(self):
        pair = ('[FO2 PASS INVENTORY] frame=1 race=1 count=1 submit||||\n'
                '[FO2 FRAME PLAN] frame=1 count=1 edges=\n')
        partial = '[FO2 PASS INVENTORY] frame=2 race=1 count=1 submit||||\n[FO2 FRAME PLAN] frame=2 co'
        lines, omitted = capture_lines(pair+partial, stopped=True)
        self.assertTrue(omitted)
        self.assertEqual(verify_plans(lines)['frames'], 1)
        for text, stopped in ((pair+partial, False), (pair+partial+'\n', True),
                              (partial+'\n'+pair, True)):
            with self.assertRaises(ValueError):
                verify_plans(capture_lines(text, stopped)[0])

    def test_truncated_trace_is_rejected(self):
        for line in ('bad', 'frame=1 race=0 count=2 clear|||1,|', 'frame=1 race=0 count=1 draw|2'):
            with self.assertRaises(ValueError):
                summarize(['[FO2 PASS INVENTORY] ' + line])

    def test_schedule_matches_independent_levels_and_history_boundaries(self):
        inventory = ('[FO2 PASS INVENTORY] frame=9 race=1 count=6 '
                     'clear|||1,|;sample|1,|||;sun|||2,|;HDR exposure|||3,|;clear|||4,|;submit||||')
        plan = '[FO2 FRAME PLAN] frame=9 count=6 waves=0,2/1/3/4/5 edges=R0,1,1,1;'
        result = verify_plans([inventory, plan], require_schedule=True)
        self.assertEqual(result, dict(frames=1, edges=1, passes=6, waves=5, max_width=2, reordered_frames=1))
        for bad in ('0/1/2/3/4/5', '0,1,2/3/4/5', '0,2,4/1/3/5', '0,2/1/3/4,5',
                    '0,2/1/3/5', '0,2/1/3/4/4', '2,0/1/3/4/5'):
            with self.assertRaises(ValueError):
                verify_plans([inventory, plan.replace('0,2/1/3/4/5', bad)])
        old = plan.replace(' waves=0,2/1/3/4/5', '')
        with self.assertRaises(ValueError):
            verify_plans([inventory, old], require_schedule=True)
        with self.assertRaises(ValueError):
            verify_plans([inventory, plan, inventory, old])

    def test_buffer_publication_and_reuse(self):
        line = ('[FO2 PASS INVENTORY] frame=1 race=1 count=4 '
                'cpu-upload|||3,|;draw||||constant,vertex,|3,4,;'
                'cpu-upload|||3,|;hdr||||index,inline,|3,')
        report = summarize([line])['race']
        self.assertEqual(report['buffer_hazards'], {'import': 1, 'RAW': 2, 'WAW': 1, 'WAR': 1})
        self.assertTrue(check_buffers(report, 'standard'))
        self.assertFalse(check_buffers(report, 'taa'))
        for bad in (line.replace('vertex,|3,4,', 'vertex,|4,'),
                    line.replace('draw||||', 'draw|4,|||'),
                    line.replace('cpu-upload|||3,|', 'cpu-upload||||')):
            with self.assertRaises(ValueError):
                summarize([bad])

    def test_disjoint_uploads_and_later_cached_read(self):
        line = ('[FO2 PASS INVENTORY] frame=1 race=1 count=5 '
                'cpu-upload|||3,|;draw||||vertex,|3,|W1:3,;'
                'cpu-upload|||4,|;hdr||||constant,|4,|W1:4,;'
                'motion||||previous,|3,4,|R1:3:4,')
        report = summarize([line])['race']
        self.assertEqual(report['whole_pages'], {'RAW': 3, 'WAW': 1, 'WAR': 1})
        self.assertEqual(report['page_ranges'], {'RAW': 4})
        for bad in (line.replace('R1:3:4', 'R2:3:4'), line.replace('W1:3', 'W1:4'),
                    line.replace('W1:4', 'X1:4'), line.replace('R1:3:4', 'R1:3:3'),
                    line.replace('cpu-upload|||4,|;', '').replace('count=5', 'count=4')):
            with self.assertRaises(ValueError):
                summarize([bad])

    def test_post_execution_is_required_only_for_the_live_audit(self):
        old = '[FO2 PASS INVENTORY] frame=1 race=1 count=1 resolve|2,||3,|'
        self.assertEqual(summarize([old])['race']['frames'], 1)
        marked = old + 'post-graph,'
        self.assertEqual(summarize([marked], require_post=True)['race']['tags']['post-graph'], 1)
        for bad in [old, marked.replace('resolve', 'draw')]:
            with self.assertRaises(ValueError):
                summarize([bad], require_post=True)

    def test_post_output_route(self):
        def route(extra):
            events = ['hdr|||1,|', 'resolve|1,||2,|'] + extra + ['draw|2,||4,|hud,', 'present|4,|||']
            return summarize([f'[FO2 PASS INVENTORY] frame=1 race=1 count={len(events)} ' +
                              ';'.join(events)])['race']
        direct = route([])
        scaled = route(['fx-scale|2,||3,|', 'fx-restore|3,||2,|'])
        self.assertTrue(check_phase(direct, 'direct'))
        self.assertFalse(check_phase(direct, 'fx'))
        self.assertTrue(check_phase(scaled, 'fx'))
        self.assertFalse(check_phase(scaled, 'direct'))
        self.assertFalse(check_phase(route(['fx-restore|2,||3,|']), 'fx'))

    def test_opaque_order(self):
        row = '[FO2 OPAQUE ORDER] enabled=1 eligible=9 moves=1 before=8 after=6 pipelines=1 textures=1 constants=0'
        frame = '[FO2 LIVE GRAPH] frame=1'
        result = verify_opaque_order([row, frame], True)
        self.assertEqual((result['moves'], result['textures']), (1, 1))
        for bad in (row.replace('enabled=1', 'enabled=0'), row.replace('moves=1', 'moves=0'),
                    row.replace('textures=1', 'textures=0'), row.replace('after=6', 'after=9')):
            with self.assertRaises(ValueError):
                verify_opaque_order([bad, frame], True)

    def test_object_graph(self):
        row = ('[FO2 OBJECT GRAPH] groups=1 singles=2 objects=5 uploads=1 prepared=5 '
               'issued=5 applied=1 published=1 segments=4 batched=3')
        frame = '[FO2 LIVE GRAPH] frame=1'
        result = verify_object_graph([row, frame, row, frame, row])
        self.assertEqual((result['frames'], result['issued'], result['published']), (2, 10, 2))
        for lines in ([frame], [row, row, frame], [row.replace('issued=5', 'issued=4'), frame],
                      [row.replace('applied=1', 'applied=0'), frame],
                      [row.replace('published=1', 'published=2'), frame]):
            with self.assertRaises(ValueError):
                verify_object_graph(lines)

    def test_geometry_windows(self):
        report = '[FO2 GEOMETRY WINDOW] windows=3 packets=7 grouped=6 max=4 issued=7'
        frame = '[FO2 LIVE GRAPH] frame=1'
        result = verify_geometry_windows([report, frame, report, frame])
        self.assertEqual((result['packets'], result['grouped'], result['maximum']), (14, 12, 4))
        for bad in (report.replace('issued=7', 'issued=6'), report.replace('max=4', 'max=33'),
                    report.replace('grouped=6', 'grouped=1'), report.replace('max=4', 'max=5')):
            with self.assertRaises(ValueError):
                verify_geometry_windows([bad, frame])
        with self.assertRaises(ValueError):
            verify_geometry_windows([frame])

    def test_live_transfers(self):
        actual = ('[FO2 PASS INVENTORY] frame=3 race=0 count=2 '
                  'draw|1,|2,|2,|graph-copy,blit,;readback|2,|||graph-readback,')
        live = ('[FO2 LIVE GRAPH] frame=3 race=0 nodes=6 edges=7 scene=0 overlay=0 shadows=0 '
                'transfers=0 buffers=3 textures=1 copies=1 reads=1 replay=0')
        stats = verify_live_graph([actual, live])
        self.assertEqual((stats['copies'], stats['readbacks'], stats['texture_edges']), (1, 1, 1))
        pages = ('[FO2 PASS INVENTORY] frame=3 race=0 count=2 '
                 'cpu-upload|||3,4,|;hdr||||vertex,|3,4,|W1:3,W2:4,')
        with self.assertRaises(ValueError):
            verify_live_graph([pages, live.replace('copies=1 reads=1', 'copies=0 reads=0').replace('buffers=3', 'buffers=1')])
        for field in ('copies', 'reads'):
            with self.assertRaises(ValueError):
                verify_live_graph([actual, live.replace(field+'=1', field+'=0')])

    def test_dispatch_coverage(self):
        actual = ('[FO2 PASS INVENTORY] frame=1 race=1 count=2 '
                  'draw|||1,|graph-stream,;snapshot|1,||2,|graph-snapshot,')
        live = ('[FO2 LIVE GRAPH] frame=1 race=1 nodes=6 edges=7 scene=0 overlay=0 shadows=0 '
                'transfers=0 buffers=1 textures=1 copies=0 reads=0 replay=0 '
                'waves=3 encoded=5 width=3 moved=2 deferred=1 streams=1 direct=2 segments=2')
        stats = verify_live_graph([actual, live])
        self.assertEqual((stats['dispatched_frames'], stats['streams'], stats['direct'], stats['segments']),
                         (1, 1, 2, 2))
        for tag in ('graph-stream,', 'graph-snapshot,'):
            with self.assertRaises(ValueError):
                verify_live_graph([actual.replace(tag, ''), live])
        with self.assertRaises(ValueError):
            verify_live_graph([actual, live.replace('direct=2', 'direct=1')])

    def test_whole_frame_schedule(self):
        actual = '[FO2 PASS INVENTORY] frame=1 race=0 count=1 clear|||1,|'
        live = ('[FO2 LIVE GRAPH] frame=1 race=0 nodes=6 edges=7 scene=0 overlay=0 shadows=0 '
                'transfers=0 buffers=1 textures=1 copies=0 reads=0 replay=0 '
                'waves=3 encoded=5 width=3 moved=2 deferred=1')
        stats = verify_live_graph([actual, live])
        self.assertEqual((stats['planned_frames'], stats['merged_frames'], stats['max_width'],
                          stats['deferred'], stats['moved']), (1, 1, 3, 1, 2))
        for field in ('waves=3', 'encoded=5', 'width=3', 'moved=2'):
            with self.assertRaises(ValueError):
                verify_live_graph([actual, live.replace(field, field[:-1]+'1')])

    def test_live_graph(self):
        actual = '[FO2 PASS INVENTORY] frame=3 race=1 count=3 sun|||1,|;hdr|1,||2,|;resolve|2,||3,|'
        live = '[FO2 LIVE GRAPH] frame=3 race=1 nodes=5 edges=8 scene=1 overlay=1 shadows=1'
        self.assertEqual(verify_live_graph([actual, live])['scene_frames'], 1)
        self.assertEqual(verify_live_graph([actual, live])['storage_transfers'], 0)
        storage = verify_live_graph([actual, live + ' transfers=2'])
        self.assertEqual((storage['shared_frames'], storage['storage_transfers']), (1, 2))
        menu = '[FO2 PASS INVENTORY] frame=3 race=0 count=2 clear|||1,|;draw||1,|1,|graph-overlay,'
        with self.assertRaises(ValueError):
            verify_live_graph([menu, live.replace('race=1', 'race=0').replace('overlay=1', 'overlay=0')])
        pair = ('[FO2 PASS INVENTORY] frame=4 race=0 count=1 submit||||\n'
                '[FO2 FRAME PLAN] frame=4 count=1 waves=0 edges=\n')
        text = live + '\n' + pair
        self.assertEqual(capture_lines(text, stopped=True), ([live], True))
        self.assertFalse(capture_lines(text)[1])
        self.assertFalse(capture_lines(pair, stopped=True)[1])
        with self.assertRaises(ValueError):
            capture_lines(text.replace('waves=0', 'waves=1'), stopped=True)
        partial = menu + '\n[FO2 FRAME PLAN] frame=3\n[FO2 LIVE GRAPH] frame='
        self.assertEqual(capture_lines(partial, stopped=True), ([], True))
        for lines in ([actual], [live], [actual, live, live], [actual, live.replace('race=1', 'race=0')],
                      [actual, live.replace('scene=1', 'scene=0')], [actual, live.replace('shadows=1', 'shadows=0')]):
            with self.assertRaises(ValueError):
                verify_live_graph(lines)

    def test_geometry_graph_coverage(self):
        def audit(event):
            line = '[FO2 PASS INVENTORY] frame=1 race=1 count=1 ' + event
            summarize([line], require_geometry=True)
        audit('hdr|3,|1,2,|1,2,|mesh,body,graph-geometry,graph-probe,')
        audit('water-depth|2,|1,|1,|puddle,graph-geometry,graph-water,')
        for event in ('hdr|||1,|mesh,', 'hdr|||1,|graph-geometry,',
                      'hdr|||1,|mesh,graph-geometry,graph-material,',
                      'hdr|||1,|mesh,graph-geometry,graph-probe,',
                      'hdr|2,||1,|puddle,graph-geometry,graph-water,',
                      'water-depth|||1,|puddle,graph-geometry,graph-water,'):
            with self.assertRaises(ValueError):
                audit(event)

    def test_scene_graph_coverage(self):
        def audit(event):
            line = '[FO2 PASS INVENTORY] frame=1 race=1 count=1 ' + event
            summarize([line], require_post=True, require_presentation=True)
        for event in ('sun|||1,|graph-sun,', 'cube-face|||2,3,|graph-cube,',
                      'camera-motion|1,||2,|post-graph,', 'object-motion||1,2,|1,2,|post-graph,'):
            audit(event)
            with self.assertRaises(ValueError):
                audit(event.rsplit('|', 1)[0] + '|')
        with self.assertRaises(ValueError):
            audit('cube-face|||2,|graph-cube,')

    def test_presentation_sources_and_curtain(self):
        def audit(*events):
            line = f'[FO2 PASS INVENTORY] frame=1 race=1 count={len(events)} ' + ';'.join(events)
            return summarize([line], require_presentation=True)
        trace = 'draw|1,2,||3,|ssr,graph-trace,'
        composite = 'draw|1,2,3,||4,|composite,graph-composite,overlay,graph-overlay,'
        capture = 'readback|4,|||graph-capture,'
        blit = 'draw|4,||5,|blit,graph-display,'
        present = 'present|5,|||'
        audit(trace, composite, capture, blit, present)
        audit('draw|1,||4,|graph-debug,', capture, 'draw|9,||5,|blit,graph-curtain,', present)
        audit(blit, present)
        for events in [(trace, blit, present), (composite, blit, present),
                       (trace, composite.replace('3,', '8,'), blit, present),
                       (trace, composite, capture.replace('4,', '8,'), blit, present),
                       (capture, blit.replace('4,', '8,'), present),
                       (blit, capture, present), (blit, present, present),
                       (blit, present.replace('5,', '9,')), (blit,)]:
            with self.assertRaises(ValueError):
                audit(*events)
