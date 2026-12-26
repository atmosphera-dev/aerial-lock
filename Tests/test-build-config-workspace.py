#!/usr/bin/env python3
"""An interrupted build-config suite leaves a workspace the next run can replace."""
import importlib.util
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("build_config", Path(__file__).with_name("test-build-config.py"))
build_config = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build_config)


class WorkspaceReuse(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="aerial-build-workspace-")
        self.addCleanup(directory.cleanup)
        self.source = Path(directory.name) / "source"
        self.source.mkdir()
        (self.source / "Makefile").write_text("all:\n")
        self.workspace = Path(directory.name) / "build-config-workspace"

    def prepare(self, **options):
        return build_config.BuildFixture(self.source, self.workspace, prepare=True, **options)

    def assert_fresh(self, fixture):
        self.assertEqual({path.name for path in self.workspace.iterdir()}, {fixture.tree.name, fixture.marker.name})
        self.assertEqual([path.name for path in fixture.tree.iterdir()], ["Makefile"])

    def interrupt(self):
        fixture = self.prepare()
        (fixture.tree / "stale.o").write_text("partial")
        (self.workspace / "auth-bound").mkdir()
        (self.workspace / "objects.json").write_text("[]")

    def test_next_run_replaces_an_interrupted_workspace(self):
        self.interrupt()
        self.assert_fresh(self.prepare())
        self.interrupt()
        self.assert_fresh(self.prepare(build_settings=False))

    def test_next_run_replaces_a_workspace_whose_setup_or_cleanup_was_cut_short(self):
        self.workspace.mkdir()
        self.assert_fresh(self.prepare())
        self.interrupt()
        remove, removed = shutil.rmtree, []

        def stop_after_first(path, *args, **kwargs):
            if removed: raise KeyboardInterrupt
            removed.append(path)
            remove(path, *args, **kwargs)
        with patch.object(build_config.shutil, "rmtree", stop_after_first), self.assertRaises(KeyboardInterrupt):
            build_config.cleanup(self.source, self.workspace)
        self.assertTrue(self.workspace.is_dir())
        self.assert_fresh(self.prepare())

    def test_interrupted_marker_never_blocks_the_next_run(self):
        def stop_halfway(record, stream):
            stream.write("{")
            raise KeyboardInterrupt
        with patch.object(build_config.json, "dump", stop_halfway), self.assertRaises(KeyboardInterrupt):
            self.prepare()
        self.assert_fresh(self.prepare())

    def test_cleanup_removes_the_workspace_and_accepts_its_absence(self):
        self.interrupt()
        for _ in range(2):
            build_config.cleanup(self.source, self.workspace)
            self.assertFalse(self.workspace.exists())

    def test_a_directory_made_elsewhere_is_never_removed(self):
        def unmarked():
            self.workspace.mkdir()

        def copied():
            self.interrupt()
            moved = self.workspace.with_name("original")
            self.workspace.rename(moved)
            shutil.copytree(moved, self.workspace)

        def linked():
            target = self.workspace.with_name("target")
            target.mkdir()
            self.workspace.symlink_to(target, target_is_directory=True)
        for make in (unmarked, copied, linked):
            with self.subTest(make.__name__):
                make()
                (self.workspace / "keep").write_text("mine")
                for act in (self.prepare, lambda: build_config.cleanup(self.source, self.workspace)):
                    with self.assertRaises(AssertionError):
                        act()
                    self.assertEqual((self.workspace / "keep").read_text(), "mine")
                if self.workspace.is_symlink(): self.workspace.unlink()
                else: shutil.rmtree(self.workspace)

    def test_phases_still_require_their_own_workspace(self):
        self.prepare()
        build_config.BuildFixture(self.source, self.workspace)
        with self.assertRaises(AssertionError):
            build_config.BuildFixture(self.source, self.workspace, build_settings=False)


if __name__ == "__main__":
    unittest.main()
