// Exports every texture of a (multi-texture) BNTX to PNG with Switch Toolbox's decoder, e.g. the remake's UI atlas
// UI/Layout2Archive/Common.Product.100.Nin_Ounce_NVN2.bntx (decompressed). Built and run by bntxdump.ps1.
// usage: BntxDump.exe <file.bntx> <out dir> [name regex]
using System;
using System.IO;
using System.Text.RegularExpressions;
using FirstPlugin;
using Toolbox.Library;
using Toolbox.Library.IO;

static class BntxDump
{
    [STAThread]
    static int Main(string[] args)
    {
        Toolbox.Library.Runtime.UseOpenGL = false;
        string path = Path.GetFullPath(args[0]);
        string outDir = Path.GetFullPath(args[1]);
        var rx = args.Length > 2 ? new Regex(args[2], RegexOptions.IgnoreCase) : null;
        Directory.CreateDirectory(outDir);
        var bntx = new BNTX();
        bntx.FileName = Path.GetFileName(path);
        bntx.FilePath = path;
        bntx.IFileInfo = new IFileInfo();
        using (var ts = new MemoryStream(File.ReadAllBytes(path)))
            bntx.Load(ts);
        int n = 0, failed = 0;
        foreach (var tex in bntx.Textures.Values)
        {
            if (rx != null && !rx.IsMatch(tex.Text)) continue;
            try
            {
                tex.Export(Path.Combine(outDir, tex.Text + ".png"), false, false, 0, 0);
                Console.WriteLine(tex.Text + " " + tex.Width + "x" + tex.Height + " " + tex.Format);
                n++;
            }
            catch (Exception e)
            {
                failed++;
                Console.WriteLine("FAILED " + tex.Text + ": " + e.Message);
            }
        }
        Console.WriteLine("exported " + n + ", failed " + failed + ", total " + bntx.Textures.Count);
        return failed;
    }
}
