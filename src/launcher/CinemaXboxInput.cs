using System;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32;

namespace Kharvox.Thief {
static class CinemaXboxInput {
 // Query just the capabilities. No buttons are captured by the launcher.
 [StructLayout(LayoutKind.Sequential,Size=20)]
 struct PadCapabilities { public byte Type, SubType; }
 [DllImport("xinput1_4.dll")] static extern uint XInputGetCapabilities(uint index,uint flags,out PadCapabilities caps);

 public static bool HasPad(){
  PadCapabilities caps;
  bool pad=false;
  for(uint i=0;i<4;i++)if(XInputGetCapabilities(i,1,out caps)==0&&caps.SubType==1){pad=true;break;}
  return pad;
 }
 public static bool HasNeutralSteamLayout(){
  // Steam's desktop profile is user-configurable. Only borrow it when Steam
  // actually selected its stock empty layout for the primary controller.
  var root=Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam","SteamPath",null) as string;
  if(String.IsNullOrEmpty(root))return false;
  using(var active=Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam\ActiveProcess")){
   int pid=active==null?0:Convert.ToInt32(active.GetValue("pid",0));
   if(pid<=0)return false;
   try{using(var steam=Process.GetProcessById(pid))if(!String.Equals(steam.ProcessName,"steam",StringComparison.OrdinalIgnoreCase))return false;}
   catch(ArgumentException){return false;}
  }
  try{
   using(var stream=new FileStream(Path.Combine(root,"logs","controller_ui.txt"),FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)){
    stream.Position=Math.Max(0,stream.Length-131072);
    string desktop=null;
    using(var reader=new StreamReader(stream,Encoding.UTF8)){
     string line;
     const string marker="Path for App ID 413080, Controller 0: ";
     while((line=reader.ReadLine())!=null){
      int at=line.IndexOf(marker,StringComparison.Ordinal);
      if(at>=0)desktop=line.Substring(at+marker.Length).Trim();
     }
    }
    return desktop!=null&&String.Equals(Path.GetFullPath(desktop),Path.GetFullPath(Path.Combine(root,"controller_base","empty.vdf")),StringComparison.OrdinalIgnoreCase);
   }
  }catch(IOException){return false;}catch(UnauthorizedAccessException){return false;}
 }
 public sealed class Session : IDisposable {
  readonly ManualResetEvent stop=new ManualResetEvent(false);
  readonly Task waiting;
  public Session(string marker,Action<string> log){
   Action activate=delegate{
    LauncherFiles.AtomicText(marker,"Cinema Xbox input");
    Select(true);log("Cinema Xbox input: requested native pad routing.");
   };
   if(HasPad())activate();
   else waiting=Task.Run(delegate{
    while(!stop.WaitOne(500)){
     if(!HasPad())continue;
     try{activate();}catch(Exception e){log("Cinema input activation failed: "+e.Message);}
     break;
    }
   });
  }
  public void Dispose(){stop.Set();if(waiting!=null)waiting.GetAwaiter().GetResult();stop.Dispose();}
 }
 public static void Select(bool cinema){
  // Valve's temporary configuration context. Zero resumes per-app selection.
  using(Process.Start(new ProcessStartInfo("steam://forceinputappid/"+(cinema?"413080":"0")){UseShellExecute=true})){}
 }
}
}
