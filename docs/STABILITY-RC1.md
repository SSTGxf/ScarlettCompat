# Stability RC1

This is a candidate for testing the compatibility layer, not a playable-title
release. No title compatibility or Windows build result is claimed for these
changes until the tests below have been run.

## Changes
- Reject malformed PE header, section, directory and relocation ranges before
  copying or applying relocations; reject oversized or unreadable file inputs.
- Use the actual LoadedPe type in the verifier, resolve relative paths before
  starting the child, and parse Unicode arguments and finite timeouts.
- Remove previous generated reports, serialize verifier parents within the
  current Windows session, and reject missing, malformed, duplicate or
  non-passing stage records. Bound report reads to 4 MiB.
- Reject failed waits, failed exit-code queries and unwritable final reports.

## Test procedure
Run from a normal interactive Windows desktop session with VS Build Tools and
the SDK configured as described in README.

```bat
build.bat
out\scarlett_verify.exe --self-test
```

The build runs the existing synthetic guest suite and now gates on the
verifier parser self-test. Then run these negative cases against copies of
the synthetic guest (the original is not modified):

```powershell
.\tests\verify_bad_pe.ps1 -Verifier .\out\scarlett_verify.exe -Guest .\out\guest_minimal.exe
```

Review logs and repeat the full suite from a fresh output directory. A
successful load or exit code is not a rendered frame or a compatibility claim.
The verifier uses process isolation for crashes, not a security sandbox;
only run trusted, authorized guest programs. The fixed report filenames are
reserved generated files and are replaced on each invocation. Archive them
before another invocation if needed. Do not run concurrent verifiers across
Windows sessions sharing the same output directories.

## Open release gates
- Full Windows build and repeatable synthetic guest passes on target hardware.
- Malformed PE and timeout/report regression tests passing.
- Review remaining import/TLS directory parsing and GPU resource lifetimes.
- Implement and verify genuine shader translation, PSO creation and graphics
  correctness with authorized test content; then demonstrate frame, menu and
  sustained rendering separately.
- Investigate intermittent driver failures with reproducible synthetic tests.

No game executables, assets, platform protection bypasses or game-specific
patches are included in this RC.
