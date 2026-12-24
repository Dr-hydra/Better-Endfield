using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace BetterEndfieldNext.Core.Services;

internal sealed record UpdateCheckResult(
    string CurrentVersion,
    string? LatestVersion,
    string ReleasesUrl,
    bool HasRelease,
    bool IsUpdateAvailable);

internal static partial class UpdateService
{
    public const string RepositoryUrl = "https://github.com/Dr-hydra/Better-Endfield";
    public const string ReleasesUrl = RepositoryUrl + "/releases";

    private static readonly HttpClient Client = CreateClient();

    // Never fall back to a literal: a hardcoded version silently goes stale and
    // then reports the wrong build forever. AssemblyVersion comes from the same
    // Directory.Build.props property and is always present.
    public static string CurrentVersion
    {
        get
        {
            Assembly assembly = Assembly.GetExecutingAssembly();
            string? informational = assembly
                .GetCustomAttribute<AssemblyInformationalVersionAttribute>()?
                .InformationalVersion?
                .Split('+')[0];
            if (!string.IsNullOrWhiteSpace(informational)) return informational;
            Version? version = assembly.GetName().Version;
            return version is null
                ? "0.0.0"
                : $"{version.Major}.{version.Minor}.{version.Build}";
        }
    }

    internal static UpdateCheckResult? ReadRelease(string? tag, string? url)
    {
        if (string.IsNullOrWhiteSpace(tag) || !VersionPattern().IsMatch(tag)
            || url is null || !url.StartsWith(ReleasesUrl + "/tag/", StringComparison.Ordinal)
            || !Uri.TryCreate(url, UriKind.Absolute, out var link)
            || !link.AbsoluteUri.StartsWith(ReleasesUrl + "/tag/", StringComparison.Ordinal)) return null;
        return new UpdateCheckResult(CurrentVersion, tag, link.AbsoluteUri, true, CompareVersions(tag, CurrentVersion) > 0);
    }

    public static async Task<UpdateCheckResult> CheckAsync(CancellationToken cancellationToken, bool refresh = false)
    {
        try
        {
            if (await DistributionService.IndexAsync(cancellationToken, refresh) is { } index &&
                index.TryGetProperty("software", out var software) && software.ValueKind == JsonValueKind.Object &&
                software.TryGetProperty("version", out var version) && version.ValueKind == JsonValueKind.String &&
                software.TryGetProperty("releaseUrl", out var url) && url.ValueKind == JsonValueKind.String &&
                ReadRelease(version.GetString(), url.GetString()) is { } release)
                return release;
        }
        catch (Exception ex) when (!cancellationToken.IsCancellationRequested &&
            ex is HttpRequestException or IOException or InvalidDataException or JsonException or OperationCanceledException)
        {
            // The software release is still available when the resource index is offline.
        }
        cancellationToken.ThrowIfCancellationRequested();
        using HttpResponseMessage response = await Client.GetAsync(
            "https://api.github.com/repos/Dr-hydra/Better-Endfield/releases/latest",
            cancellationToken);
        if (response.StatusCode == System.Net.HttpStatusCode.NotFound)
        {
            return new UpdateCheckResult(
                CurrentVersion,
                null,
                ReleasesUrl,
                HasRelease: false,
                IsUpdateAvailable: false);
        }

        response.EnsureSuccessStatusCode();
        await using Stream stream = await response.Content.ReadAsStreamAsync(cancellationToken);
        using JsonDocument document = await JsonDocument.ParseAsync(
            stream,
            cancellationToken: cancellationToken);
        JsonElement root = document.RootElement;
        string latestVersion = root.GetProperty("tag_name").GetString() ?? string.Empty;
        string releasesUrl = root.TryGetProperty("html_url", out JsonElement htmlUrl)
            ? htmlUrl.GetString() ?? ReleasesUrl
            : ReleasesUrl;
        return ReadRelease(latestVersion, releasesUrl)
            ?? throw new InvalidDataException("Invalid software release metadata.");
    }

    private static HttpClient CreateClient()
    {
        var client = new HttpClient
        {
            Timeout = TimeSpan.FromSeconds(12)
        };
        client.DefaultRequestHeaders.UserAgent.ParseAdd(
            $"BetterEndfieldNext/{CurrentVersion}");
        client.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
        return client;
    }

    private static int CompareVersions(string left, string right)
    {
        SemanticVersion leftVersion = SemanticVersion.Parse(left);
        SemanticVersion rightVersion = SemanticVersion.Parse(right);
        int comparison = leftVersion.Numeric.CompareTo(rightVersion.Numeric);
        if (comparison != 0)
        {
            return comparison;
        }
        if (leftVersion.IsPrerelease != rightVersion.IsPrerelease)
        {
            return leftVersion.IsPrerelease ? -1 : 1;
        }
        return leftVersion.PrereleaseNumber.CompareTo(rightVersion.PrereleaseNumber);
    }

    private readonly record struct SemanticVersion(
        Version Numeric,
        bool IsPrerelease,
        int PrereleaseNumber)
    {
        public static SemanticVersion Parse(string value)
        {
            Match match = VersionPattern().Match(value.Split('+')[0]);
            if (!match.Success)
            {
                return new SemanticVersion(new Version(), true, 0);
            }

            int major = int.Parse(match.Groups["major"].Value);
            int minor = int.Parse(match.Groups["minor"].Value);
            int patch = match.Groups["patch"].Success
                ? int.Parse(match.Groups["patch"].Value)
                : 0;
            string suffix = match.Groups["suffix"].Value;
            Match suffixNumber = TrailingNumberPattern().Match(suffix);
            return new SemanticVersion(
                new Version(major, minor, patch),
                !string.IsNullOrWhiteSpace(suffix),
                int.TryParse(suffixNumber.Value, out int number) ? number : 0);
        }
    }

    [GeneratedRegex(
        @"^[vV]?(?<major>\d{1,9})\.(?<minor>\d{1,9})(?:\.(?<patch>\d{1,9}))?(?<suffix>[-+].*)?$",
        RegexOptions.CultureInvariant)]
    private static partial Regex VersionPattern();

    [GeneratedRegex(@"\d+$", RegexOptions.CultureInvariant)]
    private static partial Regex TrailingNumberPattern();
}
