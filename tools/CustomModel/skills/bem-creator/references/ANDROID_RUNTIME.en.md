# Running BEM Tools on Android

> **Read through ‘End of document’ before you start.** Running a converter on a phone and targeting an Android game resource are separate decisions. AI assistants should resume interrupted reads at the last line covered and finish the setup, input and output checks before acting.

Use this page for `BEM-Tools-<version>-android-arm64.tar.gz` in an Android terminal or adb shell. To install finished packages in the game, see [Android import (Chinese)](ANDROID_BEM_ZIP_IMPORT.md).

## 1. Install and check the environment

The Android package contains a command-line launcher and Python sources. Use Python 3.10 or later. In Termux, `pkg install python` installs the interpreter. Choose a directory where the current user can read, write and execute files. Shared download folders work for data but typically cannot run the launcher directly.

The example uses the Termux home directory. Use the version you downloaded. In an adb shell with suitable permissions, omit the destination argument to `install.sh` to use `/data/local/tmp/bem-cli`.

```sh
tar -xzf BEM-Tools-1.7.5-android-arm64.tar.gz
cd BEM-Tools-1.7.5-android-arm64
sh install.sh "$HOME/bem-cli"
"$HOME/bem-cli/bem-tools" doctor
"$HOME/bem-cli/bem-tools" --version
```

Before upgrading, preserve your own work and any modified data. Installation copies the new `app/` and supporting files to the chosen location. Use a fresh directory to keep two versions separate. Run `doctor` independently after installation and check `success` and `issues`.

| Diagnostic field | What to check |
| --- | --- |
| `host.is_android` and `python.version` | Active host and interpreter |
| `deps.zstd_backend` | `stdlib` for the standard library or `cext` for the `zstandard` extension |
| `python.ext_suffix` and `python.platform_tag` | Compatibility with a prebuilt extension |
| `capabilities.source_formats` | Input formats this tool can open |
| `paths.tmpdir` and `paths.tmpdir_writable` | A writable scratch directory with enough free space |

## 2. Choose a command

`bem-tools` sets the temporary directory, module path and UTF-8 output. Override the interpreter with `BEM_PYTHON` or the temporary directory with `BEM_TOOLS_TMP`. Otherwise the launcher tries a writable `TMPDIR`, `/data/local/tmp`, the installation's `tmp` folder and `HOME`.

The following assumes `source.zip` is in the current directory. Read the inspection report before running the last two commands. Continue with automatic conversion only for a ready standard source.

```sh
bem="$HOME/bem-cli/bem-tools"
"$bem" inspect source.zip --report inspect.json
"$bem" convert source.zip -o model.bem --report convert.json
"$bem" validate model.bem --report validate.json
```

| Task | Commands |
| --- | --- |
| Save and repeat an export | `new-project`, `workspace init` and `build` |
| Edit projects and model packages | `unpack`, `pack`, `pack-zip` and `extract-assets` |
| Distribute independent packages together | Use `bundle` for the collection and `inspect` to check its members |
| Create weapon or ultimate target data | Use `target-profile` with a prepared native graph and versioned target specification |
| Diagnose an input | Run `"$bem" repair --help`. For example, `"$bem" repair ib-audit body.buf --first 0 --count 300 --stride 2` uses sample draw values. Substitute the actual ones |

Ordinary inspection, conversion and packaging actions return JSON on stdout. A successful command exits with 0. Failures normally return 2 with `issues[].code` and `issues[].message`. Argument errors, interpreter startup, `--help` and `--version` can produce different output. Give each saved `--report` a separate path. See the [Creator Guide](BEM_CREATOR_GUIDE.en.md) and [Conversion playbook](BEM_SOURCE_CONVERSION_PLAYBOOK.en.md).

## 3. Distinguish the host from the target

- The slim Android package reads directories and ZIP sources directly. Extract RAR and 7z first. The full Windows distribution includes a 7-Zip backend.
- The Android source package includes `app/skills/bem-creator/scripts/` and the builder modules. `repair` forwards to `bem_repair.py`. `bem_assemble.py` needs the accompanying modules. A copied skill folder may lack dependencies. Independent Python helpers still work alongside the frozen Windows distribution, but scripts that import top-level builder sources need those sources separately.
- The Windows native composer and external native asset extraction tools are outside this mobile CLI. The in-app composer is separate from the Windows `compose` command.
- Legacy characters and [explicit resources (Chinese)](BEM_V1_4_SPEC.md) follow their actual package definitions. `--platform android-arm64` on `inspect` or `validate` selects the reported plan for explicit targets. It cannot add Android bone, material or resource data. Check world and UI separately.
- Compare the output version, target, choices, textures and resource semantics on readback. Compression can produce different file bytes across environments.

## 4. Dependencies and common errors

Python 3.14+ can use `compression.zstd`. Earlier interpreters require the `zstandard` extension. For a matching wheel, run `"$bem" install-wheel` or `"$bem" install-wheel path/to/file.whl`. The installer extracts the extension, adapts its local suffix and checks the import. Run `doctor` again afterwards.

| Error | Action |
| --- | --- |
| `Permission denied` | Check user permissions, launcher mode and executable directory access |
| `PYTHON_TOO_OLD` | Check `BEM_PYTHON` and switch to Python 3.10 or later |
| `ZSTANDARD_MISSING` | Choose a working standard library backend or install the matching extension |
| `WHEEL_NOT_FOUND` or `WHEEL_UNSUPPORTED_PYTHON` | Supply an existing wheel built for the active Python version. Maintainers can rebuild with the repository's `build_zstandard_wheel.py` |
| `IMPORT_FAILED` | Check CPU architecture, interpreter version, extension suffix and installation location |
| `TMPDIR_NOT_WRITABLE` | Set `BEM_TOOLS_TMP` to a writable directory and rerun the check |
| `ARCHIVE_BACKEND` or `ARCHIVE_FORMAT` | Verify the real file format. Extract RAR and 7z first, then use a directory or standard ZIP |

Before delivery, check the `validate` report, every collection member and the actual appearance on the intended device. Identify any missing device checks.

**End of document**
