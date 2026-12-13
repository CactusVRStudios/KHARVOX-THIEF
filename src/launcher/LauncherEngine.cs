using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Threading;

namespace Kharvox.Thief {
sealed class CrashDumpSession {
 public readonly string Name="Local\\ThiefDump-"+Guid.NewGuid().ToString("N");
 [StructLayout(LayoutKind.Sequential,Pack=4)]
 struct ExceptionInfo {public uint thread; public IntPtr pointers; public int clientPointers;}
 [DllImport("dbghelp.dll",SetLastError=true)]
 static extern bool MiniDumpWriteDump(IntPtr process,uint pid,Microsoft.Win32.SafeHandles.SafeFileHandle file,uint flags,ref ExceptionInfo exception,IntPtr streams,IntPtr callback);
 public void Wait(Process process,string log,Action<string> report){
  string pid=process.Id.ToString(CultureInfo.InvariantCulture),channel=Name+"-"+pid;
  // A collection switch inherits the session environment. Either process can
  // reach its end of the channel first, but only this PID may acknowledge it.
  try{
   using(var mapping=MemoryMappedFile.CreateOrOpen(channel,64))
   using(var view=mapping.CreateViewAccessor())
   using(var completed=new EventWaitHandle(false,EventResetMode.ManualReset,channel+"-done"))
    WaitForRequest(process,log+"."+pid+".death.dmp",view,completed,report);
  }catch(Exception e){report("Death dump unavailable for PID "+pid+": "+e.Message);}
  process.WaitForExit();
 }
 static void WaitForRequest(Process process,string path,MemoryMappedViewAccessor view,EventWaitHandle completed,Action<string> report){
  while(!process.WaitForExit(250)){
   if(view.ReadInt32(0)!=1)continue;
   string partial=path+".partial";
   try{
    var info=new ExceptionInfo{thread=view.ReadUInt32(4),pointers=new IntPtr(view.ReadInt64(8)),clientPointers=1};
    using(var file=new FileStream(partial,FileMode.CreateNew,FileAccess.Write,FileShare.None)){
     if(!MiniDumpWriteDump(process.Handle,(uint)process.Id,file.SafeFileHandle,0x1020,ref info,IntPtr.Zero,IntPtr.Zero))
      throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
     file.Flush(true);
    }
    File.Move(partial,path);report("First-chance death exception dump: "+path);
   }catch(Exception e){report("Death dump failed: "+e.Message);}
   finally{completed.Set();}
   break;
  }
 }
}
static class LaunchSettings {
 public static void MigrateBodyVisibility(Dictionary<string,object> settings,Dictionary<string,object> defaults){
  object mode;
  if(!settings.TryGetValue("body_visibility",out mode)||object.Equals(mode,"full_body"))
   settings["body_visibility"]=defaults["body_visibility"];
  if(defaults.ContainsKey("body_visibility_layout_version"))
   settings["body_visibility_layout_version"]=defaults["body_visibility_layout_version"];
 }
 public static readonly string[] CheatKeys={"cheat_god_mode","cheat_infinite_ammo","cheat_no_reload","cheat_stealth_mode"};
 public static void Fixed(Dictionary<string,object> s){foreach(string k in new[]{"skip_logos","desktop_mirror","first_person","direct_walking","controller_tracking","controller_aim","arm_ik","physical_melee"})s[k]=true;s["direct_walk_speed"]=4;}
 public static Dictionary<string,object> Normalize(Dictionary<string,object> input,Dictionary<string,object> defaults){
  var s=new Dictionary<string,object>(input);
  if(s.ContainsKey("release")&&!LauncherFiles.ReleaseTag(Convert.ToString(s["release"])))throw new InvalidDataException("Unsupported profile version.");
  MigrateBodyVisibility(s,defaults);
  foreach(string pair in new[]{"avatar_eye_height:eye_height","avatar_eye_forward:eye_forward"}){
   string[] k=pair.Split(':');if(!s.ContainsKey(k[0])&&s.ContainsKey(k[1])&&s.ContainsKey("world_scale"))s[k[0]]=Number(s[k[1]])*Number(s["world_scale"]);
  }
  foreach(var kv in defaults)if(!s.ContainsKey(kv.Key))s[kv.Key]=kv.Value;
  if(!s.ContainsKey("disable_cracktro"))s["disable_cracktro"]=false;
  if(!s.ContainsKey("cinema_room"))s["cinema_room"]=true;
  if(!(s["cinema_room"] is bool))throw new InvalidDataException("Invalid setting: cinema_room");
  if(!s.ContainsKey("manual_climbing"))s["manual_climbing"]=false;
  if(!(s["manual_climbing"] is bool))throw new InvalidDataException("Invalid setting: manual_climbing");
  if(!s.ContainsKey("left_hand_mode"))s["left_hand_mode"]="off";
  Choice(s,"left_hand_mode","off","full","sticks","standard-sticks");
  s["release"]=defaults["release"];Fixed(s);
  foreach(var kv in defaults)if(kv.Value is bool&&!(s[kv.Key] is bool))throw new InvalidDataException("Invalid setting: "+kv.Key);
  foreach(string range in new[]{"snap_angle:15:90","smooth_speed:15:240","eye_height:0.8:2.2","eye_forward:0:0.35","avatar_eye_height:0.4:4.4","avatar_eye_forward:0:0.7","world_scale:0.25:2","render_scale:0.5:1.5","screen_distance:1:6","screen_width:1:6","stick_deadzone:0.05:0.4","grip_threshold:0.3:0.95","index_grip_force:0.05:0.8","near_clip_metres:0.02:0.15","hand_pitch_degrees:-45:60","direct_walk_speed:0.5:6"}){
   var r=range.Split(':');double n=Number(s[r[0]]);if(n<double.Parse(r[1],CultureInfo.InvariantCulture)||n>double.Parse(r[2],CultureInfo.InvariantCulture))throw new InvalidDataException("Value outside supported range: "+r[0]);
  }
  Choice(s,"game_mode","full_vr","cinema_game");Choice(s,"body_visibility","arms_only","hands_only");Choice(s,"crouch_mode","hold","toggle");Choice(s,"turn_mode","snap","smooth");Choice(s,"movement_direction","head","offhand");
  foreach(string k in new[]{"left_grip_button","right_grip_button"})if(!new double[]{0,64,128,256,512,4096,8192,16384,32768}.Contains(Number(s[k])))throw new InvalidDataException("Invalid grip binding: "+k);
  foreach(string k in new[]{"game_directory","runtime_json"})if(!(s[k] is string))throw new InvalidDataException("Invalid path setting: "+k);
  return s;
 }
 public static double Number(object value){if(!(value is int||value is long||value is double||value is decimal||value is float))throw new InvalidDataException("Expected a numeric setting.");double n=Convert.ToDouble(value,CultureInfo.InvariantCulture);if(Double.IsNaN(n)||Double.IsInfinity(n))throw new InvalidDataException("Invalid numeric setting.");return n;}
 static void Choice(Dictionary<string,object> s,string key,params string[] choices){if(!(s[key] is string)||!choices.Contains((string)s[key]))throw new InvalidDataException("Unknown setting: "+key);}
 public static Dictionary<string,object> Effective(Dictionary<string,object> saved){
  var s=new Dictionary<string,object>(saved);
  if((string)s["game_mode"]=="cinema_game"){
   foreach(string k in new[]{"manual_climbing","first_person","roomscale","block_mouse","controller_tracking","controller_aim","arm_ik","stable_upper_body","physical_melee","direct_walking","menu_pointer","virtual_gunstock","manual_reload","fast_weapon_switch","forced_cover_camera"})s[k]=false;
   foreach(string k in new[]{"stereoscopic_cinema","game_hud","gun_laser","forced_cover","original_gun_accuracy","temporal_aa"})s[k]=true;
   s["body_visibility"]="full_body";s["world_scale"]=1.0;
  }else s["cinema_room"]=false;
  return s;
 }
 public static void WriteCheats(string settingsFile,Dictionary<string,object> s){LauncherFiles.AtomicText(Path.ChangeExtension(settingsFile,"cheats"),"KHARVOX_CHEATS_1 "+String.Concat(CheatKeys.Select(k=>(bool)s[k]?"1":"0"))+"\n");}
}
sealed class ProcessResult {public int ExitCode;public string Output,Error;public bool TimedOut;}
static class LauncherProcesses {
 public static bool GameRunning(){foreach(string name in new[]{"u4","u4-l","tll","tll-l"}){var list=Process.GetProcessesByName(name);bool found=list.Length>0;foreach(var p in list)p.Dispose();if(found)return true;}return false;}
 public static ProcessStartInfo Info(string executable,IEnumerable<string> args,string directory,Dictionary<string,string> environment,bool hidden){
  var info=new ProcessStartInfo(executable,String.Join(" ",args.Select(LauncherFiles.Quote))){WorkingDirectory=directory,UseShellExecute=false,CreateNoWindow=hidden,WindowStyle=hidden?ProcessWindowStyle.Hidden:ProcessWindowStyle.Normal};
  foreach(string key in info.EnvironmentVariables.Keys.Cast<string>().Where(k=>k.StartsWith("THIEF_",StringComparison.OrdinalIgnoreCase)).ToArray())info.EnvironmentVariables.Remove(key);
  if(environment!=null)foreach(var kv in environment)info.EnvironmentVariables[kv.Key]=kv.Value;
  return info;
 }
 public static ProcessResult Query(ProcessStartInfo info,int timeout){
  info.RedirectStandardOutput=info.RedirectStandardError=true;
  info.StandardOutputEncoding=info.StandardErrorEncoding=LauncherFiles.Utf8;
  using(var process=Process.Start(info)){
   var output=process.StandardOutput.ReadToEndAsync();var error=process.StandardError.ReadToEndAsync();
   bool expired=!process.WaitForExit(timeout);if(expired){try{process.Kill();}catch(InvalidOperationException){}process.WaitForExit();}
   return new ProcessResult{ExitCode=process.ExitCode,Output=output.GetAwaiter().GetResult(),Error=error.GetAwaiter().GetResult(),TimedOut=expired};
  }
 }
}
sealed class RoomBootstrap : IDisposable {
 EventWaitHandle ready,stop,closed,dismissed;Process process;Task<string> output,error;
 readonly Action<string> log;
 public bool HandedOff {get{return stop.WaitOne(0);}}
 public RoomBootstrap(LauncherPackage package,Dictionary<string,string> env,bool showIntro,Action<string> logger,string handoffName=null){
  log=logger;string name=handoffName??"Local\\KHARVOX-Room-"+Guid.NewGuid().ToString("N");
  try{
   ready=new EventWaitHandle(false,EventResetMode.ManualReset,name+".ready");
   stop=new EventWaitHandle(false,EventResetMode.ManualReset,name+".stop");
   closed=new EventWaitHandle(false,EventResetMode.ManualReset,name+".closed");
   dismissed=new EventWaitHandle(false,EventResetMode.ManualReset,name+".dismissed");
   var helperEnv=new Dictionary<string,string>(env);
   if(!showIntro)helperEnv["THIEF_SKIP_CRACKTRO"]="1";
   helperEnv["THIEF_ROOM_ASSET"]=package.FilePath("assets/cinema-room/room.bin");
   var info=LauncherProcesses.Info(package.FilePath("bin/thief-xr-size.exe"),new[]{"--room-bootstrap",env["THIEF_OPENXR_LOADER"],name,Process.GetCurrentProcess().Id.ToString(CultureInfo.InvariantCulture)},package.Root,helperEnv,true);
   info.RedirectStandardOutput=info.RedirectStandardError=true;
   process=Process.Start(info);output=process.StandardOutput.ReadToEndAsync();error=process.StandardError.ReadToEndAsync();
   var timer=Stopwatch.StartNew();
   while(!ready.WaitOne(50)){
    if(process.HasExited)throw new InvalidOperationException("The 3D Room could not start. "+error.GetAwaiter().GetResult());
    if(timer.ElapsedMilliseconds>=45000)throw new TimeoutException("The 3D Room did not become visible. Connect and wear the headset, then launch again.");
   }
   if(process.HasExited)throw new InvalidOperationException("The 3D Room exited before game launch.");
   if(showIntro){
    if(!package.CracktroSeen)package.MarkCracktroSeen();
    while(!dismissed.WaitOne(100)){
     if(process.HasExited)throw new InvalidOperationException("The intro closed before a button was pressed. "+error.GetAwaiter().GetResult());
    }
   }
   if(env["THIEF_GAME_MODE"]=="cinema_game"){
    env["THIEF_ROOM_BOOTSTRAP"]=name;
    if(handoffName==null)env["THIEF_ROOM_SESSION"]=name;
   }
   else{
    stop.Set();
    if(!closed.WaitOne(6000)||!process.WaitForExit(3000)||process.ExitCode!=0)
     throw new InvalidOperationException("The intro could not release the headset for the game.");
   }
   log("Cracktro 2 shown="+showIntro+"; cinema room handoff="+(env["THIEF_3D_ROOM"]=="1"));
  }catch{Dispose();throw;}
 }
 public void Dispose(){
  if(stop!=null)stop.Set();
  if(process!=null){
   try{if(!process.WaitForExit(4000)){process.Kill();process.WaitForExit();}
    if(output!=null)log("Room bootstrap stdout: "+output.GetAwaiter().GetResult());
    if(error!=null)log("Room bootstrap: "+error.GetAwaiter().GetResult());
   }finally{process.Dispose();process=null;}
  }
  foreach(var e in new[]{ready,stop,closed,dismissed})if(e!=null)e.Dispose();ready=stop=closed=dismissed=null;
 }
}
sealed class LauncherEngine {
 readonly LauncherPackage package;readonly Func<bool> gameRunning;
 readonly Func<ProcessStartInfo,int,ProcessResult> query;
 bool logging;
 public LauncherEngine(LauncherPackage package):this(package,LauncherProcesses.GameRunning,LauncherProcesses.Query){}
 internal LauncherEngine(LauncherPackage package,Func<bool> running,Func<ProcessStartInfo,int,ProcessResult> query){this.package=package;gameRunning=running;this.query=query;}
 public string LaunchLog {get{return Path.Combine(package.Logs,"launcher-latest.txt");}}
 void Log(string text){if(!logging)return;Directory.CreateDirectory(package.Logs);File.AppendAllText(LaunchLog,DateTime.UtcNow.ToString("o")+" "+text+Environment.NewLine,LauncherFiles.Utf8);}
 public static string CollectionEntry(string game){
  return !File.Exists(Path.Combine(game,"u4.exe"))&&File.Exists(Path.Combine(game,"tll.exe"))?"tll":"u4";
 }
 [DllImport("kernel32.dll",SetLastError=true)]
 static extern bool GetExitCodeProcess(IntPtr process,out uint exitCode);
 static string Executable(string title){
  if(title=="u4"||title=="tll")return title+".exe";
  throw new ArgumentException("Unknown collection title: "+title);
 }
 public Dictionary<string,object> Validate(string settingsFile,string title="u4"){
  string filename=Executable(title);
  package.Verify();var s=LaunchSettings.Normalize(LauncherFiles.ReadJson(settingsFile),package.Defaults());
  if(String.IsNullOrWhiteSpace((string)s["game_directory"]))throw new InvalidDataException("Select the game folder containing "+filename+".");
  string game=Path.GetFullPath((string)s["game_directory"]),exe=Path.Combine(game,filename);
  if(!File.Exists(exe))throw new FileNotFoundException("Selected game folder does not contain "+filename+".",exe);
  var project=LauncherFiles.ReadJson(package.FilePath("project.json"));
  if(!String.Equals(LauncherFiles.Hash(exe),Convert.ToString(project[title=="u4"?"executableSha256":"lostLegacyExecutableSha256"]),StringComparison.OrdinalIgnoreCase))throw new InvalidDataException(filename+" does not match this release.");
  s["game_directory"]=game;
  string runtime=(string)s["runtime_json"];if(!String.IsNullOrWhiteSpace(runtime)){runtime=Path.GetFullPath(runtime);if(!File.Exists(runtime))throw new FileNotFoundException("OpenXR runtime manifest not found.",runtime);s["runtime_json"]=runtime;}
  return s;
 }
 public Dictionary<string,string> EnvironmentFor(Dictionary<string,object> s,string settingsFile){
  var env=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
  foreach(string map in new[]{"first_person:FIRST_PERSON","direct_walking:DIRECT_WALKING","roomscale:ROOMSCALE","block_mouse:BLOCK_MOUSE","menu_pointer:MENU_POINTER","game_hud:HUD","gun_laser:LASER_SIGHT","controller_aim:CONTROLLER_AIM","controller_tracking:CONTROLLER_TRACKING","arm_ik:ARM_IK","stable_upper_body:STABLE_UPPER_BODY","virtual_gunstock:VIRTUAL_GUNSTOCK","manual_reload:MANUAL_RELOAD","fast_weapon_switch:FAST_WEAPON_SWITCH","original_gun_accuracy:ORIGINAL_GUN_ACCURACY","cheat_god_mode:CHEAT_GOD","cheat_infinite_ammo:CHEAT_AMMO","cheat_no_reload:CHEAT_NO_RELOAD","cheat_stealth_mode:CHEAT_STEALTH","forced_cover_camera:FORCED_COVER_CAMERA","forced_cover:FORCED_COVER","physical_melee:PHYSICAL_MELEE","performance_overlay:PERFORMANCE_OVERLAY","debug_hotkeys:DEBUG_HOTKEYS","desktop_mirror:DESKTOP_MIRROR","frame_generation:FRAME_GENERATION","stereoscopic_cinema:STEREOSCOPIC_CINEMA","direct_eye_rendering:DIRECT_EYE_RENDERING"}){
   string[] m=map.Split(':');env["THIEF_"+m[1]]=(bool)s[m[0]]?"1":"0";
  }
  foreach(string map in new[]{"snap_angle:SNAP_ANGLE","smooth_speed:SMOOTH_SPEED","eye_height:EYE_HEIGHT_METRES","eye_forward:EYE_FORWARD","world_scale:WORLD_SCALE","screen_distance:SCREEN_DISTANCE","screen_width:SCREEN_WIDTH","left_grip_button:LEFT_GRIP_BUTTON","right_grip_button:RIGHT_GRIP_BUTTON","stick_deadzone:STICK_DEADZONE","grip_threshold:GRIP_THRESHOLD","index_grip_force:INDEX_GRIP_FORCE","near_clip_metres:VR_NEAR_METRES","hand_pitch_degrees:HAND_PITCH_DOWN","direct_walk_speed:DIRECT_WALK_SPEED","render_scale:RENDER_SCALE","avatar_eye_height:AVATAR_EYE_HEIGHT","avatar_eye_forward:AVATAR_EYE_FORWARD"}){
   var m=map.Split(':');env["THIEF_"+m[1]]=Convert.ToString(s[m[0]],CultureInfo.InvariantCulture);
  }
  foreach(string key in new[]{"ALPHA","STEREO","CAMERA_PROBE","PAIR_PROBE","JOINT_EYE_PREPARATION","OVERLAP_EYE_RECORDING","STEREO_REFLECTION_FALLBACK","NATIVE_EYE_ASPECT"})env["THIEF_"+key]="1";
  foreach(string key in new[]{"RECORDING_LIFETIME_AUDIT","RENDER_JOB_AUDIT","LIGHT_PASS_AUDIT","WALK_STOP_AUDIT","COMBAT_AUDIT","EFFECT_CAMERA_AUDIT","FULLRES_PARTICLES","FG_INPUT_AUDIT","SPATIAL_TAA_FAST","GAMEPLAY_PROBE","CAPTURE_ONLY","SIMULATOR","GRAPHICS_DEBUG","DIAGNOSTICS","GPU_CAPTURE"})env["THIEF_"+key]="0";
  // The collection can start its sibling title with this same environment.
  // The loaded mod selects the layout and guide for the actual executable.
  env["THIEF_LEFT_HAND_MODE"]=(string)s["game_mode"]=="full_vr"?(string)s["left_hand_mode"]:"off";
  env["THIEF_GAME_MODE"]=(string)s["game_mode"];env["THIEF_BODY_VISIBILITY"]=(string)s["body_visibility"];
  env["THIEF_OFFHAND_MOVEMENT"]=(string)s["movement_direction"]=="offhand"?"1":"0";
  env["THIEF_CROUCH_TOGGLE"]=(string)s["crouch_mode"]=="toggle"?"1":"0";
  env["THIEF_SNAP_TURN"]=(string)s["turn_mode"]=="snap"?"1":"0";
  env["THIEF_LEGACY_SPATIAL_EYES"]=(bool)s["temporal_aa"]?"0":"1";
  env["THIEF_EXPERIMENTAL_HAND_CLIMB"]=(string)s["game_mode"]=="full_vr"&&(bool)s["manual_climbing"]?"1":"0";
  env["THIEF_FG_COMMUNITY"]=(bool)s["frame_generation"]?"1":"0";
  env["THIEF_FG_COMMUNITY_DIR"]=package.FilePath("runtimes/dlss-unlocked-0.4.0");
  env["THIEF_FG_RUNTIME_DIR"]=package.FilePath("runtimes/nvidia-dlssg-310.9.1");
  env["THIEF_OPENXR_LOADER"]=package.FilePath("third_party/openxr/native/x64/release/bin/openxr_loader.dll");
  env["THIEF_CONTROLLER_LEFT_IMAGE"]=package.FilePath("assets/controller-panels/left-controller.png");
  env["THIEF_CONTROLLER_RIGHT_IMAGE"]=package.FilePath("assets/controller-panels/right-controller.png");
  env["THIEF_CONTROLLER_NOTES_IMAGE"]=package.FilePath("assets/controller-panels/controls-notes.png");
  env["THIEF_3D_ROOM"]=(string)s["game_mode"]=="cinema_game"&&s.ContainsKey("cinema_room")&&(bool)s["cinema_room"]?"1":"0";
  if((string)s["game_mode"]=="cinema_game")env["THIEF_CINEMA_LOADING_IMAGE"]=package.FilePath("assets/cinema-room/loading.png");
  if(env["THIEF_3D_ROOM"]=="1")env["THIEF_ROOM_ASSET"]=package.FilePath("assets/cinema-room/room.bin");
  env["THIEF_CHEATS_FILE"]=Path.ChangeExtension(Path.GetFullPath(settingsFile),"cheats");
  env["SteamAppId"]=env["SteamGameId"]="1659420";
  if(!String.IsNullOrWhiteSpace((string)s["runtime_json"]))env["XR_RUNTIME_JSON"]=(string)s["runtime_json"];
  return env;
 }
 public static int[] Dimensions(Dictionary<string,object> size,string mode,bool cinema){
  foreach(string key in new[]{"width","height","maxWidth","maxHeight","renderWidth","renderHeight"}){
   object value;if(!size.TryGetValue(key,out value)||!(value is int||value is long)||Convert.ToInt64(value)<64||Convert.ToInt64(value)>65536)throw new InvalidDataException("OpenXR query returned invalid "+key+".");
  }
  object actual;if(!size.TryGetValue("mode",out actual)||!String.Equals(actual as string,mode,StringComparison.Ordinal))throw new InvalidDataException("OpenXR returned an unexpected sizing policy.");
  int w=Convert.ToInt32(size["renderWidth"]),h=Convert.ToInt32(size["renderHeight"]),mw=Convert.ToInt32(size["maxWidth"]),mh=Convert.ToInt32(size["maxHeight"]);
  if(w>16384||h>16384||w>mw||h>mh)throw new InvalidDataException("Requested resolution exceeds OpenXR limits.");
  if(cinema){w=(int)(Math.Floor(Math.Min(w,mh*16.0/9)/128)*128);h=w*9/16;if(w<128||h>mh)throw new InvalidDataException("No valid 16:9 cinema allocation.");}
  return new[]{w,h};
 }
 public static bool NvidiaAdapter(Dictionary<string,object> size){
  object id;return size.TryGetValue("vendorId",out id)&&Convert.ToInt32(id)==0x10de;
 }
 public static int AdapterVendor(LauncherPackage package,string runtime){
  string exe=package.FilePath("bin/thief-xr-size.exe");
  string loader=package.FilePath("third_party/openxr/native/x64/release/bin/openxr_loader.dll");
  var env=new Dictionary<string,string>();
  if(!String.IsNullOrWhiteSpace(runtime))env["XR_RUNTIME_JSON"]=runtime;
  string output=Path.GetTempFileName();
  try{
   var query=LauncherProcesses.Query(LauncherProcesses.Info(exe,new[]{loader,"--recommendation-only","--output",output},package.Root,env,true),5000);
   if(query.ExitCode==0){
    object id;if(LauncherFiles.ReadJson(output).TryGetValue("vendorId",out id)&&Convert.ToInt32(id)>0)return Convert.ToInt32(id);
   }
   var fallback=LauncherProcesses.Query(LauncherProcesses.Info(exe,new[]{"--preferred-vendor"},package.Root,null,true),3000);
   int vendor;return Int32.TryParse(fallback.Output.Trim(),out vendor)?vendor:0;
  }finally{File.Delete(output);}
 }
 void QueryHeadset(Dictionary<string,object> s,Dictionary<string,string> env){
  string mode=(bool)s["direct_eye_rendering"]?"runtime-fov":"centered-density";
  Directory.CreateDirectory(package.Work);
  string output=Path.Combine(package.Work,"headset-size-"+Guid.NewGuid().ToString("N")+".json");
  string exe=package.FilePath("bin/thief-xr-size.exe");
  var info=LauncherProcesses.Info(exe,new[]{env["THIEF_OPENXR_LOADER"],"--"+mode,Convert.ToString(s["render_scale"],CultureInfo.InvariantCulture),"--output",output},Path.GetDirectoryName(exe),env,true);
  try{
   var result=query(info,30000);
   if(logging)LauncherFiles.AtomicText(Path.Combine(package.Logs,"headset-size-query.log"),"UTC="+DateTime.UtcNow.ToString("o")+" ExitCode="+result.ExitCode+" timedOut="+result.TimedOut+"\nSTDOUT:\n"+result.Output+"\nSTDERR:\n"+result.Error);
   string detail=logging?" See Logs/headset-size-query.log.":" Enable Logging under Rendering for diagnostic files.";
   if(result.TimedOut)throw new IOException("OpenXR headset query timed out."+detail);
   if(result.ExitCode!=0)throw new IOException("OpenXR headset query failed (exit "+result.ExitCode+"). Connect the headset and enable VR."+detail);
   if(!File.Exists(output)||new FileInfo(output).Length>65536)throw new InvalidDataException("OpenXR query returned no valid result file.");
   string json=File.ReadAllText(output);var size=LauncherFiles.ParseJson(json);var dimensions=Dimensions(size,mode,(string)s["game_mode"]=="cinema_game");
   if(!NvidiaAdapter(size)){env["THIEF_FRAME_GENERATION"]="0";env["THIEF_FG_COMMUNITY"]="0";}
   env["THIEF_EYE_WIDTH"]=dimensions[0].ToString(CultureInfo.InvariantCulture);env["THIEF_EYE_HEIGHT"]=dimensions[1].ToString(CultureInfo.InvariantCulture);
   if(logging)LauncherFiles.AtomicText(Path.Combine(package.Logs,"headset-render-sizing.json"),json);
   Log("Runtime recommendation="+size["width"]+"x"+size["height"]+"; requested="+dimensions[0]+"x"+dimensions[1]+"; policy="+mode+"; gameMode="+s["game_mode"]);
  }finally{if(File.Exists(output))File.Delete(output);}
 }
 public static byte[] GraphicsBytes(byte[] original,bool cinema){
  var encoding=Encoding.GetEncoding(28591);string text=encoding.GetString(original);
  foreach(var pair in cinema?new[]{"HDRRendering=0"}:new[]{"HDRRendering=0","MotionBlur=0.000000"}){
   string key=pair.Split('=')[0],pattern="(?m)^"+key+"=[^\\r\\n]*";
   if(Regex.Matches(text,pattern).Count!=1)throw new InvalidDataException("Graphics setting missing or duplicated: "+key);
   text=Regex.Replace(text,pattern,pair);
  }
  // Size the desktop canvas independently of the OpenXR eye allocation.
  const string widthPattern=@"(?m)^ResolutionWidth=(\d+)(?=\r?$)";
  const string heightPattern=@"(?m)^ResolutionHeight=(\d+)(?=\r?$)";
  var width=Regex.Match(text,widthPattern);var height=Regex.Match(text,heightPattern);
  int w,h;
  if(int.TryParse(width.Groups[1].Value,out w)&&int.TryParse(height.Groups[1].Value,out h)){
   int units=Math.Min(w/16,h/9);
   if(units>0){
    text=Regex.Replace(text,widthPattern,"ResolutionWidth="+(units*16));
    text=Regex.Replace(text,heightPattern,"ResolutionHeight="+(units*9));
   }
  }
  return encoding.GetBytes(text);
 }
 void PrepareGraphics(string game,bool cinema){
  string path=Path.Combine(game,"Uncharted4_data","screeninfo.cfg");byte[] before=File.ReadAllBytes(path),after=GraphicsBytes(before,cinema);
  if(before.SequenceEqual(after))return;
  // Recovery backup is required even with logging off; it is not a diagnostic log.
  var backup=Path.Combine(package.DataRoot,"backups");Directory.CreateDirectory(backup);
  File.WriteAllBytes(Path.Combine(backup,"screeninfo-before-sdr-"+DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff")+".cfg"),before);
  LauncherFiles.AtomicBytes(path,after);
 }
 void RefuseRunning(){if(gameRunning())throw new InvalidOperationException("Uncharted is already running.");}
 static Process FindNextTitle(string game,string title,DateTime earliest){
  string expected=Path.Combine(game,Executable(title));
  if(!File.Exists(expected))return null;
  var timer=Stopwatch.StartNew();
  do{
   Process match=null;
   foreach(var candidate in Process.GetProcessesByName(title)){
    try{
     // Retain a handle while the successor is alive. A process found by PID
     // has no launch handle of its own on .NET Framework.
     if(match==null&&!candidate.HasExited&&candidate.StartTime.ToUniversalTime()>=earliest&&String.Equals(candidate.MainModule.FileName,expected,StringComparison.OrdinalIgnoreCase)&&candidate.Handle!=IntPtr.Zero)match=candidate;
    }catch(InvalidOperationException){}catch(System.ComponentModel.Win32Exception){}
    finally{if(candidate!=match)candidate.Dispose();}
   }
   if(match!=null)return match;
   System.Threading.Thread.Sleep(150);
  }while(timer.ElapsedMilliseconds<6000);
  return null;
 }
 public string Run(string settingsFile,string title="u4",bool captureShotPair=false){
  using(var gate=new LauncherLock("session",package.DataRoot,0)){
   RefuseRunning();var s=LaunchSettings.Effective(Validate(settingsFile,title));logging=(bool)s["enable_logging"];
   string game=(string)s["game_directory"],target=Path.Combine(game,"dxgi.dll"),source=package.FilePath("bin/dxgi.dll");
   if(logging){Directory.CreateDirectory(package.Logs);LauncherFiles.AtomicText(LaunchLog,package.Manifest.release+" standalone launch; no script host\n");}
   var env=EnvironmentFor(s,settingsFile);QueryHeadset(s,env);RefuseRunning();
   PrepareGraphics(game,(string)s["game_mode"]=="cinema_game");LaunchSettings.WriteCheats(settingsFile,s);
   // An absent THIEF_LOG also disables native render/exception/cinema trace files.
   // Info() removes inherited THIEF_* first, so an older session cannot re-enable it.
   string runLog=logging?Path.Combine(package.Logs,"run-"+DateTime.Now.ToString("yyyyMMdd-HHmmss-fff")+".log"):"";
   if(logging)env["THIEF_LOG"]=runLog;
   if(logging&&captureShotPair&&title=="tll")env["THIEF_SHOT_PAIR_CAPTURE"]="1";
   string hash=LauncherFiles.Hash(source);bool installed=false;Process process=null;RoomBootstrap room=null;CrashDumpSession dump=null;
   CinemaXboxInput.Session xboxSession=null;
   var crashReports=new List<Task<string>>();
   var state=new Dictionary<string,object>{{"release",package.Manifest.release},{"gameDirectory",game},{"dllSha256",hash},{"pid",0},{"started",DateTime.UtcNow.ToString("o")},{"log",runLog},{"cleanupComplete",false}};
   try{
    package.RestoreCracktroHistory();
    bool showIntro=!(Object.Equals(s["disable_cracktro"],true)&&package.CracktroSeen);
    if(showIntro||env["THIEF_3D_ROOM"]=="1")room=new RoomBootstrap(package,env,showIntro,Log);
    else if((string)s["game_mode"]=="cinema_game"){
     try{room=new RoomBootstrap(package,env,false,Log);}
     catch(Exception e){Log("Loading screen helper unavailable: "+e.Message);}
    }
    RefuseRunning();
    if(File.Exists(package.SessionPath)){
     var previous=LauncherFiles.ReadJson(package.SessionPath);
     if(!Object.Equals(previous["cleanupComplete"],true))FinishSession(previous);
    }
    if(File.Exists(target)){
     byte[] original=File.ReadAllBytes(target);
     string originalHash;
     using(var stream=new MemoryStream(original))originalHash=LauncherFiles.Hash(stream);
     string backup=BackupPath(originalHash);
     if(File.Exists(backup)){
      if(LauncherFiles.Hash(backup)!=originalHash)throw new IOException("Existing proxy backup differs. Restore the backup before starting the game.");
     }else LauncherFiles.AtomicBytes(backup,original);
     state["originalSha256"]=originalHash;
    }
    LauncherFiles.WriteJson(package.SessionPath,state);
    LauncherFiles.AtomicBytes(target,File.ReadAllBytes(source));installed=true;
    if(logging){try{dump=new CrashDumpSession();env["THIEF_DUMP_CHANNEL"]=dump.Name;}catch(Exception e){Log("Crash dump setup failed: "+e.Message);}}
    var info=LauncherProcesses.Info(Path.Combine(game,Executable(title)),(bool)s["skip_logos"]?new[]{"skiplogos"}:new string[0],game,env,false);
    if((string)s["game_mode"]=="cinema_game"&&CinemaXboxInput.HasNeutralSteamLayout()){
     state["temporarySteamInput"]=true;
     LauncherFiles.WriteJson(package.SessionPath,state);
     xboxSession=new CinemaXboxInput.Session(SteamInputMarker,Log);
     info.EnvironmentVariables["THIEF_CINEMA_NATIVE_XBOX"]="1";
     Log("Cinema Xbox input: native pad routing enabled for this session.");
    }
    process=Process.Start(info);state["gameMode"]=s["game_mode"];
    while(process!=null){
     var started=process.StartTime.ToUniversalTime();
     state["title"]=title;state["pid"]=process.Id;state["started"]=started.ToString("o");
     LauncherFiles.WriteJson(package.SessionPath,state);if(logging)LauncherFiles.WriteJson(Path.Combine(package.Logs,"session.json"),state);
     Log(title+".exe PID "+process.Id+"; mode="+s["game_mode"]+"; log="+runLog);
     var handle=process.Handle;
     if(dump!=null)dump.Wait(process,runLog,Log);else process.WaitForExit();
     uint exitCode;bool known=GetExitCodeProcess(handle,out exitCode);
     Log(title+".exe PID "+process.Id+(known?" exited with code 0x"+exitCode.ToString("X8",CultureInfo.InvariantCulture):" exited; status unavailable")+".");
     if(logging&&known&&exitCode!=0){
      string executable=Executable(title);int pid=process.Id;
      crashReports.Add(Task.Run(()=>GameCrashReport.Preserve(game,executable,pid,started,runLog)));
     }
     int previousPid=process.Id;
     process.Dispose();process=null;
     title=title=="u4"?"tll":"u4";process=FindNextTitle(game,title,started);
     if(process!=null&&room!=null&&env.ContainsKey("THIEF_ROOM_SESSION")&&room.HandedOff){
      room.Dispose();room=null;
      string next=env["THIEF_ROOM_SESSION"]+".after-"+previousPid.ToString(CultureInfo.InvariantCulture);
      try{room=new RoomBootstrap(package,env,false,Log,next);}
      catch(Exception e){Log("Title-switch room unavailable: "+e.Message);}
     }
    }
    return logging?"Game session ended.":"Game session ended. Logging was disabled.";
   }finally{
    // If a state/log write failed AFTER Process.Start, still keep this worker
    // alive until the game exits. Never unload a proxy from a live session.
    if(process!=null){try{process.WaitForExit();}finally{process.Dispose();}}
    try{if(room!=null)room.Dispose();}finally{if(xboxSession!=null)xboxSession.Dispose();RestoreSteamInput(state);}
    if(installed&&!gameRunning())FinishSession(state);
    foreach(var capture in crashReports){string result=capture.Result;if(result!=null)Log(result);}
   }
  }
 }
 public string Recover(){
  using(var gate=new LauncherLock("session",package.DataRoot,0)){
   RefuseRunning();if(!File.Exists(package.SessionPath))return "No interrupted session recorded.";
   var state=LauncherFiles.ReadJson(package.SessionPath);
   if(Object.Equals(state["cleanupComplete"],true))return "No interrupted session recorded.";
   return FinishSession(state);
  }
 }
 string BackupPath(string hash){return Path.Combine(package.DataRoot,"backups","proxy-"+hash+".dll");}
 string SteamInputMarker {get{return Path.Combine(package.DataRoot,"cinema-steam-input.active");}}
 void RestoreSteamInput(Dictionary<string,object> state){
  object temporary;
  if(!state.TryGetValue("temporarySteamInput",out temporary)||!Object.Equals(temporary,true))return;
  if(File.Exists(SteamInputMarker)){CinemaXboxInput.Select(false);File.Delete(SteamInputMarker);}
  state["temporarySteamInput"]=false;
  LauncherFiles.WriteJson(package.SessionPath,state);
  Log("Cinema Xbox input: resumed automatic Steam layout selection.");
 }
 string FinishSession(Dictionary<string,object> state){
   object directory,hash,prior;
   if(!state.TryGetValue("gameDirectory",out directory)||!(directory is string)||!state.TryGetValue("dllSha256",out hash)||!(hash is string)||!Regex.IsMatch((string)hash,@"\A[0-9a-fA-F]{64}\z"))throw new InvalidDataException("Invalid session ownership record.");
   string target=Path.Combine(Path.GetFullPath((string)directory),"dxgi.dll");
   string current=File.Exists(target)?LauncherFiles.Hash(target):null;
   state.TryGetValue("originalSha256",out prior);
   string original=prior as string;
   if(prior!=null&&(original==null||!Regex.IsMatch(original,@"\A[0-9a-fA-F]{64}\z")))throw new InvalidDataException("Invalid session ownership record.");
   RefuseRunning();
   RestoreSteamInput(state);
   string message="No temporary mod DLL remains.";
   if(current!=null&&current!=(string)hash&&current!=original){
    // A replacement installed externally now owns this path. Preserve it.
    message="DLL differs from the recorded session. No file was removed.";
   }else if(original!=null){
    if(current!=original){
     string backup=BackupPath(original);
     if(!File.Exists(backup)||LauncherFiles.Hash(backup)!=original)throw new IOException("Cannot restore the original dxgi.dll. The backup is missing or modified.");
     LauncherFiles.AtomicBytes(target,File.ReadAllBytes(backup));
    }
    message="Original dxgi.dll restored.";
   }else if(current!=null){File.Delete(target);message="Removed the unchanged mod DLL from the interrupted session.";}
   state["cleanupComplete"]=true;LauncherFiles.WriteJson(package.SessionPath,state);
   return message;
 }
}
}
