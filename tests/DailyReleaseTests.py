"""Exercise the release decision without writing to GitHub."""
import contextlib
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import daily_release as release


class DailyReleaseTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = Path(temp.name)
        self.git("init", "-q", "-b", "main")
        self.git("config", "user.name", "Release Test")
        self.git("config", "user.email", "test@example.invalid")
        self.git("config", "commit.gpgsign", "false")
        self.cmake = self.repo / "CMakeLists.txt"
        self.cmake.write_text("project(SingLilt VERSION 0.28.0 LANGUAGES CXX)\n", encoding="utf-8")
        self.git("add", "CMakeLists.txt")
        self.commit("Initial version")
        self.git("tag", "v0.28.0")

    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.repo, text=True).strip()

    def commit(self, message):
        self.git("commit", "-q", "--allow-empty", "-m", message)
        return self.git("rev-parse", "HEAD")

    def test_no_merge_or_direct_commit(self):
        self.assertFalse(release.has_merge(self.repo, "v0.28.0"))
        self.commit("Merge pull request #123 (only a message)")
        with patch.object(release, "associated_pulls", return_value=[]):
            self.assertFalse(release.has_merge(self.repo, "v0.28.0"))

    def test_merge_after_a_missed_night_only_counts_once(self):
        self.git("switch", "-q", "-c", "feature")
        self.commit("Feature")
        self.git("switch", "-q", "main")
        self.git("merge", "--no-ff", "-q", "-m", "Integrate feature", "feature")
        self.commit("Follow-up")
        self.assertTrue(release.has_merge(self.repo, "v0.28.0"))
        self.git("tag", "v0.28.1")
        self.assertFalse(release.has_merge(self.repo, "v0.28.1"))

    def test_squash_or_rebase_must_be_merged_into_main(self):
        sha = self.commit("Feature (#23)")
        pr = {"base": {"ref": "main"}, "merged_at": "2026-12-13", "merge_commit_sha": sha}
        for change, expected in [({}, True), ({"base": {"ref": "dev"}}, False),
                                 ({"merged_at": None}, False), ({"merge_commit_sha": "other"}, False)]:
            with patch.object(release, "associated_pulls", return_value=[pr | change]):
                self.assertEqual(release.has_merge(self.repo, "v0.28.0"), expected)

    def test_unrelated_release_is_not_a_baseline(self):
        self.git("switch", "-q", "-c", "other")
        self.commit("Other release")
        self.git("tag", "v0.29.0")
        self.git("switch", "-q", "main")
        with self.assertRaises(RuntimeError):
            release.has_merge(self.repo, "v0.29.0")

    def test_version_and_stamp(self):
        self.assertEqual(release.next_version("0.28.0", "v0.28.0", set()), "0.28.1")
        self.assertEqual(release.next_version("0.28.0", "v0.28.0", {"v0.28.1"}), "0.28.2")
        self.assertEqual(release.next_version("0.29.0", "v0.28.9", set()), "0.29.0")
        with self.assertRaises(ValueError):
            release.next_version("0.28.0", "v0.29.0", set())
        release.stamp(self.cmake, "0.28.1")
        self.assertEqual(release.project_version(self.cmake), "0.28.1")
        with self.assertRaises(ValueError):
            release.stamp(self.cmake, "0.28.2-beta")

    def run_plan(self, event="schedule", ref="refs/heads/main", preview=False):
        result = self.repo / "output"
        result.write_text("", encoding="utf-8")
        env = {"GITHUB_EVENT_NAME": event, "GITHUB_REF": ref, "GITHUB_REF_NAME": ref.split("/")[-1],
               "GITHUB_REF_TYPE": "tag" if ref.startswith("refs/tags/") else "branch",
               "GITHUB_SHA": self.git("rev-parse", "HEAD"), "GITHUB_OUTPUT": str(result),
               "GITHUB_STEP_SUMMARY": str(self.repo / "summary"), "CHECK_DAILY": str(preview).lower()}
        with contextlib.chdir(self.repo), patch.object(os, "environ", os.environ | env), \
                patch.object(release, "latest_tag", return_value="v0.28.0"), \
                patch.object(release, "pages", return_value=[]):
            release.plan()
        return dict(line.split("=", 1) for line in result.read_text().splitlines())

    def test_manual_preflight_and_tag_rules(self):
        self.assertEqual(self.run_plan("workflow_dispatch")["build"], "true")
        self.assertEqual(self.run_plan("push", "refs/tags/v0.28.0")["build"], "true")
        with self.assertRaises(ValueError):
            self.run_plan("push", "refs/tags/v0.28.1")
        with self.assertRaises(RuntimeError):
            self.run_plan("schedule", "refs/heads/other")

    def test_daily_gates(self):
        self.assertEqual(self.run_plan()["build"], "false")
        sha = self.commit("Squashed change")
        merged = {"base": {"ref": "main"}, "merged_at": "2026-12-13", "merge_commit_sha": sha}
        with patch.object(release, "associated_pulls", return_value=[merged]):
            self.assertEqual(self.run_plan(), {"build": "true", "version": "0.28.1", "previous": "v0.28.0"})
            self.assertEqual(self.run_plan("workflow_dispatch", preview=True)["build"], "false")
        self.assertEqual(release.project_version(self.cmake), "0.28.0")

    def test_publish_to_isolated_git_remote(self):
        # Exercise the real commit and atomic push, intercepting only the GitHub calls.
        remote = self.repo / "origin.git"
        self.git("init", "--bare", "-q", str(remote))
        self.git("remote", "add", "origin", str(remote))
        self.git("push", "-q", "origin", "main")
        sha = self.git("rev-parse", "HEAD")
        env = {"GITHUB_EVENT_NAME": "schedule", "GITHUB_REF": "refs/heads/main", "GITHUB_SHA": sha,
               "SINGLILT_VERSION": "0.28.1", "PREVIOUS_TAG": "v0.28.0"}
        dist = self.repo / "dist"
        dist.mkdir()
        (dist / "test.zip").write_bytes(b"fixture")
        calls = []
        real_output = release.output

        def run(*args, **kwargs):
            if args[0] == "gh":
                calls.append(args)
                return ""
            return real_output(*args, **kwargs)

        with contextlib.chdir(self.repo), patch.object(os, "environ", os.environ | env), \
                patch.object(release, "pages", return_value=[]), patch.object(release, "output", run), \
                patch.object(release, "latest_tag", side_effect=["v0.28.0", "v0.28.1", "v0.28.1"]):
            with patch.object(os, "environ", os.environ | {"GITHUB_EVENT_NAME": "workflow_dispatch"}):
                with self.assertRaises(RuntimeError):
                    release.publish()
            release.publish()
            with self.assertRaises(RuntimeError):
                release.publish()
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0][:4], ("gh", "release", "create", "v0.28.1"))
        self.assertIn("--latest", calls[0])
        self.assertNotIn("--draft", calls[0])
        self.assertIn("Beta", calls[0][calls[0].index("--notes") + 1])
        self.assertEqual(self.git("--git-dir", str(remote), "rev-parse", "main"),
                         self.git("--git-dir", str(remote), "rev-parse", "v0.28.1"))
        self.assertEqual(release.project_version(self.cmake), "0.28.1")
        self.assertFalse(release.has_merge(self.repo, "v0.28.1"))


if __name__ == "__main__":
    unittest.main()
