import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_native_races import buffer_windows, check_gpu


class CapabilitiesTest(unittest.TestCase):
    def test_common_render_state_and_materials(self):
        with tempfile.TemporaryDirectory() as work:
            for name in ('raster_pass_check', 'pass_audit_check', 'scene_post_gate_check', 'frame_plan_check', 'scene_frame_graph_check', 'render_common_check', 'render_water_draw_check', 'guest_graphics_state_check',
                         'scene_shader_bindings_check', 'scene_frontend_check', 'scene_overlay_batch_check'):
                with self.subTest(name=name):
                    exe = Path(work) / name
                    source = Path(__file__).with_name(name + '.cpp')
                    subprocess.run(['c++', '-std=c++17', source, '-o', exe], check=True)
                    subprocess.run([exe], check=True)

    def test_upload_ranges(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'ranges'
            source = Path(__file__).with_name('render_upload_ranges_check.cpp')
            subprocess.run(['c++', '-std=c++17', source, '-o', exe], check=True)
            subprocess.run([exe], check=True)

    def test_geometry_and_instancing(self):
        with tempfile.TemporaryDirectory() as work:
            for name in ('render_geometry_copies_check', 'scene_reader_check', 'scene_sort_check', 'scene_node_mirror_check', 'scene_instance_audit_check', 'scene_primary_queues_check', 'render_instance_batch_check', 'render_static_batch_check', 'render_sprite_quad_check'):
                with self.subTest(name=name):
                    exe = Path(work) / name
                    source = Path(__file__).with_name(name + '.cpp')
                    subprocess.run(['c++', '-std=c++17', source, '-o', exe], check=True)
                    subprocess.run([exe], check=True)

    def test_static_mesh_lifetime_gles2(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'scene_static_path_check'
            source = Path(__file__).with_name('scene_static_path_check.cpp')
            subprocess.run(['c++', '-std=c++17', '-DFO2_GLES2', source, '-o', exe], check=True)
            subprocess.run([exe], check=True)

    def test_scene_visibility(self):
        with tempfile.TemporaryDirectory() as work:
            for name in ('scene_auxiliary_check', 'scene_sector_check', 'scene_moving_index_check', 'scene_view_camera_check', 'scene_ground_query_check', 'scene_view_traversal_check', 'scene_visibility_check', 'scene_shadow_check', 'scene_track_check', 'scene_track_selection_check', 'scene_tree_lod_check', 'scene_billboard_check',
                         'scene_shadow_gather_check', 'scene_pose_check', 'offcamera_car_scene_check'):
                with self.subTest(name=name):
                    exe = Path(work) / name
                    source = Path(__file__).with_name(name + '.cpp')
                    subprocess.run(['c++', '-std=c++17', source, '-o', exe], check=True)
                    subprocess.run([exe], check=True)

    def test_material_reuse(self):
        with tempfile.TemporaryDirectory() as work:
            for name in ('scene_environment_check', 'state_keys_check', 'render_material_group_check', 'group_execution_check', 'render_material_fifo_check',
                         'scene_pipeline_state_check', 'scene_draw_state_check',
                         'scene_buffer_bindings_check', 'scene_material_record_check',
                         'scene_command_queue_check'):
                with self.subTest(name=name):
                    exe = Path(work) / name
                    source = Path(__file__).with_name(name + '.cpp')
                    subprocess.run(['c++', '-O2', '-std=c++17', source, '-o', exe], check=True)
                    subprocess.run([exe], check=True)

    def test_upload_windows(self):
        def line(frame, racing):
            return (f'[FO2 BUFFERS] frame={frame} racing={racing} pooled=1 creates=2 '
                    'pages=3 reused=4 bytes=1200 hits=5 saved=600\n')
        log = line(120, 0) + line(240, 1) + line(360, 1) + line(600, 1) + line(720, 0)
        self.assertEqual(buffer_windows(log, True), [[2, 3, 4, 1200, 5, 600]])
        self.assertFalse(buffer_windows(log, False))

    def test_target_profiles(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'profiles'
            source = Path(__file__).with_name('render_profiles_check.cpp')
            subprocess.run(['c++', '-std=c++17', source, '-o', exe], check=True)
            subprocess.run([exe], check=True)

    def test_texture_selection(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'capabilities'
            source = Path(__file__).with_name('render_capabilities_check.cpp')
            subprocess.run(['c++', '-std=c++17', source, '-o', exe], check=True)
            subprocess.run([exe], check=True)

    def test_device_log(self):
        line = '[FO2 GPU] bc123=1 astc4x4=1 rt_api=1 unified=1 max_buffer=4096 use_bc=1 allow_astc=1'
        disabled = line.replace('use_bc=1', 'use_bc=0')
        self.assertEqual(check_gpu(line, False), (True, True))
        self.assertEqual(check_gpu(disabled, True), (True, False))
        self.assertEqual(check_gpu(disabled.replace('bc123=1', 'bc123=0'), False), (True, False))
        for log in ('', disabled, line.replace('allow_astc=1', 'allow_astc=0'), line.replace('bc123=1', 'bc123=0')):
            self.assertEqual(check_gpu(log, False), (False, False))
        self.assertEqual(check_gpu(line, True), (False, False))

    def test_rt_audit_requires_real_trace_and_cpu_pixels(self):
        from check_native_races import rt_frames
        gpu = '[FO2 GPU] bc123=1 astc4x4=1 rt_api=1 unified=1 max_buffer=4096 use_bc=0 allow_astc=0'
        self.assertEqual(check_gpu(gpu, False, rt=True), (True, False))
        for flag in ('rt_api=1', 'use_bc=0', 'allow_astc=0'):
            self.assertFalse(check_gpu(gpu.replace(flag, flag[:-1] + str(1-int(flag[-1]))), False, rt=True)[0])
        trace = '[FO2 RT WATER] frame=690 same-frame, triangles=77, 240x135 rays: secondary=8 hit=4 offscreen=3'
        self.assertEqual(rt_frames(trace), [690])
        for token in ('hit=4', 'triangles=77', 'secondary=8'):
            self.assertEqual(rt_frames(trace.replace(token, token.split('=')[0] + '=0')), [])
