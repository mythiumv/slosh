# Makes gray copies of Windows' icon libraries for Windhawk's Resource Redirect mod. Windows' own files are only read.
param([Parameter(Mandatory)][string]$Out, [Parameter(Mandatory)][string]$Compiler)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @'
using System; using System.Collections.Generic; using System.Drawing; using System.Drawing.Imaging; using System.IO; using System.Runtime.InteropServices;
public static class GrayIcons {
  delegate bool NameProc(IntPtr m, IntPtr type, IntPtr name, IntPtr p);
  delegate bool LangProc(IntPtr m, IntPtr type, IntPtr name, ushort lang, IntPtr p);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr LoadLibraryEx(string f, IntPtr h, uint flags);
  [DllImport("kernel32.dll")] static extern bool FreeLibrary(IntPtr m);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool EnumResourceNames(IntPtr m, IntPtr type, NameProc cb, IntPtr p);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool EnumResourceLanguages(IntPtr m, IntPtr type, IntPtr name, LangProc cb, IntPtr p);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindResourceEx(IntPtr m, IntPtr type, IntPtr name, ushort lang);
  [DllImport("kernel32.dll")] static extern IntPtr LoadResource(IntPtr m, IntPtr r);
  [DllImport("kernel32.dll")] static extern IntPtr LockResource(IntPtr r);
  [DllImport("kernel32.dll")] static extern int SizeofResource(IntPtr m, IntPtr r);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr BeginUpdateResource(string f, bool delete);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool UpdateResource(IntPtr u, IntPtr type, IntPtr name, ushort lang, byte[] data, int size);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool EndUpdateResource(IntPtr u, bool discard);

  static void Gray(byte[] b, int i) { b[i] = b[i + 1] = b[i + 2] = (byte)((b[i] * 114 + b[i + 1] * 587 + b[i + 2] * 299) / 1000); }

  static byte[] Convert(byte[] d) {
    if (d.Length > 8 && d[0] == 0x89 && d[1] == 'P') {
      using (Bitmap source = new Bitmap(new MemoryStream(d)))
      using (Bitmap b = source.Clone(new Rectangle(0, 0, source.Width, source.Height), PixelFormat.Format32bppArgb)) {
        BitmapData l = b.LockBits(new Rectangle(0, 0, b.Width, b.Height), ImageLockMode.ReadWrite, b.PixelFormat);
        byte[] px = new byte[l.Stride * l.Height]; Marshal.Copy(l.Scan0, px, 0, px.Length);
        for (int i = 0; i < px.Length; i += 4) Gray(px, i);
        Marshal.Copy(px, 0, l.Scan0, px.Length); b.UnlockBits(l);
        MemoryStream o = new MemoryStream(); b.Save(o, ImageFormat.Png); return o.ToArray();
      }
    }
    int header = BitConverter.ToInt32(d, 0);
    if (header != 40) return null;
    int w = BitConverter.ToInt32(d, 4), h = BitConverter.ToInt32(d, 8) / 2, bpp = BitConverter.ToInt16(d, 14), used = BitConverter.ToInt32(d, 32);
    if (bpp <= 8) { int n = used != 0 ? used : 1 << bpp; for (int i = 0; i < n; i++) Gray(d, 40 + 4 * i); }
    else if (bpp == 24 || bpp == 32) { int stride = (w * bpp + 31) / 32 * 4; for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) Gray(d, 40 + y * stride + x * bpp / 8); }
    else return null;
    return d;
  }

  public static string Make(string source, string blank, string target) {
    IntPtr icon = (IntPtr)3, group = (IntPtr)14; int done = 0, skipped = 0, groups = 0;
    List<KeyValuePair<IntPtr, ushort>> all = new List<KeyValuePair<IntPtr, ushort>>();
    IntPtr m = LoadLibraryEx(source, IntPtr.Zero, 0x22);
    if (m == IntPtr.Zero) throw new Exception("cannot read " + source);
    EnumResourceNames(m, icon, (a, t, n, p) => { EnumResourceLanguages(a, t, n, (a2, t2, n2, lang, p2) => { all.Add(new KeyValuePair<IntPtr, ushort>(n2, lang)); return true; }, IntPtr.Zero); return true; }, IntPtr.Zero);
    // Group names can be text, which is only valid inside the callback, so keep a copy
    List<KeyValuePair<IntPtr, ushort>> lists = new List<KeyValuePair<IntPtr, ushort>>();
    EnumResourceNames(m, group, (a, t, n, p) => {
      IntPtr key = (ulong)n > 0xFFFF ? Marshal.StringToHGlobalUni(Marshal.PtrToStringUni(n)) : n;
      EnumResourceLanguages(a, t, n, (a2, t2, n2, lang, p2) => { lists.Add(new KeyValuePair<IntPtr, ushort>(key, lang)); return true; }, IntPtr.Zero); return true; }, IntPtr.Zero);
    File.Copy(blank, target, true);
    IntPtr u = BeginUpdateResource(target, false);
    if (u == IntPtr.Zero) throw new Exception("cannot edit " + target);
    foreach (KeyValuePair<IntPtr, ushort> e in all) {
      IntPtr r = FindResourceEx(m, icon, e.Key, e.Value); byte[] d = new byte[SizeofResource(m, r)];
      Marshal.Copy(LockResource(LoadResource(m, r)), d, 0, d.Length);
      byte[] g = Convert(d);
      if (g == null) { skipped++; g = d; }
      if (!UpdateResource(u, icon, e.Key, e.Value, g, g.Length)) throw new Exception("update failed: error " + Marshal.GetLastWin32Error() + ", icon " + e.Key + ", language " + e.Value + ", " + g.Length + " bytes, after " + done);
      done++;
    }
    foreach (KeyValuePair<IntPtr, ushort> e in lists) {
      IntPtr r = FindResourceEx(m, group, e.Key, e.Value); byte[] d = new byte[SizeofResource(m, r)];
      Marshal.Copy(LockResource(LoadResource(m, r)), d, 0, d.Length);
      if (!UpdateResource(u, group, e.Key, e.Value, d, d.Length)) throw new Exception("group failed: error " + Marshal.GetLastWin32Error());
      groups++;
    }
    FreeLibrary(m);
    if (!EndUpdateResource(u, false)) throw new Exception("saving failed " + Marshal.GetLastWin32Error());
    return Path.GetFileName(target) + ": " + done + " images, " + skipped + " left in color, " + groups + " icons";
  }
}
'@
$null = New-Item -ItemType Directory -Force $out
# Windows refuses to edit copies of its own libraries, so start from an empty one
$blank = "$env:TEMP\blank-icons.dll"
Set-Content "$env:TEMP\blank-icons.c" 'int blank;' -Encoding Ascii
& $Compiler -x c -target x86_64-w64-mingw32 -shared -o $blank "$env:TEMP\blank-icons.c"
if ($LASTEXITCODE) { throw 'Making the empty library failed.' }
$rules = foreach ($name in 'imageres.dll', 'shell32.dll') {
    [Console]::WriteLine([GrayIcons]::Make("$env:SystemRoot\SystemResources\$name.mun", $blank, "$out\$name"))
    "%SystemRoot%\System32\$name=$name"
}
Set-Content "$out\theme.ini" (@('[redirections]') + $rules) -Encoding Unicode
