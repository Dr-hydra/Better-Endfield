# Model overlay integration

The Windows target is `BetterEndfieldNext.ModelOverlay` with output name
`BetterEndfieldNext.ModelOverlay.exe`, staged beside `BetterEndfieldNext.CustomModel.dll`.
Sources: `overlay/main.cpp`, `overlay/model_overlay.rc`; link
`BetterEndfieldNext.CustomModelCore`, `gdiplus`, `shell32`, `user32`, `gdi32`.
Use C++20, UNICODE/_UNICODE, WIN32_LEAN_AND_MEAN, NOMINMAX, UTF-8 and the existing
static MSVC runtime. As for MmdOverlay, use `/MANIFEST:NO` with the explicit rc.
Only add this target on Windows. None of these helpers enters Android builds.

## Card panel and package resources

Open `panel.html` directly in a browser for an isolated demo with sample
data. The native target embeds that document as resource 101. The desktop
build publishes WPF first and passes the restored package's `build/native`
directory to CMake as `BE_WEBVIEW2_SDK`. Release packaging enables
`BE_REQUIRE_MODEL_WEBVIEW` so a missing header or x64 static loader cannot
silently remove the card view. Standalone native builds can still use GDI
without the SDK.

The companion starts WebView2 Evergreen on first display. The window stays
hidden while the embedded page requests the catalogue (`ready`) and renders
it (`rendered`). Closing the panel or switching away during startup keeps
it hidden. A failed initialization, failed first render or lost main WebView2
process switches to GDI and records the stage and HRESULT in
`%LOCALAPPDATA%\BetterEndfieldNext\logs\model-overlay.log`.

For `models/Example v1 [12345678].bem` look in
`models/assets/Example v1 [12345678]/` for `thumbnail.webp` or `preview.png`.
The Windows import service extracts the optional binary manifest fields
`preview` and `ui` with `extract-assets`. Native ZIP packages use named entries
and are converted by `import-zip`. Both formats work without new rendering
capabilities. The importer owns directories marked with `.bem-owner`. It uses
the final installed stem, including any collision suffix. The companion
never extracts artwork. Missing artwork falls back to the core avatar or item icon, then a
text placeholder. The embedded page only receives opaque artwork URLs.
An optional sibling `ui/index.html` runs in a sandboxed frame. The SDK is
embedded as resource 102 and injected before author code. See the
[author guide](../../../../docs/custom_model/BEM_WEB_UI.md) for the contract.
Author pages require WebView2's source-aware resource filter (ICoreWebView2_22).
Older runtimes retain the standard controls.

`[CustomModel] overlay_zoom` is a percentage (50 to 150). Zero or absent
selects automatic sizing using game client dimensions in DIPs. Click the
percentage to reset to 100%, right-click to return to automatic sizing.
The runtime clamps the rendered size without rewriting the preference.
The panel uses the existing settings transactions for edits and shared memory
for driver playback, speed and vertex upload mode.

## Settings transaction (UI and companion)

- Exact mutex: `Local\BetterEndfieldNext.CustomModel.Settings`. This is a dedicated
  per-login-session custom-model settings scope, independent of other overlays.
- UTF-8 without BOM; same profile `catalog/custom-model/runtime.ini` as the host.
  Preserve unknown sections, keys, dormant selections and experimental flags.
- Lock, read current bytes, merge only the operation delta, create a unique temp
  file in the same directory, flush/close, atomically replace, release the mutex.
  Never overwrite current settings with an old whole-library snapshot.
- Parse BEM metadata outside the lock. The native helper uses an optimistic variant:
  read under lock, resolve the operation outside the lock, then lock and compare the
  full baseline bytes before replacement; if changed, rebase and retry. Mutex timeout,
  invalid selection and replacement failure leave the previous file intact.
- Each Windows resource has one active package. Enabling a conflicting package
  replaces the previous selection and keeps its saved options. Packages for
  separate roots, such as a weapon and a character, can run together. When an
  older profile enables a model and a separate extension on the same root, the
  model stays active. Refresh the desktop library to rebuild local structures.
- The desktop manager and overlay share `compatibility_mode`. It defaults to
  false so BEM 1.0–1.6 packages try the 2.0 runtime first. Turning it on uses
  the legacy runtime for those packages. BEM 2.0 packages keep their normal
  route. The setting preserves enabled packages, selections and existing caches.
- The native controls require review for explicit global scope before activation
  or editing. Approval is tied to the displayed file generation. The host mounts
  the author page only after review and rejects writes from stale sessions.
- Explicit close-all sets every `Mod.*` section false, including entries
  whose files are missing. Per-control option/tick deltas merge into the latest complete
  default-filled selection. `parameters` contains effective ticks (neutral for unavailable
  controls); `parameters_saved` contains remembered ticks including dormant controls.

```
[CustomModel]
overlay_enabled=true
overlay_visible=false
overlay_hotkey=PLUS
compatibility_mode=false

[Mod.package-id]
package=<existing absolute or root-relative BEM path>
enabled=true
options=group:choice&other-group:choice
parameters=width:500&height:300
parameters_saved=width:700&height:300
```

Fixed appearances in BEM 1.0 and 2.0 use `appearance`. Composable models use
`options`, and a standalone attachment needs neither field. PLUS is bare VK_OEM_PLUS (0xBB),
the main keyboard `=` key; ADD is VK_ADD (0x6B), the numpad key. Read aliases are
OemPlus, OEM_PLUS, `=`, and literal `+`; modifier chords remain supported. The
custom-model adapter uses the shared input parser and rejects unknown bindings.

## Lifecycle and IPC

Host creates `Local\BetterEndfieldNext.ModelOverlay.<game-pid>` mapping, initializes
`model_overlay_protocol.h::Shared`, then starts the companion with `--game-pid`
and `--mapping`. Shared paths are immutable for the session. The installed library
is `<install-root>/models`, the legacy library is `<runtime-root>/packages`; saved
`Mod.* package` paths are authoritative. The host handles Win32 process lifetime
and publishes startup hot-switch mode plus the existing registry pump acceptance
result/hash. It also exchanges driver controls. It performs no Unity calls on a companion/overlay thread.

Companion polls fresh runtime settings and package mtimes. It uses a per-game mutex
to prevent duplicate windows, follows the game client with per-monitor DPI, hides on
loss of foreground/minimize, and exits on game exit or host shutdown. Closing the
window saves `overlay_visible=false`; disabling leaves management files intact.
The companion remains available to observe later `overlay_enabled=true` even when
initially disabled. Runtime experimental mode changes continue to require restart.
Only the original registry/generation/resource-job path handles model replacement;
the overlay has no payload decode, warmup, replacement or model hook command.

Save feedback means persisted/accepted by the existing runtime, not that a frame-sliced
load has finished. With hot_switch off it reports restart required. No explanatory
small print is rendered in the window.

## Offline verification

In the `panel.html` demo, click the model name, the gap beside the switch
and the bottom edge of the card. Each click should leave the list and the
enabled state unchanged. The switch should toggle in place. Click the preview
or focus it and press Enter to open details. Repeat at 50% and 150% zoom.

`tests/model_overlay_tests.cpp` is a standalone local test executable linked with
the freshly compiled bem.cpp/mod_registry.cpp and the existing BemZstd static library.
It exercises panel startup and failure handling, complete/default/dormant selections, constraints, ticks, unknown fields,
per-character exclusivity, close-all, optimistic concurrent UI rebase, parallel writers,
metadata reuse and OEM aliases. Compile the companion and module translation units
locally; do not run a full build, deployment or a game session for this work.
