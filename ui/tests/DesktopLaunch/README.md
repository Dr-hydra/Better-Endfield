# Desktop launch regression

Run `pwsh -File ui/tests/DesktopLaunch/run.ps1` with the workspace .NET SDK installed. An explicit local configuration can be supplied with `-WorkspaceConfig`.

The harness links production voice-catalog, display and XInput deployment services, supplies a tiny synthetic PCK/index, and runs the Release assembly. It creates only synthetic game/install/settings directories under the build output; no real game or injector is launched.

Checks cover voice preparation, catalog rollback, cache reuse with missing durations, OptiScaler repair and removal, preservation of existing user files, proxy installation and immediate inspection, persisted JSON ownership, repeated launcher installation, recovery of a same-hash proxy without its manifest, old-version updates, uninstall status and unknown-loader protection. Debug symbols are disabled to reproduce the published Release metadata behavior.

`-PreviousProxyPath <official v4.0.0 payload>` also verifies unmarked-release upgrade/manifest repair and uninstall. A one-byte-modified copy must remain protected.

To verify the serialization contract after obfuscation, supply `-PublishedAssembly`, `-ManifestType` and `-Dependencies` together. The type must be the deployed manifest type name. Without these parameters the harness reports this check as skipped.
