# Logs and diagnostics

[简体中文](DIAGNOSTICS.md) · [Install and start](../../README.en.md#install-and-start) · [Documentation](../INDEX.md)

## Locate the problem

| Symptom | Check first | Useful sources |
| --- | --- | --- |
| Windows launch is disabled | Check the game path. If you selected XInput, install or update the proxy in Settings | Manager, Host |
| No in-game features work | Check for No injection on Windows. On Android, check [framework scope](../../android/README.md#english) and restart the game process | Manager, Host |
| One feature fails | Record the page, character or scene. After a game update, check for both app and core resource updates | Affected module |
| A media screen stops updating | Try a local image, then check the video or Windows capture source separately | Media screen |
| An update stops | Note whether the app or core resource update failed. Keep the error message and local resource version | Manager |

## Capture one reproduction

1. Open **Settings → Logs and diagnostics** on Windows or **About → Logs and diagnostics** on Android. You can also search for “log level” on the home page.
2. Leave the global level at **Info**. Under **Advanced**, set the affected module to **Debug**. For example, select only the music module for a track-switching problem. Use **Trace** briefly if the sequence of events is still unclear.
3. Note the time and reproduce the issue once. For startup problems, restart the game after changing the level.
4. Select **Export logs**, review the output and return the module to the global setting. Increasing verbosity only affects new entries.

**Off** disables regular logging for that source. **Error** records failures. **Warn** adds warnings. **Info** adds routine status and is the default. **Debug** adds diagnostic details. **Trace** adds the most detail and fills files fastest. A module override takes precedence over the global setting. Expensive diagnostic sampling has separate controls.

## Export and clear

- **Windows** exports a ZIP of known application logs. The default directory is `%LocalAppData%\BetterEndfieldNext\logs`. The desktop app, background service and game process write separate files.
- **Android** opens the system share sheet with a text report of up to 4 MiB. Reading private game logs requires root. Without access, the report still includes local diagnostics and identifies missing data.
- Writers rotate at about 4 MiB per file and keep up to three backups. Export important entries before clearing. Clearing leaves saved reports and the Android system log intact. A stopped game processes the clear request on its next launch.

The exporter masks common sensitive fields. Before [filing a public issue](https://github.com/Dr-hydra/Better-Endfield/issues), check usernames, account details, UIDs, tokens, personal paths and screenshots. Include only the relevant excerpts, app and game versions, OS, loading method, steps to reproduce, expected behavior and actual result.
