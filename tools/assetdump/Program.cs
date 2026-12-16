// assetdump: reads the game's packed assets (IoStore .utoc/.ucas) and writes them as JSON, Blueprint
// bytecode included, so the game's own logic can be read instead of guessed at.
//
//   assetdump list <filter...>            asset paths containing every filter (case-insensitive)
//   assetdump dump <out dir> <filter...>  each matching asset as <out dir>/<path>.json
//   assetdump raw <out dir> <filter...>   any matching packed file as it is (config .ini files)
//   assetdump find <type> <filter...>     exports whose type contains <type>, one JSON line each on
//                                         stdout (name, type, its properties); writes no files
//
// The game's Paks folder comes from tools/game-dir.ps1 (the Steam install); mappings from sdk/.
// Oodle (the game's compression) is a DLL next to this tool: oo2core_9_win64.dll.
using CUE4Parse.Compression;
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider;
using CUE4Parse.UE4.Versions;
using Newtonsoft.Json;

// The repo is the folder above the tool that holds tools/game-dir.ps1; that script names the game folder.
static string RepoRoot() {
    var d = new DirectoryInfo(AppContext.BaseDirectory);
    while (d != null && !File.Exists(Path.Combine(d.FullName, "tools", "game-dir.ps1"))) d = d.Parent;
    return d?.FullName ?? throw new Exception("repo not found above the tool");
}

static string GameDir(string repo) {
    var psi = new System.Diagnostics.ProcessStartInfo("powershell.exe",
        $"-NoProfile -ExecutionPolicy Bypass -File \"{Path.Combine(repo, "tools", "game-dir.ps1")}\"") {
        RedirectStandardOutput = true, UseShellExecute = false };
    using var p = System.Diagnostics.Process.Start(psi)!;
    var dir = p.StandardOutput.ReadToEnd().Trim();
    p.WaitForExit();
    if (p.ExitCode != 0 || !Directory.Exists(dir)) throw new Exception("game folder not found (tools/game-dir.ps1)");
    return dir;
}

if (args.Length < 2 || (args[0] != "list" && args[0] != "dump" && args[0] != "raw" && args[0] != "find" && args[0] != "findin" && args[0] != "grep")) {
    Console.Error.WriteLine("usage: assetdump list <filter...> | assetdump dump <out dir> <filter...>");
    return 2;
}
var repo = RepoRoot();
var game = GameDir(repo);
var oodle = Path.Combine(AppContext.BaseDirectory, OodleHelper.OODLE_DLL_NAME);
if (!File.Exists(oodle)) oodle = Path.Combine(repo, "tools", "assetdump", OodleHelper.OODLE_DLL_NAME);
if (!File.Exists(oodle)) {
    Console.Error.WriteLine($"missing {OodleHelper.OODLE_DLL_NAME} (see tools/assetdump/README.md)");
    return 1;
}
OodleHelper.Initialize(oodle);

// CUE4Parse 1.2.2 reads usmap up to version 3; Dumper-7 writes 4. usmap_v3.py converts it.
var usmaps = Directory.GetFiles(Path.Combine(repo, "sdk"), "*.usmap.cue4parse", SearchOption.AllDirectories);
if (usmaps.Length == 0) {
    Console.Error.WriteLine("no sdk/<build>/Mappings/*.usmap.cue4parse: run tools/assetdump/usmap_v3.py (see README)");
    return 1;
}
var usmap = usmaps.OrderBy(f => f).Last();
var provider = new DefaultFileProvider(Path.Combine(game, "Sandfall", "Content", "Paks"), SearchOption.TopDirectoryOnly,
                                       new VersionContainer(EGame.GAME_UE5_4), StringComparer.OrdinalIgnoreCase);
provider.MappingsContainer = new FileUsmapTypeMappingsProvider(usmap);
provider.ReadScriptData = true;
provider.Initialize();
provider.Mount();

if (args[0] == "raw") {
    // Any packed file as it is (config .ini files and the like): raw <outdir> <filter...>
    var rawFilters = args.Skip(2).ToArray();
    var rawMatches = provider.Files.Keys.Where(p => rawFilters.All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase))).OrderBy(p => p).ToList();
    if (rawMatches.Count > 200) {
        Console.Error.WriteLine($"{rawMatches.Count} files match; narrow the filter (limit 200)");
        return 1;
    }
    foreach (var p in rawMatches) {
        var file = Path.Combine(args[1], p);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllBytes(file, provider.SaveAsset(p));
        Console.WriteLine(file);
    }
    return 0;
}

if (args[0] == "grep") {
    // Which assets mention a name (an import, a function, a property): grep <text> <filter...>.
    // Searches each asset's unpacked bytes (its name table holds every name it uses), in memory.
    var needle = System.Text.Encoding.ASCII.GetBytes(args[1]);
    var grepFilters = args.Skip(2).ToArray();
    var hits = 0;
    foreach (var p in provider.Files.Keys.Where(p => p.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) || p.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
                 .Where(p => grepFilters.All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase))).OrderBy(p => p)) {
        try {
            var bytes = provider.SaveAsset(p);
            if (bytes.AsSpan().IndexOf(needle) >= 0) {
                Console.WriteLine(p);
                ++hits;
            }
        } catch (Exception) {
        }
    }
    Console.Error.WriteLine($"{hits} assets");
    return 0;
}

if (args[0] == "findin") {
    // findin <text> <file of package paths>: every export in those packages whose type or outer
    // contains the text, one JSON line each (as find, without searching every package).
    var text = args[1];
    var found = 0;
    foreach (var p in File.ReadAllLines(args[2]).Select(l => l.Trim()).Where(l => l.Length > 0)) {
        try {
            foreach (var e in provider.LoadPackage(p).GetExports()) {
                var outer = e.Outer?.Name ?? "";
                if (!e.ExportType.Contains(text, StringComparison.OrdinalIgnoreCase) && !outer.Contains(text, StringComparison.OrdinalIgnoreCase)) continue;
                Console.WriteLine(JsonConvert.SerializeObject(new { package = p, export = Newtonsoft.Json.Linq.JToken.Parse(JsonConvert.SerializeObject(e)) }));
                ++found;
            }
        } catch (Exception ex) {
            Console.Error.WriteLine($"{p}: {ex.Message}");
        }
    }
    Console.Error.WriteLine($"{found} exports");
    return 0;
}

if (args[0] == "find") {
    // In memory, no limit: a level's thousands of chunks can be searched without writing them out.
    var type = args[1];
    var findFilters = args.Skip(2).ToArray();
    var found = 0;
    foreach (var p in provider.Files.Keys.Where(p => p.EndsWith(".umap", StringComparison.OrdinalIgnoreCase) || p.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase))
                 .Where(p => findFilters.All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase))).OrderBy(p => p)) {
        try {
            foreach (var e in provider.LoadPackage(p).GetExports()) {
                if (!e.ExportType.Contains(type, StringComparison.OrdinalIgnoreCase)) continue;
                Console.WriteLine(JsonConvert.SerializeObject(new { package = p, export = Newtonsoft.Json.Linq.JToken.Parse(JsonConvert.SerializeObject(e)) }));
                ++found;
            }
        } catch (Exception ex) {
            Console.Error.WriteLine($"{p}: {ex.Message}");
        }
    }
    Console.Error.WriteLine($"{found} exports");
    return 0;
}

bool dump = args[0] == "dump";
string outDir = dump ? args[1] : "";
var filters = args.Skip(dump ? 2 : 1).ToArray();
var matches = provider.Files.Keys
    .Where(p => p.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) || p.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
    .Where(p => filters.All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase)))
    .OrderBy(p => p).ToList();
if (!dump) {
    foreach (var p in matches) Console.WriteLine(p);
    Console.Error.WriteLine($"{matches.Count} assets");
    return 0;
}
if (matches.Count > 200) {
    Console.Error.WriteLine($"{matches.Count} assets match; narrow the filter (limit 200)");
    return 1;
}
foreach (var p in matches) {
    try {
        var exports = provider.LoadPackage(p).GetExports();
        var file = Path.Combine(outDir, Path.ChangeExtension(p, ".json"));
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file, JsonConvert.SerializeObject(exports, Formatting.Indented));
        Console.WriteLine(file);
    } catch (Exception e) {
        Console.Error.WriteLine($"{p}: {e.Message}");
    }
}
return 0;
