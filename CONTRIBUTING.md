# Contributing

**Every fix comes with a test, seen failing first.** Write the test, run it
against the code as it is and see it fail, then make the change and see it
pass. Say in the commit what the test showed before and after.

**A quirk of a real modem comes with its recording.** When a fault was found
on a call with a real modem, add the recording of that call as a fixture
(`test/fixtures/`, see `tools/README.md` for the format and `fixtures.txt`
there for the settings each one was recorded with), and a test that replays
it and fails without the fix. Name the modem, its firmware and the date.

**Originality.** Write from the ITU-T recommendations. Do not copy code from
other modem or compression implementations (spandsp, D-Modem, vendor
sources); spandsp may be used as a peer in the interop tests, never copied.

**Code.** Portable C99. Fixed-point only in the signal path (`sim/` and the
tests may use double). No allocation after `v90m_create`; no global or
static mutable state: two modems in one process must stay independent.
Nothing outside `include/v90modem.h` is part of the API.

**Checks.** A change is ready when `make check` passes, and `make check-arm`
for anything in the signal path. A change that should not alter what the
modem sends shows it: the same transmit hash from `make bench-v90`, and
`make golden` with no golden file changed. A golden file is re-recorded
only when the change explains it, and the commit says which and why
(`docs/testing.md`; `make verify` runs all of this at once).

## Branches and releases

**Send pull requests to `main`.** `main` is where the next minor release is built. New features, new API and anything that changes behaviour land there first, under the CHANGELOG's "Unreleased" section.

**Patch releases come from a branch per release.** Each patch release (0.7.6, 0.7.7, 0.7.8) has a branch named after it (`v076`, `v077`, `v078`). Each one is cut from the previous release's tag, not from `main`, so it carries only that release's fixes. You don't need to target these branches. If your fix matters for people on the current release, say so in the pull request: the maintainers decide whether it goes into the next patch and backport it themselves, keeping your authorship.

**Keep patch releases ABI-compatible.** Preserve existing function signatures, enum values and structure layouts. Use new functions, new enum values at the end, or new option bits that default to off. The Makefile's `SOVER` is independent of `VERSION`. Change it explicitly for a new ABI in a minor or major release and document the migration.

**Check public header changes on both targets.** Run `make check-abi check-abi-arm` with Python 3, the ARM cross compiler and QEMU. Review the differences against the previous references before recording either one. For a compatible addition or a deliberate SONAME change, run `make abi-record abi-record-arm`, review both manifest diffs and rerun the checks. The manifests record function names, so review signature changes separately.

**Planned work is tracked in issues.** Larger work (for example #23, the link supervisor for 0.9.0) has an issue with its plan. Check there, or open one, before starting something big, so work isn't duplicated.

**Releases.** Each release is a tag (`vX.Y.Z`) and a GitHub release with a source tarball, `libv90modem-X.Y.Z.tar.gz`, attached. Hosts that pin a version should pin that tarball's sha256, not GitHub's generated archive.

By contributing you agree that your contribution is licensed under
GPL-2.0-only, like the rest of the library.
