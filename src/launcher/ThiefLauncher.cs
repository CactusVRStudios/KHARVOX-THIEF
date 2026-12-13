// Choice/Option model and WPF settings workflow adapted from CircleLauncher.cs.
// KHARVOX CIRCLE MIT notice: licenses/CIRCLE-MIT.txt. No Motor/FG launcher code.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace Kharvox.Thief {
sealed class Choice {
    public string Key {get;private set;}
    public string Label {get;private set;}
    public Choice(string key,string label){Key=key;Label=label;}
    public override string ToString(){return Label;}
}
sealed class Option {
    public string Key,Label;
    public object Default;
    public double Min,Max;
    public FrameworkElement Control;
    public Option(string key,string label,object value,double min=0,double max=0){Key=key;Label=label;Default=value;Min=min;Max=max;}
}
sealed class Launcher : Window {
    readonly LauncherPackage package;
    readonly string root,settingsPath,releaseTag;
    readonly JavaScriptSerializer json=new JavaScriptSerializer();
    readonly Dictionary<string,object> settings;
    readonly List<Option> options=new List<Option>();
    readonly List<Button> tabs=new List<Button>();
    readonly Dictionary<StackPanel,Grid> helpTables=new Dictionary<StackPanel,Grid>();
    readonly List<ScrollViewer> pages=new List<ScrollViewer>();
    readonly Brush bg=Brush("#15191D"),panel=Brush("#1D2329"),muted=Brush("#ACB4BD"),accent=Brush("#D8B476");
    readonly Grid canvas=new Grid();
    FrameworkElement cracktroRow;
    Grid footer; int helpIndex;
    readonly TextBlock status=new TextBlock();
    TextBox gamePath,runtimePath;
    Button launch,launchLostLegacy;
    bool busy;
    static Brush Brush(string color){return (Brush)new BrushConverter().ConvertFromString(color);}
    object Value(string key){object v;return settings.TryGetValue(key,out v)?v:null;}
    public Launcher(LauncherPackage bundle,bool preview=false){
        package=bundle;root=package.Root;
        releaseTag=package.Manifest.release;
        if(!LauncherFiles.ReleaseTag(releaseTag))throw new InvalidDataException("Unsupported package version.");
        settingsPath=preview?Path.Combine(package.DataRoot,"preview-settings.json"):package.SettingsPath;
        string source=File.Exists(settingsPath)?settingsPath:Path.Combine(root,"settings.json");
        if(!preview&&!File.Exists(source)&&File.Exists(package.PreviousSettingsPath))source=package.PreviousSettingsPath;
        var defaults=package.Defaults();
        settings=File.Exists(source)?json.Deserialize<Dictionary<string,object>>(File.ReadAllText(source)):new Dictionary<string,object>(defaults);
        if(settings==null)throw new InvalidDataException("settings.json must contain a JSON object.");
        LaunchSettings.MigrateBodyVisibility(settings,defaults);
        if(!settings.ContainsKey("motion_layout_version")){settings["motion_layout_version"]=2;settings["physical_melee"]=true;}
        // Migrate the previous metre-based eye fields before merging defaults.
        if(!settings.ContainsKey("avatar_eye_height")&&settings.ContainsKey("eye_height")&&settings.ContainsKey("world_scale"))settings["avatar_eye_height"]=Convert.ToDouble(settings["eye_height"])*Convert.ToDouble(settings["world_scale"]);
        if(!settings.ContainsKey("avatar_eye_forward")&&settings.ContainsKey("eye_forward")&&settings.ContainsKey("world_scale"))settings["avatar_eye_forward"]=Convert.ToDouble(settings["eye_forward"])*Convert.ToDouble(settings["world_scale"]);
        foreach(var kv in defaults)if(!settings.ContainsKey(kv.Key))settings.Add(kv.Key,kv.Value);
        if(!LauncherFiles.ReleaseTag(Convert.ToString(Value("release"))))throw new InvalidDataException("Unsupported profile version.");
        settings["release"]=releaseTag;
        ApplyFixedSettings(settings);
        settings["game_directory"]=WindowsGamePath(FindGame(Convert.ToString(Value("game_directory"))));
        if(!preview)WriteSettings(settings);
        string releaseLabel=releaseTag.StartsWith("BETA-")?"Beta "+releaseTag.Substring(5):releaseTag.StartsWith("FINAL-")?releaseTag.Substring(6):releaseTag;
        if(releaseTag=="FINAL-1.5")releaseLabel+=" Local";
        Title="KHARVOX THIEF | "+releaseLabel;Width=980;Height=760;MinWidth=860;MinHeight=680;
        WindowStartupLocation=WindowStartupLocation.CenterScreen;Background=bg;Foreground=Brushes.White;FontFamily=new FontFamily("Segoe UI");FontSize=14;
        canvas.Background=bg;canvas.Margin=new Thickness(26);Content=canvas;
        canvas.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        canvas.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        canvas.RowDefinitions.Add(new RowDefinition{Height=new GridLength(1,GridUnitType.Star)});
        canvas.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        var header=new Grid();header.ColumnDefinitions.Add(new ColumnDefinition());header.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
        var logo=new Image{Source=new CroppedBitmap(new BitmapImage(new Uri(Path.Combine(root,"assets","branding","kharvox-thief-banner-transparent.png"))),new Int32Rect(0,140,2172,410)),Width=650,Height=126,Stretch=Stretch.Uniform,HorizontalAlignment=HorizontalAlignment.Left};RenderOptions.SetBitmapScalingMode(logo,BitmapScalingMode.HighQuality);header.Children.Add(logo);header.Margin=new Thickness(0,0,0,18);
        int developmentIndex=-1;
        var badge=Button(releaseLabel,delegate{tabs[developmentIndex].Visibility=Visibility.Visible;Select(developmentIndex);});
        badge.VerticalAlignment=VerticalAlignment.Center;badge.Foreground=accent;badge.BorderBrush=accent;
        Grid.SetColumn(badge,1);header.Children.Add(badge);canvas.Children.Add(header);
        var body=new Grid();body.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(174)});body.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});Grid.SetRow(body,2);canvas.Children.Add(body);
        var sidebar=new Grid{Margin=new Thickness(0,0,18,0)};body.Children.Add(sidebar);
        sidebar.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        sidebar.RowDefinitions.Add(new RowDefinition{Height=new GridLength(1,GridUnitType.Star)});
        sidebar.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        var nav=new StackPanel();sidebar.Children.Add(nav);
        var supportImage=new Image{Source=new BitmapImage(new Uri(Path.Combine(root,"assets","branding","ko-fi-support.png"))),Stretch=Stretch.Uniform};
        RenderOptions.SetBitmapScalingMode(supportImage,BitmapScalingMode.HighQuality);
        var support=new Button{Name="KoFiSupportButton",Content=supportImage,Height=83,Padding=new Thickness(0),BorderThickness=new Thickness(0),Background=Brushes.Transparent,Cursor=System.Windows.Input.Cursors.Hand,ToolTip="Support Cactus VR Studios on Ko-fi"};
        System.Windows.Automation.AutomationProperties.SetName(support,"Support Cactus VR Studios on Ko-fi");
        support.Click+=delegate{Open("https://ko-fi.com/cactusvrstudios");};
        Grid.SetRow(support,2);sidebar.Children.Add(support);
        var pageHost=new Grid{Background=panel};Grid.SetColumn(pageHost,1);body.Children.Add(pageHost);
        var helpGroups=new StackPanel{Margin=new Thickness(0,0,0,14)};
        var render=Page("Rendering",nav,pageHost,helpGroups);
        ChoiceField(render,"game_mode","Game mode",new[]{new Choice("full_vr","Full VR"),new Choice("cinema_game","3D Cinema Game")},
            "Choose first-person Full VR or play on a virtual 3D screen.");
        gamePath=PathField(render,"Game folder",Convert.ToString(Value("game_directory")),false);
        Number(render,"render_scale","Render target scale",.5,1.5,
            "Raise for a sharper image. Lower for better performance.");
        Bool(render,"stereoscopic_cinema","Stereoscopic Cinema",
            "Adds depth to rendered cutscenes in Full VR.");
        Bool(render,"cinema_room","3D Room",
            "Places the cinema screen in a virtual room.");
        Bool(render,"disable_cracktro","Disable Cracktro",
            "Skips the KHARVOX intro at startup.");
        cracktroRow=(FrameworkElement)options.Last().Control.Parent;
        package.RestoreCracktroHistory();
        RefreshCracktroOption();
        Activated+=delegate{RefreshCracktroOption();};
        Bool(render,"frame_generation","DLSS Frame Generation (2×)",
            "Generates an extra frame between rendered frames.");
        Bool(render,"performance_overlay","Performance overlay (F4)",
            "Shows frame rate and frame generation status.");
        Bool(render,"enable_logging","Enable Logging",
            "Saves diagnostic logs for troubleshooting.");
        var movement=Page("Movement",nav,pageHost,helpGroups);
        Bool(movement,"manual_climbing","Free Climb (experimental)",
            "Use grips to hold ledges. Reach to traverse, push down to climb up and release both grips to drop. Also enables arm jumps, bar swings, rope pulls, swimming and motion steering in Full VR.");
        ChoiceField(movement,"crouch_mode","Crouch button",new[]{new Choice("hold","Hold"),new Choice("toggle","Toggle")},
            "Hold to crouch or press once to toggle.");
        ChoiceField(movement,"movement_direction","Movement direction",new[]{new Choice("head","Head direction"),new Choice("offhand","Offhand direction")},
            "Move forward where you look or where your offhand points.");
        ChoiceField(movement,"turn_mode","Turning mode",new[]{new Choice("snap","Snap Turn"),new Choice("smooth","Smooth Turn")},
            "Choose snap turns or smooth turning.");
        Number(movement,"snap_angle","Snap angle (degrees)",15,90,
            "Sets the angle of each snap turn.");
        Number(movement,"smooth_speed","Smooth turn (degrees/s)",15,240,
            "Sets how fast you turn while holding the stick.");
        ChoiceField(movement,"left_hand_mode","Left Hand Mode",new[]{new Choice("off","Off"),new Choice("full","Full Button Swap"),new Choice("sticks","Stick swap only"),new Choice("standard-sticks","Keep standard sticks")},
            "Keep standard sticks puts the weapon in the left hand, while keeping the standard thumbsticks and face buttons. The other left-hand layouts swap the sticks. Full Button Swap also swaps the face buttons.");
        Number(movement,"stick_deadzone","Stick deadzone",.05,.4,
            "Raise this if the character moves or turns with the sticks at rest.");
        Number(movement,"index_grip_force","Index grip pressure",.05,.8,
            "Sets how firmly you squeeze an Index controller to activate its grip.");
        var input=Page("VR Options",nav,pageHost,helpGroups);
        ChoiceField(input,"body_visibility","Body Visibility",new[]{new Choice("arms_only","Body IK"),new Choice("hands_only","Hands Only")},
            "In Full VR, Body IK shows your tracked arms and hands. Hands Only shows your hands and hides worn clothing and accessories.");
        Bool(input,"game_hud","Game HUD",
            "Shows the game’s on-screen indicators.");
        Bool(input,"gun_laser","Gun Laser",
            "On by default. In Full VR, shows the weapon laser when you grip the weapon with both hands. In 3D Cinema Game, the laser is always enabled.");
        Bool(input,"virtual_gunstock","Virtual gunstock",
            "Steadies a two-handed long gun held near your shoulder.");
        Bool(input,"manual_reload","Manual reload",
            "Take ammo from your offhand shoulder and insert it into the weapon.");
        Bool(input,"fast_weapon_switch","Fast weapon switch",
            "Speeds up stick-based weapon changes in A Thief’s End.");
        Bool(input,"original_gun_accuracy","Original Gun Accuracy",
            "Uses the original game’s weapon spread.");
        var cheats=Page("Cheats",nav,pageHost,helpGroups);
        Bool(cheats,"cheat_god_mode","God Mode",
            "Protects the player from damage.");
        Bool(cheats,"cheat_infinite_ammo","Infinite Ammo",
            "Keeps reserve ammunition from running out.");
        Bool(cheats,"cheat_no_reload","No Reload",
            "Lets you keep firing without reloading.");
        Bool(cheats,"cheat_stealth_mode","Stealth Mode",
            "Makes enemies less likely to spot you. They can still hear you.");
        var development=Page("Development",nav,pageHost,helpGroups,true);
        developmentIndex=tabs.Count-1;tabs[developmentIndex].Visibility=Visibility.Collapsed;
        Bool(development,"debug_hotkeys","Debug Hotkeys",
            "Enables extra keyboard shortcuts for VR diagnostics.");
        Heading(development,"Rendering");
        Bool(development,"direct_eye_rendering","Direct eye rendering (experimental)",
            "Renders each eye using the headset’s own field of view.");
        Bool(development,"temporal_aa","Separate TAA history per eye (experimental)",
            "Keeps separate anti-aliasing histories for the left and right eye.");
        Heading(development,"Body and tracking");
        Bool(development,"forced_cover","Forced Cover",
            "Snaps the character to cover using the game’s original controls.");
        Bool(development,"forced_cover_camera","Forced Cover Camera",
            "Turns your view with the character when entering or leaning out of cover.");
        Bool(development,"roomscale","Roomscale body follow",
            "Moves your character as you walk in your play space.");
        Number(development,"avatar_eye_height","Camera height in avatar (game units)",.4,4.4,
            "Raises or lowers your viewpoint inside the character.");
        Number(development,"avatar_eye_forward","Forward camera offset (game units)",0,.7,
            "Moves your viewpoint forward inside the character.");
        Number(development,"world_scale","World scale (game units per metre)",.25,2,
            "Lower values make the game world look larger.");
        Number(development,"near_clip_metres","VR near clipping distance (metres)",.02,.15,
            "Sets how close objects can get before they disappear from view.");
        Bool(development,"stable_upper_body","Stable upper body (experimental)",
            "Reduces torso movement while your arms follow the controllers.");
        Number(development,"hand_pitch_degrees","Hand pitch down (degrees)",-45,60,
            "Tilts your virtual hands up or down relative to the controllers.");
        var grips=new[]{new Choice("0","None"),new Choice("256","LB"),new Choice("512","RB"),new Choice("64","LS"),new Choice("128","RS"),new Choice("4096","A"),new Choice("8192","B"),new Choice("16384","X"),new Choice("32768","Y")};
        ChoiceField(development,"left_grip_button","Traversal left grip",grips,
            "Assigns a gamepad button to the left grip for traversal.");
        ChoiceField(development,"right_grip_button","Traversal right grip",grips,
            "Assigns a gamepad button to the right grip for traversal.");
        Number(development,"grip_threshold","Touch grip activation",.3,.95,
            "Sets how far you squeeze a Touch grip to activate it.");
        Heading(development,"Cinema screen");
        Bool(development,"menu_pointer","Laser pointer for menus",
            "Point with the right controller and pull the trigger to select.");
        Number(development,"screen_distance","Distance (metres)",1,6,
            "Sets how far the cinema screen sits from you.");
        Number(development,"screen_width","Width (metres)",1,6,
            "Sets the width of the cinema screen.");
        Heading(development,"Runtime and input");
        runtimePath=PathField(development,"OpenXR manifest (optional)",Convert.ToString(Value("runtime_json")),true,
            "Select an OpenXR runtime or leave blank to use the active one.");
        Bool(development,"block_mouse","Block mouse input in VR gameplay",
            "Ignores mouse input during VR gameplay.");
        var notes=Page("Help",nav,pageHost);
        var diagrams=new Grid{Margin=new Thickness(0,0,0,16)};
        notes.Children.Add(diagrams);
        var handLayout=(ComboBox)options.First(o=>o.Key=="left_hand_mode").Control;
        foreach(var name in new[]{"left-controller.png","right-controller.png"}){
            var image=new Image{Stretch=Stretch.Uniform,Margin=new Thickness(3,0,3,0)};
            Action updateDiagram=delegate{
                var layout=handLayout.SelectedItem as Choice;
                bool standard=layout!=null&&layout.Key=="standard-sticks";
                diagrams.Visibility=standard?Visibility.Collapsed:Visibility.Visible;
                if(standard){image.Source=null;return;}
                var prefix=layout==null||layout.Key=="off"?"":layout.Key+"-";
                image.Source=new BitmapImage(new Uri(package.FilePath("assets/controller-panels/"+prefix+name)));
            };
            handLayout.SelectionChanged+=delegate{updateDiagram();};updateDiagram();
            RenderOptions.SetBitmapScalingMode(image,BitmapScalingMode.HighQuality);
            System.Windows.Automation.AutomationProperties.SetName(image,name.StartsWith("left")?"Left controller bindings":"Right controller bindings");
            Grid.SetColumn(image,diagrams.ColumnDefinitions.Count);
            diagrams.ColumnDefinitions.Add(new ColumnDefinition());
            diagrams.Children.Add(image);
        }
        Heading(notes,"Quick controls");
        var basics=Text("Move with the left stick and turn with the right. Pull the trigger on your weapon hand to fire. Grip across your torso for the sidearm or behind your shoulder for a long gun. Repeat to stow. With Manual reload on, take a fresh magazine from the opposite shoulder. Simply bring it to the weapon to reload. There is no mag eject button. For the attic toy pistol, release the trigger, then squeeze and release the weapon-hand grip away from your shoulder.",14,Brushes.White);
        basics.Margin=new Thickness(0,0,0,7);notes.Children.Add(basics);
        var leftHand=Text("In Left Hand Mode, reach to the right hip or behind the left shoulder. With Keep standard sticks, move with the left stick and turn with the right. The other left-hand layouts swap those sticks. Vehicles, mounted guns and lockpicking keep their usual controls.",14,Brushes.White);
        leftHand.Margin=new Thickness(0,0,0,16);notes.Children.Add(leftHand);
        Heading(notes,"Free Climb (experimental)");
        notes.Children.Add(Text("Hold one grip and reach sideways with your free hand. Reach quickly for a transfer, then grip on arrival. Push down to climb over a ledge. Release both grips to drop. On a rope, grip high and pull down to climb or grip low and lift to descend. Pump your arms on bars and release to jump. Swim with strokes, look down to dive and reach up with both grips to exit. To steer a car, hold one or both grips and turn your hands. The stick takes priority.",14,Brushes.White));
        notes.Children.Add(Text("Lift both arms to jump. Crouch in tall grass to keep your position while looking around. You can still move with the stick. The game decides which ledges you can grab.",14,Brushes.White));
        var guides=new WrapPanel{Margin=new Thickness(0,8,0,14)};
        foreach(var guide in new[]{"climbing-en","driving-combat-en","climbing-es","driving-combat-es"}){
            string path=package.FilePath("assets/guides/"+guide+".png");
            if(!File.Exists(path))continue;
            string label=guide.StartsWith("climbing")?"Climbing":"Driving & combat";
            guides.Children.Add(Button(label+(guide.EndsWith("-en")?" (EN)":" (ES)"),delegate{Open(path);}));
        }
        if(guides.Children.Count>0){
            Heading(notes,"Illustrated guides by Shaak4");
            notes.Children.Add(guides);
        }
        Heading(notes,"3D Cinema Game controller");
        notes.Children.Add(Text("Cinema switches between Xbox and Steam Frame when you press a button, squeeze a trigger or move a stick on the other controller. When your Steam desktop layout is empty, the launcher temporarily selects it to avoid keyboard bindings and restores normal Steam layout selection when Cinema ends. For other Steam layouts, select Gamepad to see Xbox prompts and use B to go back.",14,Brushes.White));
        notes.Children.Add(helpGroups);
        var logs=Button("Open logs",delegate{Directory.CreateDirectory(package.Logs);Open(package.Logs);});
        var helpActions=new StackPanel{Orientation=Orientation.Horizontal};
        helpActions.Children.Add(logs);
        helpActions.Children.Add(Button("Show Cracktro",async delegate(object sender,RoutedEventArgs e){
            var button=(Button)sender;
            button.IsEnabled=false;
            try{await ShowDesktopCracktro();}
            catch(Exception error){MessageBox.Show(this,error.Message,"Show Cracktro",MessageBoxButton.OK,MessageBoxImage.Error);}
            finally{button.IsEnabled=true;}
        }));
        notes.Children.Add(helpActions);
        helpIndex=tabs.Count-1;
        footer=new Grid{Margin=new Thickness(0,20,0,0)};footer.ColumnDefinitions.Add(new ColumnDefinition());footer.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});Grid.SetRow(footer,3);canvas.Children.Add(footer);
        status.Text="Ready.";status.Foreground=muted;status.TextWrapping=TextWrapping.Wrap;status.Margin=new Thickness(0,0,16,0);status.VerticalAlignment=VerticalAlignment.Center;footer.Children.Add(status);
        var actions=new StackPanel{Orientation=Orientation.Horizontal};Grid.SetColumn(actions,1);footer.Children.Add(actions);
        launchLostLegacy=Button("Start The Lost Legacy",async delegate{await Run("tll");});
        actions.Children.Add(launchLostLegacy);
        launch=Button("Start Uncharted 4",async delegate{await Run("u4");});
        launch.Background=accent;launch.Foreground=bg;launch.FontWeight=FontWeights.SemiBold;actions.Children.Add(launch);
        Select(0);
        var mode=(ComboBox)options.First(o=>o.Key=="game_mode").Control;
        mode.SelectionChanged+=delegate{UpdateGameMode();};UpdateGameMode();
        foreach(var option in options)WatchOption(option);
        gamePath.TextChanged+=delegate{SaveChange("game_directory",()=>WindowsGamePath(gamePath.Text.Trim()));};
        gamePath.LostFocus+=delegate{gamePath.Text=WindowsGamePath(gamePath.Text.Trim());};
        runtimePath.TextChanged+=delegate{SaveChange("runtime_json",()=>runtimePath.Text.Trim());};
        Loaded+=delegate{RefreshFrameGeneration();};
        runtimePath.TextChanged+=delegate{if(IsLoaded)RefreshFrameGeneration();};
    }
    async Task ShowDesktopCracktro(){
        string pid;
        using(var launcher=Process.GetCurrentProcess())pid=launcher.Id.ToString(CultureInfo.InvariantCulture);
        var args=new[]{"--desktop-cracktro",package.FilePath("assets/cracktro2"),pid};
        var info=LauncherProcesses.Info(package.FilePath("bin/thief-xr-size.exe"),args,package.Root,null,false);
        info.CreateNoWindow=true;
        info.RedirectStandardError=true;
        using(var process=Process.Start(info)){
            var error=process.StandardError.ReadToEndAsync();
            await Task.Run(()=>process.WaitForExit());
            var detail=(await error).Trim();
            if(process.ExitCode!=0)throw new InvalidOperationException("Could not play the desktop Cracktro. "+detail);
        }
    }
    void RefreshCracktroOption(){
        cracktroRow.Visibility=package.CracktroSeen?Visibility.Visible:Visibility.Collapsed;
    }
    int adapterQuery;
    async void RefreshFrameGeneration(){
        int version=++adapterQuery;
        var box=(CheckBox)options.First(o=>o.Key=="frame_generation").Control;
        box.IsEnabled=false;box.IsChecked=false;box.Content="Detecting GPU…";
        var row=(FrameworkElement)box.Parent;row.Opacity=.55;
        string runtime=runtimePath.Text.Trim();
        await Task.Delay(250);
        if(version!=adapterQuery)return;
        int vendor=0;
        try{vendor=await Task.Run(()=>LauncherEngine.AdapterVendor(package,runtime));}catch(Exception error){System.Diagnostics.Trace.WriteLine(error.Message);}
        if(version!=adapterQuery)return;
        bool available=vendor==0x10de;row.Opacity=available?1:.55;
        box.Content=available?"Enabled":vendor==0x1002?"Unavailable on AMD":"Requires NVIDIA GPU";
        box.IsChecked=available&&Convert.ToBoolean(Value("frame_generation"));
        box.IsEnabled=available;
    }
    void UpdateGameMode(){
        var choice=((ComboBox)options.First(o=>o.Key=="game_mode").Control).SelectedItem as Choice;
        bool cinema=choice!=null&&choice.Key=="cinema_game";
        ((FrameworkElement)options.First(o=>o.Key=="cinema_room").Control.Parent).Visibility=cinema?Visibility.Visible:Visibility.Collapsed;
        foreach(int index in new[]{1,2}){tabs[index].Visibility=cinema?Visibility.Collapsed:Visibility.Visible;pages[index].IsEnabled=!cinema;}
        foreach(var option in options.Where(o=>new[]{"stereoscopic_cinema","temporal_aa","direct_eye_rendering","forced_cover","forced_cover_camera","menu_pointer","block_mouse","roomscale","body_visibility"}.Contains(o.Key)))option.Control.IsEnabled=!cinema;
        launchLostLegacy.ToolTip=launch.ToolTip=cinema?"Start in 3D Cinema Game mode":"Start in Full VR mode";
    }
    TextBlock Text(string text,double size,Brush color){return new TextBlock{Text=text,FontSize=size,Foreground=color,TextWrapping=TextWrapping.Wrap};}
    Button Button(string caption,RoutedEventHandler action){var b=new Button{Content=caption,Padding=new Thickness(13,9,13,9),Margin=new Thickness(4,0,0,0),Background=panel,Foreground=Brushes.White,BorderBrush=Brush("#43505A"),Cursor=System.Windows.Input.Cursors.Hand};b.Click+=action;return b;}
    StackPanel Page(string name,StackPanel nav,Grid host,StackPanel helpGroups=null,bool followTabVisibility=false){
        int index=pages.Count;var b=Button(name,delegate{Select(index);});b.HorizontalContentAlignment=HorizontalAlignment.Left;b.Margin=new Thickness(0,0,0,7);b.BorderThickness=new Thickness(0);tabs.Add(b);nav.Children.Add(b);
        var contents=new StackPanel{Margin=new Thickness(24,20,24,24)};var scroll=new ScrollViewer{Content=contents,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled};pages.Add(scroll);host.Children.Add(scroll);
        if(helpGroups!=null){
            var table=new Grid{Margin=new Thickness(22,8,8,2)};
            table.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});
            table.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(2,GridUnitType.Star)});
            var section=new Expander{Header=Text(name,16,Brushes.White),Content=table,Padding=new Thickness(3),Margin=new Thickness(0,0,0,4),Foreground=Brushes.White};
            if(followTabVisibility)section.SetBinding(VisibilityProperty,new System.Windows.Data.Binding("Visibility"){Source=b});
            helpGroups.Children.Add(section);helpTables.Add(contents,table);
        }
        return contents;
    }
    void Select(int i){if(footer!=null)footer.Visibility=i==helpIndex?Visibility.Collapsed:Visibility.Visible;for(int j=0;j<pages.Count;++j){pages[j].Visibility=i==j?Visibility.Visible:Visibility.Collapsed;tabs[j].Background=i==j?accent:bg;tabs[j].Foreground=i==j?bg:muted;}}
    void Heading(StackPanel page,string label){var t=Text(label,21,Brushes.White);t.Margin=new Thickness(0,0,0,14);page.Children.Add(t);}
    void HelpRow(StackPanel page,string label,string description){
        var table=helpTables[page];
        int row=table.RowDefinitions.Count;table.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        var name=Text(label,14,Brushes.White);name.Margin=new Thickness(0,0,14,9);
        var detail=Text(description,14,muted);detail.Margin=new Thickness(0,0,0,9);
        Grid.SetRow(name,row);Grid.SetRow(detail,row);Grid.SetColumn(detail,1);
        table.Children.Add(name);table.Children.Add(detail);
    }
    void Row(StackPanel page,Option option,string description){
        HelpRow(page,option.Label,description);
        var g=new Grid{Margin=new Thickness(0,0,0,12),MinHeight=32};
        g.ColumnDefinitions.Add(new ColumnDefinition());g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(145)});
        var label=Text(option.Label,14,Brushes.White);label.Margin=new Thickness(0,0,16,0);label.VerticalAlignment=VerticalAlignment.Center;
        g.Children.Add(label);option.Control.VerticalAlignment=VerticalAlignment.Center;
        Grid.SetColumn(option.Control,1);g.Children.Add(option.Control);options.Add(option);page.Children.Add(g);
    }
    void Bool(StackPanel page,string key,string label,string description){var o=new Option(key,label,Value(key));o.Control=new CheckBox{IsChecked=Convert.ToBoolean(o.Default),Content="Enabled",Foreground=Brushes.White,Margin=new Thickness(8,4,0,0)};Row(page,o,description);}
    void Number(StackPanel page,string key,string label,double low,double high,string description){var o=new Option(key,label,Value(key),low,high);o.Control=new TextBox{Text=Convert.ToDouble(o.Default).ToString("0.###",CultureInfo.GetCultureInfo("en-US")),Padding=new Thickness(7),Background=Brush("#EDF0F2"),Foreground=bg};Row(page,o,description);}
    void ChoiceField(StackPanel page,string key,string label,Choice[] choices,string description){var o=new Option(key,label,Value(key));var c=new ComboBox{ItemsSource=choices,Padding=new Thickness(5),Foreground=Brushes.Black};c.SelectedItem=choices.FirstOrDefault(x=>x.Key==Convert.ToString(o.Default,CultureInfo.InvariantCulture));o.Control=c;Row(page,o,description);}
    TextBox PathField(StackPanel page,string caption,string value,bool runtime,string description=null){
        if(description!=null)HelpRow(page,caption,description);
        page.Children.Add(Text(caption,14,Brushes.White));var g=new Grid{Margin=new Thickness(0,7,0,17)};g.ColumnDefinitions.Add(new ColumnDefinition());g.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});var field=new TextBox{Text=value,Padding=new Thickness(7),Background=Brush("#EDF0F2"),Foreground=bg,VerticalContentAlignment=VerticalAlignment.Center};g.Children.Add(field);
        var browse=Button("...",delegate{var dialog=new Microsoft.Win32.OpenFileDialog{Filter=runtime?"OpenXR manifest (*.json)|*.json":"Legacy of Thieves Collection (u4.exe, tll.exe)|u4.exe;tll.exe",CheckFileExists=true};if(dialog.ShowDialog(this)==true)field.Text=runtime?dialog.FileName:Path.GetDirectoryName(dialog.FileName);});Grid.SetColumn(browse,1);g.Children.Add(browse);page.Children.Add(g);return field;
    }
    object ReadOption(Option option){
        var box=option.Control as CheckBox;
        if(box!=null)return box.IsChecked==true;
        var combo=option.Control as ComboBox;
        if(combo!=null){
            var choice=combo.SelectedItem as Choice;
            if(choice==null)throw new InvalidDataException(option.Label+": Select an option.");
            return option.Key.EndsWith("_button")?(object)Int32.Parse(choice.Key,CultureInfo.InvariantCulture):choice.Key;
        }
        string text=((TextBox)option.Control).Text.Trim();
        double value;
        if(!Double.TryParse(text,NumberStyles.Float,CultureInfo.InvariantCulture,out value)&&
           !Double.TryParse(text,NumberStyles.Float,CultureInfo.CurrentCulture,out value))
            throw new InvalidDataException(option.Label+": Invalid number.");
        if(Double.IsNaN(value)||value<option.Min||value>option.Max)
            throw new InvalidDataException(option.Label+": Range "+option.Min+" to "+option.Max+".");
        return value;
    }
    void WatchOption(Option option){
        Action changed=delegate{
            if(option.Key=="frame_generation"&&!option.Control.IsEnabled)return;
            SaveChange(option.Key,()=>ReadOption(option));
        };
        var box=option.Control as CheckBox;
        if(box!=null){box.Checked+=delegate{changed();};box.Unchecked+=delegate{changed();};}
        else if(option.Control is ComboBox)((ComboBox)option.Control).SelectionChanged+=delegate{changed();};
        else ((TextBox)option.Control).TextChanged+=delegate{changed();};
    }
    void SaveChange(string key,Func<object> read){
        bool cheat=LaunchSettings.CheatKeys.Contains(key);
        try{
            object value=read();
            var next=new Dictionary<string,object>(settings);
            next[key]=value;
            WriteSettings(next,cheat);
            settings[key]=value;
            if(!busy)status.Text=cheat?"Cheats saved.":"Shared profile saved.";
        }catch(Exception error){status.Text=cheat?"Could not apply cheats: "+error.Message:error.Message;}
    }
    static void ApplyFixedSettings(Dictionary<string,object> values){
        foreach(var key in new[]{"skip_logos","desktop_mirror","first_person","direct_walking","controller_tracking","controller_aim","arm_ik","physical_melee"})values[key]=true;
        values["direct_walk_speed"]=4;
    }
    void WriteSettings(Dictionary<string,object> values,bool writeCheats=true){
        Directory.CreateDirectory(Path.GetDirectoryName(settingsPath));
        string temp=settingsPath+"."+Guid.NewGuid().ToString("N")+".tmp";
        try{File.WriteAllText(temp,json.Serialize(values),new UTF8Encoding(false));if(File.Exists(settingsPath))File.Replace(temp,settingsPath,settingsPath+".bak");else File.Move(temp,settingsPath);}
        finally{if(File.Exists(temp))File.Delete(temp);}
        if(writeCheats)LaunchSettings.WriteCheats(settingsPath,values);
    }
    static string WindowsGamePath(string path){
        return path.Replace(Path.AltDirectorySeparatorChar,Path.DirectorySeparatorChar);
    }
    static bool CollectionFolder(string folder){return !String.IsNullOrWhiteSpace(folder)&&(File.Exists(Path.Combine(folder,"u4.exe"))||File.Exists(Path.Combine(folder,"tll.exe")));}
    static string FindGame(string configured){
        if(CollectionFolder(configured))return configured;
        var roots=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach(var key in new[]{@"HKEY_CURRENT_USER\Software\Valve\Steam",@"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\Valve\Steam",@"HKEY_LOCAL_MACHINE\SOFTWARE\Valve\Steam"}){
            try{var value=Microsoft.Win32.Registry.GetValue(key,key.StartsWith("HKEY_CURRENT_USER")?"SteamPath":"InstallPath",null) as string;if(!String.IsNullOrWhiteSpace(value))roots.Add(value);}catch(System.Security.SecurityException){}
        }
        roots.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),"Steam"));
        var libraries=new HashSet<string>(roots,StringComparer.OrdinalIgnoreCase);
        foreach(var path in roots){
            try{var file=Path.Combine(path,"steamapps","libraryfolders.vdf");if(File.Exists(file))foreach(System.Text.RegularExpressions.Match m in System.Text.RegularExpressions.Regex.Matches(File.ReadAllText(file),"\"path\"\\s+\"([^\"]+)\""))libraries.Add(m.Groups[1].Value.Replace("\\\\","\\"));}catch(IOException){}catch(UnauthorizedAccessException){}
        }
        foreach(var library in libraries){
            try{
                var manifest=Path.Combine(library,"steamapps","appmanifest_1659420.acf");
                if(File.Exists(manifest)){
                    var m=System.Text.RegularExpressions.Regex.Match(File.ReadAllText(manifest),"\"installdir\"\\s+\"([^\"]+)\"");
                    if(m.Success){var folder=Path.Combine(library,"steamapps","common",m.Groups[1].Value);if(CollectionFolder(folder))return folder;}
                }
                var standard=Path.Combine(library,"steamapps","common","Uncharted Legacy of Thieves Collection");if(CollectionFolder(standard))return standard;
            }catch(IOException){}catch(UnauthorizedAccessException){}
        }
        var epic=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),"Epic","EpicGamesLauncher","Data","Manifests");
        try{if(Directory.Exists(epic))foreach(var file in Directory.GetFiles(epic,"*.item")){
            try{var item=new JavaScriptSerializer().Deserialize<Dictionary<string,object>>(File.ReadAllText(file));object location;if(item!=null&&item.TryGetValue("InstallLocation",out location)){var folder=Convert.ToString(location);if(CollectionFolder(folder))return folder;}}catch(ArgumentException){}catch(IOException){}catch(UnauthorizedAccessException){}
        }}catch(IOException){}catch(UnauthorizedAccessException){}
        return "";
    }
    async Task Run(string title){
        if(busy)return;
        try{
            // Validate the current editor contents and retry any failed autosave before starting.
            var next=new Dictionary<string,object>(settings);
            foreach(var option in options){
                if(option.Key=="frame_generation"&&!option.Control.IsEnabled)continue;
                next[option.Key]=ReadOption(option);
            }
            next["game_directory"]=WindowsGamePath(gamePath.Text.Trim());
            next["runtime_json"]=runtimePath.Text.Trim();
            WriteSettings(next);
            foreach(var pair in next)settings[pair.Key]=pair.Value;
        }catch(Exception error){status.Text=error.Message;return;}
        if(LauncherProcesses.GameRunning()){status.Text="Uncharted is running. This session will not be closed. Try again after exiting the game.";return;}
        await RunHelper("--run",title);
    }
    async Task RunHelper(string mode,string title="u4"){
        if(busy)return;
        busy=true;launch.IsEnabled=launchLostLegacy.IsEnabled=false;
        string report=null;
        try{
            Directory.CreateDirectory(package.Work);
            report=Path.Combine(package.Work,"operation-"+Guid.NewGuid().ToString("N")+".json");
            string exe=System.Reflection.Assembly.GetExecutingAssembly().Location;
            var info=LauncherProcesses.Info(exe,new[]{mode,"--title",title,"--settings",settingsPath,"--data-root",package.DataRoot,"--report",report},Path.GetDirectoryName(exe),null,true);
            using(var process=Process.Start(info)){
                status.Text=mode=="--recover"?"Checking interrupted session ...":package.CracktroSeen&&Convert.ToBoolean(Value("disable_cracktro"))?"Starting the game.":"Starting the headset intro. Press any button during the intro to launch the game.";
                var finished=Task.Run(()=>process.WaitForExit());
                while(mode=="--run"&&cracktroRow.Visibility==Visibility.Collapsed&&!finished.IsCompleted){
                    await Task.WhenAny(finished,Task.Delay(500));
                    RefreshCracktroOption();
                }
                await finished;
                string message=File.Exists(report)?Convert.ToString(LauncherFiles.ReadJson(report)["message"]):"Background launcher ended without a result. Enable Logging under Rendering for diagnostics.";
                status.Text=(process.ExitCode==0?"":"Launch aborted: ")+message;
            }
        }catch(Exception e){status.Text=e.Message;}
        finally{try{if(report!=null&&File.Exists(report))File.Delete(report);}catch(IOException){}busy=false;launch.IsEnabled=launchLostLegacy.IsEnabled=true;}
    }
    static void Open(string path){try{Process.Start(new ProcessStartInfo(path){UseShellExecute=true});}catch(Exception e){MessageBox.Show(e.Message,"KHARVOX THIEF");}}
    public void Preview(string path,int page=0){
        Select(page);
        // Render our own unshown WPF tree. No desktop interaction or game APIs.
        Content=null;var surface=new Border{Width=980,Height=720,Background=bg,Child=canvas};
        surface.Measure(new Size(980,720));surface.Arrange(new Rect(0,0,980,720));surface.UpdateLayout();
        var bitmap=new RenderTargetBitmap(980,720,96,96,PixelFormats.Pbgra32);bitmap.Render(surface);var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));using(var file=File.Create(path))encoder.Save(file);
    }
}
static class Program {
    static void WriteStartupError(string dataRoot,Exception error){
        try{
            string directory=dataRoot??Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"KHARVOX THIEF");
            Directory.CreateDirectory(directory);
            File.WriteAllText(Path.Combine(directory,"launcher-startup-error.txt"),DateTime.UtcNow.ToString("o")+"\n"+error);
        }catch{}
    }
    [STAThread] static int Main(string[] args){
        if(LauncherPlatform.IsWineOnLinux()){
            LauncherPlatform.ShowLinuxNotice();
            return 1;
        }
        return Run(args);
    }
    static int Run(string[] args){
        string report=null,dataRoot=null,settingsArgument=null;bool logging=false;LauncherPackage package=null;
        try{
            var options=new Dictionary<string,string>();string mode="",preview=null;int page=0;
            for(int i=0;i<args.Length;++i){
                string a=args[i];
                if(new[]{"--data-root","--settings","--report","--preview","--page","--title"}.Contains(a)){
                    if(i+1>=args.Length||options.ContainsKey(a))throw new ArgumentException("Missing or duplicate launcher argument: "+a);options[a]=args[++i];
                }else if(a=="--capture-shot-pair"&&!options.ContainsKey(a))options.Add(a,"1");
                else if(new[]{"--run","--verify","--verify-package","--recover"}.Contains(a)&&mode.Length==0)mode=a;
                else throw new ArgumentException("Unknown launcher argument: "+a);
            }
            options.TryGetValue("--report",out report);options.TryGetValue("--data-root",out dataRoot);options.TryGetValue("--preview",out preview);
            options.TryGetValue("--settings",out settingsArgument);
            if(options.ContainsKey("--capture-shot-pair")&&(mode!="--run"||!options.ContainsKey("--title")||options["--title"]!="tll"))
                throw new ArgumentException("--capture-shot-pair requires --run --title tll.");
            if(options.ContainsKey("--page"))page=Int32.Parse(options["--page"]);
            package=LauncherPackage.Embedded(dataRoot);logging=preview==null&&package.LoggingRequested(settingsArgument);package.Ensure();
            if(mode.Length>0){
                string settingsFile=options.ContainsKey("--settings")?Path.GetFullPath(options["--settings"]):File.Exists(package.SettingsPath)?package.SettingsPath:package.FilePath("profiles/"+package.Manifest.release+".json");
                var engine=new LauncherEngine(package);string message;
                string title=options.ContainsKey("--title")?options["--title"]:"u4";
                if(mode=="--run")message=engine.Run(settingsFile,title,options.ContainsKey("--capture-shot-pair"));
                else if(mode=="--recover")message=engine.Recover();
                else if(mode=="--verify"){engine.Validate(settingsFile,title);message="Package, profile and game version verified. No game launch or OpenXR query performed.";}
                else{package.Verify();message="Embedded package and cache verified. No game launch or OpenXR query performed.";}
                if(report!=null)LauncherFiles.WriteJson(Path.GetFullPath(report),new{success=true,message=message,release=package.Manifest.release,cache=package.Root,files=package.Manifest.files.Length});return 0;
            }
            AppDomain.CurrentDomain.UnhandledException+=delegate(object sender,UnhandledExceptionEventArgs evt){
                var error=evt.ExceptionObject as Exception;
                if(error!=null)WriteStartupError(dataRoot,error);
            };
            var app=new Application{ShutdownMode=ShutdownMode.OnMainWindowClose};var window=new Launcher(package,preview!=null);
            if(preview!=null){window.Preview(Path.GetFullPath(preview),page);return 0;}
            app.Run(window);return 0;
        }catch(Exception e){
            if(args.Length==0)WriteStartupError(dataRoot,e);
            if(logging&&package!=null)try{Directory.CreateDirectory(package.Logs);File.WriteAllText(Path.Combine(package.Logs,"launcher-error.txt"),e.ToString());}catch{}
            if(report!=null)try{LauncherFiles.WriteJson(Path.GetFullPath(report),new{success=false,message=e.Message});}catch{}
            if(args.Length==0)MessageBox.Show(e.Message,"KHARVOX THIEF - Launch error");return 1;
        }
    }
}
}

