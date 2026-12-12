# Releasing

CI (`.github/workflows/build.yml`) builds and tests every push to `main` and
every pull request:

| Job | Runner | Output |
|---|---|---|
| Linux x86_64 / arm64 | Debian 12 container (the binary needs glibc 2.34+), static SDL | `w4native-V-linux-ARCH.tar.gz` |
| macOS universal | macos-15, arm64 + x86_64, macOS 11+ | `w4native-V-macos-universal.zip` (ad-hoc signed `.app`) |
| UEFI x86-64 | ubuntu-24.04, EDK2 (cached), golden test in QEMU/KVM | `W4.efi`, `w4native-V-uefi-x86_64.zip` (stick folder) |

The files are attached to each run as artifacts.

To release version X.Y.Z:

1. Set the version in `CMakeLists.txt` (`project(w4native VERSION X.Y.Z)`)
   and `uefi/W4Pkg/App/W4.h` (`W4_VERSION`), commit, push.
2. Tag and push the tag: `git tag -a vX.Y.Z -m "w4native X.Y.Z" && git push origin vX.Y.Z`.
3. The run for the tag checks that the tag matches both versions, then
   creates a **draft** release with all packages and `SHA256SUMS.txt`.
4. Review the draft on GitHub (Releases), edit the notes, publish.
