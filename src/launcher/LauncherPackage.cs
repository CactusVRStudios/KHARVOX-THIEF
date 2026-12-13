using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;

namespace Kharvox.Thief {
sealed class PackageFile { public string path {get;set;} public string sha256 {get;set;} public long bytes {get;set;} }
sealed class PackageManifest {
 public string release {get;set;} public string layout {get;set;} public bool gameRuntimeTestPerformed {get;set;}
 public PackageFile[] files {get;set;}
}
static class LauncherFiles {
 public static readonly UTF8Encoding Utf8=new UTF8Encoding(false);
 public static string Hash(Stream stream){using(var sha=SHA256.Create())return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-","").ToLowerInvariant();}
 public static string Hash(string file){using(var s=File.OpenRead(file))return Hash(s);}
 public static string TextHash(string text){using(var s=new MemoryStream(Utf8.GetBytes(text)))return Hash(s);}
 public static bool ReleaseTag(string text){return Regex.IsMatch(text??"",@"\A(?:ALPHA-R(?=[0-9]*[1-9])[0-9]{3,}|BETA-(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)|FINAL-1\.(?:0|[1-9][0-9]*))\z");}
 public static Dictionary<string,object> ReadJson(string file){return ParseJson(File.ReadAllText(file));}
 public static Dictionary<string,object> ParseJson(string text){var d=new JavaScriptSerializer().Deserialize<Dictionary<string,object>>(text);if(d==null)throw new InvalidDataException("Expected a JSON object.");return d;}
 public static void AtomicText(string file,string text){AtomicBytes(file,Utf8.GetBytes(text));}
 public static void AtomicBytes(string file,byte[] bytes){
  Directory.CreateDirectory(Path.GetDirectoryName(file));string temp=file+"."+Guid.NewGuid().ToString("N")+".tmp";
  try{File.WriteAllBytes(temp,bytes);if(File.Exists(file))File.Replace(temp,file,null);else File.Move(temp,file);}
  finally{if(File.Exists(temp))File.Delete(temp);}
 }
 public static void WriteJson(string file,object value){AtomicText(file,new JavaScriptSerializer().Serialize(value));}
 // Windows command-line quoting, including embedded quotes and trailing slashes.
 // These are ProcessStartInfo arguments; no command interpreter is involved.
 public static string Quote(string value){
  var b=new StringBuilder("\"");int slashes=0;
  foreach(char c in value){if(c=='\\'){++slashes;continue;}if(c=='"'){b.Append('\\',slashes*2+1);b.Append(c);}else{b.Append('\\',slashes);b.Append(c);}slashes=0;}
  b.Append('\\',slashes*2);return b.Append('"').ToString();
 }
 public static string Within(string root,string relative){
  if(String.IsNullOrWhiteSpace(relative)||Path.IsPathRooted(relative)||relative.Contains(":")||relative.Contains("\\")||relative.Split('/').Any(x=>x=="."||x==".."||x.Length==0||x.EndsWith(".")||x.EndsWith(" ")))throw new InvalidDataException("Invalid embedded file path.");
  string full=Path.GetFullPath(Path.Combine(root,relative.Replace('/',Path.DirectorySeparatorChar)));
  if(!full.StartsWith(Path.GetFullPath(root).TrimEnd('\\')+"\\",StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("Embedded file escapes cache.");return full;
 }
 public static void NoReparse(string path){
  for(string p=Path.GetFullPath(path);!String.IsNullOrEmpty(p);p=Path.GetDirectoryName(p))
   if((Directory.Exists(p)||File.Exists(p))&&(File.GetAttributes(p)&FileAttributes.ReparsePoint)!=0)throw new IOException("Cache contains a redirected path: "+p);
 }
}
sealed class LauncherLock : IDisposable {
 readonly Mutex mutex;bool acquired;
 public LauncherLock(string purpose,string identity,int timeout){
  mutex=new Mutex(false,"Local\\KHARVOX.THIEF."+purpose+"."+LauncherFiles.TextHash(identity.ToUpperInvariant()).Substring(0,24));
  try{try{acquired=mutex.WaitOne(timeout);}catch(AbandonedMutexException){acquired=true;}if(!acquired)throw new IOException("Another launcher is already using this "+purpose+". Try again after it finishes.");}
  catch{mutex.Dispose();throw;}
 }
 public void Dispose(){if(acquired){mutex.ReleaseMutex();acquired=false;}mutex.Dispose();}
}
sealed class LauncherPackage {
 public readonly string DataRoot,Root,Logs,ManifestText;
 public readonly PackageManifest Manifest;
 readonly Func<Stream> payload;
 // Keep recovery, the session mutex and proxy backups shared across builds.
 public string SettingsPath {get{return Path.Combine(DataRoot,Manifest.release=="FINAL-1.5"?"settings-community-1.5.json":"settings.json");}}
 public string PreviousSettingsPath {get{return Path.Combine(DataRoot,"settings.json");}}
 public string SessionPath {get{return Path.Combine(DataRoot,"session.json");}}
 string CracktroSeenPath {get{return Path.Combine(DataRoot,"cracktro2.seen");}}
 public bool CracktroSeen {get{return File.Exists(CracktroSeenPath);}}
 public void MarkCracktroSeen(){
  using(File.Open(CracktroSeenPath,FileMode.OpenOrCreate,FileAccess.Write,FileShare.ReadWrite)){}
 }
 public void RestoreCracktroHistory(){
  if(CracktroSeen||!File.Exists(SessionPath))return;
  // R190 could only start a game after the visible intro was dismissed.
  Dictionary<string,object> previous;
  try{previous=LauncherFiles.ReadJson(SessionPath);}
  catch(IOException){return;}catch(ArgumentException){return;}catch(InvalidOperationException){return;}
  object release,pid;
  if(previous.TryGetValue("release",out release)&&Object.Equals(release,"ALPHA-R190")&&
     previous.TryGetValue("pid",out pid)&&pid is int&&(int)pid>0)MarkCracktroSeen();
 }
 public string Work {get{return Path.Combine(DataRoot,"work");}}
 public bool LoggingRequested(string settingsFile=null){
  try{var file=settingsFile??SettingsPath;object value;return File.Exists(file)&&LauncherFiles.ReadJson(file).TryGetValue("enable_logging",out value)&&value is bool&&(bool)value;}catch{return false;}
 }
 public static LauncherPackage Embedded(string dataRoot=null){
  var assembly=Assembly.GetExecutingAssembly();string manifest;
  using(var s=assembly.GetManifestResourceStream("Thief.Package.Manifest")){if(s==null)throw new InvalidDataException("Embedded release manifest missing.");using(var r=new StreamReader(s))manifest=r.ReadToEnd();}
  return new LauncherPackage(dataRoot??Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"KHARVOX THIEF"),manifest,()=>assembly.GetManifestResourceStream("Thief.Package.Payload"));
 }
 internal LauncherPackage(string dataRoot,string manifest,Func<Stream> openPayload,string launcherDirectory=null){
  DataRoot=Path.GetFullPath(dataRoot);ManifestText=manifest;payload=openPayload;
  Manifest=new JavaScriptSerializer().Deserialize<PackageManifest>(manifest);
  if(Manifest==null||!LauncherFiles.ReleaseTag(Manifest.release)||Manifest.layout!="embedded-cache-v1"||Manifest.files==null||Manifest.files.Length==0||Manifest.files.Length>256)throw new InvalidDataException("Unsupported embedded package.");
  Root=Path.Combine(DataRoot,"packages",Manifest.release,LauncherFiles.TextHash(manifest).Substring(0,20));
  Logs=Path.Combine(Path.GetFullPath(launcherDirectory??Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location)),"Logs");
  var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
  foreach(var f in Manifest.files){
   LauncherFiles.Within(Root,f.path);
   if(!names.Add(f.path)||f.path.Equals("manifest.json",StringComparison.OrdinalIgnoreCase)||!Regex.IsMatch(f.sha256??"",@"\A[0-9a-f]{64}\z")||f.bytes<0||f.bytes>256L*1024*1024)throw new InvalidDataException("Invalid package entry.");
   if(new[]{".ps1",".psm1",".bat",".cmd",".py"}.Contains(Path.GetExtension(f.path).ToLowerInvariant()))throw new InvalidDataException("Executable scripts are not part of the standalone package.");
  }
 }
 public string FilePath(string relative){return LauncherFiles.Within(Root,relative);}
 bool Matches(PackageFile f){string path=FilePath(f.path);LauncherFiles.NoReparse(path);return File.Exists(path)&&new FileInfo(path).Length==f.bytes&&LauncherFiles.Hash(path)==f.sha256;}
 public void Ensure(){
  LauncherFiles.NoReparse(Root);
  using(var gate=new LauncherLock("package",Root,30000)){
   Directory.CreateDirectory(Root);
   using(var stream=payload()){
    if(stream==null)throw new InvalidDataException("Embedded runtime payload missing.");
    using(var zip=new ZipArchive(stream,ZipArchiveMode.Read)){
     var blobs=new Dictionary<string,ZipArchiveEntry>(StringComparer.Ordinal);
     foreach(var e in zip.Entries)if(!blobs.ContainsKey(e.FullName))blobs.Add(e.FullName,e);else throw new InvalidDataException("Duplicate payload blob.");
     foreach(var f in Manifest.files){
      if(Matches(f))continue;
      ZipArchiveEntry e;if(!blobs.TryGetValue(f.sha256,out e)||e.Length!=f.bytes)throw new InvalidDataException("Missing payload: "+f.path);
      // Read/check before committing. Failed or interrupted extraction never
      // leaves a partial DLL under its final name, even with concurrent EXEs.
      byte[] bytes;using(var input=e.Open())using(var output=new MemoryStream()){input.CopyTo(output);bytes=output.ToArray();}
      using(var check=new MemoryStream(bytes))if(LauncherFiles.Hash(check)!=f.sha256)throw new InvalidDataException("Damaged embedded payload: "+f.path);
      string path=FilePath(f.path);LauncherFiles.NoReparse(path);LauncherFiles.AtomicBytes(path,bytes);
     }
    }
   }
   string stored=Path.Combine(Root,"manifest.json");LauncherFiles.NoReparse(stored);
   if(!File.Exists(stored)||File.ReadAllText(stored)!=ManifestText)LauncherFiles.AtomicText(stored,ManifestText);
  }
 }
 public void Verify(){foreach(var f in Manifest.files)if(!Matches(f))throw new InvalidDataException("Cached file missing or modified: "+f.path);}
 public Dictionary<string,object> Defaults(){
  var defaults=LauncherFiles.ReadJson(FilePath("profiles/"+Manifest.release+".json"));
  if(!defaults.ContainsKey("manual_climbing"))defaults["manual_climbing"]=false;
  return defaults;
 }
}
}
