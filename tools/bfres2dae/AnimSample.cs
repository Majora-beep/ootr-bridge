// Samples skeletal animations from bfres anim files with Switch Toolbox's own FSKA evaluator and
// writes every frame's local bone transforms to JSON.
// usage: AnimSample.exe <romfs-like root> <out.json> <name regex> <anim.bfres> [...]
// JSON: { animName: { "frames": N, "file": f, "bones": { bone: [[px,py,pz, qx,qy,qz,qw, sx,sy,sz], ...per frame] } } }
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

static class AnimSample
{
    static string F(float v) { return v.ToString("0.######", CultureInfo.InvariantCulture); }

    [STAThread]
    static int Main(string[] args)
    {
        Toolbox.Library.Runtime.UseOpenGL = false;
        string root = Path.GetFullPath(args[0]);
        string outPath = Path.GetFullPath(args[1]);
        var rx = new Regex(args[2]);
        new Syroot.NintenTools.NSW.Bfres.ResFile(Path.Combine(root, "Shader", "ExternalBinaryString.bfres"));

        var sb = new StringBuilder("{\n");
        bool firstAnim = true;
        foreach (var rel in args.Skip(3))
        {
            var res = new Syroot.NintenTools.NSW.Bfres.ResFile(Path.Combine(root, rel));
            foreach (var ska in res.SkeletalAnims)
            {
                if (!rx.IsMatch(ska.Name)) continue;
                var anim = new Bfres.Structs.FSKA(ska);
                int frames = Math.Max(1, ska.FrameCount);
                if (!firstAnim) sb.Append(",\n");
                firstAnim = false;
                sb.AppendFormat("\"{0}\": {{\"frames\": {1}, \"file\": \"{2}\", \"bones\": {{", ska.Name, frames, Path.GetFileName(rel));
                bool firstBone = true;
                foreach (var kn in anim.Bones)
                {
                    if (!firstBone) sb.Append(", ");
                    firstBone = false;
                    sb.AppendFormat("\"{0}|{1}\": [", kn.Text, kn.RotType);
                    for (int f = 0; f <= frames; f++)
                    {
                        var p = kn.GetPosition(f); var s = kn.GetScale(f);
                        // Euler-mode bones: X/Y/Z ROT hold angles (radians); quaternion mode: X/Y/Z/W.
                        float ax = kn.XROT.GetValue(f, 0), ay = kn.YROT.GetValue(f, 0), az = kn.ZROT.GetValue(f, 0), aw = kn.WROT.GetValue(f, 0);
                        if (f > 0) sb.Append(",");
                        sb.Append("[" + string.Join(",", new[] { F(p.X), F(p.Y), F(p.Z), F(ax), F(ay), F(az), F(aw), F(s.X), F(s.Y), F(s.Z) }) + "]");
                    }
                    sb.Append("]");
                }
                sb.Append("}}");
                Console.WriteLine("sampled " + ska.Name + " (" + frames + " frames, " + anim.Bones.Count + " bones)");
            }
        }
        sb.Append("\n}\n");
        File.WriteAllText(outPath, sb.ToString());
        return 0;
    }
}
