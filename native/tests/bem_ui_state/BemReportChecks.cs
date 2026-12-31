using BetterEndfieldNext.Core.Services;

internal static class BemReportChecks
{
    internal static void Run(Action<bool, string> check)
    {
        var source = BemInspectionSummary.Read("""{"format":"component-n","analysis":{"components":[{},{}],"textures":24,"errors":[]}}""");
        check(source.CanProvideRecipe && !source.CanAutoConvert && !source.AlreadyPackaged && source.Detail.Contains("24"),
            "Source data alone was presented as conversion-ready");
        var verified = BemInspectionSummary.Read("""{"format":"component-n","conversion_ready":true,"matching":{"character_name":"女管理员","warnings":[]}}""");
        check(verified.CanAutoConvert && !verified.CanProvideRecipe && verified.Detail.Contains("女管理员"),
            "Verified conversion did not preserve the target and direct action");
        foreach (string format in new[] { "BEMv1", "BEMv1.1", "BEMv1.3" })
        {
            var package = BemInspectionSummary.Read(System.Text.Json.JsonSerializer.Serialize(new { format }));
            check(package.AlreadyPackaged && !package.CanProvideRecipe && !package.CanAutoConvert && package.NextStep.Length > 0,
                format + " did not offer direct import");
        }
        check(BemReportPresentation.Package("""{"package":{"name":"组合包","option_groups":[{"name":"服装"}]},"size":1000}""").Contains("服装"),
            "Creator report omitted option groups");
        var ambiguous = BemInspectionSummary.Read("""{"format":"unknown","entries":[{},{}]}""");
        check(ambiguous.CanProvideRecipe && !ambiguous.CanAutoConvert && ambiguous.Detail.Contains("2"), "Ambiguous entry guidance");
        check(BemReportPresentation.Failure("""{"issues":[{"message":"Missing verified profile"}]}""") == "Missing verified profile",
            "Failure report did not expose the diagnostic");
        var manual = BemInspectionSummary.Read("""{"format":"hash-lod","automation":{"status":"manual_only","reasons":["Custom Shader"]}}""");
        check(!manual.CanAutoConvert && !manual.AlreadyPackaged && manual.Detail.Contains("Custom Shader"), "Custom shader was not flagged for manual handling");
        var mapping = BemInspectionSummary.Read("""{"format":"hash-lod","automation":{"status":"requires_mapping","reasons":["Material mapping required"]},"analysis":{"components":[],"textures":0,"errors":[]}}""");
        check(!mapping.CanAutoConvert && mapping.CanProvideRecipe && mapping.Detail.Contains("Material mapping required"),
            "Mapping requirement did not explain why automatic conversion is unavailable");
    }
}
