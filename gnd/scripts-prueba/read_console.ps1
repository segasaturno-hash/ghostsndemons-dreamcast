param([int]$ProcId, [string]$Out)
# Lee todo el texto de la consola de otro proceso (la consola serie de Flycast).
Add-Type @'
using System; using System.Text; using System.Runtime.InteropServices;
public class C {
  [StructLayout(LayoutKind.Sequential)] public struct COORD { public short X, Y; }
  [StructLayout(LayoutKind.Sequential)] public struct SR { public short L, T, R, B; }
  [StructLayout(LayoutKind.Sequential)] public struct CSBI { public COORD size; public COORD cur; public short attr; public SR win; public COORD max; }
  [DllImport("kernel32.dll")] public static extern bool FreeConsole();
  [DllImport("kernel32.dll")] public static extern bool AttachConsole(uint pid);
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] public static extern IntPtr CreateFile(string n, uint a, uint s, IntPtr sa, uint c, uint f, IntPtr t);
  [DllImport("kernel32.dll")] public static extern bool GetConsoleScreenBufferInfo(IntPtr h, out CSBI i);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern bool ReadConsoleOutputCharacter(IntPtr h, StringBuilder b, uint n, COORD c, out uint r);
  public static string Read(uint pid) {
    FreeConsole();
    if (!AttachConsole(pid)) return "(no se pudo adjuntar a la consola)";
    IntPtr h = CreateFile("CONOUT$", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
    CSBI i; GetConsoleScreenBufferInfo(h, out i);
    var all = new StringBuilder();
    for (short y = 0; y <= i.cur.Y; y++) {
      var sb = new StringBuilder(i.size.X); uint r; COORD c; c.X = 0; c.Y = y;
      ReadConsoleOutputCharacter(h, sb, (uint)i.size.X, c, out r);
      all.AppendLine(sb.ToString().TrimEnd());
    }
    FreeConsole();
    return all.ToString();
  }
}
'@
[C]::Read([uint32]$ProcId) | Out-File -Encoding utf8 $Out
