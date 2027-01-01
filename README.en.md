# Better Endfield Next

[English](README.en.md) · [简体中文](README.md)

Better Endfield Next is an unofficial open-source toolkit for *Arknights: Endfield*. Manage character appearances, voices, cameras, MMD playback and the game interface on Windows and Android. Windows also supports combat analysis and headhunting history.

**[Download the latest stable release](https://github.com/Dr-hydra/Better-Endfield/releases/latest)** · [Changelog](CHANGELOG.md) · [Documentation](docs/INDEX.md) · [Diagnostics](docs/user/DIAGNOSTICS.en.md) · [Report an issue](https://github.com/Dr-hydra/Better-Endfield/issues)

## Install and start

### Windows

1. Install the `Setup.exe` asset. You need Windows 10 or 11 x64 and the [.NET 10 Desktop Runtime for x64](https://dotnet.microsoft.com/en-us/download/dotnet/10.0). Windows may flag the project's self-signed certificate as untrusted.
2. Open the manager and check the game path. A new configuration defaults to **No injection**, which starts the game with in-game enhancements disabled.
3. To use in-game features, choose a loading method on the home page or in Settings, enable the features you want, then restart the game.

| Loading method | When to choose it | How to start |
| --- | --- | --- |
| Built-in injector | Start from the manager without placing a loader proxy in the game folder | Use the manager or a shortcut it creates |
| XInput autoload | Also load from the official launcher or a game shortcut | Install or update the proxy in Settings first. The manager disables normal and Steam launch while the proxy is missing or outdated |

Remove the project's XInput proxy in the manager before switching methods. The manager leaves other software's `xinput1_4.dll` in place. OptiScaler has separate deployment controls. See [Steam launch for the Chinese client](docs/host/STEAM_CN_LAUNCH.md) for details.

### Android

1. Install the `Android-arm64.apk` asset on an ARM64 device running Android 10 or newer. In-game features require a framework that supports libxposed API 102.
2. Enable the module in the framework and select the game client you play in its scope.
3. Configure features in the module app, force-stop the game and reopen it. The panel lives in the game window and needs no system overlay permission. See the [Android guide](android/README.md#english).

When migrating from 3.x, back up your own files. On Windows, remove the old XInput proxy before uninstalling the old app. Next has a separate installation identity. Reconfigure your settings, re-enable the Android module and select its scope again. You can reimport BEM and MMD files.

## Feature overview

Search the home page for a feature such as “Hide UID”, “Media screen” or “FOV” to jump to its settings. On Windows, use the arrow keys to select, Enter to open and Esc to clear. Results depend on the client version, hardware and imported content.

| Feature | Windows x64 | Android ARM64 |
| --- | --- | --- |
| [Character models](docs/custom_model/INDEX.md) | Import, preview and manage appearances and parts | Same, plus mobile texture conversion |
| Title screen and voice | Characters, animations, theme colors and per-character languages | Supported |
| [Camera and MMD](docs/modules/CAMERA.md) | Free camera, time freeze, camera paths and dancing with teammates and NPCs while moving | Group dancing and movement with in-game playback controls |
| Interface and sustained dash | UID, HUD, touch layout, mouse-to-touch and character dash | UID, HUD, PC layout and character dash |
| [Reception room screens](docs/modules/MEDIA_SCREEN.md) | Images, videos, local window projection and control | Images and videos |
| Display | [OptiScaler](docs/ui/DISPLAY_PIPELINE.md) upscaling, frame generation and sharpening | Internal rendering resolution |
| [Combat analysis](docs/combat_stats/COMBAT_RUNTIME_CONTRACTS.md) and [headhunting history](docs/web/WEB_BACKEND_ARCHITECTURE.md) | Local storage, analysis, import, export and sharing | — |
| [OmniMix](docs/music/OMNIMIX.md) | Local music backend | — |

[Endfield Mod Loader](https://github.com/Dr-hydra/Endfield-Mod-Loader) provides third-party native modules and first-person mode as a separate project. [Downloads](https://github.com/Dr-hydra/Endfield-Mod-Loader/releases/latest) · [First-person guide](https://github.com/Dr-hydra/Endfield-Mod-Loader/blob/main/examples/first-person/README.md)

## BEM models and creator tools

Import a `.bem` package and choose an appearance in the model manager. You can install several packages for a character and enable one at a time. Restart the game to apply changes. Experimental hot switching depends on resource reloads. Close the game before updating or removing packages.

- [Model settings and experiments](docs/user/MODELS.md) · [Model preview](docs/custom_model/BEM_PREVIEW.md) · [Android import](docs/custom_model/ANDROID_BEM_ZIP_IMPORT.md)
- [Creator guide](docs/custom_model/BEM_CREATOR_GUIDE.en.md) · [Format and API references](docs/custom_model/INDEX.md) · [BEM Studio](https://github.com/Dr-hydra/BEM-Studio/releases/latest)

## Development and support

- Start with the [architecture overview](docs/architecture/RUNTIME.md) and [build instructions](docs/workspace/BUILDING.md). Review the [testing guide](docs/workspace/TESTING.md) and [commit policy](docs/workspace/COMMIT_POLICY.md) before submitting changes.
- Include the app and game versions, platform, loading method and steps to reproduce in reports. Follow the [diagnostics guide](docs/user/DIAGNOSTICS.en.md) and remove personal information before sharing logs.

## License

Better Endfield Next is licensed under [AGPL-3.0-only](LICENSE) and is independent of the game developer and publisher. See [third-party notices](THIRD_PARTY_NOTICES.md) and the [name and logo policy](NAME_AND_LOGO.en.md). Consider the service rules and account risks before use. Check redistribution rights for models, motion data and audio before sharing them.
