"""Plan and publish the midnight SingLilt release from a fixed main snapshot."""
import json
import os
import re
import subprocess
import sys
from pathlib import Path


VERSION = r"[0-9]+\.[0-9]+\.[0-9]+"
PROJECT = re.compile(rf"^project\(SingLilt VERSION ({VERSION}) LANGUAGES CXX\)$", re.MULTILINE)
CMAKE = Path("CMakeLists.txt")


def output(*args, cwd=None):
    return subprocess.check_output(args, cwd=cwd, encoding="utf-8").strip()


def pages(endpoint):
    data = output("gh", "api", "--paginate", "--slurp",
                  f"repos/{os.environ['GITHUB_REPOSITORY']}/{endpoint}")
    return [item for page in json.loads(data) for item in page]


def latest_tag():
    tag = output("gh", "api", f"repos/{os.environ['GITHUB_REPOSITORY']}/releases/latest",
                 "--jq", ".tag_name")
    if not re.fullmatch("v" + VERSION, tag):
        raise ValueError(f"Unexpected Latest release tag: {tag}")
    return tag


def associated_pulls(sha):
    return pages(f"commits/{sha}/pulls?per_page=100")


def has_merge(repo, tag):
    # A release may be several nights old if a build failed or a schedule was missed.
    base = output("git", "rev-parse", "--verify", f"refs/tags/{tag}^{{commit}}", cwd=repo)
    if output("git", "merge-base", base, "HEAD", cwd=repo) != base:
        raise RuntimeError(f"{tag} is not an ancestor of this build")
    commits = output("git", "rev-list", "--first-parent", "--parents", f"{base}..HEAD", cwd=repo)
    rows = [line.split() for line in commits.splitlines()]
    if any(len(row) > 2 for row in rows):
        return True
    # Squash and rebase merges have only one parent. Never infer a PR from its subject.
    for sha, *_ in rows:
        for pr in associated_pulls(sha):
            if pr["merged_at"] and pr["base"]["ref"] == "main" and pr["merge_commit_sha"] == sha:
                return True
    return False


def project_version(path):
    versions = PROJECT.findall(path.read_text(encoding="utf-8"))
    if len(versions) != 1:
        raise ValueError("Expected one SingLilt project version")
    return versions[0]


def next_version(current, latest, reserved):
    major, minor, patch = map(int, current.split("."))
    previous = tuple(map(int, latest[1:].split(".")))
    if (major, minor, patch) < previous:
        raise ValueError("CMake version is behind the published release")
    if (major, minor, patch) == previous:
        patch += 1
    # Never replace a manual draft or a tag left by an interrupted upload.
    while f"v{major}.{minor}.{patch}" in reserved:
        patch += 1
    if patch > 65535:
        raise ValueError("Increment the minor version before building Windows resources")
    return f"{major}.{minor}.{patch}"


def stamp(path, version):
    if not re.fullmatch(VERSION, version):
        raise ValueError("Expected a numeric release version")
    if project_version(path) != version:
        text = path.read_text(encoding="utf-8")
        text = PROJECT.sub(f"project(SingLilt VERSION {version} LANGUAGES CXX)", text)
        with path.open("w", encoding="utf-8", newline="\n") as stream:
            stream.write(text)


def plan():
    env = os.environ
    preview = env.get("CHECK_DAILY") == "true"
    daily = env["GITHUB_EVENT_NAME"] == "schedule" or preview
    version = project_version(CMAKE)
    previous = ""
    build = True
    if daily:
        if env["GITHUB_REF"] != "refs/heads/main":
            raise RuntimeError("The daily check runs on main only")
        previous = latest_tag()
        merged = has_merge(Path.cwd(), previous)
        build = merged and not preview
        if merged:
            reserved = set(output("git", "tag", "--list", "v*").splitlines())
            reserved.update(item["tag_name"] for item in pages("releases?per_page=100"))
            version = next_version(version, previous, reserved)
            message = f"New merge since {previous}. Next release: v{version}."
        else:
            message = f"No new merge into main since {previous}. Skipping all packages."
        if preview:
            message += " Check only. No build or publication."
    else:
        if env["GITHUB_REF_TYPE"] == "tag" and env["GITHUB_REF_NAME"] != f"v{version}":
            raise ValueError("Tag and CMake version disagree")
        message = f"Build v{version} from {env['GITHUB_SHA']}."
    print(message)
    with open(env["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as summary:
        print(message, file=summary)
    with open(env["GITHUB_OUTPUT"], "a", encoding="utf-8") as result:
        print(f"build={str(build).lower()}\nversion={version}\nprevious={previous}", file=result)


def publish():
    env = os.environ
    if env["GITHUB_EVENT_NAME"] != "schedule" or env["GITHUB_REF"] != "refs/heads/main":
        raise RuntimeError("Only a scheduled main build can publish automatically")
    version, previous = env["SINGLILT_VERSION"], env["PREVIOUS_TAG"]
    tag = f"v{version}"
    if latest_tag() != previous:
        raise RuntimeError("Latest changed during the build")
    remote = output("git", "ls-remote", "--exit-code", "origin", "refs/heads/main").split()[0]
    if remote != env["GITHUB_SHA"] or output("git", "rev-parse", "HEAD") != remote:
        raise RuntimeError("main changed during the build. The next daily run will include the new changes.")
    if any(item["tag_name"] == tag for item in pages("releases?per_page=100")):
        raise RuntimeError(f"A release already exists for {tag}")
    stamp(CMAKE, version)
    if output("git", "diff", "--name-only", "--", str(CMAKE)):
        output("git", "-c", "user.name=github-actions[bot]", "-c",
               "user.email=41898282+github-actions[bot]@users.noreply.github.com",
               "commit", "-m", f"Release SingLilt {version}", "--", str(CMAKE))
    # A tag created by GITHUB_TOKEN does not launch another push workflow.
    # Publish the already verified packages here, without rebuilding a second time.
    output("git", "tag", tag, "HEAD")
    output("git", "push", "--atomic", "origin", "HEAD:refs/heads/main", f"refs/tags/{tag}")
    notes = ("Windows x64 and Ubuntu 24.04 x64 are stable. **macOS 26 for Apple Silicon is Beta** "
             "and uses ad hoc signing without Apple notarization.\n\n"
             "Windows 和 Ubuntu 为正式版。macOS 26 仅支持 Apple Silicon，属于 Beta 版，尚未通过 Apple 公证。")
    output("gh", "release", "create", tag, "--verify-tag", "--latest",
           "--title", f"SingLilt {version}", "--generate-notes", "--notes-start-tag", previous,
           "--notes", notes, *sorted(Path("dist").iterdir()))
    if latest_tag() != tag:
        raise RuntimeError(f"Publication did not update Latest to {tag}")


if __name__ == "__main__":
    if sys.argv[1:] == ["plan"]:
        plan()
    elif sys.argv[1:] == ["stamp"]:
        stamp(CMAKE, os.environ["SINGLILT_VERSION"])
    elif sys.argv[1:] == ["publish"]:
        publish()
    else:
        raise SystemExit("Usage: daily_release.py plan|stamp|publish")
