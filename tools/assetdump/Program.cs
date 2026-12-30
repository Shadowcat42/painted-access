// assetdump: reads the game's packed assets (IoStore .utoc/.ucas) and writes them as JSON, Blueprint
// bytecode included, so the game's own logic can be read instead of guessed at.
//
//   assetdump mesh <out dir> <filter...>  static meshes' triangles as .obj (what "complex as simple" collides with)
//   assetdump land <package list file> <x0> <x1> <y0> <y1>  landscape heights in that box: "x y z" per vertex
//   assetdump landgrid <filter...>        each landscape collision piece's grid: "x y scale-x scale-y scale-z quads quad-scale yaw package"
//   assetdump solid <out dir or -> <map path... or @file>  everything solid in a level, exactly as the game has it (Solid.cs)
//   assetdump list <filter...>            asset paths containing every filter (case-insensitive)
//   assetdump dump <out dir> <filter...>  each matching asset as <out dir>/<path>.json
//   assetdump raw <out dir> <filter...>   any matching packed file as it is (config .ini files)
//   assetdump rawin <out dir> <list file> the packed files named in the list, as they are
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

if (args.Length < 2 || (args[0] != "list" && args[0] != "dump" && args[0] != "raw" && args[0] != "rawin" && args[0] != "find" && args[0] != "findin" && args[0] != "grep" && args[0] != "mesh" && args[0] != "land" && args[0] != "landgrid" && args[0] != "solid")) {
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

if (args[0] == "solid") return Solid.Run(provider, args[1], args[2].StartsWith("@") ? File.ReadAllLines(args[2][1..]).Where(l => l.Trim().Length > 0).Select(l => l.Trim()).ToList() : args.Skip(2).ToList());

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

if (args[0] == "rawin") {
    foreach (var p in File.ReadLines(args[2]).Where(l => l.Length > 0)) {
        if (!provider.Files.ContainsKey(p)) { Console.Error.WriteLine($"not found: {p}"); continue; }
        var file = Path.Combine(args[1], p);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllBytes(file, provider.SaveAsset(p));
    }
    return 0;
}

if (args[0] == "landgrid") {
    // Where the corners of the ground's squares lie, for the traces that must not meet them (off_corners in engine.cpp).
    var ci = System.Globalization.CultureInfo.InvariantCulture;
    var name = System.Text.Encoding.ASCII.GetBytes("LandscapeHeightfieldCollisionComponent");
    int maps = 0, pieces = 0;
    foreach (var p in provider.Files.Keys.Where(p => p.EndsWith(".umap", StringComparison.OrdinalIgnoreCase) && args.Skip(1).All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase))).OrderBy(p => p)) {
        ++maps;
        try {
            if (provider.SaveAsset(p).AsSpan().IndexOf(name) < 0) continue;
            foreach (var e in provider.LoadPackage(p).GetExports().Where(e => e.ExportType == "LandscapeHeightfieldCollisionComponent")) {
                var root = e.GetOrDefault<CUE4Parse.UE4.Assets.Exports.UObject?>("AttachParent");
                var at = root?.GetOrDefault("RelativeLocation", new CUE4Parse.UE4.Objects.Core.Math.FVector(0, 0, 0)) ?? new(0, 0, 0);
                var sc = root?.GetOrDefault("RelativeScale3D", new CUE4Parse.UE4.Objects.Core.Math.FVector(1, 1, 1)) ?? new(1, 1, 1);
                var yaw = root?.GetOrDefault("RelativeRotation", new CUE4Parse.UE4.Objects.Core.Math.FRotator(0, 0, 0)).Yaw ?? 0;
                var rel = e.GetOrDefault("RelativeLocation", new CUE4Parse.UE4.Objects.Core.Math.FVector(0, 0, 0));
                Console.WriteLine(string.Format(ci, "{0:R} {1:R} {2:R} {3:R} {4:R} {5} {6:R} {7:R} {8}{9}", at.X + sc.X * rel.X, at.Y + sc.Y * rel.Y, sc.X, sc.Y, sc.Z,
                    e.GetOrDefault("CollisionSizeQuads", 0), e.GetOrDefault("CollisionScale", 0f), yaw, p, root == null ? " NOROOT" : ""));
                ++pieces;
            }
        } catch (Exception ex) {
            Console.Error.WriteLine($"{p}: {ex.Message}");
        }
    }
    Console.Error.WriteLine($"{maps} maps, {pieces} pieces");
    return 0;
}

if (args[0] == "land") {
    var ci = System.Globalization.CultureInfo.InvariantCulture;
    var box = args.Skip(2).Take(4).Select(a => double.Parse(a, ci)).ToArray();
    // With a sixth argument "holes": only the points whose square (towards +x +y) is cut out of the ground, by the
    // engine's visibility layer ("DataLayer", a hole from 170 of 255 up). No collision there.
    bool holes = args.Length > 6 && args[6] == "holes";
    foreach (var p in File.ReadLines(args[1]).Where(l => l.Length > 0)) {
        foreach (var e in provider.LoadPackage(p).GetExports().Where(e => e.ExportType == "LandscapeComponent")) {
            var root = e.GetOrDefault<CUE4Parse.UE4.Assets.Exports.UObject?>("AttachParent");
            var at = root?.GetOrDefault("RelativeLocation", new CUE4Parse.UE4.Objects.Core.Math.FVector(0, 0, 0)) ?? new(0, 0, 0);
            var sc = root?.GetOrDefault("RelativeScale3D", new CUE4Parse.UE4.Objects.Core.Math.FVector(1, 1, 1)) ?? new(1, 1, 1);
            var rel = e.GetOrDefault("RelativeLocation", new CUE4Parse.UE4.Objects.Core.Math.FVector(0, 0, 0));
            int quads = e.GetOrDefault("SubsectionSizeQuads", 63), subs = e.GetOrDefault("NumSubsections", 1);
            double X(int i) => at.X + sc.X * (rel.X + i);
            double Y(int j) => at.Y + sc.Y * (rel.Y + j);
            if (X(0) > box[1] || X(quads * subs) < box[0] || Y(0) > box[3] || Y(quads * subs) < box[2]) continue;
            var tex = e.GetOrDefault<CUE4Parse.UE4.Assets.Exports.Texture.UTexture2D?>("HeightmapTexture");
            var mip = tex?.PlatformData?.Mips?.FirstOrDefault(m => m.BulkData?.Data != null);
            Console.Error.WriteLine($"{e.Name} at {at} scale {sc} rel {rel} texture {tex?.Format} {mip?.SizeX}x{mip?.SizeY}");
            if (mip == null) continue;
            var bias = e.GetOrDefault("HeightmapScaleBias", new CUE4Parse.UE4.Objects.Core.Math.FVector4(0, 0, 0, 0));
            int ox = (int)Math.Round(bias.Z * mip.SizeX), oy = (int)Math.Round(bias.W * mip.SizeY);
            var d = mip.BulkData!.Data!;
            byte[]? hd = null; int hw = 0, hx = 0, hy = 0, hc = 0;
            if (holes) {
                foreach (var a in e.GetOrDefault("WeightmapLayerAllocations", Array.Empty<CUE4Parse.UE4.Assets.Objects.FStructFallback>())) {
                    if (a.GetOrDefault("LayerInfo", new CUE4Parse.UE4.Objects.UObject.FPackageIndex()).Name != "DataLayer") continue;
                    var wt = e.GetOrDefault("WeightmapTextures", Array.Empty<CUE4Parse.UE4.Assets.Exports.Texture.UTexture2D>())[a.GetOrDefault<byte>("WeightmapTextureIndex")];
                    var wm = wt.PlatformData.Mips.First(m => m.BulkData?.Data != null);
                    var wb = e.GetOrDefault("WeightmapScaleBias", new CUE4Parse.UE4.Objects.Core.Math.FVector4(0, 0, 0, 0));
                    hd = wm.BulkData!.Data!; hw = wm.SizeX; hx = (int)(wb.Z * wm.SizeX); hy = (int)(wb.W * wm.SizeY);
                    hc = new[] { 2, 1, 0, 3 }[a.GetOrDefault<byte>("WeightmapTextureChannel")];
                    Console.Error.WriteLine($"{e.Name} hole layer, texture {wt.Format} {wm.SizeX}x{wm.SizeY}, channel byte {hc}, from {hx} {hy}");
                }
                if (hd == null) continue;
            }
            for (int sj = 0; sj < subs; sj++) for (int j = 0; j <= quads; j++) for (int si = 0; si < subs; si++) for (int i = 0; i <= quads; i++) {
                double x = X(si * quads + i), y = Y(sj * quads + j);
                if (x < box[0] || x > box[1] || y < box[2] || y > box[3]) continue;
                int o = ((oy + sj * (quads + 1) + j) * mip.SizeX + ox + si * (quads + 1) + i) * 4;  // BGRA: height in R (high), G (low)
                if (hd != null && (i == quads || j == quads || hd[((hy + sj * (quads + 1) + j) * hw + hx + si * (quads + 1) + i) * 4 + hc] < 170)) continue;
                double h = ((d[o + 2] << 8 | d[o + 1]) - 32768) / 128.0;
                Console.WriteLine(string.Format(ci, "{0:F1} {1:F1} {2:F1}", x, y, at.Z + sc.Z * (rel.Z + h)));
            }
        }
    }
    return 0;
}

if (args[0] == "mesh") {
    var meshFilters = args.Skip(2).ToArray();
    foreach (var p in provider.Files.Keys.Where(p => p.EndsWith(".uasset") && meshFilters.All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase))).Take(50).ToList()) {
        foreach (var m in provider.LoadPackage(p).GetExports().OfType<CUE4Parse.UE4.Assets.Exports.StaticMesh.UStaticMesh>()) {
            var lod = m.RenderData?.LODs?.FirstOrDefault(l => l.PositionVertexBuffer != null && l.IndexBuffer != null);
            if (lod == null) continue;
            var inv = System.Globalization.CultureInfo.InvariantCulture;
            var text = new System.Text.StringBuilder();
            foreach (var v in lod.PositionVertexBuffer!.Verts) text.Append(string.Format(inv, "v {0} {1} {2}\n", v.X, v.Y, v.Z));
            for (int i = 0; i + 2 < lod.IndexBuffer!.Length; i += 3) text.Append($"f {lod.IndexBuffer[i] + 1} {lod.IndexBuffer[i + 1] + 1} {lod.IndexBuffer[i + 2] + 1}\n");
            Directory.CreateDirectory(args[1]);
            var file = Path.Combine(args[1], m.Name + ".obj");
            File.WriteAllText(file, text.ToString());
            Console.WriteLine(file);
        }
    }
    return 0;
}

if (args[0] == "grep" && args[1].StartsWith("@")) {
    // grep @<file> <filter...>: several names in one go; each asset with the ones it holds.
    var needles = File.ReadAllLines(args[1][1..]).Select(l => l.Trim()).Where(l => l.Length > 0).ToArray();
    var bytesOf = needles.Select(System.Text.Encoding.ASCII.GetBytes).ToArray();
    var paths = provider.Files.Keys.Where(p => p.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) || p.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
        .Where(p => args.Skip(2).All(f => p.Contains(f, StringComparison.OrdinalIgnoreCase))).ToList();
    var failed = 0;
    Parallel.ForEach(paths, new ParallelOptions { MaxDegreeOfParallelism = 3 }, p => {
        try {
            var b = provider.SaveAsset(p);
            var has = needles.Where((_, i) => b.AsSpan().IndexOf(bytesOf[i]) >= 0).ToList();
            if (has.Count > 0) lock (needles) Console.WriteLine(p + "\t" + string.Join(",", has));
        } catch (Exception) { Interlocked.Increment(ref failed); }
    });
    Console.Error.WriteLine($"{paths.Count} assets looked at, {failed} couldn't be read");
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
