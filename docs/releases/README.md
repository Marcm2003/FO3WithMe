# Releasing

Pushing a `vX.Y.Z` tag runs [`.github/workflows/release.yml`](../../.github/workflows/release.yml). It builds Windows and Linux, runs the tests, packages `FO3WithMe-X.Y.Z-win32.zip` and `FO3WithMe-X.Y.Z-linux-x86_64.tar.gz`, and publishes the GitHub release.

1. Bump the version in `CMakeLists.txt`, `assets/fomod/info.xml`, `launcher/resources/app.rc`, and the download names in `README.md` and `docs/LINUX.md`. The workflow stops if the tag, `CMakeLists.txt`, `info.xml` and `app.rc` disagree.
2. Write the notes in `docs/releases/vX.Y.Z.md`: just the bullet list of changes. The workflow adds the "What's New" heading, the protocol note (bumped or unchanged since the previous tag), the SHA-256 table and the links. Without this file the notes list the commit subjects since the previous tag.
3. Commit, then tag and push:

   ```sh
   git tag vX.Y.Z
   git push origin main vX.Y.Z
   ```

A tag with a hyphen (`v0.2.0-beta.1`) is published as a pre-release. To try the pipeline without publishing, run **Actions → Release → Run workflow**: the archives and notes are kept as a workflow artifact.

To build the archives locally from your own binaries:

```sh
python tools/release.py package --version X.Y.Z --win-bin build/win32/bin/Release --linux-bin <dir with fo3coop-server and fo3coop-bot> --out dist
python tools/release.py notes --version X.Y.Z --dist dist --out dist/notes.md
```
