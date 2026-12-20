# Releasing

CI (`.github/workflows/build.yml`) builds and tests every push to `main` and
every pull request:

| Job | Runner | Output |
|---|---|---|
| Linux x86_64 / arm64 | ubuntu-24.04 (gcc + make), checked to be fully static | `w4native-V-linux-ARCH.tar.gz` |
| macOS universal | macos-15, arm64 + x86_64, macOS 11+, checked to link only system libraries | `w4native-V-macos-universal.zip` (ad-hoc signed `.app`) |
| Windows x86_64 / arm64 | windows-2025 (clang + lld + make), both built there and checked to import only system DLLs (no C runtime); arm64 tested on windows-11-arm | `w4native-V-windows-ARCH.zip` (unsigned `w4native.exe`) |
| UEFI x86-64 | ubuntu-24.04 (clang + lld), golden test in QEMU/KVM | `W4.efi`, `Launcher.efi`, `w4native-V-uefi-x86_64.zip` (stick folder) |

The files are attached to each run as artifacts.

Hosted runners are sometimes short (mostly macOS): a job can be cancelled
after waiting 15 minutes without ever starting. `.github/workflows/retry.yml`
then reruns that run's failed jobs once (with the jobs that depend on them,
such as the draft release). A second such cancellation is left for you:
`gh run rerun RUN_ID --failed`.

To release version X.Y.Z:

1. Set `VERSION := X.Y.Z` in the `Makefile` (every build takes it from
   there), commit, push.
2. Tag and push the tag: `git tag -a vX.Y.Z -m "w4native X.Y.Z" && git push origin vX.Y.Z`.
3. The run for the tag checks that the tag matches the version, then
   creates a **draft** release with all packages and `SHA256SUMS.txt`.
4. Review the draft on GitHub (Releases), edit the notes, publish.
