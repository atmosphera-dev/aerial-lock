#!/usr/bin/env python3
"""Acceptance contract regressions. Run only inside an authorized execution VM."""
import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import uuid

import acceptance as a
import guest_acceptance as guest
import vm_platform


def outcome(backend, group, case):
    value = dict(status='PASS', exit=0, unlock_and_destroy=True, desktop_input=True,
                 sync_confirmed=True, no_lock_time_desktop_input=True, real_pam=True,
                  wrong_rejected=True, lock_retained=True, rejected=True)
    if case == 'main-crash':
        value.update(main_pids=[11, 12, 13], sampled_frames=dict(samples=10, error=None, samples_with_desktop_marker=0))
    if case in ('emergency-missing', 'emergency-exhausted'):
        value.update(exit=3, no_automatic_unlock=True, protection_previously_confirmed=True)
    if case == 'compositor-death': value['compositor_dead'] = True
    return value


class Contract(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.inputs = self.root / 'slices'
        self.output = self.root / 'merged'
        self.plan = dict(schema=1, source_revision='revision', source_identity='source', image_specification='image-spec',
                         image_tools={'tool': 'digest'}, image_lock_sha256=a.identity({}),
                         run='100', attempt='1', matrix=a.matrix())

    def populate(self, attempt=1, *, formatted=False):
        for row in self.plan['matrix']:
            self.record_slice(row['slice'], attempt, formatted=formatted)

    def record_slice(self, name, attempt, *, formatted=True, instance=None):
        row = next(row for row in self.plan['matrix'] if row['slice'] == name)
        folder = f'acceptance-slice-{name}-{self.plan["run"]}-p{self.plan["attempt"]}-{attempt}' if formatted else name
        root = self.inputs / folder
        root.mkdir(parents=True)
        instance = instance or str(uuid.uuid4())
        cells = [dict(id=cell, outcome=outcome(row['backend'], row['group'], cell.split('/')[-1])) for cell in row['cells']]
        for cell in cells:
            cell['outcome'].update(instance_uuid=instance, source_identity='source', backend=row['backend'])
        summary = dict(schema=1, status='PASS', backend=row['backend'], group=row['group'],
            cells=cells, planned=len(cells), exercised=len(cells), no_surviving_locker=True,
            source_revision=self.plan['source_revision'], source_identity=self.plan['source_identity'],
            instance_uuid=instance, image_sha256='a' * 64, acceptance_plan=a.identity(self.plan), elapsed_seconds=10)
        request = dict(uuid=instance, backend=row['backend'], group=row['group'], image_sha256='a' * 64,
                       source_revision='revision', source_freeze_identity='source', acceptance_plan=a.identity(self.plan))
        a.write(root / 'summary.json', summary)
        a.write(root / 'request.json', request)
        a.write(root / 'instance.json', dict(uuid=instance, image_sha256='a' * 64, qemu_exit=0))
        (root / 'diagnostics.tar.gz').write_bytes(b'compact evidence')
        (root / 'resolved-lock.json').write_text('{}')
        a.write(root / 'image-manifest.json', dict(image_sha256='a' * 64,
            lock_sha256=a.digest(root / 'resolved-lock.json'), tools=self.plan['image_tools']))
        self.assertEqual(a.result(self.plan, name, root, root / 'slice.json', attempt)['status'], 'PASS')
        return root

    def merge(self, attempt=1, **kwargs):
        return a.merge(self.plan, self.inputs, self.output, attempt=attempt, **kwargs)

    def merge_cli(self, plan_path, attempt, *flags):
        return subprocess.run([sys.executable, str(Path(a.__file__)), 'merge', '--plan', str(plan_path),
                               '--inputs', str(self.inputs), '--output', str(self.output),
                               '--attempt', str(attempt), *flags],
                              cwd=Path(a.__file__).parents[2], capture_output=True, text=True, timeout=20)

    def assert_failure_reports(self):
        summary = json.loads((self.output / 'summary.json').read_text())
        self.assertEqual(summary['status'], 'FAIL')
        self.assertTrue(summary['errors'])
        self.assertIn('<failure ', (self.output / 'junit.xml').read_text())
        self.assertIn('# VM acceptance: FAIL', (self.output / 'summary.md').read_text())
        return summary

    def change(self, slice_id, filename, function, reseal=False):
        root = self.inputs / slice_id
        path = root / filename
        value = json.loads(path.read_text())
        function(value)
        a.write(path, value)
        if reseal:
            record = json.loads((root / 'slice.json').read_text())
            record['evidence'][filename] = a.digest(path)
            a.write(root / 'slice.json', record)

    def test_matrix_is_deterministic_disjoint_and_complete(self):
        self.assertEqual(a.matrix(), a.matrix())
        self.assertEqual(len(a.matrix()), 4)
        cells = [cell for row in a.matrix() for cell in row['cells']]
        self.assertEqual(len(cells), 12)
        self.assertEqual(len(cells), len(set(cells)))
        self.assertEqual({row['backend'] for row in a.matrix()}, set(a.COMPOSITORS))
        self.assertEqual({row['group'] for row in a.matrix()}, set(a.GROUPS))
        self.assertNotIn('M1', str(cells))
        self.assertEqual({row['capability'] for row in a.matrix()}, {'nested-one-output-software'})

    def test_acceptance_workflow_preserves_plan_outputs_and_attempt_provenance(self):
        workflow = (Path(a.__file__).parents[2] / '.github/workflows/vm-acceptance.yml').read_text()
        plan, slice_job = workflow.split('\n  slice:\n', 1)
        slice_job, merge = slice_job.split('\n  merge:\n', 1)
        plan_name = 'name: ${{ needs.plan.outputs.plan_artifact }}'
        for job in (slice_job, merge):
            self.assertIn(plan_name, job)
            self.assertNotIn('acceptance-plan-', job)
            self.assertIn('--attempt "$GITHUB_RUN_ATTEMPT"', job)
        for output in ('plan_attempt', 'plan_artifact'):
            self.assertIn(f'{output}: ${{{{ steps.plan.outputs.{output} }}}}', plan)
        self.assertEqual(plan.count('name: acceptance-plan-${{ github.run_id }}-${{ github.run_attempt }}'), 1)
        self.assertIn('name: acceptance-slice-${{ matrix.slice }}-${{ github.run_id }}'
                      '-p${{ needs.plan.outputs.plan_attempt }}-${{ github.run_attempt }}', slice_job)
        self.assertIn('pattern: acceptance-slice-*-${{ github.run_id }}-p${{ needs.plan.outputs.plan_attempt }}-*', merge)
        for token in ('merge-multiple: false', 'MATRIX_STATUS: ${{ needs.slice.result }}',
                      '--matrix-status "$MATRIX_STATUS"',
                      'id: download_plan\n        continue-on-error: true',
                      'id: download_slices\n        continue-on-error: true',
                      'PLAN_DOWNLOAD_OUTCOME: ${{ steps.download_plan.outcome }}',
                      'SLICES_DOWNLOAD_OUTCOME: ${{ steps.download_slices.outcome }}',
                      '--plan-download-outcome "$PLAN_DOWNLOAD_OUTCOME"',
                      '--slices-download-outcome "$SLICES_DOWNLOAD_OUTCOME"'):
            self.assertIn(token, merge)

    def test_exact_matrix_produces_one_summary_and_junit(self):
        self.populate()
        summary = self.merge()
        self.assertEqual(summary['status'], 'PASS')
        self.assertEqual(summary['planned'], summary['exercised'])
        self.assertTrue((self.output / 'junit.xml').is_file())
        self.assertTrue((self.output / 'summary.md').is_file())

    def test_parse_positive_int(self):
        for value, expected in ((1, 1), ('2', 2), ('10', 10)):
            with self.subTest(value=value):
                self.assertEqual(a.parse_positive_int(value, 'attempt'), (expected, None))
        for value in (True, False, None, 1.5, 0, -1, '0', '', ' 1', '1 ', '+1', '-1', 'stale', '\u0661'):
            with self.subTest(value=value):
                self.assertEqual(a.parse_positive_int(value, 'attempt'), (None, 'attempt must be a positive integer'))

    def test_partial_rerun_uses_newest_slice_from_the_frozen_plan(self):
        self.populate(formatted=True)
        self.change('acceptance-slice-niri-pam-100-p1-1', 'slice.json', lambda value: value.update(status='FAIL'))
        self.record_slice('niri-pam', 2)
        summary = self.merge(attempt=2)
        self.assertEqual(summary['status'], 'PASS', summary['errors'])
        self.assertEqual(summary['plan_attempt'], 1)
        expected = {row['slice']: 1 for row in self.plan['matrix']}
        expected['niri-pam'] = 2
        self.assertEqual(summary['attempts'], expected)
        markdown = (self.output / 'summary.md').read_text()
        self.assertIn('Plan attempt: 1', markdown)
        self.assertIn('| niri-pam | 2 | PASS |', markdown)

    def test_latest_failed_slice_never_falls_back_to_older_pass(self):
        self.populate(formatted=True)
        newest = self.record_slice('niri-smoke', 2)
        self.change(newest.name, 'slice.json', lambda value: value.update(status='FAIL'))
        summary = self.merge(attempt=2)
        self.assertEqual(summary['attempts']['niri-smoke'], 2)
        self.assertEqual(summary['exercised'], summary['planned'] - 1)
        self.assert_failure_reports()

    def test_corrupt_newest_slice_never_falls_back_to_older_pass(self):
        self.populate(formatted=True)
        newest = self.record_slice('niri-smoke', 2)
        (newest / 'diagnostics.tar.gz').write_bytes(b'corrupted')
        summary = self.merge(attempt=2)
        self.assertEqual(summary['attempts']['niri-smoke'], 2)
        self.assertEqual(summary['exercised'], summary['planned'] - 1)
        self.assertIn('checksum/containment', ' '.join(self.assert_failure_reports()['errors']))
        (newest / 'slice.json').write_text('{')
        for missing in (False, True):
            with self.subTest(missing=missing):
                if missing:
                    (newest / 'slice.json').unlink()
                summary = self.merge(attempt=2)
                self.assertNotIn('niri-smoke', summary['attempts'])
                self.assertEqual(summary['exercised'], summary['planned'] - 1)
                self.assert_failure_reports()

    def damage_record(self, name, attempt, content):
        """Leave a failed attempt's artifact with a missing (None) or unreadable record."""
        root = self.inputs / f'acceptance-slice-{name}-100-p1-{attempt}'
        (root / 'slice.json').unlink()
        if content is not None: (root / 'slice.json').write_bytes(content)
        return root

    def test_valid_newer_slice_replaces_missing_or_unreadable_record(self):
        for label, content in (('missing', None), ('empty', b''), ('truncated', b'{'), ('not-text', b'\xff')):
            with self.subTest(record=label):
                self.inputs = self.root / label
                self.populate(formatted=True)
                old = self.damage_record('niri-pam', 1, content)
                self.record_slice('niri-pam', 2)
                summary = self.merge(attempt=2)
                self.assertEqual(summary['status'], 'PASS', summary['errors'])
                self.assertEqual(summary['attempts']['niri-pam'], 2)
                self.assertEqual(summary['exercised'], summary['planned'])
                self.assertEqual(len(summary['superseded']), 1)
                self.assertIn(old.name, summary['superseded'][0])
                self.assertIn(old.name, (self.output / 'summary.md').read_text())

    def test_replacement_must_itself_be_valid(self):
        self.populate(formatted=True)
        self.damage_record('niri-pam', 1, None)
        newest = self.record_slice('niri-pam', 2)
        (newest / 'diagnostics.tar.gz').write_bytes(b'corrupted')
        self.merge(attempt=2)
        self.assertIn('checksum/containment', ' '.join(self.assert_failure_reports()['errors']))
        # Nor does a middle attempt stand in when the newest record is unreadable too.
        self.record_slice('niri-pam', 3)
        self.damage_record('niri-pam', 3, b'{')
        summary = self.merge(attempt=3)
        self.assertNotIn('niri-pam', summary['attempts'])
        self.assertEqual(summary['superseded'], [])
        self.assert_failure_reports()

    def test_unreadable_record_keeps_vm_identity_checks(self):
        for name, attempt in (('niri-pam', 2), ('niri-smoke', 1)):
            with self.subTest(shared_with=name):
                self.inputs = self.root / f'shared-{name}'
                self.populate(formatted=True)
                old = self.damage_record('niri-pam', 1, None)
                instance = json.loads((old / 'instance.json').read_text())['uuid']
                self.record_slice('niri-pam', 2, instance=instance if name == 'niri-pam' else None)
                if name == 'niri-smoke':
                    shutil.rmtree(self.inputs / 'acceptance-slice-niri-smoke-100-p1-1')
                    self.record_slice(name, attempt, instance=instance)
                self.merge(attempt=2)
                self.assertIn('shared instance across slice attempts', ' '.join(self.assert_failure_reports()['errors']))
        for label, damage in (('unreadable', lambda path: path.write_text('{')),
                              ('nameless', lambda path: path.write_text('{}')),
                              ('symlink', lambda path: (path.unlink(), path.symlink_to(path.with_name('request.json'))))):
            with self.subTest(receipt=label):
                self.inputs = self.root / f'receipt-{label}'
                self.populate(formatted=True)
                damage(self.damage_record('niri-pam', 1, None) / 'instance.json')
                self.record_slice('niri-pam', 2)
                self.assertEqual(self.merge(attempt=2)['superseded'], [])
                self.assert_failure_reports()

    def test_only_an_unreadable_record_of_this_plan_is_superseded(self):
        def linked(old):
            (old / 'slice.json').symlink_to(old / 'summary.json')

        def nested(old):
            (old / 'copy').mkdir()
            (old / 'copy/slice.json').write_text('{')

        def twice(old):
            shutil.copytree(old, self.inputs / 'again' / old.name)

        def stale(old):
            a.write(old / 'slice.json', dict(schema=1, slice='niri-pam', plan_identity='other', slice_attempt=1))

        for label, change, message in (('linked', linked, 'symlink refused'), ('nested', nested, 'copy: '),
                                       ('twice', twice, 'duplicate slice attempt'), ('stale', stale, 'stale plan identity')):
            with self.subTest(case=label):
                self.inputs = self.root / f'only-{label}'
                self.populate(formatted=True)
                change(self.damage_record('niri-pam', 1, None))
                self.record_slice('niri-pam', 2)
                if label == 'twice': (self.inputs / 'again/acceptance-slice-niri-pam-100-p1-1/slice.json').write_text('{')
                self.merge(attempt=2)
                self.assertIn(message, ' '.join(self.assert_failure_reports()['errors']))

    def test_old_plan_cannot_supply_missing_slice_on_full_rerun(self):
        self.populate(formatted=True)
        self.plan['attempt'] = '2'
        for row in self.plan['matrix']:
            if row['slice'] != 'niri-smoke':
                self.record_slice(row['slice'], 2)
        # Even an old record presented under the new namespace remains stale.
        shutil.copytree(self.inputs / 'acceptance-slice-niri-smoke-100-p1-1',
                        self.inputs / 'acceptance-slice-niri-smoke-100-p2-2')
        summary = self.merge(attempt=2)
        self.assertNotIn('niri-smoke', summary['attempts'])
        self.assertIn('stale plan identity', ' '.join(self.assert_failure_reports()['errors']))

    def test_partial_rerun_after_full_rerun(self):
        self.plan['attempt'] = '2'
        self.populate(attempt=2, formatted=True)
        self.record_slice('niri-pam', 3)
        summary = self.merge(attempt=3)
        self.assertEqual(summary['status'], 'PASS', summary['errors'])
        self.assertEqual(summary['plan_attempt'], 2)
        self.assertEqual(summary['attempts']['niri-smoke'], 2)
        self.assertEqual(summary['attempts']['niri-pam'], 3)

    def test_complete_second_attempt_needs_no_first_attempt_artifacts(self):
        self.populate(attempt=2, formatted=True)
        summary = self.merge(attempt=2)
        self.assertEqual(summary['status'], 'PASS', summary['errors'])
        self.assertEqual(set(summary['attempts'].values()), {2})

    def test_merge_only_rerun_can_use_all_first_attempt_artifacts(self):
        self.populate(formatted=True)
        summary = self.merge(attempt=2)
        self.assertEqual(summary['status'], 'PASS', summary['errors'])
        self.assertEqual(set(summary['attempts'].values()), {1})

    def test_latest_selection_orders_attempts_numerically_in_either_input_order(self):
        paths = [self.record_slice('niri-smoke', attempt) / 'slice.json' for attempt in (2, 10)]
        for order in (paths, list(reversed(paths))):
            with self.subTest(order=order):
                selected, errors, instances, superseded = a.select_latest_slices(order, self.plan, 10)
                self.assertEqual((errors, superseded), ([], []))
                self.assertEqual(selected['niri-smoke'][1]['slice_attempt'], 10)
                self.assertEqual(len(set(instances)), 2)
        _, errors, _, _ = a.select_latest_slices([paths[0], paths[0]], self.plan, 10)
        self.assertIn('duplicate slice attempt', ' '.join(errors))

    def test_artifact_name_must_match_record(self):
        self.populate(formatted=True)
        original = self.inputs / 'acceptance-slice-niri-smoke-100-p1-1'
        wrong = original.with_name('acceptance-slice-niri-pam-100-p1-2')
        original.rename(wrong)
        self.merge(attempt=2)
        self.assertIn('slice artifact name does not match record', ' '.join(self.assert_failure_reports()['errors']))

    def test_newest_artifact_directory_cannot_link_outside_inputs(self):
        self.populate(formatted=True)
        newest = self.record_slice('niri-smoke', 2)
        outside = self.root / 'outside-slice'
        newest.rename(outside)
        newest.symlink_to(outside, target_is_directory=True)
        summary = self.merge(attempt=2)
        self.assertNotIn('niri-smoke', summary['attempts'])
        self.assertIn('symlink refused', ' '.join(self.assert_failure_reports()['errors']))

    def test_invalid_record_attempts_fail_closed(self):
        self.plan['attempt'] = '2'
        self.populate(attempt=2)
        for invalid in (True, '2', 0, -1, 1.5, 1, 4, None):
            with self.subTest(invalid=invalid):
                self.change('niri-smoke', 'slice.json', lambda value: value.update(slice_attempt=invalid))
                self.merge(attempt=3)
                self.assertIn('invalid slice attempt', ' '.join(self.assert_failure_reports()['errors']))

    def test_plan_cannot_be_newer_than_merge_attempt(self):
        self.plan['attempt'] = '2'
        self.populate(attempt=2, formatted=True)
        self.merge(attempt=1)
        self.assertIn('plan attempt exceeds merge attempt', self.assert_failure_reports()['errors'])

    def test_instance_uuid_is_unique_across_all_same_plan_attempts(self):
        for name, attempt in (('niri-pam', 1), ('niri-pam', 2), ('niri-smoke', 2)):
            with self.subTest(name=name, attempt=attempt):
                self.inputs = self.root / f'{name}-{attempt}'
                self.populate(formatted=True)
                original = self.inputs / 'acceptance-slice-niri-smoke-100-p1-1'
                instance = json.loads((original / 'slice.json').read_text())['instance_uuid']
                duplicate = self.inputs / f'acceptance-slice-{name}-100-p1-{attempt}'
                if duplicate.exists():
                    shutil.rmtree(duplicate)
                self.record_slice(name, attempt, instance=instance)
                if name == 'niri-smoke':
                    self.change(original.name, 'slice.json', lambda value: value.update(status='FAIL'))
                self.merge(attempt=2)
                self.assertIn('shared instance across slice attempts', ' '.join(self.assert_failure_reports()['errors']))

    def test_failed_download_outcomes_cannot_be_hidden_by_pass_artifacts(self):
        self.populate(formatted=True)
        plan_path = self.root / 'plan.json'
        a.write(plan_path, self.plan)
        for label in ('plan', 'slices'):
            with self.subTest(label=label):
                result = self.merge_cli(plan_path, 2, f'--{label}-download-outcome', 'failure')
                self.assertEqual(result.returncode, 1, result.stderr)
                summary = self.assert_failure_reports()
                self.assertEqual(summary['exercised'], summary['planned'])
                self.assertIn(f'{label} download outcome: failure', summary['errors'])

    def test_missing_slice_is_not_a_skip_or_pass(self):
        self.populate()
        shutil.rmtree(self.inputs / 'niri-smoke')
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_duplicate_slice_is_rejected(self):
        self.populate()
        shutil.copytree(self.inputs / 'niri-smoke', self.inputs / 'duplicate')
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_corrupt_or_missing_evidence_is_rejected(self):
        for mode in ('corrupt', 'missing'):
            with self.subTest(mode=mode):
                if self.inputs.exists(): shutil.rmtree(self.inputs)
                self.populate()
                path = self.inputs / 'niri-smoke/diagnostics.tar.gz'
                path.write_bytes(b'changed') if mode == 'corrupt' else path.unlink()
                self.assertEqual(self.merge()['status'], 'FAIL')

    def test_removed_required_evidence_entry_is_rejected(self):
        self.populate()
        self.change('niri-smoke', 'slice.json', lambda value: value['evidence'].pop('diagnostics.tar.gz'))
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_stale_source_tool_image_spec_run_and_attempt_plans_are_rejected(self):
        self.populate()
        for key in ('source_revision', 'source_identity', 'image_specification', 'run', 'attempt'):
            with self.subTest(key=key):
                stale = copy.deepcopy(self.plan)
                stale[key] = 'stale'
                self.assertEqual(a.merge(stale, self.inputs, self.output, attempt=1)['status'], 'FAIL')
                self.assert_failure_reports()

    def test_failed_blocked_cancelled_or_infra_slices_are_not_passes(self):
        self.populate()
        for status in ('FAIL', 'BLOCKED', 'CANCELLED', 'INFRA_ERROR', 'UNAVAILABLE'):
            with self.subTest(status=status):
                self.change('niri-smoke', 'slice.json', lambda value: value.update(status=status))
                self.assertEqual(self.merge()['status'], 'FAIL')

    def test_matrix_failure_cannot_be_hidden_by_valid_artifacts(self):
        self.populate()
        for status in ('failure', 'cancelled', 'skipped', ''):
            with self.subTest(status=status):
                self.assertEqual(self.merge(matrix_status=status)['status'], 'FAIL')
                self.assertIn('matrix job status: ' + status, self.assert_failure_reports()['errors'])

    def test_changed_and_duplicated_cell_sets_are_rejected(self):
        self.populate()
        self.change('niri-emergency-recovery', 'summary.json', lambda value: value['cells'].__setitem__(1, value['cells'][0]), reseal=True)
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_summary_pass_is_not_enough_without_consumer_outcome(self):
        self.populate()
        self.change('niri-smoke', 'summary.json', lambda value: value['cells'][0]['outcome'].update(desktop_input=False), reseal=True)
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_instance_image_and_request_identity_must_agree(self):
        for filename, key in (('instance.json', 'image_sha256'), ('instance.json', 'uuid'), ('request.json', 'source_freeze_identity')):
            with self.subTest(filename=filename, key=key):
                if self.inputs.exists(): shutil.rmtree(self.inputs)
                self.populate()
                self.change('niri-smoke', filename, lambda value: value.update({key: 'foreign'}), reseal=True)
                self.assertEqual(self.merge()['status'], 'FAIL')

    def test_image_provenance_is_revalidated_after_download(self):
        self.populate()
        self.change('niri-smoke', 'image-manifest.json', lambda value: value.update(tools={'foreign': 'tool'}), reseal=True)
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_malformed_slice_still_writes_failure_summary(self):
        self.populate()
        (self.inputs / 'niri-smoke/slice.json').write_text('{')
        self.assertEqual(self.merge()['status'], 'FAIL')
        self.assertTrue((self.output / 'junit.xml').is_file())

    def test_malformed_slice_identity_never_breaks_failure_reporting(self):
        self.populate()
        for name in ([], {}, None, 17):
            with self.subTest(name=name):
                a.write(self.inputs / 'niri-smoke/slice.json', {'slice': name})
                summary = self.merge()
                self.assertEqual(summary['status'], 'FAIL')
                self.assertTrue(summary['errors'])
                for filename in ('summary.json', 'junit.xml', 'summary.md'):
                    self.assertTrue((self.output / filename).is_file())

    def test_image_plan_binds_lock_content_and_manifest_binds_exact_bytes(self):
        source = Path(a.__file__).parents[2]
        plan = a.freeze(source, 'revision', 'run', '1')
        content = json.loads((source / 'Tests/vm/image.lock.json').read_text())
        image = self.root / 'image'
        image.mkdir()
        lock = image / 'resolved-lock.json'
        lock.write_text(json.dumps(content, separators=(',', ':')))
        a.write(image / 'image-manifest.json', dict(image_sha256='a' * 64,
            lock_sha256=a.digest(lock), tools=plan['image_tools']))
        a.validate_image(plan, image, 'a' * 64)
        lock.write_text(lock.read_text() + '\n')
        with self.assertRaises(ValueError): a.validate_image(plan, image, 'a' * 64)
        content['snapshot'] = '2000/01/01'
        lock.write_text(json.dumps(content))
        a.write(image / 'image-manifest.json', dict(image_sha256='a' * 64,
            lock_sha256=a.digest(lock), tools=plan['image_tools']))
        with self.assertRaises(ValueError): a.validate_image(plan, image, 'a' * 64)

    def test_local_matrix_preserves_original_configuration_path_base(self):
        origin = self.root / 'original'
        origin.mkdir()
        config = dict(instance='original', host='test-vm', user='tester', storage='storage',
                      guest_root='/home/tester/acceptance', ssh_key='keys/id', firmware='bios.fd', qemu='bin/qemu')
        a.write(origin / 'config.json', config)
        image = self.root / 'image.qcow2'
        image.write_bytes(b'not booted: matrix transport is mocked')
        checksums = self.root / 'SHA256SUMS'
        checksums.write_text(a.digest(image) + '  ' + image.name + '\n')
        observed = []
        def capture(args, plan):
            observed.append(json.loads(Path(args.config).read_text()))
        args = SimpleNamespace(workspace=str(self.root), source=str(Path(a.__file__).parents[2]), revision='revision',
            image=str(image), checksums=str(checksums), config=str(origin / 'config.json'))
        with patch.object(a, 'run_slice', side_effect=capture), patch.object(a, 'result') as record, \
                patch.object(a, 'merge', return_value=dict(status='PASS', exercised=0, planned=12)) as merge:
            a.local(args)
        self.assertEqual([call.kwargs['attempt'] for call in record.call_args_list], [1] * len(a.GROUPS))
        self.assertEqual([call.kwargs['attempt'] for call in merge.call_args_list], [1] * (len(a.GROUPS) + 1))
        self.assertEqual(len(observed), len(a.GROUPS))
        for cfg in observed:
            for name in ('ssh_key', 'firmware', 'qemu'):
                self.assertEqual(cfg[name], str(origin / config[name]))
            self.assertTrue(cfg['instance'].startswith('acceptance-niri-'))
            self.assertTrue(Path(cfg['storage']).is_relative_to(self.root / 'v'))

    def test_adapter_deadline_bounds_blocked_cleanup_and_retains_evidence(self):
        root = self.root / 'guest'
        for name in ('run', 'results'): (root / name).mkdir(parents=True)
        worker = root / 'fixture-worker.py'
        worker.write_text('import json, pathlib, signal, sys, time\n'
            'job=json.loads(pathlib.Path(sys.argv[1]).read_text())\n'
            'root=pathlib.Path(job["request"]["root"])\n'
            '(root/"results/acceptance-progress.json").write_text("retained progress")\n'
            '(root/"run/BLOCKED.json").write_text("retained live-lock latch")\n'
            'print("cleanup blocked", flush=True)\n'
            'signal.signal(signal.SIGTERM, signal.SIG_IGN)\n'
            'while True: time.sleep(60)\n')
        request = dict(root=str(root), backend='niri', group='smoke', group_seconds=1, acceptance_plan='plan')
        started = time.monotonic()
        with patch.object(guest, '__file__', str(worker)), self.assertRaises(subprocess.TimeoutExpired):
            guest.run({}, self.root, root, dict(run=root / 'run', results=root / 'results'),
                      root / 'run/owned-vm.json', dict(os.environ), request)
        self.assertLess(time.monotonic() - started, 5)
        self.assertEqual((root / 'results/acceptance-progress.json').read_text(), 'retained progress')
        self.assertTrue((root / 'run/BLOCKED.json').is_file())
        self.assertIn('cleanup blocked', (root / 'results/acceptance-adapter.log').read_text())

    def test_acceptance_junit_names_do_not_require_a_plan_token(self):
        names = vm_platform.group_testcases('emergency-failures', 'niri')
        self.assertEqual(names, [f'niri/emergency-failures/{case}' for case in a.FAULTS])
        self.assertEqual(vm_platform.group_testcases('niri-smoke', 'niri'), ['niri/unlock/1'])
        self.assertEqual(vm_platform.group_testcases('niri-emergency', 'niri'),
                         ['niri/emergency/missing-runner', 'niri/emergency/main-crash'])

    def test_adapter_consumes_only_complete_identity_bound_worker_result(self):
        root = self.root / 'adapter-result'
        for name in ('run', 'results'): (root / name).mkdir(parents=True)
        worker = root / 'fixture-worker.py'
        worker.write_text('import json, pathlib, sys\n'
            'job=json.loads(pathlib.Path(sys.argv[1]).read_text())\n'
            'root=pathlib.Path(job["request"]["root"])\n'
            '(root/"results/acceptance-worker-result.json").write_text(json.dumps(job["summary"]))\n')
        request = dict(root=str(root), backend='niri', group='smoke', group_seconds=5,
                       acceptance_plan='plan', uuid='instance', source_freeze_identity='source')
        value = dict(instance_uuid='instance', source_identity='source', source_revision='rev', image_sha256='image',
            backend='niri', group='smoke', acceptance_plan='plan', planned=1, exercised=1,
            no_surviving_locker=True, status='PASS', cells=[dict(id='niri/smoke/unlock', outcome=outcome('niri', 'smoke', 'unlock'))])
        args = (self.root, root, dict(run=root / 'run', results=root / 'results'), root / 'run/owned-vm.json',
                dict(os.environ), request)
        with patch.object(guest, '__file__', str(worker)):
            observed = copy.deepcopy(value)
            guest.run(observed, *args)
            self.assertEqual(observed, value)
        # A worker's PASS cannot replace the actual caller identity or contract.
        original = worker.read_text()
        for mutation in ('job["summary"]["instance_uuid"]="other"',
                         'job["summary"]["cells"][0]["outcome"]["desktop_input"]=False'):
            worker.write_text(original.replace('root=pathlib.Path', mutation + '\nroot=pathlib.Path'))
            with patch.object(guest, '__file__', str(worker)), self.assertRaises((ValueError, RuntimeError)):
                guest.run(copy.deepcopy(value), *args)

    def test_evidence_path_escape_is_rejected(self):
        self.populate()
        outside = self.root / 'external'
        outside.write_text('not owned evidence')
        self.change('niri-smoke', 'slice.json', lambda value: value['evidence'].update({'../../external': a.digest(outside)}))
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_result_preserves_missing_and_failed_driver_as_failure(self):
        root = self.root / 'empty'
        root.mkdir()
        value = a.result(self.plan, 'niri-smoke', root, root / 'slice.json', attempt='2')
        self.assertEqual(value['status'], 'FAIL')
        self.assertEqual(value['slice_attempt'], 2)
        a.write(root / 'instance.json', dict(uuid='failed-instance'))
        value = a.result(self.plan, 'niri-smoke', root, root / 'slice.json', attempt=2)
        self.assertEqual(value['status'], 'FAIL')
        self.assertEqual(value['instance_uuid'], 'failed-instance')
        self.plan['attempt'] = '2'
        with self.assertRaisesRegex(ValueError, 'precedes plan attempt'):
            a.result(self.plan, 'niri-smoke', root, root / 'slice.json', attempt=1)

    def test_image_failure_collection_keeps_diagnostics_not_private_storage(self):
        image = self.root / 'image'
        image.mkdir()
        for name in ('provision.log', 'failure.json', 'serial.log', 'aerial-ci-arch-x86_64.qcow2', 'seed.iso', 'id_ed25519'):
            (image / name).write_text('fixture')
        (image / 'qemu.log').symlink_to(image / 'id_ed25519')
        a.collect_image(image, self.output)
        self.assertEqual({path.name for path in (self.output / 'image-build').iterdir()},
                         {'provision.log', 'failure.json', 'serial.log'})

    def test_absent_image_still_allows_combined_failure_collection(self):
        a.collect_image(self.root / 'missing-image', self.output)
        self.assertTrue((self.output / 'image-build').is_dir())

    def test_niri_recovery_rejects_desktop_frame_exposure(self):
        value = outcome('niri', 'emergency-recovery', 'main-crash')
        value['sampled_frames']['samples_with_desktop_marker'] = 2
        with self.assertRaises(ValueError): a.validate_outcome('niri', 'emergency-recovery', 'main-crash', value)

    def test_manual_groups_and_hyprland_are_not_claimed_as_ci_coverage(self):
        for backend, group in (('hyprland', 'smoke'), ('niri', 'writer-handoff'), ('niri', 'panel'), ('niri', 'power')):
            with self.subTest(backend=backend, group=group), self.assertRaises((ValueError, KeyError)):
                a.cases(backend, group)

    def test_wrong_right_requires_both_rejection_and_retained_lock(self):
        for key in ('wrong_rejected', 'lock_retained', 'unlock_and_destroy', 'desktop_input'):
            value = outcome('niri', 'pam', 'wrong-right')
            value[key] = False
            with self.subTest(key=key), self.assertRaises(ValueError):
                a.validate_outcome('niri', 'pam', 'wrong-right', value)

    def test_recovery_requires_real_pam_and_complete_frame_observations(self):
        for key in ('real_pam', 'rejected', 'sync_confirmed', 'no_lock_time_desktop_input'):
            value = outcome('niri', 'emergency-recovery', 'main-crash')
            value[key] = False
            with self.subTest(key=key), self.assertRaises(ValueError):
                a.validate_outcome('niri', 'emergency-recovery', 'main-crash', value)
        for frames in ({}, dict(samples=0, error=None), dict(samples=1, error='capture failed')):
            value = outcome('niri', 'emergency-recovery', 'main-crash')
            value['sampled_frames'] = frames
            with self.subTest(frames=frames), self.assertRaises(ValueError):
                a.validate_outcome('niri', 'emergency-recovery', 'main-crash', value)

    def test_exhaustion_and_compositor_death_require_observed_exit_class(self):
        for case in ('emergency-missing', 'emergency-exhausted', 'compositor-death'):
            value = outcome('niri', 'emergency-failures', case)
            value['exit'] = 1
            with self.subTest(case=case), self.assertRaises(ValueError):
                a.validate_outcome('niri', 'emergency-failures', case, value)

    def test_resealed_failure_marker_cannot_become_a_success(self):
        self.populate()
        path = self.inputs / 'niri-smoke/stop-error.json'
        a.write(path, dict(error='abnormal disposal'))
        self.change('niri-smoke', 'slice.json', lambda value: value['evidence'].update({'stop-error.json': a.digest(path)}))
        self.assertEqual(self.merge()['status'], 'FAIL')

    def test_missing_or_malformed_plan_emits_combined_failure(self):
        for content in (None, '{', '[]', 'null'):
            with self.subTest(content=content):
                path = self.root / 'bad-plan.json'
                if content is not None: path.write_text(content)
                result = self.merge_cli(path, 2)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assert_failure_reports()


if __name__ == '__main__':
    unittest.main()
