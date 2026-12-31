// solid: everything in a level that has collision, read from the game's own records: the exact cooked shapes, where each
// thing stands (Blueprint defaults and attachments included), and whether its collision profile blocks the player.
//   mesh.bin     int count; per shape: int vertices, int triangles, floats, ints
//   solid.bin    per shape of mesh.bin: int pieces that are full inside (a trace starting in one hits at once), then for
//                each its first triangle and how many; none for bodies made of triangles, which are hollow
//   things.tsv   shape id, 12 numbers (rows of the matrix), what (block, climb, both, pawn, crouch), component type, mesh, actor,
//                component, profile, cell, data layers (comma-separated; empty: always there)
//   points.tsv   what the player gets about by (ReadPoints): kind, actor, cell, data layers, words that say how it is, 7 numbers
//                (from and to, radius), and for a handhold the ones it's linked to (comma-separated)
//   report.txt   what was read, and everything it could NOT turn into a shape: nothing is left out silently
using System.Collections.Concurrent;
using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using CUE4Parse.FileProvider;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.Component.StaticMesh;
using CUE4Parse.UE4.Assets.Objects;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.PhysicsEngine;
using CUE4Parse.UE4.Objects.UObject;

static class Solid {
    record struct P3(double X, double Y, double Z);
    sealed class Shape { public List<P3> V = new(); public List<int> F = new(); public List<int> Solid = new(); public int Id = -1; }
    // Rotation as axes (rows), place, scale: put together the way the engine does, scales multiplied per axis.
    sealed record Pose(double[] R, P3 L, P3 S);
    sealed record Profile(string Name, bool Query, string Type, Dictionary<string, int> Answers);

    static readonly ConcurrentDictionary<string, UObject?> Loaded = new();
    static readonly ConcurrentDictionary<string, Lazy<Shape?>> Shapes = new();
    static readonly ConcurrentDictionary<string, int> Trouble = new();
    static readonly Dictionary<string, Profile> Profiles = new(StringComparer.OrdinalIgnoreCase);
    static readonly Dictionary<string, (int Answer, bool Trace)> Channels = new(StringComparer.OrdinalIgnoreCase);
    static readonly Dictionary<string, string> ChannelIds = new(StringComparer.OrdinalIgnoreCase);

    static void Note(string what) => Trouble.AddOrUpdate(what, 1, (_, n) => n + 1);

    // --- properties, through the Blueprint defaults ---
    static UObject? Load(ResolvedObject? r) {
        if (r == null) return null;
        string key;
        try { key = r.GetPathName(); } catch { return null; }
        if (key.StartsWith("/Script/")) return null;
        return Loaded.GetOrAdd(key, _ => { try { return r.Load(); } catch { Note("could not load " + key); return null; } });
    }
    static List<UObject> Chain(UObject o) {
        var list = new List<UObject> { o };
        for (var t = Load(o.Template); t != null && list.Count < 12 && !list.Contains(t); t = Load(t.Template)) list.Add(t);
        return list;
    }
    static T? Get<T>(List<UObject> chain, string name, T? otherwise) {
        foreach (var o in chain) if (o.Properties.Any(p => p.Name.Text == name)) return o.GetOrDefault<T>(name, otherwise!);
        return otherwise;
    }
    static T? Field<T>(List<UObject> chain, string of, string name) where T : class {
        foreach (var o in chain) {
            var s = o.GetOrDefault<FStructFallback?>(of);
            if (s != null && s.Properties.Any(p => p.Name.Text == name)) return s.GetOrDefault<T?>(name);
        }
        return null;
    }
    static string? NameField(List<UObject> chain, string of, string name) {
        foreach (var o in chain) {
            var s = o.GetOrDefault<FStructFallback?>(of);
            if (s != null && s.Properties.Any(p => p.Name.Text == name)) return s.GetOrDefault<FName>(name).Text;
        }
        return null;
    }

    // --- collision profiles, from the game's own settings ---
    static int Answer(string s) => s.Contains("Ignore") ? 0 : s.Contains("Overlap") ? 1 : 2;
    static void ReadProfiles(DefaultFileProvider provider) {
        foreach (var c in new[] { "WorldStatic", "WorldDynamic", "Pawn", "Visibility", "Camera", "PhysicsBody", "Vehicle", "Destructible" }) Channels[c] = (2, c is "Visibility" or "Camera");
        var texts = provider.Files.Keys.Where(k => k.EndsWith("BaseEngine.ini", StringComparison.OrdinalIgnoreCase) || k.EndsWith("DefaultEngine.ini", StringComparison.OrdinalIgnoreCase))
            .OrderBy(k => k.Contains("Base") ? 0 : 1).Select(k => Encoding.UTF8.GetString(provider.SaveAsset(k))).ToList();
        foreach (var t in texts)
            foreach (Match m in Regex.Matches(t, @"DefaultChannelResponses=\(Channel=(\w+),DefaultResponse=(\w+),bTraceType=(\w+),bStaticObject=\w+,Name=""(\w+)""")) {
                Channels[m.Groups[4].Value] = (Answer(m.Groups[2].Value), m.Groups[3].Value == "True");
                ChannelIds[m.Groups[1].Value] = m.Groups[4].Value;
            }
        static void Custom(string line, Dictionary<string, int> a) {
            foreach (Match m in Regex.Matches(line, @"\(Channel=""(\w+)""(?:,Response=(\w+))?\)")) a[m.Groups[1].Value] = m.Groups[2].Success ? Answer(m.Groups[2].Value) : 2;
        }
        foreach (var t in texts)
            foreach (Match m in Regex.Matches(t, @"^\+Profiles=\(Name=""(\w+)"",CollisionEnabled=(\w+),.*?ObjectTypeName=""(\w*)"".*$", RegexOptions.Multiline)) {
                var a = Channels.ToDictionary(c => c.Key, c => c.Value.Answer, StringComparer.OrdinalIgnoreCase);
                Custom(m.Value, a);
                Profiles[m.Groups[1].Value] = new(m.Groups[1].Value, m.Groups[2].Value.StartsWith("Query"), m.Groups[3].Value.Length > 0 ? m.Groups[3].Value : "WorldStatic", a);
            }
        foreach (var t in texts)
            foreach (Match m in Regex.Matches(t, @"^\+EditProfiles=\(Name=""(\w+)"".*$", RegexOptions.Multiline))
                if (Profiles.TryGetValue(m.Groups[1].Value, out var p)) Custom(m.Value, p.Answers);
        if (!Profiles.ContainsKey("Pawn")) throw new Exception("the collision profiles could not be read");
    }
    // What a component's collision is: its profile by name, or its own answers where the profile is "Custom".
    static Profile Collision(List<UObject> chain, string of, string native) {
        var name = NameField(chain, of, "CollisionProfileName") ?? native;
        if (Profiles.TryGetValue(name, out var p)) return p;
        var enabled = NameField(chain, of, "CollisionEnabled");
        var type = NameField(chain, of, "ObjectType")?.Split("::").Last() ?? "ECC_WorldStatic";
        type = ChannelIds.TryGetValue(type, out var named) ? named : type.Replace("ECC_", "");
        var a = Channels.ToDictionary(c => c.Key, c => c.Value.Answer, StringComparer.OrdinalIgnoreCase);
        var list = Field<FStructFallback>(chain, of, "CollisionResponses")?.GetOrDefault("ResponseArray", Array.Empty<FStructFallback>()) ?? Array.Empty<FStructFallback>();
        foreach (var r in list) a[r.GetOrDefault<FName>("Channel").Text] = Answer(r.GetOrDefault<FName>("Response").Text);
        if (name != "Custom" && name != "None") Note("unknown collision profile " + name);
        return new("custom", enabled == null || enabled.Contains("Query"), type, a);
    }
    static bool Blocks(Profile p) => p.Query && p.Answers.GetValueOrDefault("Pawn", 2) == 2 && Profiles["Pawn"].Answers.GetValueOrDefault(p.Type, 2) == 2;
    static bool Climbs(Profile p) => p.Query && p.Answers.GetValueOrDefault("Climbable", 0) == 2;

    // --- poses ---
    static double[] Axes(FRotator r) {
        double k = Math.PI / 180, sp = Math.Sin(r.Pitch * k), cp = Math.Cos(r.Pitch * k), sy = Math.Sin(r.Yaw * k), cy = Math.Cos(r.Yaw * k), sr = Math.Sin(r.Roll * k), cr = Math.Cos(r.Roll * k);
        return new[] { cp * cy, cp * sy, sp, sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp, -(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp };
    }
    static double[] Axes(FQuat q) {
        double x = q.X, y = q.Y, z = q.Z, w = q.W;
        return new[] { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) };
    }
    static P3 P(FVector v) => new(v.X, v.Y, v.Z);
    static P3 Turn(double[] r, P3 v) => new(r[0] * v.X + r[3] * v.Y + r[6] * v.Z, r[1] * v.X + r[4] * v.Y + r[7] * v.Z, r[2] * v.X + r[5] * v.Y + r[8] * v.Z);
    static P3 At(Pose p, P3 v) { var t = Turn(p.R, new(v.X * p.S.X, v.Y * p.S.Y, v.Z * p.S.Z)); return new(t.X + p.L.X, t.Y + p.L.Y, t.Z + p.L.Z); }
    static Pose Mul(Pose parent, Pose child) {
        var r = new double[9];
        for (int j = 0; j < 3; ++j) { var t = Turn(parent.R, new(child.R[3 * j], child.R[3 * j + 1], child.R[3 * j + 2])); r[3 * j] = t.X; r[3 * j + 1] = t.Y; r[3 * j + 2] = t.Z; }
        return new(r, At(parent, child.L), new(parent.S.X * child.S.X, parent.S.Y * child.S.Y, parent.S.Z * child.S.Z));
    }
    static Pose World(UObject c, int depth = 0) {
        var ch = Chain(c);
        var own = new Pose(Axes(Get(ch, "RelativeRotation", new FRotator(0, 0, 0))), P(Get(ch, "RelativeLocation", new FVector(0, 0, 0))), P(Get(ch, "RelativeScale3D", new FVector(1, 1, 1))));
        var parent = c.GetOrDefault<UObject?>("AttachParent");
        if (parent == null) { if (ch.Skip(1).Any(o => o.Properties.Any(p => p.Name.Text == "AttachParent"))) Note("attached only in its Blueprint: " + c.ExportType); return own; }
        if (depth > 10) { Note("attachments too deep"); return own; }
        if (parent.Properties.Count == 0 && parent.Template == null && parent.ExportType.StartsWith("Level")) return own;
        if (c.GetOrDefault("AttachSocketName", new FName("None")).Text != "None") Note("attached to a socket (placed at the parent's middle): " + c.ExportType);
        var up = World(parent, depth + 1);
        var all = Mul(up, own);
        return new(Get(ch, "bAbsoluteRotation", false) ? own.R : all.R, Get(ch, "bAbsoluteLocation", false) ? own.L : all.L, Get(ch, "bAbsoluteScale", false) ? own.S : all.S);
    }

    // --- shapes ---
    static void Quad(Shape s, int a, int b, int c, int d) => s.F.AddRange(new[] { a, b, c, a, c, d });
    static void Box(Shape s, Pose at, P3 h) {
        int b = s.V.Count, f = s.F.Count;
        for (int i = 0; i < 8; ++i) s.V.Add(At(at, new((i & 1) != 0 ? h.X : -h.X, (i & 2) != 0 ? h.Y : -h.Y, (i & 4) != 0 ? h.Z : -h.Z)));
        Quad(s, b, b + 2, b + 3, b + 1); Quad(s, b + 4, b + 5, b + 7, b + 6); Quad(s, b, b + 1, b + 5, b + 4); Quad(s, b + 2, b + 6, b + 7, b + 3); Quad(s, b, b + 4, b + 6, b + 2); Quad(s, b + 1, b + 3, b + 7, b + 5);
        s.Solid.Add(f / 3); s.Solid.Add((s.F.Count - f) / 3);
    }
    // A ball stretched into a capsule along its z: rings of 16.
    static void Capsule(Shape s, Pose at, double r, double half) {
        const int N = 16, K = 5;
        int b = s.V.Count, rings = 2 * K, f = s.F.Count;
        for (int i = 0; i < rings; ++i) {
            bool top = i >= K;
            double t = Math.PI / 2 * (top ? (i - K) / (K - 1.0) : -(K - 1 - i) / (K - 1.0));
            for (int j = 0; j < N; ++j) s.V.Add(At(at, new(r * Math.Cos(t) * Math.Cos(2 * Math.PI * j / N), r * Math.Cos(t) * Math.Sin(2 * Math.PI * j / N), r * Math.Sin(t) + (top ? half : -half))));
        }
        for (int i = 0; i + 1 < rings; ++i) for (int j = 0; j < N; ++j) Quad(s, b + i * N + j, b + i * N + (j + 1) % N, b + (i + 1) * N + (j + 1) % N, b + (i + 1) * N + j);
        s.Solid.Add(f / 3); s.Solid.Add((s.F.Count - f) / 3);
    }
    static void Convex(Shape s, FKConvexElem c, Pose scale, string who) {
        var v = (c.VertexData ?? Array.Empty<FVector>()).Select(p => At(scale, At(new(Axes(c.Transform.Rotation), P(c.Transform.Translation), P(c.Transform.Scale3D)), P(p)))).ToList();
        var ix = c.IndexData ?? Array.Empty<int>();
        if (v.Count < 4 || ix.Length < 12) { Note($"a hull with {v.Count} corners and {ix.Length} indices: {who}"); return; }
        int b = s.V.Count, from = s.F.Count;
        var m = new P3(v.Average(p => p.X), v.Average(p => p.Y), v.Average(p => p.Z));
        s.V.AddRange(v);
        for (int i = 0; i + 2 < ix.Length; i += 3) {
            P3 A = v[ix[i]], B = v[ix[i + 1]], C = v[ix[i + 2]];
            P3 u = new(B.X - A.X, B.Y - A.Y, B.Z - A.Z), w = new(C.X - A.X, C.Y - A.Y, C.Z - A.Z), n = new(u.Y * w.Z - u.Z * w.Y, u.Z * w.X - u.X * w.Z, u.X * w.Y - u.Y * w.X);
            bool outward = n.X * (A.X - m.X) + n.Y * (A.Y - m.Y) + n.Z * (A.Z - m.Z) > 0;
            s.F.AddRange(outward ? new[] { b + ix[i], b + ix[i + 1], b + ix[i + 2] } : new[] { b + ix[i], b + ix[i + 2], b + ix[i + 1] });
        }
        s.Solid.Add(from / 3); s.Solid.Add((s.F.Count - from) / 3);
    }
    // The cooked triangles (Chaos::FTriangleMeshImplicitObject), found by the fixed fields written round its corners.
    static bool Triangles(Shape s, byte[] d, string who) {
        for (int i = 8; i + 38 < d.Length; ++i) {
            if (!(d[i] == 1 && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 0 && d[i + 8] == 11 && d[i + 9] == 0 && d[i + 13] == 0 && d[i + 16] == 0 && d[i + 17] == 11 && d[i + 18] == 1 && d[i + 19] == 0)) continue;
            int count = BitConverter.ToInt32(d, i + 22);
            long j = i + 26 + 12L * count;
            if (count < 3 || j + 8 > d.Length) continue;
            uint big = BitConverter.ToUInt32(d, (int)j);
            int t = BitConverter.ToInt32(d, (int)j + 4), size = big == 1 ? 4 : 2;
            if (big > 1 || t < 1 || j + 8 + 3L * size * t > d.Length) continue;
            int b = s.V.Count, at = (int)j + 8;
            for (int k = 0; k < count; ++k) s.V.Add(new(BitConverter.ToSingle(d, i + 26 + 12 * k), BitConverter.ToSingle(d, i + 30 + 12 * k), BitConverter.ToSingle(d, i + 34 + 12 * k)));
            for (int k = 0; k < 3 * t; ++k) {
                int n = size == 4 ? BitConverter.ToInt32(d, at + 4 * k) : BitConverter.ToUInt16(d, at + 2 * k);
                if (n < 0 || n >= count) { Note("triangles pointing at no corner: " + who); return false; }
                s.F.Add(b + n);
            }
            return true;
        }
        return false;
    }
    // Round shapes don't stretch: their size follows the engine's rule for the scale, so those are made per scale.
    static bool Round(UBodySetup b) => (b.AggGeom?.SphereElems?.Length ?? 0) + (b.AggGeom?.SphylElems?.Length ?? 0) > 0;
    static readonly double[] One = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    static bool Complex(UBodySetup b) => b.GetOrDefault("CollisionTraceFlag", new FName("")).Text.Contains("ComplexAsSimple");
    static Shape? Body(UBodySetup b, P3 k, string who) {
        var s = new Shape();
        if (Complex(b)) {
            var d = b.CookedFormatData?.Formats.Values.FirstOrDefault()?.Data;
            if (d == null || !Triangles(s, d, who)) { Note("no triangles in a body that uses them: " + who); return null; }
            for (int i = 0; i < s.V.Count; ++i) s.V[i] = new(s.V[i].X * k.X, s.V[i].Y * k.Y, s.V[i].Z * k.Z);
            return s;
        }
        var by = new Pose(One, new(0, 0, 0), k);
        double ax = Math.Abs(k.X), ay = Math.Abs(k.Y), az = Math.Abs(k.Z);
        foreach (var c in b.AggGeom?.ConvexElems ?? Array.Empty<FKConvexElem>()) Convex(s, c, by, who);
        foreach (var c in b.AggGeom?.BoxElems ?? Array.Empty<FKBoxElem>()) {
            int from = s.V.Count;
            Box(s, new(Axes(c.Rotation), P(c.Center), new(1, 1, 1)), new(c.X / 2, c.Y / 2, c.Z / 2));
            for (int i = from; i < s.V.Count; ++i) s.V[i] = At(by, s.V[i]);
        }
        foreach (var c in b.AggGeom?.SphereElems ?? Array.Empty<FKSphereElem>()) Capsule(s, new(One, At(by, P(c.Center)), new(1, 1, 1)), c.Radius * Math.Min(ax, Math.Min(ay, az)), 0);
        foreach (var c in b.AggGeom?.SphylElems ?? Array.Empty<FKSphylElem>()) {
            double r = c.Radius * Math.Max(ax, ay), h = Math.Max((c.Length / 2 + c.Radius) * az, r);
            Capsule(s, new(Axes(c.Rotation), At(by, P(c.Center)), new(1, 1, 1)), r, h - r);
        }
        if ((b.AggGeom?.TaperedCapsuleElems?.Length ?? 0) > 0) Note("tapered capsules: " + who);
        return s.F.Count > 0 ? s : null;
    }

    sealed record Thing(Shape S, Pose At, string What, string Kind, string Mesh, string Actor, string Part, string Profile, string Cell);

    static string Short(string path) => path.Split('/').Last().Split('.')[0];

    static IEnumerable<Thing> Read(IPackage pkg, string cell) {
        var conditional = pkg.GetExports().Where(e => e.ExportType == "BP_ConditionCheckerComponent_C" && e.Properties.Any(q => q.Name.Text == "ConditionChecker" &&
            Newtonsoft.Json.JsonConvert.SerializeObject(q.Tag).Contains("ObjectName"))).Select(e => e.Outer?.Name ?? "").ToHashSet();
        foreach (var e in pkg.GetExports()) {
            var type = e.ExportType;
            bool box = type.EndsWith("BoxComponent") && !type.StartsWith("SF_"), ball = type == "SphereComponent", cap = type == "CapsuleComponent", brush = type == "BrushComponent";
            bool mesh = e is UStaticMeshComponent;
            if (!mesh && !box && !ball && !cap && !brush) {
                if (type.EndsWith("Component") && e.Properties.Any(p => p.Name.Text == "BodyInstance") && Collision(Chain(e), "BodyInstance", "NoCollision") is var q && Blocks(q))
                    Note($"blocks the player but its shape is not read: {type} on {e.Outer?.ExportType}");
                continue;
            }
            var actor = e.Outer as UObject;
            var on = actor?.ExportType ?? "";
            if (actor != null && !Get(Chain(actor), "bActorEnableCollision", true)) { Note("actors with collision switched off: " + on); continue; }
            // A ride's walls are up only while it moves: its script takes them away when the level starts and at each end.
            if (on is "BP_GPE_Lift_Reacher_C" or "BP_GPE_Lift_Elevator_C" ? e.Name.StartsWith("InvisibleWall") : on == "BP_GPE_MovingLocomotive_C" ? e.Name is "InvisibleWall1" or "Cube_FloorCollision" : on == "BP_GPE_Jellyfish_C" && e.Name == "SM_Cylinder_InvisibleWall_Cylinder") {
                Note("a ride's wall, there only on the way: " + on);
                continue;
            }
            var chain = Chain(e);
            UStaticMeshAndBody? sm = null;
            Profile prof;
            UBodySetup? body = null;
            string name = type;
            if (mesh) {
                sm = MeshOf(chain);
                if (sm == null) { Note("a mesh part with no mesh set: " + on); continue; }
                body = chain.Select(o => o.GetOrDefault<UObject?>("BodySetup") as UBodySetup).FirstOrDefault(o => o != null) ?? sm.Body;  // a bent (spline) mesh has its own
                if (type.Contains("SplineMesh") && ReferenceEquals(body, sm.Body)) Note("a bent mesh without a body of its own: " + sm.Name);
                name = sm.Name;
                bool plain = on == "StaticMeshActor";
                prof = Get(chain, "bUseDefaultCollision", plain) && body != null ? Collision(new() { sm.Body ?? body }, "DefaultInstance", "BlockAll") : Collision(chain, "BodyInstance", plain ? "BlockAll" : "BlockAllDynamic");
            } else if (brush) {
                body = Get<UObject?>(chain, "BrushBodySetup", null) as UBodySetup;
                prof = Collision(chain, "BodyInstance", on.Contains("BlockingVolume") ? "InvisibleWall" : "OverlapAll");
                if (!Blocks(prof) && chain.Count == 1 && !e.Properties.Any(p => p.Name.Text == "BodyInstance")) Note("volumes taken not to block (the engine's own default): " + on);
            } else {
                prof = Collision(chain, "BodyInstance", on.Contains("InvisibleWall") ? "InvisibleWall" : "OverlapAllDynamic");
            }
            bool blocks = Blocks(prof), climbs = Climbs(prof);
            // Not solid, but the mod's map needs them: where the game crouches the player, and where it sends them back.
            if (box && on is "BP_GPE_StanceVolume_C" && e.Name == "Box") {
                var stance = Chain(actor!).Select(o => o.Properties.FirstOrDefault(q => q.Name.Text == "ForcedStance")?.Tag?.GenericValue?.ToString()).FirstOrDefault(v => v != null) ?? "1";
                if (stance != "0" && !stance.EndsWith("Standing") && !stance.EndsWith("NewEnumerator0")) {
                    var h = P(Get(chain, "BoxExtent", new FVector(32, 32, 32)));
                    var at = World(e);
                    var one = Shapes.GetOrAdd("box", _ => new(() => { var q = new Shape(); Box(q, new(One, new(0, 0, 0), new(1, 1, 1)), new(1, 1, 1)); return q; })).Value;
                    yield return new(one, at with { S = new(at.S.X * h.X, at.S.Y * h.Y, at.S.Z * h.Z) }, "crouch", type, name, actor!.Name, e.Name, stance, cell);
                    continue;
                }
            }
            if (!blocks && !climbs) { if (mesh) Note("mesh parts that don't block the player (profile " + prof.Name + ")"); continue; }
            var what = prof.Type == "Pawn" || e.Name == "CollisionCylinder" ? "pawn" : blocks && climbs ? "both" : climbs ? "climb" : "block";
            var pose = World(e);
            var poses = new List<Pose>();
            if (e is UInstancedStaticMeshComponent many) {
                var data = many.PerInstanceSMData;
                if ((data == null || data.Length == 0) && type.StartsWith("Foliage") && !e.Properties.Any(p => p.Name.Text == "InstanceCountToRender")) continue;  // painted with none left
                if (data == null || data.Length == 0) { Note("no copies listed (made while the game runs?): " + on + " " + name); continue; }
                foreach (var t in data) poses.Add(Mul(pose, new(Axes(t.TransformData.Rotation), P(t.TransformData.Translation), P(t.TransformData.Scale3D))));
            } else poses.Add(pose);
            foreach (var at in poses) {
                Shape? s;
                var place = at;
                if (box) {
                    var h = P(Get(chain, "BoxExtent", new FVector(32, 32, 32)));
                    s = Shapes.GetOrAdd("box", _ => new(() => { var q = new Shape(); Box(q, new(One, new(0, 0, 0), new(1, 1, 1)), new(1, 1, 1)); return q; })).Value;
                    place = at with { S = new(at.S.X * h.X, at.S.Y * h.Y, at.S.Z * h.Z) };
                } else if (ball || cap) {
                    double ax = Math.Abs(at.S.X), ay = Math.Abs(at.S.Y), az = Math.Abs(at.S.Z);
                    double r = ball ? Get(chain, "SphereRadius", 32f) * Math.Min(ax, Math.Min(ay, az)) : Get(chain, "CapsuleRadius", 22f) * Math.Min(ax, ay);
                    double half = ball ? 0 : Math.Max(Get(chain, "CapsuleHalfHeight", 44f) * az - r, 0);
                    s = new Shape(); Capsule(s, new(One, new(0, 0, 0), new(1, 1, 1)), r, half);
                    place = at with { S = new(1, 1, 1) };
                } else {
                    if (body == null) { Note("no collision body: " + name); break; }
                    var key = (sm?.Path ?? e.GetPathName()) + (sm != null && !ReferenceEquals(body, sm.Body) ? e.GetPathName() : "");
                    if (!Complex(body) && Round(body)) {
                        var k = at.S;
                        s = Shapes.GetOrAdd(string.Create(CultureInfo.InvariantCulture, $"{key} {k.X:F4} {k.Y:F4} {k.Z:F4}"), _ => new(() => Body(body, k, name))).Value;
                        place = at with { S = new(1, 1, 1) };
                    } else s = Shapes.GetOrAdd(key, _ => new(() => Body(body, new(1, 1, 1), name))).Value;
                    if (s == null) { Note("blocks by its profile, but has no shape in the game either: " + name); break; }
                }
                // An invisible wall with a condition loses its collision once that's met (BP_InvisibleWall_NavModifier's own script).
                if (what != "climb" && actor != null && conditional.Contains(actor.Name)) {
                    if (actor.ExportType == "BP_InvisibleWall_NavModifier_C") what = "later";
                    else Note("solid, with a condition whose effect isn't known: " + actor.ExportType);
                }
                yield return new(s, place, what, type, name, actor?.Name ?? "", e.Name, prof.Name, cell);
            }
        }
    }

    sealed record UStaticMeshAndBody(string Name, string Path, UBodySetup? Body);
    static readonly ConcurrentDictionary<string, UStaticMeshAndBody?> Meshes = new();
    // The mesh's own reader keeps its body apart from the properties; the package holds just the one either way.
    static UBodySetup? BodyOf(UObject? m) => m == null ? null : m.Owner?.GetExports().OfType<UBodySetup>().FirstOrDefault(b => b.Outer?.Name == m.Name);
    static UStaticMeshAndBody? MeshOf(List<UObject> chain) {
        foreach (var o in chain) {
            if (!o.Properties.Any(p => p.Name.Text == "StaticMesh")) continue;
            var r = o.GetOrDefault<FPackageIndex?>("StaticMesh")?.ResolvedObject;
            if (r == null) return null;
            var path = r.GetPathName();
            return Meshes.GetOrAdd(path, _ => {
                UObject? m = null;
                try { m = r.Load(); } catch { }
                if (m == null) Note("mesh could not be loaded: " + path);
                return new(Short(path).ToLowerInvariant(), path, BodyOf(m));
            });
        }
        return null;
    }

    // --- the ground: heights from each piece's height picture, holes from its "DataLayer" weights (170 of 255 up) ---
    //   land.bin     per piece: doubles x y (first corner), step x, step y; int corners n; n*n floats (rows along y); n*n bytes
    //                (1: the square towards +x +y is cut out)
    sealed record Ground(double X, double Y, double SX, double SY, int N, float[] Z, bool[] Hole);
    static Ground? ReadGround(UObject e) {
        var root = e.GetOrDefault<UObject?>("AttachParent");
        var at = root?.GetOrDefault("RelativeLocation", new FVector(0, 0, 0)) ?? new(0, 0, 0);
        var sc = root?.GetOrDefault("RelativeScale3D", new FVector(1, 1, 1)) ?? new(1, 1, 1);
        if (root != null && Math.Abs(root.GetOrDefault("RelativeRotation", new FRotator(0, 0, 0)).Yaw) > 0.01) Note("ground that is turned (read as if it weren't)");
        var rel = e.GetOrDefault("RelativeLocation", new FVector(0, 0, 0));
        int quads = e.GetOrDefault("SubsectionSizeQuads", 63), subs = e.GetOrDefault("NumSubsections", 1), n = quads * subs + 1;
        var tex = e.GetOrDefault<CUE4Parse.UE4.Assets.Exports.Texture.UTexture2D?>("HeightmapTexture");
        var mip = tex?.PlatformData?.Mips?.FirstOrDefault(m => m.BulkData?.Data != null);
        if (mip == null) { Note("ground without a height picture"); return null; }
        var bias = e.GetOrDefault("HeightmapScaleBias", new FVector4(0, 0, 0, 0));
        int ox = (int)Math.Round(bias.Z * mip.SizeX), oy = (int)Math.Round(bias.W * mip.SizeY);
        var d = mip.BulkData!.Data!;
        byte[]? hd = null; int hw = 0, hx = 0, hy = 0, hc = 0;
        foreach (var a in e.GetOrDefault("WeightmapLayerAllocations", Array.Empty<FStructFallback>())) {
            if (a.GetOrDefault("LayerInfo", new FPackageIndex()).Name != "DataLayer") continue;
            var wt = e.GetOrDefault("WeightmapTextures", Array.Empty<CUE4Parse.UE4.Assets.Exports.Texture.UTexture2D>())[a.GetOrDefault<byte>("WeightmapTextureIndex")];
            var wm = wt.PlatformData.Mips.First(m => m.BulkData?.Data != null);
            var wb = e.GetOrDefault("WeightmapScaleBias", new FVector4(0, 0, 0, 0));
            hd = wm.BulkData!.Data!; hw = wm.SizeX; hx = (int)(wb.Z * wm.SizeX); hy = (int)(wb.W * wm.SizeY);
            hc = new[] { 2, 1, 0, 3 }[a.GetOrDefault<byte>("WeightmapTextureChannel")];
        }
        var z = new float[n * n]; var hole = new bool[n * n];
        for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
            int si = Math.Min(i / quads, subs - 1), sj = Math.Min(j / quads, subs - 1), li = i - si * quads, lj = j - sj * quads;
            int o = ((oy + sj * (quads + 1) + lj) * mip.SizeX + ox + si * (quads + 1) + li) * 4;
            z[j * n + i] = (float)(at.Z + sc.Z * (rel.Z + ((d[o + 2] << 8 | d[o + 1]) - 32768) / 128.0));
            hole[j * n + i] = hd != null && i < n - 1 && j < n - 1 && hd[((hy + sj * (quads + 1) + lj) * hw + hx + si * (quads + 1) + li) * 4 + hc] >= 170;
        }
        return new(at.X + sc.X * rel.X, at.Y + sc.Y * rel.Y, sc.X, sc.Y, n, z, hole);
    }

    // --- grapples, ropes, handholds, jump spots and doors: the same parts of each the mod asks the game for (collect_links) ---
    sealed record Point(string Kind, string Actor, string Cell, string Words, P3 From, P3 To, double Radius, string Linked);
    static readonly Dictionary<string, string> Goals = new() {
        ["BP_jRPG_Enemy_World_Base_Seamless_C"] = "enemy", ["BP_jRPG_SavePointDialog_C"] = "flag", ["BP_jRPG_NPC_Base_C"] = "person", ["BP_DamageableLevelElement_Parent_C"] = "breakable",
        ["BP_PaintCage_C"] = "cage", ["BP_jRPG_InteractionObject_Base_C"] = "object", ["BP_InteractionObjectBase_C"] = "object", ["BP_GPE_InteractibleBridge_C"] = "bridge",
    };
    static readonly ConcurrentDictionary<string, List<string>> Kins = new();
    // An actor's class and the ones it comes from.
    static List<string> Kin(UObject e) => Kins.GetOrAdd(e.ExportType, _ => {
        var names = new List<string>();
        for (var c = e.Class as UStruct; c != null && names.Count < 20; c = c.SuperStruct?.Load<UStruct>()) names.Add(c.Name);
        if (names.Count < 2) Note("a class whose parents weren't found: " + e.ExportType);
        return names;
    });
    static IEnumerable<Point> ReadPoints(IPackage pkg, string cell) {
        foreach (var e in pkg.GetExports()) {
            var type = e.ExportType;
            if (e.Outer?.Name != "PersistentLevel" || !type.EndsWith("_C")) continue;
            if (type != "BP_GrapplePoint_C" && Kin(e).Contains("BP_GrapplePoint_C")) type = "BP_GrapplePoint_C";  // Verso's Draft has its own kind
            if (type.Contains("Ladder")) Note("a ladder, not read: " + type);
            bool door = type.StartsWith("BP_GPE_") && type.Contains("Door"), ride = Kin(e).Contains("BP_GPE_InteractibleMovingPlatform_C");
            // What the scanner lists (nav.cpp's category_of): not for the map, but it has to be reachable on it.
            if (Kin(e).Select(k => Goals.GetValueOrDefault(k)).FirstOrDefault(g => g != null) is { } goal && !door && e.GetOrDefault<UObject?>("RootComponent") is { } root)
                yield return new("goal", e.Name, cell, goal, World(root).L, World(root).L, 0, type);
            if (type is not ("BP_GrapplePoint_C" or "BP_GPE_Rope_C" or "BP_Holds_C" or "BP_ShortJumper_C" or "BP_jRPG_MapSpawnPoint_C" or "BP_jRPG_MapTeleportPoint_C" or "BP_DeadZone_C" or "BP_GPE_GestralRace_DeadZone_C") && !door && !ride) continue;
            var chain = Chain(e);
            Pose? Part(string name) {
                var c = e.GetOrDefault<UObject?>(name);
                if (c == null) Note($"a part not found: {name} of {type}");
                return c == null ? null : World(c);
            }
            string Words(params string[] flags) => string.Join(' ', flags.Where(f => Get(chain, f, false)));
            if (ride) {
                // From where the player gets on to the same place at the track's other end, as the mod does it (collect_links).
                var track = e.GetOrDefault<UObject?>("MovingSpline");
                if (Part("InteractionRange") is not { } board || Part("AttachPoint") is not { } on || track == null) continue;
                var curve = Get<FStructFallback?>(Chain(track), "SplineCurves", null)?.GetOrDefault<FStructFallback?>("position", null)?.GetOrDefault("Points", Array.Empty<FStructFallback>());
                if (curve == null || curve.Length < 2) { Note("a ride whose track wasn't found: " + type); continue; }
                var t = World(track);
                P3 End(FStructFallback p) => At(t, P(p.GetOrDefault("OutVal", new FVector(0, 0, 0))));
                P3 a = End(curve[0]), b = End(curve[^1]);
                double Far(P3 p) => Math.Pow(p.X - on.L.X, 2) + Math.Pow(p.Y - on.L.Y, 2) + Math.Pow(p.Z - on.L.Z, 2);
                if (Far(b) < Far(a)) (a, b) = (b, a);
                yield return new("ride", e.Name, cell, "", board.L, new(board.L.X + b.X - a.X, board.L.Y + b.Y - a.Y, board.L.Z + b.Z - a.Z), 100, "");
            } else if (type == "BP_GrapplePoint_C") {
                var ball = e.GetOrDefault<UObject?>("InteractionRange");
                if (Part("InteractionRange") is not { } at || Part("LandingSpot") is not { } to) continue;
                double r = Get(Chain(ball!), "SphereRadius", 32f) * Math.Min(Math.Abs(at.S.X), Math.Min(Math.Abs(at.S.Y), Math.Abs(at.S.Z)));
                yield return new("grapple", e.Name, cell, "", at.L, to.L, r, "");
            } else if (type == "BP_GPE_Rope_C") {
                if (Part("BottomInteractionPromptLocation") is not { } low || Part("TopInteractionPromptLocation") is not { } top) continue;
                yield return new("rope", e.Name, cell, Words("IsActivatedByDefault", "CanBeActivatedFromTop", "CanBeActivatedFromBottom"), low.L, top.L, 100, "");
            } else if (type == "BP_ShortJumper_C") {
                if (Part("Box") is not { } at || Part("JumpLandingLocationArrow") is not { } to) continue;
                yield return new("short_jump", e.Name, cell, "", at.L, to.L, 100, "");
            } else if (type is "BP_jRPG_MapTeleportPoint_C" or "BP_DeadZone_C" or "BP_GPE_GestralRace_DeadZone_C") {
                // Touched, the first leaves the level and the second sends the player back ("fall"): the middle, half the size, and
                // the yaw in place of the radius.
                var box = type == "BP_DeadZone_C" ? "TriggerBox" : type == "BP_GPE_GestralRace_DeadZone_C" ? "DeadZone" : "TeleportBox";
                if (Part(box) is not { } at) continue;
                var h = P(Get(Chain(e.GetOrDefault<UObject?>(box)!), "BoxExtent", new FVector(32, 32, 32)));
                yield return new(type == "BP_jRPG_MapTeleportPoint_C" ? "exit" : "fall", e.Name, cell, "", at.L, new(Math.Abs(at.S.X) * h.X, Math.Abs(at.S.Y) * h.Y, Math.Abs(at.S.Z) * h.Z), Math.Atan2(at.R[1], at.R[0]) * 180 / Math.PI, "");
            } else {
                if (Part("RootComponent") is not { } at) continue;
                if (type == "BP_jRPG_MapSpawnPoint_C") { yield return new("spawn", e.Name, cell, "", at.L, at.L, 0, ""); continue; }
                if (door) { yield return new("door", e.Name, cell, "", at.L, at.L, 0, ""); continue; }
                var on = Part("EnterExitLocation") ?? at;
                var linked = e.GetOrDefault("LinkedHolds", Array.Empty<FPackageIndex>()).Select(i => i.Name);
                yield return new("hold", e.Name, cell, Words("IsTopHold", "IsBottomHold"), at.L, on.L, 100, string.Join(',', linked));
            }
        }
    }

    // With "-" for the folder: only what could and couldn't be read, for each map, and every solid thing's owner to actors.txt.
    public static int Run(DefaultFileProvider provider, string outDir, IReadOnlyList<string> maps) {
        ReadProfiles(provider);
        int bad = 0;
        var owners = new HashSet<string>();
        foreach (var m in maps) {
            Trouble.Clear(); Shapes.Clear(); Meshes.Clear(); Loaded.Clear();
            try { bad += ReadMap(provider, outDir == "-" ? null : maps.Count == 1 ? outDir : Path.Combine(outDir, Short(m)), m, owners); }
            catch (Exception x) { Console.WriteLine($"FAILED {m}: {x.GetType().Name} {x.Message}"); ++bad; }
            GC.Collect();
        }
        if (outDir == "-") File.WriteAllLines("actors.txt", owners.OrderBy(o => o));
        return bad > 0 ? 1 : 0;
    }

    // The story layers the level takes away at some point of the story (BP_ConditionalDataLayersManager: a flag, and what to
    // switch when it's set). A wall in one stands in the files, and is gone for a player who is past it.
    static void ReadSwitches(IPackage pkg, HashSet<string> goes) {
        foreach (var e in pkg.GetExports().Where(e => e.ExportType == "BP_ConditionalDataLayersManager_C")) {
            // A rule whose condition holds switches its layers on, to loaded only, or off; when it doesn't, the reverse, if the rule
            // says so (InverseActivationsWhenConditionIsFalse). So any of them may be off at some time.
            foreach (var tag in e.Properties.Where(p => p.Name.Text == "ConditionalDataLayers"))
                foreach (var rule in Newtonsoft.Json.Linq.JToken.Parse(Newtonsoft.Json.JsonConvert.SerializeObject(tag.Tag)).SelectTokens("$..[?(@)]").OfType<Newtonsoft.Json.Linq.JObject>().Where(o => o.Properties().Any(p => p.Name.StartsWith("DataLayersToDeactivate")))) {
                    var back = rule.Properties().Any(p => p.Name.StartsWith("InverseActivations") && p.Value.ToString() == "True");
                    foreach (var p in rule.Properties()) {
                        var off = p.Name.StartsWith("DataLayersToDeactivate") || p.Name.StartsWith("DataLayersToLoad") || (back && p.Name.StartsWith("DataLayersToActivate"));
                        if (off) foreach (Match m in Regex.Matches(p.Value.ToString(), @"DataLayerAsset'(\w+)'")) goes.Add(m.Groups[1].Value);
                        if (p.Name.StartsWith("DataLayerNames") && p.Value.HasValues) Note("story layers switched by name, not read: " + p.Value.ToString(Newtonsoft.Json.Formatting.None));
                    }
                }
        }
    }

    static int ReadMap(DefaultFileProvider provider, string? outDir, string map, HashSet<string> owners) {
        var clock = System.Diagnostics.Stopwatch.StartNew();
        var main = provider.LoadPackage(map);
        var layers = new Dictionary<string, string>();
        var cells = new Dictionary<string, string>();
        var start = new SortedDictionary<string, string>();
        var goes = new HashSet<string>();
        foreach (var e in main.GetExports()) {
            if (e.ExportType.StartsWith("DataLayerInstance")) {
                var asset = e.GetOrDefault<FPackageIndex?>("DataLayerAsset")?.Name ?? e.Name;
                layers[e.Name] = asset;
                start[asset] = e.GetOrDefault("InitialRuntimeState", new FName("Unloaded")).Text.Split("::").Last();
            }
        }
        foreach (var e in main.GetExports().Where(e => e.ExportType.Contains("RuntimeLevelStreamingCell"))) {
            var tag = e.Properties.FirstOrDefault(p => p.Name.Text == "DataLayers");
            var text = tag == null ? "" : Newtonsoft.Json.JsonConvert.SerializeObject(tag.Tag);
            cells[e.Name] = string.Join(",", Regex.Matches(text, @"DataLayer_\w+").Select(m => layers.GetValueOrDefault(m.Value, m.Value)).Distinct());
            if (text.Length > 0 && cells[e.Name].Length == 0) Note("a cell's layers not understood: " + text[..Math.Min(200, text.Length)]);
        }
        var folder = map[..^5] + "/_Generated_/";
        var maps = provider.Files.Keys.Where(k => k.StartsWith(folder, StringComparison.OrdinalIgnoreCase) && k.EndsWith(".umap", StringComparison.OrdinalIgnoreCase)).ToList();
        maps.Add(map);
        var all = new ConcurrentBag<Thing>();
        var ground = new ConcurrentBag<Ground>();
        var points = new ConcurrentBag<Point>();
        Parallel.ForEach(maps, new ParallelOptions { MaxDegreeOfParallelism = 5 }, p => {
            var cell = p == map ? "" : Short(p);
            if (cell != "" && !cells.ContainsKey(cell)) Note("cells the level doesn't list");
            try {
                var pkg = p == map ? main : provider.LoadPackage(p);
                foreach (var t in Read(pkg, cell)) all.Add(t);
                foreach (var t in ReadPoints(pkg, cell)) points.Add(t);
                lock (goes) ReadSwitches(pkg, goes);
                foreach (var e in pkg.GetExports().Where(e => e.ExportType == "LandscapeComponent")) if (ReadGround(e) is { } g) ground.Add(g);
            }
            catch (Exception x) { Note($"CELL FAILED {p}: {x.GetType().Name} {x.Message}"); }
        });
        foreach (var t in all) owners.Add(t.Actor);
        if (outDir == null) {
            Console.WriteLine($"{Short(map)}: {maps.Count} cells, {all.Count} solid things, {ground.Count} pieces of ground, {clock.Elapsed.TotalSeconds:F0} s");
            foreach (var (k, n) in Trouble.Where(t => !t.Key.StartsWith("mesh parts that don't") && !t.Key.StartsWith("blocks by its profile") && !t.Key.StartsWith("a mesh part with no") && !t.Key.StartsWith("volumes taken")).OrderByDescending(t => t.Value).Take(12)) Console.WriteLine($"    {n} {k}");
            // What a script could switch: the Blueprints that own something solid, and the story layers.
            foreach (var g in all.Where(t => t.Actor.StartsWith("BP_") || t.Actor.Contains("_C_")).GroupBy(t => Regex.Replace(t.Actor, @"_C_.*$|_C\d*$", "_C") + "\t" + t.What).OrderByDescending(g => g.Count()))
                Console.WriteLine($"owner\t{Short(map)}\t{g.Key}\t{g.Select(t => t.Actor).Distinct().Count()}");
            foreach (var (k, v) in start) Console.WriteLine($"layer\t{Short(map)}\t{k}\t{v}\t{cells.Values.Count(x => x.Split(',').Contains(k))}\t{(goes.Contains(k) ? "goes away later" : "")}\t{all.Count(t => t.What != "pawn" && cells.GetValueOrDefault(t.Cell, "").Split(',').Contains(k))}");
            return Trouble.Keys.Any(k => k.StartsWith("CELL FAILED")) ? 1 : 0;
        }
        Directory.CreateDirectory(outDir);
        using (var w = new BinaryWriter(File.Create(Path.Combine(outDir, "land.bin"))))
            foreach (var g in ground.OrderBy(g => g.X).ThenBy(g => g.Y)) {
                w.Write(g.X); w.Write(g.Y); w.Write(g.SX); w.Write(g.SY); w.Write(g.N);
                foreach (var z in g.Z) w.Write(z);
                foreach (var h in g.Hole) w.Write(h);
            }
        var shapes = new List<Shape>();
        var ci = CultureInfo.InvariantCulture;
        using (var w = new StreamWriter(Path.Combine(outDir, "things.tsv"))) {
            foreach (var t in all.OrderBy(t => t.Cell).ThenBy(t => t.Actor).ThenBy(t => t.Part).ThenBy(t => t.At.L.X)) {
                if (t.S.Id < 0) { t.S.Id = shapes.Count; shapes.Add(t.S); }
                var (r, l, s) = (t.At.R, t.At.L, t.At.S);
                var m = new[] { r[0] * s.X, r[3] * s.Y, r[6] * s.Z, l.X, r[1] * s.X, r[4] * s.Y, r[7] * s.Z, l.Y, r[2] * s.X, r[5] * s.Y, r[8] * s.Z, l.Z };
                w.WriteLine(string.Join('\t', new[] { t.S.Id.ToString(), string.Join(' ', m.Select(v => v.ToString("F5", ci))), t.What, t.Kind, t.Mesh, t.Actor, t.Part, t.Profile, t.Cell, cells.GetValueOrDefault(t.Cell, "") }));
            }
        }
        using (var w = new StreamWriter(Path.Combine(outDir, "points.tsv"))) {
            foreach (var t in points.OrderBy(t => t.Kind).ThenBy(t => t.Actor))
                w.WriteLine(string.Join('\t', t.Kind, t.Actor, t.Cell, cells.GetValueOrDefault(t.Cell, ""), t.Words, string.Join(' ', new[] { t.From.X, t.From.Y, t.From.Z, t.To.X, t.To.Y, t.To.Z, t.Radius }.Select(v => v.ToString("F1", ci))), t.Linked));
        }
        using (var w = new BinaryWriter(File.Create(Path.Combine(outDir, "mesh.bin")))) {
            w.Write(shapes.Count);
            foreach (var s in shapes) {
                w.Write(s.V.Count); w.Write(s.F.Count / 3);
                foreach (var v in s.V) { w.Write((float)v.X); w.Write((float)v.Y); w.Write((float)v.Z); }
                foreach (var f in s.F) w.Write(f);
            }
        }
        using (var w = new BinaryWriter(File.Create(Path.Combine(outDir, "solid.bin"))))
            foreach (var s in shapes) { w.Write(s.Solid.Count / 2); foreach (var n in s.Solid) w.Write(n); }
        using (var w = new StreamWriter(Path.Combine(outDir, "report.txt"))) {
            w.WriteLine($"{map}: {maps.Count} cells, {all.Count} solid things of {shapes.Count} shapes, {shapes.Sum(s => (long)s.F.Count / 3)} triangles, {ground.Count} pieces of ground, in {clock.Elapsed.TotalSeconds:F0} s");
            foreach (var g in all.GroupBy(t => t.What + " " + t.Kind).OrderByDescending(g => g.Count())) w.WriteLine($"  {g.Count()} {g.Key}");
            foreach (var g in points.GroupBy(t => t.Kind).OrderBy(g => g.Key)) w.WriteLine($"  {g.Count()} {g.Key} points");
            w.WriteLine("story layers (at the start):");
            foreach (var (k, v) in start) w.WriteLine($"  {k}: {v}, {cells.Values.Count(c => c.Split(',').Contains(k))} cells{(goes.Contains(k) ? ", goes away later" : "")}");
            w.WriteLine("not turned into a shape, or worth knowing:");
            foreach (var (k, n) in Trouble.OrderByDescending(t => t.Value)) w.WriteLine($"  {n} {k}");
        }
        Console.WriteLine(File.ReadLines(Path.Combine(outDir, "report.txt")).First());
        return Trouble.Keys.Any(k => k.StartsWith("CELL FAILED")) ? 1 : 0;
    }
}
