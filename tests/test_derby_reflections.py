import json
from pathlib import Path
import tempfile
import unittest

from scripts.summarize_derby_reflections import measure, read_image, summarize


class PuddleReflectionTest(unittest.TestCase):
    def test_mixed_footprints_dry_pixels_and_contrast_threshold(self):
        # Four rays sampled at pixels 1, 3, 5 and 7. Only the left pair
        # and the last ray are cars. The final receiver is dry.
        wet = bytes([0, 0, 0, 255])*7 + bytes(4)
        after = bytes(v for color in [0, 2, 4, 99, 99, 99, 99, 99] for v in (0, color, 0))
        result, image = measure((8, 1), (4, 1), bytes([2, 2, 1, 2]), wet, bytes(24), after)
        self.assertEqual(result, dict(car_material_rays_on_water=2, water_pixels_with_only_car_samples=3,
                                      changed_pixels=2, changed_pixels_at_least_3_levels=1, max_channel_delta=4))
        self.assertEqual(image, bytes([0, 16, 32, 0, 0, 0, 0, 0]))

    def test_incomplete_and_stale_marks_are_unavailable(self):
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp)
            (run/'run-info.txt').write_text('test_scene=derby-puddle\nreflection_mode=rt\n')
            slot = run/'marks/slot-0'
            capture = slot/'reflection/slot-2'
            capture.mkdir(parents=True)
            (slot/'mark.json').write_text(json.dumps(dict(id=9, captured_renderer_frame=10,
                                                          reflection_ready=True, ssr_enabled=True, debug_view='ssr')))
            self.assertIn('unavailable', summarize(run)[0])
            (capture/'inspection.json').write_text(json.dumps(dict(rt_same_frame_compared=True, frame=10, rt_source_frame=9)))
            self.assertIn('unavailable', summarize(run)[0])
            image = capture/'rt-hit-source.pgm'
            image.write_bytes(b'P5\n2 1\n255\n\x0a\x20')
            self.assertEqual(read_image(image, b'P5', 1), ((2, 1), bytes([10, 32])))


if __name__ == '__main__':
    unittest.main()
