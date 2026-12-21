"""Build topology regressions without invoking Docker or changing active settings."""
import contextlib
import importlib.util
import io
from pathlib import Path
import threading
import unittest
from unittest.mock import Mock, call, patch

spec = importlib.util.spec_from_file_location(
    'shire_build', Path(__file__).with_name('shire-build.py'))
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


class CliTopologyTests(unittest.TestCase):
    def setUp(self):
        # These assert the serial order; SHIRE_BUILD_SERIAL=1 selects it. ConcurrentBuildTests cover the rest.
        patcher = patch.object(build, 'SERIAL', True)
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_build(self, config):
        operations = Mock()
        with contextlib.ExitStack() as stack:
            stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
            stack.enter_context(patch.object(build, 'get_build_dirs', return_value={}))
            for name in ('build_42', 'build_simulith', 'build_component_sim',
                         'build_simulith_director_and_server', 'build_component_cli'):
                operations.attach_mock(stack.enter_context(patch.object(build, name)), name)
            build.build_cli(config)
        return operations.mock_calls

    def test_eps_cli_builds_consumers_before_packaging_director(self):
        config = {'global': {'build': {'cli': [{'name': 'eps'}]}},
                  'mission_cfg': {'components': [
                      {'name': n} for n in ('adcs', 'demo', 'eps', 'radio')]}}
        self.assertEqual(self.run_build(config), [
            call.build_42(config, {}), call.build_simulith(config, {}),
            call.build_component_sim('adcs', {}), call.build_component_sim('demo', {}),
            call.build_component_sim('eps', {}), call.build_component_sim('radio', {}),
            call.build_simulith_director_and_server(config, {}),
            call.build_component_cli('eps', {})])

    def test_spacecraft_topology_wins_and_explicit_cli_is_included_once(self):
        config = {'global': {'build': {'cli': [{'name': 'eps'}, {'name': 'demo'}]}},
                  'mission_cfg': {'components': [{'name': 'radio'}]},
                  'spacecraft_cfg': {'components': [{'name': 'demo'}]}}
        calls = self.run_build(config)
        self.assertEqual([c for c in calls if c[0] == 'build_component_sim'], [
            call.build_component_sim('demo', {}), call.build_component_sim('eps', {})])
        self.assertEqual([c for c in calls if c[0] == 'build_component_cli'], [
            call.build_component_cli('eps', {}), call.build_component_cli('demo', {})])

    def test_no_cli_clients_performs_no_build(self):
        self.assertEqual(self.run_build({}), [])

    def test_sim_build_includes_42_and_configured_devices_before_runtime_packaging(self):
        config = {'spacecraft_cfg': {'components': [{'name': 'demo'}, {'name': 'radio'}]}}
        operations = Mock()
        with contextlib.ExitStack() as stack:
            stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
            stack.enter_context(patch.object(build, 'get_build_dirs', return_value={}))
            for name in ('build_42', 'build_simulith', 'build_component_sim',
                         'build_simulith_director_and_server', 'build_fsw'):
                operations.attach_mock(stack.enter_context(patch.object(build, name)), name)
            build.build_sim(config)
        self.assertEqual(operations.mock_calls, [
            call.build_42(config, {}), call.build_simulith(config, {}),
            call.build_component_sim('demo', {}), call.build_component_sim('radio', {}),
            call.build_simulith_director_and_server(config, {})])


class ConcurrentBuildTests(unittest.TestCase):
    def setUp(self):
        patcher = patch.object(build, 'SERIAL', False)
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_all(self, config, names, **kwargs):
        operations = Mock()
        with contextlib.ExitStack() as stack:
            stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
            stack.enter_context(patch.object(build, 'get_build_dirs', return_value={}))
            for name in names:
                operations.attach_mock(stack.enter_context(patch.object(build, name)), name)
            build.build_all(config) if kwargs.get('everything') else build.build_sim(config)
        return operations.mock_calls

    def test_compiles_overlap_but_images_keep_their_order(self):
        config = {'spacecraft_cfg': {'components': [{'name': 'demo'}, {'name': 'radio'}]}}
        names = ('build_42', 'build_simulith', 'build_component_sim', 'compile_fsw', 'package_fsw',
                 'build_simulith_director_and_server', 'build_gsw')
        calls = self.run_all(config, names, everything=True)
        compiled = {'build_simulith', 'build_component_sim', 'compile_fsw'}
        # 42 first, then every compile in any order, then the image steps in the serial order.
        self.assertEqual(calls[0], call.build_42(config, {}))
        self.assertEqual({c[0] for c in calls[1:5]}, compiled)
        self.assertEqual(sorted(c[1] for c in calls[1:5] if c[0] == 'build_component_sim'),
                         [('demo', {}), ('radio', {})])
        self.assertEqual(calls[5:], [call.build_simulith_director_and_server(config, {}),
                                     call.package_fsw(config), call.build_gsw(config)])

    def test_standalone_sim_build_does_not_compile_flight_software(self):
        config = {'spacecraft_cfg': {'components': [{'name': 'demo'}]}}
        calls = self.run_all(config, ('build_42', 'build_simulith', 'build_component_sim', 'compile_fsw',
                                      'build_simulith_director_and_server'))
        self.assertNotIn('compile_fsw', [c[0] for c in calls])
        self.assertEqual(calls[-1], call.build_simulith_director_and_server(config, {}))

    def test_a_failed_task_lets_the_others_finish_and_then_fails_the_build(self):
        finished = []
        release = threading.Event()

        def failing():
            release.set()
            raise SystemExit(1)

        def slow():
            release.wait(5)
            finished.append('slow')

        output = io.StringIO()
        with contextlib.redirect_stdout(output), patch.object(build, 'available_jobs', return_value=8), \
                self.assertRaises(SystemExit):
            build.run_tasks([('bad', failing, False), ('good', slow, False)])
        self.assertEqual(finished, ['slow'])
        self.assertIn('bad: FAILED', output.getvalue())
        self.assertIn('good: done', output.getvalue())

    def test_heavy_task_keeps_the_job_budget_and_light_tasks_share_a_quarter(self):
        seen = {}

        def record(label):
            return lambda: seen.__setitem__(label, build._task.jobs)

        with contextlib.redirect_stdout(io.StringIO()), patch.object(build, 'available_jobs', return_value=20):
            build.run_tasks([('fsw', record('fsw'), True), ('a', record('a'), False), ('b', record('b'), False),
                             ('c', record('c'), False), ('d', record('d'), False), ('e', record('e'), False)])
        self.assertEqual(seen, {'fsw': 20, 'a': 1, 'b': 1, 'c': 1, 'd': 1, 'e': 1})

    def test_task_output_is_printed_as_one_block_and_serial_mode_prints_directly(self):
        def task():
            with patch.object(build.subprocess, 'run',
                              return_value=Mock(returncode=0, stdout='compiled\n', stderr='')):
                build.run_make('build-sim', cwd='/tmp', in_docker=False)

        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            build.run_tasks([('one', task, False), ('two', task, False)])
        text = output.getvalue()
        self.assertEqual(text.count('----- one: done -----'), 1)
        self.assertEqual(text.count('compiled'), 2)
        with patch.object(build, 'SERIAL', True), contextlib.redirect_stdout(io.StringIO()) as direct:
            build.run_tasks([('one', task, False), ('two', task, False)])
        self.assertNotIn('-----', direct.getvalue())


if __name__ == '__main__':
    unittest.main()
