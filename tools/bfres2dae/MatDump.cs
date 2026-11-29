// Dumps bfres materials: texture refs, sampler assigns, shader options and shader params (floats).
// usage: MatDump.exe <romfs-like root> <model.bfres> [material name regex]
using System;
using System.Linq;
using System.Text.RegularExpressions;
using Syroot.NintenTools.NSW.Bfres;

static class MatDump
{
    [STAThread]
    static int Main(string[] args)
    {
        Toolbox.Library.Runtime.UseOpenGL = false;
        string root = System.IO.Path.GetFullPath(args[0]);
        new ResFile(System.IO.Path.Combine(root, "Shader", "ExternalBinaryString.bfres"));
        var res = new ResFile(System.IO.Path.Combine(root, args[1]));
        var rx = new Regex(args.Length > 2 ? args[2] : ".");
        if (res.ExternalFiles != null)  // null on some models (the Simple Tunic mods)
            for (int i = 0; i < res.ExternalFiles.Count; i++)
                Console.WriteLine("external file: " + (res.ExternalFileDict != null && i < res.ExternalFileDict.Count ? res.ExternalFileDict.GetKey(i) : "?") + " (" + (res.ExternalFiles[i] != null && res.ExternalFiles[i].Data != null ? res.ExternalFiles[i].Data.Length : -1) + " bytes)");
        foreach (var model in res.Models)
            foreach (var mat in model.Materials)
            {
                if (!rx.IsMatch(mat.Name)) continue;
                Console.WriteLine("== " + mat.Name + "  shader " + mat.ShaderAssign.ShadingModelName);
                for (int i = 0; i < mat.TextureRefs.Count; i++)
                    Console.WriteLine("  tex[" + i + "] " + mat.TextureRefs[i] + "  sampler " + (i < mat.SamplerDict.Count ? mat.SamplerDict.GetKey(i) : "?"));
                var sa = mat.ShaderAssign;
                foreach (var prop in sa.GetType().GetProperties())
                {
                    var v = prop.GetValue(sa, null);
                    if (prop.Name.EndsWith("Dict") && v != null)
                    {
                        var cnt = (int)v.GetType().GetProperty("Count").GetValue(v, null);
                        var getKey = v.GetType().GetMethod("GetKey");
                        var list = sa.GetType().GetProperty(prop.Name.Replace("Dict", "s"));
                        var vals = list != null ? list.GetValue(sa, null) as System.Collections.IList : null;
                        for (int i = 0; i < cnt; i++)
                            Console.WriteLine("  " + prop.Name + " " + getKey.Invoke(v, new object[] { i }) + " = " + (vals != null && i < vals.Count ? vals[i] : "?"));
                    }
                }
                foreach (var p in mat.ShaderParams)
                {
                    var data = mat.ShaderParamData;
                    int n = Math.Max(0, Math.Min((int)p.DataSize / 4, 16));
                    var vals = Enumerable.Range(0, n).Select(k => BitConverter.ToSingle(data, p.DataOffset + 4 * k).ToString("0.####"));
                    Console.WriteLine("  param " + p.Name + " (" + p.Type + ") " + string.Join(" ", vals));
                }
            }
        return 0;
    }
}
