// Headless batch exporter built on Switch Toolbox's own libraries.
// usage: BfresExport.exe <romfs-like root with Model/, Tex/, Shader/> <out dir> <model.bfres> [...]
// Exports each bfres model to <out>/<name>/<name>.dae (with skeleton) and every texture the
// model's materials reference from Tex/*.bntx to PNG beside it.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Toolbox.Library;
using FirstPlugin;

static class BfresExport
{
    [STAThread]
    static int Main(string[] args)
    {
        // The loader asks the GUI for its object editor; give it an empty MDI host window.
        Runtime.MainForm = new System.Windows.Forms.Form { IsMdiContainer = true };
        Runtime.UseOpenGL = false;
        Runtime.RenderModels = false;
        Runtime.DisplayViewport = false;
        Runtime.UseDirectXTexDecoder = true;
        string root = Path.GetFullPath(args[0]);
        Runtime.ExecutableDir = AppDomain.CurrentDomain.BaseDirectory;
        Runtime.TotkGamePath = root; // mesh-codec dictionaries live under <root>/Shader and <root>/Pack
        string outDir = Path.GetFullPath(args[1]);

        // Names in v10 bfres are external string IDs; loading the table registers it.
        new Syroot.NintenTools.NSW.Bfres.ResFile(Path.Combine(root, "Shader", "ExternalBinaryString.bfres"));
        // Switch Toolbox would re-decompress Shader/ExternalBinaryString.bfres.zs with TotK's zstd
        // dictionary (wrong game). Pre-seed its table cache with the strings we just loaded instead.
        {
            var mc = typeof(BFRES).Assembly.GetType("FirstPlugin.MeshCodec");
            var cacheField = mc.GetField("ExternalStringTables", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static);
            var cache = (Dictionary<string, Dictionary<long, string>>)cacheField.GetValue(null);
            var strings = typeof(Syroot.NintenTools.NSW.Bfres.ResFile).Assembly
                .GetType("Syroot.NintenTools.NSW.Bfres.StringCache")
                .GetField("Strings", System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Static);
            var table = new Dictionary<long, string>((Dictionary<long, string>)strings.GetValue(null));
            cache[Path.GetFullPath(Path.Combine(root, "Shader", "ExternalBinaryString.bfres.zs"))] = table;
            Console.WriteLine("external strings: " + table.Count);
        }

        // Index every texture in Tex/ by name (each .bntx holds one texture).
        var texDir = Path.Combine(root, "Tex");
        var texFiles = Directory.GetFiles(texDir, "*.bntx")
            .ToDictionary(f => Path.GetFileNameWithoutExtension(f), f => f, StringComparer.OrdinalIgnoreCase);

        int failures = 0;
        foreach (var rel in args.Skip(2))
        {
            string path = Path.Combine(root, rel);
            string name = Path.GetFileNameWithoutExtension(path);
            string dst = Path.Combine(outDir, name);
            Directory.CreateDirectory(dst);
            try
            {
                var bfres = new BFRES();
                bfres.FileName = Path.GetFileName(path);
                bfres.FilePath = path;
                bfres.IFileInfo = new IFileInfo();
                using (var fs = File.OpenRead(path))
                    bfres.Load(fs);

                // Collect textures referenced by materials.
                var wanted = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var model in bfres.ExportableModels)
                    foreach (var mat in model.Materials)
                        foreach (var tm in mat.TextureMaps)
                            if (!string.IsNullOrEmpty(tm.Name)) wanted.Add(tm.Name);

                var textures = new List<STGenericTexture>();
                foreach (var tname in wanted)
                {
                    string tf;
                    if (!texFiles.TryGetValue(tname, out tf)) { Console.WriteLine("  missing texture " + tname); continue; }
                    var bntx = new BNTX();
                    bntx.FileName = Path.GetFileName(tf);
                    bntx.FilePath = tf;
                    bntx.IFileInfo = new IFileInfo();
                    using (var ts = new MemoryStream(File.ReadAllBytes(tf)))
                        bntx.Load(ts);
                    foreach (var tex in bntx.Textures.Values)
                    {
                        string png = Path.Combine(dst, tex.Text + ".png");
                        if (!File.Exists(png))
                        {
                            try { tex.Export(png, false, false, 0, 0); }
                            catch (Exception e) { Console.WriteLine("  texture export failed " + tex.Text + ": " + e.Message); }
                        }
                        textures.Add(tex);
                    }
                }

                foreach (var model in bfres.ExportableModels)
                {
                    var fmdl = model as Bfres.Structs.FMDL;
                    string dae = Path.Combine(dst, model.Text + ".dae");
                    var settings = new DAE.ExportSettings();
                    settings.ImageExtension = ".png";
                    settings.ExportTextures = false; // already written above
                    // Meshes with no triangles (a mod that hides a part, e.g. the Simple Tunic's vest, empties its
                    // index buffers) make DAE.Export throw "Sequence contains no elements": leave them out.
                    var meshes = model.Objects.Where(o => o.vertices.Count > 0 && o.lodMeshes.Count > 0 &&
                        o.lodMeshes[Math.Min(o.DisplayLODIndex, o.lodMeshes.Count - 1)].faces.Count > 0).ToList();
                    foreach (var o in model.Objects.Except(meshes)) Console.WriteLine("  empty mesh left out: " + o.Text);
                    DAE.Export(dae, settings, meshes, model.Materials.ToList(), textures,
                        fmdl != null ? fmdl.Skeleton : null, null);
                    Console.WriteLine(rel + " -> " + dae + "  (" + meshes.Count + " meshes, " +
                        (fmdl != null ? fmdl.Skeleton.bones.Count : 0) + " bones, " + textures.Count + " textures)");
                }
            }
            catch (Exception e)
            {
                failures++;
                Console.WriteLine("FAILED " + rel + ": " + e);
            }
        }
        return failures;
    }
}
