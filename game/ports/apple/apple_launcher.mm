#ifdef PAL4_IOS
#import <UIKit/UIKit.h>
#include <unistd.h>
using Button = UIButton;
using Label = UILabel;
using View = UIView;
using Color = UIColor;

using Font = UIFont;
#else
#import <AppKit/AppKit.h>
using Button = NSButton;
using Label = NSTextField;
using View = NSView;
using Color = NSColor;

using Font = NSFont;
#endif
#import <GameController/GameController.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "apple_player.h"
#include "apple_update.h"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace pal4::sdl_game;
using namespace pal4::launcher;

namespace {
NSUserDefaults *Prefs() { return NSUserDefaults.standardUserDefaults; }
NSString *Version() {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    return [NSString stringWithFormat:@"%@-%@",info[@"CFBundleShortVersionString"],info[@"CFBundleVersion"]];
}
int SampleMask() { return [Prefs() objectForKey:@"MSAAMask"] ? int([Prefs() integerForKey:@"MSAAMask"]) : 6; }
void LoadSettings() {
    appleSettings.active=true;
    appleSettings.version=Version().UTF8String;
    appleSettings.advance=[Prefs() boolForKey:@"AutoAdvance"];
    appleSettings.speed=[Prefs() boolForKey:@"AutoSpeed"];
    appleSettings.fps=[Prefs() boolForKey:@"ShowFPS"];
    appleSettings.debug=[Prefs() boolForKey:@"DebugMenu"];
    appleSettings.graph=[Prefs() boolForKey:@"ShowFPSGraph"];
    appleSettings.position=[Prefs() floatForKey:@"TabPosition"];
    if ([Prefs() objectForKey:@"TabHeight"]) appleSettings.height=[Prefs() floatForKey:@"TabHeight"];
    NSInteger samples=[Prefs() integerForKey:@"MSAA"];
    appleSettings.samples=samples==4 && (SampleMask()&4) ? 4 :
        (samples==4 || samples==2) && (SampleMask()&2) ? 2 : 0;
}
Color *Tint(int hex) {
    return [Color colorWithRed:(hex>>16)/255. green:((hex>>8)&255)/255. blue:(hex&255)/255. alpha:1];
}
Label *Text(NSString *text, CGFloat size, int hex, int lines=1) {
#ifdef PAL4_IOS
    Label *label=[UILabel new];
    label.numberOfLines=lines;
#else
    Label *label=[NSTextField wrappingLabelWithString:text];
    label.maximumNumberOfLines=lines;
#endif
    label.font=[Font systemFontOfSize:size weight:size>=24 ? 0.3 : 0.0];
    label.textColor=Tint(hex);
    return label;
}
void SetText(Label *label, NSString *value) {
#ifdef PAL4_IOS
    label.text=value;
#else
    label.stringValue=value;
#endif
}
void Paint(View *view, int color, CGFloat radius) {
#ifndef PAL4_IOS
    view.wantsLayer=YES;
#endif
    view.layer.backgroundColor=Tint(color).CGColor;
    view.layer.cornerRadius=radius;
}
constexpr int Background=0x101521, Panel=0x1e293b, Border=0x33435b, Selected=0x213b45;
constexpr int Ink=0xf0f5fb, Muted=0xadbace, Accent=0x66e4cb;
void Box(View *view,int fill,int edge,int stroke=1) {
    Paint(view,fill,12);
    view.layer.borderWidth=stroke;
    view.layer.borderColor=Tint(edge).CGColor;
}
void StyleButton(Button *button, NSString *title, NSString *subtitle, bool focused) {
    int ink=!button.enabled?Muted:focused?Accent:Ink;
    Box(button,!button.enabled?0x172131:focused?Selected:Panel,focused?Accent:Border,focused?2:1);
    auto line=[&](NSString *value,CGFloat size){
        return [[NSAttributedString alloc] initWithString:value attributes:@{
            NSForegroundColorAttributeName:Tint(ink),NSFontAttributeName:[Font systemFontOfSize:size]}];
    };
    NSMutableAttributedString *text=[line(title,17) mutableCopy];
    if(subtitle.length)[text appendAttributedString:line([@"\n" stringByAppendingString:subtitle],13)];
#ifdef PAL4_IOS
    [button setAttributedTitle:text forState:UIControlStateNormal];
    button.accessibilityLabel=title;
#else
    button.attributedTitle=text;
    button.needsDisplay=YES;
    [button setAccessibilityLabel:title];
#endif
}
enum Page { Home, Settings, Data, Saves, Guide, Reports, Update };
#ifdef PAL4_IOS
// Read the installed bundle. A signing tool may change these keys or the name.
bool DocumentsShared() {
    NSDictionary *info=NSBundle.mainBundle.infoDictionary;
    return [info[@"UIFileSharingEnabled"] boolValue] && [info[@"LSSupportsOpeningDocumentsInPlace"] boolValue];
}
NSString *SharedFolderName() {
    NSBundle *bundle=NSBundle.mainBundle;
    return [bundle objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?:
           [bundle objectForInfoDictionaryKey:@"CFBundleName"] ?: @"OpenPAL4";
}
bool IsTemporaryCopy(NSURL *url) {
    NSFileManager *manager=NSFileManager.defaultManager;
    NSURLRelationship relation;
    return url.isFileURL && [manager getRelationship:&relation ofDirectoryAtURL:manager.temporaryDirectory
                                       toItemAtURL:url error:nil] && relation==NSURLRelationshipContains;
}
#endif
}
#ifndef PAL4_IOS
@interface PAL4Content : NSView
@end
@implementation PAL4Content
- (BOOL)isFlipped { return YES; }
@end
@interface PAL4Button : NSButton
@end
@implementation PAL4Button
- (void)drawRect:(NSRect)dirty {
    auto title=self.attributedTitle;
    [title drawAtPoint:NSMakePoint(14,(NSHeight(self.bounds)-title.size.height)/2)];
}
@end
#else
using PAL4Content = UIView;
#endif
namespace pal4::sdl_game {
void ApplePlayerHost::ReportSceneSampleMask(unsigned mask) {
    if (appleSettings.active) [Prefs() setInteger:mask&6 forKey:@"MSAAMask"];
}
void SavePanelSettings() {
    [Prefs() setBool:appleSettings.advance forKey:@"AutoAdvance"];
    [Prefs() setBool:appleSettings.speed forKey:@"AutoSpeed"];
    [Prefs() setFloat:appleSettings.position forKey:@"TabPosition"];
    [Prefs() setBool:appleSettings.fps forKey:@"ShowFPS"];
    [Prefs() setBool:appleSettings.graph forKey:@"ShowFPSGraph"];
    [Prefs() setFloat:appleSettings.height forKey:@"TabHeight"];
}
}

#ifdef PAL4_IOS
@interface PAL4Launcher : UIViewController <UIDocumentPickerDelegate>
#else
@interface PAL4Launcher : NSViewController <NSWindowDelegate>
#endif
{
    DataLocations _locations;
    Label *_heading, *_engine, *_version, *_message, *_title, *_hint, *_msaa;
    View *_status, *_progress, *_shade, *_dialog;
    NSMutableArray<Button *> *_buttons, *_choices;
    Button *_updateIcon;
    NSInteger _selection;
    Page _page;
    BOOL _busy, _ready, _overwrite, _saves, _withSaves, _picking, _checking, _crash;
    BOOL _fps, _graph, _debug;
    int _samples, _lastButtons, _percent;
    NSTimer *_timer;
    NSURLSessionTask *_task;
    NSDictionary *_asset;
    NSString *_release, *_notes;
    NSURL *_report;
}
@property(nonatomic) BOOL started;
- (instancetype)initWithLocations:(const DataLocations&)locations;
- (void)importPackage:(NSURL *)url;
@end

@implementation PAL4Launcher
- (instancetype)initWithLocations:(const DataLocations&)locations {
    if ((self=[super initWithNibName:nil bundle:nil])) {
        _locations=locations;
        _ready=DataReady(locations);
        _report=[NSURL fileURLWithPath:@((_locations.saveDirectory.parent_path()/"reports/last-interruption.json").c_str())];
        _crash=[NSFileManager.defaultManager fileExistsAtPath:_report.path];
    }
    return self;
}
- (Label *)label:(NSString *)title size:(CGFloat)size color:(int)color lines:(int)lines in:(View *)parent {
    Label *label=Text(title,size,color,lines);
    SetText(label,title);
    [parent addSubview:label];
    return label;
}
- (Button *)button:(int)tag in:(View *)parent {
#ifdef PAL4_IOS
    Button *b=[UIButton buttonWithType:UIButtonTypeCustom];
    b.titleLabel.numberOfLines=2;
    b.contentHorizontalAlignment=UIControlContentHorizontalAlignmentLeft;
    b.titleLabel.adjustsFontSizeToFitWidth=YES;
    b.configuration=UIButtonConfiguration.plainButtonConfiguration;
    UIButtonConfiguration *config=b.configuration;
    config.contentInsets=NSDirectionalEdgeInsetsMake(2,14,2,4);
    b.configuration=config;
    [b addTarget:self action:@selector(tapped:) forControlEvents:UIControlEventTouchUpInside];
#else
    Button *b=[[PAL4Button alloc] initWithFrame:NSZeroRect];
    b.bordered=NO;b.target=self;b.action=@selector(tapped:);
    b.focusRingType=NSFocusRingTypeNone;
#endif
    b.tag=tag;[parent addSubview:b];return b;
}
- (void)loadView {
    self.view=[[PAL4Content alloc] initWithFrame:CGRectMake(0,0,800,442)];
    Paint(self.view,Background,0);
    _heading=[self label:@"仙剑奇侠传四" size:28 color:Ink lines:1 in:self.view];
    _engine=[self label:@"VULKAN" size:12 color:Accent lines:1 in:self.view];
    _version=[self label:[@"版本 " stringByAppendingString:NSBundle.mainBundle.infoDictionary[@"CFBundleShortVersionString"]]
        size:14 color:Muted lines:1 in:self.view];
#ifdef PAL4_IOS
    _version.textAlignment=NSTextAlignmentRight;
#else
    _version.alignment=NSTextAlignmentRight;
#endif
    _buttons=[NSMutableArray array];
    for(int i=0;i<6;++i)[_buttons addObject:[self button:i in:self.view]];
    _updateIcon=[self button:6 in:self.view];
    View *dot=[[View alloc] initWithFrame:CGRectMake(29,6,6,6)];
#ifdef PAL4_IOS
    dot.userInteractionEnabled=NO;
#endif
    [_updateIcon addSubview:dot];Paint(dot,0xffca68,3);
    _status=[PAL4Content new];[self.view addSubview:_status];Box(_status,Panel,Border);
    _message=[self label:@"" size:14 color:Ink lines:2 in:_status];
    _progress=[View new];[_status addSubview:_progress];Paint(_progress,Accent,2);
    _shade=[PAL4Content new];[self.view addSubview:_shade];Paint(_shade,0,0);
    _shade.layer.backgroundColor=[Tint(0) colorWithAlphaComponent:.62].CGColor;
    _dialog=[PAL4Content new];[_shade addSubview:_dialog];Box(_dialog,Panel,Border);
    _title=[self label:@"" size:20 color:Ink lines:1 in:_dialog];
    _hint=[self label:@"" size:14 color:Muted lines:5 in:_dialog];
    _msaa=[self label:@"场景抗锯齿（MSAA）" size:16 color:Ink lines:1 in:_dialog];
    _choices=[NSMutableArray array];
    for(int i=0;i<8;++i)[_choices addObject:[self button:i in:_dialog]];
    [self home];
    __weak PAL4Launcher *weak=self;
    _timer=[NSTimer timerWithTimeInterval:.04 repeats:YES block:^(NSTimer *timer){[weak pollPad];}];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}
#ifdef PAL4_IOS
- (void)viewDidLayoutSubviews { [super viewDidLayoutSubviews];[self layoutMenu]; }
#else
- (void)viewDidLayout { [super viewDidLayout];[self layoutMenu]; }
#endif
- (void)layoutMenu {
    CGRect bounds=self.view.bounds;
#ifdef PAL4_IOS
    bounds=UIEdgeInsetsInsetRect(bounds,self.view.safeAreaInsets);
#endif
    CGFloat x=bounds.origin.x+26,y=bounds.origin.y+18,w=bounds.size.width-52,h=bounds.size.height;
    CGFloat half=(w-10)/2;
    CGFloat row=std::clamp((h-148-(_crash?48:0))/3,CGFloat(43),CGFloat(60));
    if(_crash && h<335)y-=12;
    _heading.frame=CGRectMake(x,y,w-175,34);
    _engine.frame=CGRectMake(x,y+34,90,16);
    _version.frame=CGRectMake(x+w-180,y+12,_asset?130:180,24);
    _updateIcon.frame=CGRectMake(x+w-42,y+4,42,42);
    y+=64;
    for(int i=0;i<4;++i)_buttons[i].frame=CGRectMake(x+(i%2)*(half+10),y+(i/2)*(row+8),half,row);
    y+=2*(row+8);
    _buttons[4].frame=CGRectMake(x,y,w,row);
    y+=row+12;
    CGFloat statusHeight=std::clamp(CGRectGetMaxY(bounds)-y-(_crash?54:10),CGFloat(32),CGFloat(54));
    _status.frame=CGRectMake(x,y,w,statusHeight);
#ifdef PAL4_IOS
    _message.frame=CGRectMake(14,(_busy?3:6),w-28,statusHeight-10);
#else
    _message.frame=CGRectMake(14,(_busy?4:8),w-28,statusHeight-8);
#endif
    _progress.frame=CGRectMake(14,statusHeight-6,(w-28)*_percent/100.,3);
    _buttons[5].frame=CGRectMake(x,std::min(y+statusHeight+8,CGRectGetMaxY(bounds)-40),w,38);
    _shade.frame=self.view.bounds;
    CGFloat dw=std::min(w,CGFloat(540)),dh=std::min(h-8,CGFloat(_page==Settings?358:245));
    _dialog.frame=CGRectMake(CGRectGetMidX(bounds)-dw/2,CGRectGetMidY(bounds)-dh/2,dw,dh);
    _title.frame=CGRectMake(20,10,dw-40,26);
    CGFloat dy=42;
    if(_page==Settings){
        CGFloat step=(dh-164)/4;
        for(int i=0;i<3;++i)_choices[i].frame=CGRectMake(12,dy+i*step,dw-24,step-1);
        dy+=3*step;
        _msaa.frame=CGRectMake(22,dy,dw-40,23);dy+=25;
        for(int i=0;i<3;++i)_choices[3+i].frame=CGRectMake(12+i*(dw-24)/3,dy,(dw-24)/3-3,step);
        dy+=step+3;
        _hint.frame=CGRectMake(22,dy,dw-44,dh-dy-53);
    }else{
        _hint.frame=CGRectMake(20,dy,dw-40,_page==Data || _page==Saves?82:dh-dy-60);
        _choices[0].frame=CGRectMake(10,dh-107,dw-20,44);
    }
    _choices[6].frame=CGRectMake(dw-254,dh-51,100,41);
    _choices[7].frame=CGRectMake(dw-148,dh-51,136,41);
}
- (void)refresh {
    auto titles=@[@"启动游戏",@"检查更新",@"设置",@"导入游戏数据",@"单独导入存档",@"导出崩溃报告"];
    auto subtitles=@[@"进入游戏主菜单",@"检查并安装新版程序",@"帧率、抗锯齿与调试",
        @"从本机选择 .pal4data",@"从本机选择 .pal4save，不改动游戏数据",@""];
    for(Button *b in _buttons){
        b.hidden=b.tag==5 && !_crash;
        b.enabled=!_busy && _page==Home && !(b.tag==1 && _checking);
        StyleButton(b,titles[b.tag],subtitles[b.tag],_selection==b.tag && _page==Home);
    }
    _updateIcon.hidden=!_asset;
    _updateIcon.enabled=!_busy && !_checking && _page==Home;
    StyleButton(_updateIcon,@"↓",@"",_selection==6);
    _progress.hidden=!_busy;
    _shade.hidden=_page==Home;
    _msaa.hidden=_page!=Settings;
    for(Button *b in _choices)b.hidden=YES;
    if(_page!=Home){
        auto show=[&](int i,NSString *name,bool enabled=true){
            Button *b=self->_choices[i];b.hidden=NO;b.enabled=enabled;
            StyleButton(b,name,nil,i==self->_selection);
        };
        auto check=[](bool on,NSString *name){return [(on?@"☑  ":@"☐  ") stringByAppendingString:name];};
        if(_page==Settings){
            show(0,check(_fps,@"显示帧率（FPS）"));
            show(1,check(_graph,@"显示帧率曲线"));
            show(2,check(_debug,@"在悬浮箭头中启用调试功能"));
            for(int n=0;n<3;++n){
                int value=n*2;
                show(3+n,[(_samples==value?@"◉  ":@"○  ") stringByAppendingString:@[@"关闭",@"2×",@"4×"][n]],
                    !value || (SampleMask()&value));
            }
        }else if(_page==Saves)show(0,check(_overwrite,@"覆盖同编号存档（先备份旧档和预览图）"));
        else if(_page==Data)show(0,check(_withSaves,@"同时导入数据包里的游戏存档（不会覆盖现有存档）"));
        show(6,_page==Guide || _page==Update?@"稍后":@"取消");
        show(7,_page==Settings?@"确定":_page==Guide?@"导入游戏数据":_page==Reports?@"导出":_page==Update?@"更新":@"选择文件");
    }
    [self layoutMenu];
}
- (void)home {
    _page=Home;_selection=0;
    _saves=_overwrite=_withSaves=NO;
    SetText(_message,_ready?@"游戏数据已就绪。":@"尚未导入完整的游戏数据和界面文件。");
#ifdef PAL4_IOS
    if (!_ready && !DocumentsShared())
        _message.text=@"此安装包未完整开启文件共享。请点「导入游戏数据」，从「下载」中选择 .pal4data。";
#endif
    [self refresh];
}
- (void)dialog:(Page)page title:(NSString *)title hint:(NSString *)hint {
    _page=page;_selection=page==Settings || page==Data || page==Saves?0:6;
    SetText(_title,title);SetText(_hint,hint);[self refresh];
}
- (void)pickData:(BOOL)saves {
    _saves=saves;_withSaves=_overwrite=NO;
    NSString *dataHint=@"请选择自己制作的 .pal4data 文件。若只需要游戏资源，保持下方选项关闭。";
#ifdef PAL4_IOS
    dataHint=DocumentsShared() ?
        [NSString stringWithFormat:@"从「下载」中选择 .pal4data，无需先移动文件。也可先回到启动器首页，再用「文件」把资源包放进「%@」文件夹，切回游戏自动导入。",SharedFolderName()] :
        @"此安装包未完整开启文件共享。请直接从「下载」中选择 .pal4data。系统会先复制一份，请预留复制和解包空间。";
#endif
    [self dialog:saves?Saves:Data title:saves?@"单独导入存档":@"导入游戏数据"
        hint:saves?@"请选择制作器生成的 .pal4save 存档包。默认跳过已有槽位，不改动游戏资源。":dataHint];
}
- (void)pollPad {
    if(_busy && [_task isKindOfClass:NSURLSessionDownloadTask.class]){
        int value=int(100*_task.progress.fractionCompleted);
        if(value!=_percent){
            _percent=value;[self layoutMenu];
            SetText(_message,[NSString stringWithFormat:@"正在下载更新  ·  %d%%",value]);
        }
    }
    auto pad=GCController.controllers.firstObject.extendedGamepad;
    int keys=(pad.dpad.up.pressed || pad.leftThumbstick.yAxis.value>.6f) |
        ((pad.dpad.down.pressed || pad.leftThumbstick.yAxis.value<-.6f)<<1) |
        (pad.buttonA.pressed<<2) | (pad.buttonB.pressed<<3) |
        ((pad.dpad.left.pressed || pad.leftThumbstick.xAxis.value<-.6f)<<4) |
        ((pad.dpad.right.pressed || pad.leftThumbstick.xAxis.value>.6f)<<5);
    int down=keys & ~_lastButtons;
    _lastButtons=keys;
    if(_busy || _picking || self.started || !down)return;
#ifdef PAL4_IOS
    if(self.presentedViewController)return;
#endif
    NSArray<Button *> *items=_page==Home?[_buttons arrayByAddingObject:_updateIcon]:_choices;
    if(down&51){
        int delta=(down&17)?-1:1;
        NSInteger index=_selection;
        if(_page==Home && (down&3) && index<=3){
            if(index==1 && (down&1) && _asset)index=6;
            else index=std::clamp<NSInteger>(index+2*delta,0,4);
        }else{
            for(NSUInteger i=0;i<items.count;++i){
                index=(index+delta+items.count)%items.count;
                if(items[index].enabled && !items[index].hidden)break;
            }
        }
        _selection=index;[self refresh];
    }else if(down&4) [self tapped:items[_selection]];
    else if((down&8) && _page!=Home) [self home];
}
- (void)tapped:(Button *)sender {
    if (_busy || _picking || self.started || !sender.enabled) return;
    int i=int(sender.tag);
    if(_page!=Home){
        if(i==6){[self home];return;}
        _selection=i;
        if(i!=7){
            if(_page==Saves)_overwrite=!_overwrite;
            else if(_page==Data)_withSaves=!_withSaves;
            else if(i==0)_fps=!_fps;
            else if(i==1)_graph=!_graph;
            else if(i==2)_debug=!_debug;
            else _samples=2*(i-3);
            [self refresh];return;
        }
        switch(_page){
        case Settings:
            appleSettings.fps=_fps;appleSettings.graph=_graph;
            appleSettings.debug=_debug;appleSettings.samples=_samples;
            SavePanelSettings();
            [Prefs() setBool:_debug forKey:@"DebugMenu"];
            [Prefs() setInteger:_samples forKey:@"MSAA"];
            [self home];return;
        case Guide:[self pickData:NO];return;
        case Data: case Saves:
            _page=Home;_selection=0;[self refresh];[self choose:_saves];return;
        case Reports:[self home];[self share:_report sender:_buttons[5]];return;
        case Update:[self home];[self download];return;
        default:return;
        }
    }
    switch(i){
    case 0:
        _ready=DataReady(_locations);
        if(!_ready){
            [self dialog:Guide title:@"需要导入游戏数据" hint:
                @"1. 将制作器放到原版《仙剑奇侠传四》根目录。\n2. 使用包含界面的新版制作器生成 .pal4data。\n3. 点「导入游戏数据」，在系统文件选择器中选中它。\n导入一次即可，以后只更新程序，不必重新导入。"];
            return;
        }
        self.started=YES;
#ifndef PAL4_IOS
        [NSApp stopModal];
#endif
        break;
    case 1:[self checkUpdates:YES];break;
    case 2:
        _fps=appleSettings.fps;_graph=appleSettings.graph;_debug=appleSettings.debug;_samples=appleSettings.samples;
        [self dialog:Settings title:@"设置" hint:SampleMask()==0?@"当前设备不支持 2× 或 4× 抗锯齿。":
            @"下次启动游戏时生效。倍数越高，耗电越多；若帧率下降，请降低倍数或关闭。"];break;
    case 3:[self pickData:NO];break;
    case 4:[self pickData:YES];break;
    case 5:[self dialog:Reports title:@"导出崩溃报告" hint:@"上次运行中断，系统清理后台也可能留下记录。报告包含运行日志和场景状态，请检查后再分享。"];break;
    case 6:[self updateDetails];break;
    }
}
- (void)choose:(BOOL)saves {
    _saves=saves;
    if (!saves && !_locations.publish) {
        SetText(_message,@"本版本使用内置资源，只支持单独导入存档。");return;
    }
    _picking=YES;
#ifdef PAL4_IOS
    UIDocumentPickerViewController *picker=[[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:@[UTTypeData] asCopy:(!saves && !DocumentsShared())];
    picker.delegate=self;
    [self presentViewController:picker animated:YES completion:nil];
#else
    NSOpenPanel *picker=NSOpenPanel.openPanel;
    picker.message=saves?@"请选择独立存档包":@"请选择含高清界面的 .pal4data 游戏资源包。";
    picker.allowedContentTypes=@[[UTType typeWithFilenameExtension:saves?@"pal4save":@"pal4data"]];
    NSInteger result=[picker runModal];
    _picking=NO;
    if (result==NSModalResponseOK)[self importPackage:picker.URL];
#endif
}
#ifdef PAL4_IOS
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller { _picking=NO; }
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    _picking=NO;
    if (urls.count)[self importPackage:urls.firstObject];
}
- (void)checkSharedFolder:(NSNotification *)notification {
    if (!_locations.publish || _busy || _picking || _page!=Home || self.presentedViewController ||
        self.started || (_ready && notification)) return;
    _saves=_withSaves=_overwrite=NO;
    NSFileManager *manager = NSFileManager.defaultManager;
    NSURL *documents = [manager URLForDirectory:NSDocumentDirectory inDomain:NSUserDomainMask
        appropriateForURL:nil create:YES error:nil];
    if (!documents) return;
    // Finder shares Documents only. Never scan the private save or resource trees.
    NSArray<NSURL *> *files = [manager contentsOfDirectoryAtURL:documents
        includingPropertiesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey]
        options:NSDirectoryEnumerationSkipsHiddenFiles error:nil];
    if (files && !files.count) {
        // Give Files a visible document even before the first transfer.
        NSURL *guide=[documents URLByAppendingPathComponent:@"OpenPAL4-导入说明.txt"];
        NSString *text=@"将一个 .pal4data 文件放在本目录，无需解压。首次导入时打开游戏或切回启动器首页，自动导入会跳过存档。\n"
                        @"也可以在启动器点「导入游戏数据」直接选择文件。确认导入成功后可删除传入的资源包。\n";
        [[text dataUsingEncoding:NSUTF8StringEncoding] writeToURL:guide options:NSDataWritingWithoutOverwriting error:nil];
    }
    if (_ready) return;
    NSURL *candidate = nil;
    for (NSURL *file in files) {
        if (![file.pathExtension.lowercaseString isEqualToString:@"pal4data"]) continue;
        NSNumber *regular = nil, *link = nil;
        if (![file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:nil] || !regular.boolValue ||
            ![file getResourceValue:&link forKey:NSURLIsSymbolicLinkKey error:nil] || link.boolValue) continue;
        if (candidate) {
            _message.text = @"共享文件夹中有多个 .pal4data 资源包，请手动选择一个。";
            return;
        }
        candidate = file;
    }
    if (candidate) [self importPackage:candidate];
}
#else
- (BOOL)windowShouldClose:(NSWindow *)window {
    if (_busy || _picking) return NO;
    [NSApp stopModal];return NO;
}
#endif
- (void)importPackage:(NSURL *)url {
    if (_busy || self.started) return;
#ifdef PAL4_IOS
    // A provider URL or a transfer in Documents always belongs to the user.
    const bool temporaryCopy=!_saves && !DocumentsShared() && IsTemporaryCopy(url);
#endif
    if (![url.pathExtension.lowercaseString isEqualToString:_saves?@"pal4save":@"pal4data"]){
#ifdef PAL4_IOS
        if (temporaryCopy) unlink(url.fileSystemRepresentation);
#endif
        SetText(_message,_saves?@"请选择 .pal4save 存档包。":@"请选择 .pal4data 资源包。");return;
    }
    _busy=YES;_percent=0;[self refresh];
#ifdef PAL4_IOS
    const BOOL wasIdleTimerDisabled=UIApplication.sharedApplication.idleTimerDisabled;
    UIApplication.sharedApplication.idleTimerDisabled=YES;
#endif
    SetText(_message,@"正在校验并导入，请保持应用在前台。");
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        @autoreleasepool {
            const BOOL scoped=[url startAccessingSecurityScopedResource];
            NSFileCoordinator *coordinator=[[NSFileCoordinator alloc] initWithFilePresenter:nil];
            NSError *error=nil;
            __block NSString *failure=nil, *message=nil;
            [coordinator coordinateReadingItemAtURL:url options:0 error:&error byAccessor:^(NSURL *file) {
                try {
                    std::ifstream input(file.fileSystemRepresentation,std::ios::binary);
                    if (!input)throw std::runtime_error("无法打开文件，请先下载到本地。");
                    auto progress=[self,last=-1](std::uint64_t done,std::uint64_t total) mutable {
                        const int percent=total?int(100*done/total):0;
                        if(last!=percent){
                            last=percent;
                            dispatch_async(dispatch_get_main_queue(), ^{
                                self->_percent=percent;[self layoutMenu];
                                SetText(self->_message,[NSString stringWithFormat:@"正在校验并导入  ·  %d%%",percent]);
                            });
                        }
                        return true;
                    };
                    if (self->_saves){
                        auto result=ImportSavePackage(self->_locations,input,self->_overwrite,progress);
                        message=[NSString stringWithFormat:@"已导入 %u 个存档，跳过 %u 个已有槽位。",
                            result.savedSlots,result.skippedSlots];
                    }else{
                        auto result=ImportDataPackage(self->_locations,input,self->_withSaves,progress);
                        if (!DataReady(self->_locations))throw std::runtime_error("资源不完整，请检查原版数据和高清界面。");
                        message=self->_withSaves?[NSString stringWithFormat:@"游戏数据已就绪。已导入 %u 个存档，跳过 %u 个已有槽位。",
                            result.savedSlots,result.skippedSlots]:@"游戏数据已就绪。";
                    }
                }catch(const std::exception& e){failure=@(e.what()) ?: @"导入失败，请检查包文件。";}
            }];
            if(scoped)[url stopAccessingSecurityScopedResource];
#ifdef PAL4_IOS
            if (temporaryCopy) unlink(url.fileSystemRepresentation);
#endif
            dispatch_async(dispatch_get_main_queue(), ^{
#ifdef PAL4_IOS
                UIApplication.sharedApplication.idleTimerDisabled=wasIdleTimerDisabled;
#endif
                self->_busy=NO;
                self->_ready=DataReady(self->_locations);
                [self home];
                SetText(self->_message,failure ?: error.localizedDescription ?: message ?: @"导入失败");
            });
        }
    });
}
- (void)share:(NSURL *)file sender:(Button *)sender {
#ifdef PAL4_IOS
    UIActivityViewController *sheet=[[UIActivityViewController alloc] initWithActivityItems:@[file] applicationActivities:nil];
    sheet.popoverPresentationController.sourceView=sender;
    sheet.popoverPresentationController.sourceRect=sender.bounds;
    [self presentViewController:sheet animated:YES completion:nil];
#else
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[file]];
#endif
}
- (void)begin {
#ifdef PAL4_IOS
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(checkSharedFolder:)
        name:UISceneWillEnterForegroundNotification object:self.view.window.windowScene];
    [self checkSharedFolder:nil];
#endif
    if(!_busy)[self checkUpdates:NO];
}
- (void)finish {
    [_timer invalidate];[_task cancel];
    [NSNotificationCenter.defaultCenter removeObserver:self];
}
- (void)checkUpdates:(BOOL)manual {
    if(_checking || _busy)return;
    _checking=YES;
    if(manual)SetText(_message,@"正在检查更新…");
    [self refresh];
    NSURL *url=[NSURL URLWithString:@"https://api.github.com/repos/zhangjiyz/OpenPAL4/releases?per_page=50"];
    NSURLRequest *request=[NSURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:12];
    __weak PAL4Launcher *weak=self;
    _task=[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error){
        id list=nil;
        if(!error && [(NSHTTPURLResponse *)response statusCode]==200 && data.length && data.length<4*1024*1024)
            list=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
        BOOL valid=[list isKindOfClass:NSArray.class];
        NSDictionary *update=valid?pal4::apple::FindUpdate(list,[NSBundle.mainBundle.infoDictionary[@"CFBundleVersion"] integerValue]):nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            PAL4Launcher *owner=weak;
            if(!owner || owner.started)return;
            owner->_checking=NO;
            owner->_task=nil;
            if(valid){
                owner->_asset=update[@"asset"];
                owner->_notes=update[@"notes"];
                owner->_release=update[@"version"];
            }
            [owner refresh];
            if(!manual || owner->_page!=Home || owner->_busy || owner->_picking)return;
            if(valid && update)[owner updateDetails];
            else SetText(owner->_message,valid?@"未发现适用于此设备的新版本。":@"检查更新失败，请稍后重试。");
        });
    }];
    [_task resume];
}
- (void)updateDetails {
    if(!_asset || _checking)return;
    NSString *size=[NSByteCountFormatter stringFromByteCount:[_asset[@"size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile];
#ifdef PAL4_IOS
    NSString *install=@"下载后需要自行签名安装。";
#else
    NSString *install=@"下载后请退出游戏，解压并替换应用。";
#endif
    [self dialog:Update title:@"发现新版本" hint:[NSString stringWithFormat:@"版本 %@  ·  %@\n%@\n%@",_release,size,install,_notes]];
}
- (void)download {
    NSDictionary *asset=_asset;
    if(!asset || _checking || _busy)return;
    _busy=YES;_percent=0;[self refresh];SetText(_message,@"正在下载更新…");
    NSURL *url=[NSURL URLWithString:asset[@"browser_download_url"]];
    NSMutableURLRequest *request=[NSMutableURLRequest requestWithURL:url];
    request.timeoutInterval=45;
    _task=[NSURLSession.sharedSession downloadTaskWithRequest:request completionHandler:^(NSURL *file, NSURLResponse *response, NSError *error){
        NSURL *result=nil;
        if(!error && [(NSHTTPURLResponse *)response statusCode]==200 && file && pal4::apple::VerifyDownload(file,asset)){
            NSURL *folder=[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
            folder=[folder URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
            NSURL *target=[folder URLByAppendingPathComponent:asset[@"name"]];
            if([NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil] &&
               [NSFileManager.defaultManager moveItemAtURL:file toURL:target error:nil])result=target;
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_busy=NO;self->_task=nil;[self refresh];
            SetText(self->_message,result?@"已验证安装包，请手动完成安装。":@"下载或校验失败，请重试。");
            if(result)[self share:result sender:self->_buttons[1]];
        });
    }];
    [_task resume];
}
@end

namespace pal4::sdl_game {
bool ShowAppleLauncher(const DataLocations& locations,void *scene) {
    @autoreleasepool {
#ifndef PAL4_IOS
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        if (@available(macOS 14.0,*)) [NSApp activate];
        else [NSApp activateIgnoringOtherApps:YES];
#endif
        LoadSettings();
        try {PrepareAppleReports(locations.saveDirectory.parent_path());}
        catch(const std::exception& e){NSLog(@"OpenPAL4 reports: %s",e.what());}
        PAL4Launcher *launcher=[[PAL4Launcher alloc] initWithLocations:locations];
#ifdef PAL4_IOS
        UIWindow *window=[[UIWindow alloc] initWithWindowScene:(__bridge UIWindowScene *)scene];
        window.rootViewController=launcher;
        [window makeKeyAndVisible];
        [launcher begin];
        while (!launcher.started) {
            @autoreleasepool {
                [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.05]];
            }
        }
        window.hidden=YES;
        window.rootViewController=nil;
#else
        NSWindow *window=[NSWindow windowWithContentViewController:launcher];
        window.styleMask=NSWindowStyleMaskTitled|NSWindowStyleMaskClosable;
        window.title=@"OpenPAL4";
        window.delegate=launcher;
        [window center];
        [launcher begin];
        [NSApp runModalForWindow:window];
        [window orderOut:nil];
#endif
        [launcher finish];
        return launcher.started;
    }
}
}
