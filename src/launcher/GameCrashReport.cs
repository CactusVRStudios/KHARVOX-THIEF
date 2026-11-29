using System;
using System.Diagnostics;
using System.IO;
using System.Threading;

namespace Kharvox.Thief {
static class GameCrashReport {
 // Both collection executables use a local Crashpad database. Its uploader
 // can remove a report within seconds. Only retain a completed dump of the
 // current PID containing the exception stream written by the game's reporter.
 internal static bool Matches(Stream input,int pid,DateTime startedUtc){
  if(input.Length<32)return false;
  using(var reader=new BinaryReader(input,System.Text.Encoding.UTF8,true)){
   input.Position=0;
   if(reader.ReadUInt32()!=0x504d444d||(reader.ReadUInt32()&0xffff)!=0xa793)return false;
   uint count=reader.ReadUInt32(),directory=reader.ReadUInt32();
   input.Position=20;
   var timestamp=new DateTime(1970,1,1,0,0,0,DateTimeKind.Utc).AddSeconds(reader.ReadUInt32());
   if(timestamp<startedUtc.AddSeconds(-1)||directory+12L*count>input.Length||count>4096)return false;
   bool owner=false,exception=false;
   for(uint i=0;i<count;i++){
    input.Position=directory+12L*i;
    uint type=reader.ReadUInt32(),size=reader.ReadUInt32(),rva=reader.ReadUInt32();
    if((long)rva+size>input.Length)return false;
    input.Position=rva;
    if(type==15&&size>=12){
     uint structSize=reader.ReadUInt32(),flags=reader.ReadUInt32(),process=reader.ReadUInt32();
     owner=structSize>=12&&structSize<=size&&(flags&1)!=0&&process==(uint)pid;
    }else if(type==6&&size>=168){
     uint thread=reader.ReadUInt32();
     input.Position=rva+8L;
     uint code=reader.ReadUInt32();
     input.Position=rva+160L;
     uint contextSize=reader.ReadUInt32(),contextRva=reader.ReadUInt32();
     exception=thread!=0&&code!=0&&contextSize!=0&&(long)contextRva+contextSize<=input.Length;
    }
   }
   return owner&&exception;
  }
 }
 public static string Preserve(string game,string executable,int pid,DateTime startedUtc,string log){
  string directory=Path.Combine(game,executable+"_dumps","reports");
  string target=log+"."+pid+".crash.dmp";
  try{
   if(!Directory.Exists(directory)||File.Exists(target))return null;
   var timer=Stopwatch.StartNew();
   do{
    foreach(string file in Directory.EnumerateFiles(directory,"*.dmp")){
     FileStream source;
     try{source=new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete);}
     catch(IOException){continue;} // Still being written or already collected.
     using(source){
      if(!Matches(source,pid,startedUtc))continue;
      string partial=target+"."+Guid.NewGuid().ToString("N")+".partial";
      try{
       source.Position=0;
       using(var output=new FileStream(partial,FileMode.CreateNew,FileAccess.Write,FileShare.None)){
        source.CopyTo(output);output.Flush(true);
       }
       File.Move(partial,target);
      }finally{if(File.Exists(partial))File.Delete(partial);}
      return "Game crash report: "+target;
     }
    }
    Thread.Sleep(100);
   }while(timer.ElapsedMilliseconds<2000);
   return "No completed game crash report available for PID "+pid+".";
  }catch(Exception e){return "Game crash report unavailable for PID "+pid+": "+e.Message;}
 }
}
}
