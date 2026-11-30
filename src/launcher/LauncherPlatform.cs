using System;
using System.Runtime.InteropServices;

namespace Kharvox.Thief {
static class LauncherPlatform {
    [DllImport("ntdll.dll", CallingConvention=CallingConvention.Cdecl, ExactSpelling=true)]
    static extern void wine_get_host_version(out IntPtr system, out IntPtr release);

    [DllImport("user32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    static extern int MessageBoxW(IntPtr owner, string text, string caption, uint type);

    internal static bool IsWineOnLinux(){
        IntPtr system, release;
        try{
            wine_get_host_version(out system, out release);
        }catch(EntryPointNotFoundException){
            return false;
        }
        return String.Equals(Marshal.PtrToStringAnsi(system),"Linux",StringComparison.OrdinalIgnoreCase);
    }

    internal static void ShowLinuxNotice(){
        MessageBoxW(IntPtr.Zero,"LINUX NOT SUPPORTED","KHARVOX THIEF",0x30);
    }
}
}
