# Gacha storage and sync regression

Run `pwsh -File ui/tests/GachaRecordStoreTests/run.ps1` using the workspace .NET SDK. Pass `-WorkspaceConfig` to select an explicit workspace configuration.

The harness links production models, storage, statistics and the API client. It runs the Release build without debug symbols. All API calls use an in-memory HTTP handler.

Checks cover export schema and timestamp, character/weapon/pool field preservation, export/import round trips, empty data, old exports, optional pool metadata, automatic cache persistence, and a filesystem failure preserving an earlier export. Other checks cover same-second exports, recovery of damaged caches, pool metadata errors, incremental sync with unnamed records, pagination and continuation, cross-pool pity and unknown UP results.

All fixtures live in a unique temporary directory. Real caches and Documents exports are untouched.
