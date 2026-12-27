using System.Text.Json;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Host.Rpc;

public sealed partial class BeRpcDispatcher
{
    // Only the manager sees this file identity. The iframe gets the SDK snapshot,
    // never a path, package ID, settings document or capability for another model.
    private static string? AuthorStamp(BemPackage package)
    {
        if (!package.HasAuthorPage) return null;
        try
        {
            var model = new FileInfo(package.File);
            var folder = new DirectoryInfo(BemPackageService.PanelDirectory(package.File));
            var ui = new DirectoryInfo(Path.Combine(folder.FullName, "ui"));
            var entry = new FileInfo(Path.Combine(ui.FullName, "index.html"));
            var owner = new FileInfo(Path.Combine(folder.FullName, ".bem-owner"));
            foreach (FileSystemInfo node in new FileSystemInfo[] { model, folder.Parent!, folder, ui, entry })
                if (!node.Exists || node.Attributes.HasFlag(FileAttributes.ReparsePoint)) return null;
            if (entry.Length == 0 || (owner.Exists && (owner.Attributes.HasFlag(FileAttributes.ReparsePoint) ||
                owner.Length > 96 || File.ReadAllText(owner.FullName) != package.Id))) return null;
            return FormattableString.Invariant($"{model.FullName}|{model.Length}|{model.LastWriteTimeUtc.Ticks}|{entry.Length}|{entry.LastWriteTimeUtc.Ticks}");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    // ManageModelPackagesAsync holds _libraryGate and has just read the latest
    // settings. Validate the entire patch before committing once, including
    // dependencies which become available only after the other changes.
    private static async Task<JsonElement> AuthorPanelAsync(BemPackageService service, string method, JsonElement? request)
    {
        string id = RequiredText(request, "id");
        string stamp = RequiredText(request, "stamp");
        var package = service.Packages.SingleOrDefault(p => p.Id == id);
        if (package == null || AuthorStamp(package) != stamp)
            return DesktopResult(new { stale = true });
        if (method == "model.authorApply")
        {
            var args = RequiredParameter(request, "args");
            if (args.ValueKind != JsonValueKind.Object || args.GetRawText().Length > 65536)
                throw new ArgumentException("Invalid request");
            switch (RequiredText(request, "operation"))
            {
                case "reset" when !args.EnumerateObject().Any():
                    if (package.IsComposable) package.RestoreOptions("");
                    else package.SelectedAppearance = package.DefaultAppearance;
                    foreach (var field in package.Parameters) package.SelectedParameters[field.Id] = field.Default;
                    break;
                case "apply":
                    ApplyAuthorPatch(package, args);
                    break;
                default:
                    throw new ArgumentException("Unsupported operation");
            }
            if (AuthorStamp(package) != stamp) return DesktopResult(new { stale = true });
            await service.SaveAsync();
        }
        return DesktopResult(new { snapshot = AuthorSnapshot(package, OptionalText(request, "lang") == "en") });
    }

    private static void ApplyAuthorPatch(BemPackage package, JsonElement args)
    {
        var fields = new HashSet<string>(StringComparer.Ordinal);
        var groups = new HashSet<string>(StringComparer.Ordinal);
        var ticks = new HashSet<string>(StringComparer.Ordinal);
        foreach (var field in args.EnumerateObject())
        {
            if (field.Name is not ("options" or "parameters") || !fields.Add(field.Name) ||
                field.Value.ValueKind != JsonValueKind.Object)
                throw new ArgumentException("Unsupported preset field");
            foreach (var edit in field.Value.EnumerateObject())
            {
                if (field.Name == "parameters")
                {
                    var parameter = package.Parameters.SingleOrDefault(p => p.Id == edit.Name);
                    if (!ticks.Add(edit.Name) || parameter == null || edit.Value.ValueKind != JsonValueKind.Number ||
                        !edit.Value.TryGetUInt32(out uint value) || !parameter.Accepts(value))
                        throw new ArgumentException("Invalid parameter");
                    package.SelectedParameters[edit.Name] = value;
                    continue;
                }
                if (!groups.Add(edit.Name) || edit.Value.ValueKind != JsonValueKind.String)
                    throw new ArgumentException("Invalid option");
                var choice = edit.Value.GetString()!;
                if (package.IsComposable)
                {
                    if (!package.OptionGroups.Any(group => group.Id == edit.Name && group.Choices.Any(c => c.Id == choice)))
                        throw new ArgumentException("Unknown choice");
                    package.SelectedOptions[edit.Name] = choice;
                }
                else if (edit.Name == "appearance" && package.Appearances.Any(a => a.Id == choice))
                    package.SelectedAppearance = choice;
                else throw new ArgumentException("Unknown appearance");
            }
        }
        if (groups.Count + ticks.Count == 0) throw new ArgumentException("Empty preset");
        var active = package.EffectiveOptions();
        if (!package.OptionsValid() || (package.IsComposable && !groups.IsSubsetOf(active.Keys)) ||
            package.Parameters.Any(p => ticks.Contains(p.Id) && !package.ParameterAvailable(p)))
            throw new ArgumentException("Control unavailable in selected combination");
    }

    private static object AuthorSnapshot(BemPackage package, bool english)
    {
        // A standalone 2.0 plan may have neither options nor an appearance.
        bool fixedAppearance = !package.IsComposable && package.Appearances.Count != 0;
        List<BemOptionGroup> groups = !fixedAppearance ? package.OptionGroups :
            [new() {
                Id = "appearance", Name = english ? "Appearance" : "外观",
                Choices = package.Appearances.Select(a => new BemOptionChoice { Id = a.Id, Name = a.Name }).ToList()
            }];
        var options = !fixedAppearance ? package.SelectedOptions :
            new Dictionary<string, string>(StringComparer.Ordinal) { ["appearance"] = package.SelectedAppearance };
        var active = package.IsComposable ? package.EffectiveOptions() : options;

        // Probe one candidate at a time, restoring the saved (possibly hidden) value.
        bool CanChoose(string group, string choice)
        {
            if (!active.ContainsKey(group)) return false;
            if (package.SelectionConstraints.Count == 0) return true;
            var saved = options[group];
            try
            {
                options[group] = choice;
                return package.OptionsValid();
            }
            finally { options[group] = saved; }
        }

        return new
        {
            info = new
            {
                package.Name, package.Author, package.Version, package.TargetId, package.TargetKind,
                formatVersion = FormattableString.Invariant($"{package.FormatMajor}.{package.FormatMinor}"),
                platform = "windows-x64", package.RequiredCapabilities,
                hostCapabilities = new { options = true, parameters = true, liveDrivers = false }
            },
            schema = new
            {
                groups = groups.Select(g => new { g.Id, g.Name, g.Choices }),
                parameters = package.Parameters.Select(p => new { p.Id, p.Name, p.Min, p.Max, p.Step, p.Default, p.Neutral })
            },
            state = new
            {
                package.Enabled, options, parameters = package.SelectedParameters,
                availableGroups = active.Keys,
                availableParameters = package.Parameters.Where(package.ParameterAvailable).Select(p => p.Id),
                availableChoices = groups.ToDictionary(g => g.Id,
                    g => g.Choices.Where(c => CanChoose(g.Id, c.Id)).Select(c => c.Id).ToArray()),
                // A manager is not a live in-game driver session.
                drivers = Array.Empty<object>()
            }
        };
    }
}
