# Releasing

CI (`.github/workflows/build.yml`) builds and tests every push to `main` and
every pull request:

| Job | Runner | Output |
|---|---|---|
| Linux x86_64 / arm64 | ubuntu-24.04 (gcc + make), checked to be fully static | `w4native-V-linux-ARCH.tar.gz` |
| macOS universal | macos-15, arm64 + x86_64, macOS 11+, checked to link only system libraries | `w4native-V-macos-universal.zip` (ad-hoc signed `.app`) |
| UEFI x86-64 | ubuntu-24.04 (clang + lld), golden test in QEMU/KVM | `W4.efi`, `Launcher.efi`, `w4native-V-uefi-x86_64.zip` (stick folder) |

The files are attached to each run as artifacts.

To release version X.Y.Z:

1. Set `VERSION := X.Y.Z` in the `Makefile` (every build takes it from
   there), commit, push.
2. Tag and push the tag: `git tag -a vX.Y.Z -m "w4native X.Y.Z" && git push origin vX.Y.Z`.
3. The run for the tag checks that the tag matches the version, then
   creates a **draft** release with all packages and `SHA256SUMS.txt`.
4. Review the draft on GitHub (Releases), edit the notes, publish.
