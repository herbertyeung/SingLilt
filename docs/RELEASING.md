# Releasing

## Daily releases

The [Release workflow](https://github.com/herbertyeung/SingLilt/actions/workflows/release.yml) checks `main` at 00:00 in `America/Toronto`. GitHub may queue a scheduled run later. It looks back to the tag of the latest public stable release, so a missed schedule or failed build does not lose a merge.

- A merge on the first-parent history of `main` qualifies. Squash and rebase merges qualify when GitHub associates the commit with a merged PR into `main`. Direct commits alone do not trigger builds. Once a merge qualifies, the build includes the entire checked-out snapshot.
- One run produces at most one version. The patch number advances by one unless CMake already specifies a newer version. Existing tags and drafts are reserved.
- Windows, Ubuntu and the Apple Silicon macOS Beta use the same version. Only after the three jobs and file checks pass does the workflow push the version change and tag together, then publish a stable GitHub Release marked Latest. Only the macOS package is Beta. The push uses the built-in workflow token, so it does not start another tag workflow.
- If `main` or Latest changes while building, the workflow stops and checks again the next night. A failed upload can leave a tag or draft. Inspect the failed run before removing anything. A later run skips reserved versions and compares against the last successful public release.

For a read-only preview, select **Run workflow** on `main` and enable **Check for new merges on main without building or publishing**. An ordinary branch dispatch still builds packages without publishing. A manually pushed version tag still produces a draft.

## Before manual tagging

1. Review code, documentation, third-party notices and example files.
2. Build Release and run the local suite. Record any private-fixture or hardware coverage separately.
3. Confirm the version agrees in CMake, the application and the Windows resource file.
4. Create a portable package and installer, then test installation, upgrade and uninstall.
5. Review the Git diff before pushing.

The release tag must match the version in CMake.

## Local artifacts

```powershell
pwsh -NoProfile -File scripts/setup-installer.ps1
pwsh -NoProfile -File scripts/package.ps1 -Zip
pwsh -NoProfile -File scripts/installer.ps1 -PackageDirectory build/releases/SingLilt-0.28.0-win-x64-core
pwsh -NoProfile -File scripts/source-archives.ps1
pwsh -NoProfile -File scripts/verify-installer.ps1 -Installer build/releases/SingLilt-0.28.0-win-x64-core-setup.exe
```

Use `-OutputDirectory` to put release artifacts on another drive. `package.ps1 -IncludeAnalysis` creates the full payload when all optional components have been deployed. ZIP and installer names identify version, architecture and edition.

The package manifest lists every payload file, its size and SHA256. Installer compilation validates those entries before reading the payload. Both archives and installers receive `.sha256` sidecars. An existing output is not silently replaced.

The release also includes corresponding Qt Base, Declarative and Multimedia, FFmpeg, ICU, FluidSynth and libsndfile source archives. Their URLs and hashes are pinned in `packaging/third-party-sources.json`; publish this source ZIP alongside the Windows and Ubuntu packages. The macOS Beta includes separate Homebrew dependency records and source references.

The installer uses a stable AppId and a per-user directory. It creates a Start menu entry and an optional desktop shortcut. Installation never runs setup/download scripts, and uninstall does not remove JPP files, preferences or practice history.

## GitHub Actions

`ci.yml` tests Debug/Release core and desktop builds, including standalone runtime startup, language switching and themes. `release.yml` builds and tests Windows x64, Ubuntu 24.04 x64 and the Apple Silicon macOS 26 Beta independently. The Ubuntu job verifies the installed and extracted archive with the development Qt directory hidden, then uploads the TGZ and its SHA256 file. The macOS job validates the extracted Beta ZIP by checking the app version, bundled libraries, signatures and startup. The release job waits for all three platforms and checks the five SHA256 sidecars.

For a manual release, push the version tag only when the matching commit is ready. Review the Windows installer, portable ZIP, source ZIP, Ubuntu archive, macOS Beta ZIP and checksums before publishing the draft. Keep only the macOS download labeled Beta.

Installers are not code-signed yet. Add signing only after a certificate and signing process have been chosen; do not store a certificate or password in the repository.
