#ifdef PAL4_IOS
#import <UIKit/UIKit.h>
#include <unistd.h>
using Scroll = UIScrollView;
using Shape = UIBezierPath;
using Label = UILabel;
using View = UIView;
using Color = UIColor;

using Font = UIFont;
#else
#import <AppKit/AppKit.h>
using Scroll = NSScrollView;
using Shape = NSBezierPath;
using Label = NSTextField;
using View = NSView;
using Color = NSColor;

using Font = NSFont;
#endif
#import <GameController/GameController.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "apple_launcher.h"
#include "apple_lan.h"
#include "apple_settings.h"
#include "apple_save_export.h"
#include "launcher/core/import/background_save.h"
#include "launcher/ui/adaptive_home.h"
#include "launcher_navigation.h"
#include "launcher_text.h"
#include "launcher/core/flow/launcher_flow.h"
#include "launcher/ui/theme_icon.h"
#include "launcher/ports/apple/apple_update.h"
#include "launcher/ports/apple/apple_crash_upload.h"
#ifdef PAL4_IOS
#include "launcher/ports/ios/self_signed_update.h"
#include "launcher/ports/ios/pad_editor.h"
#else
#include "launcher/ports/macos/files.h"
#include "launcher/ports/macos/install_update.h"
#endif
#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

using pal4::apple::appleSettings;
using pal4::launcher::DataLocations;
using pal4::launcher::Phase;
namespace ui = pal4::launcher::ui;
using namespace pal4::apple::navigation;

namespace {
NSString *const ThemeKey=@"LauncherTheme";
#ifdef PAL4_IOS
NSString *const Port=@"iOS";
#else
NSString *const Port=@"macOS";
#endif
NSUserDefaults *Prefs() { return NSUserDefaults.standardUserDefaults; }
NSString *Version() {
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    return [NSString stringWithFormat:@"%@-%@",info[@"CFBundleShortVersionString"],info[@"CFBundleVersion"]];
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
void Box(View *view,int fill,int edge,int stroke=1) {
    Paint(view,fill,9);
    view.layer.borderWidth=stroke;
    view.layer.borderColor=Tint(edge).CGColor;
}
enum Page { Home, Settings, ImportMenu, Data, Saves, Guide, Reports, Update, About, Help };
#ifdef PAL4_IOS
constexpr bool CanExit=false;
#else
constexpr bool CanExit=true;
#endif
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
#else
using PAL4Content = UIView;
#endif

// Use identical typography and the shared 24-unit sun/moon contours on
// both platforms without depending on a particular system icon font.
#ifdef PAL4_IOS
@interface PAL4Button : UIButton
#else
@interface PAL4Button : NSButton
#endif
@property(nonatomic) int glyph;
@property(nonatomic) BOOL automatic, leading;
@property(nonatomic,strong) Color *ink;
@property(nonatomic,copy) NSAttributedString *caption;
@property(nonatomic,copy) NSAttributedString *detail;
@end
@implementation PAL4Button
#ifndef PAL4_IOS
- (BOOL)isFlipped { return YES; }
#endif
- (void)drawRect:(CGRect)dirty {
    CGFloat w=CGRectGetWidth(self.bounds),h=CGRectGetHeight(self.bounds);
    if(self.glyph){
        CGFloat size=std::min(w,h)*.52;
        Shape *path=[Shape bezierPath];
        ui::themeContours(self.glyph,[&](std::span<const float> points){
            for(size_t i=0;i<points.size();i+=2){
                CGPoint p=CGPointMake((w-size)/2+points[i]*size/24,(h-size)/2-(self.automatic?6:0)+points[i+1]*size/24);
                if(!i)[path moveToPoint:p];
#ifdef PAL4_IOS
                else [path addLineToPoint:p];
#else
                else [path lineToPoint:p];
#endif
            }
            [path closePath];
        });
        [self.ink setFill];[path fill];
        if(self.automatic)[self.caption drawAtPoint:CGPointMake((w-self.caption.size.width)/2,h-16)];
        return;
    }
    CGFloat gap=self.detail?std::min<CGFloat>(5,h*.04):0;
    CGSize a=self.caption.size,b=self.detail?self.detail.size:CGSizeZero;
    CGFloat y=(h-a.height-gap-b.height)/2;
    [self.caption drawAtPoint:CGPointMake(self.leading?14:(w-a.width)/2,y)];
    if(self.detail)[self.detail drawAtPoint:CGPointMake(self.leading?14:(w-b.width)/2,y+a.height+gap)];
}
@end
using Button = PAL4Button;

namespace {
void StyleButton(Button *button,const ui::Palette& p,NSString *title,bool focused,CGFloat size,
                 NSString *subtitle=nil,bool primary=false,bool warning=false,int glyph=0) {
    unsigned fill=warning?p.warningPanel:primary?p.primary:focused?p.hover:p.panel;
    unsigned ink=warning?p.warning:primary?p.onPrimary:focused?p.onHover:p.text;
    unsigned edge=warning?p.warning:focused?p.accent:primary?p.primary:p.border;
    Box(button,fill,edge,focused?2:1);
    auto line=[&](NSString *value,CGFloat height,unsigned color,CGFloat weight){
        Font *font=[Font systemFontOfSize:height weight:weight];
        CGFloat width=[value sizeWithAttributes:@{NSFontAttributeName:font}].width;
        CGFloat room=CGRectGetWidth(button.bounds)-(button.leading?28:8);
        if(room>0 && width>room)font=[Font systemFontOfSize:height*room/width weight:weight];
        return [[NSAttributedString alloc] initWithString:value attributes:@{
            NSForegroundColorAttributeName:Tint(color),NSFontAttributeName:font}];
    };
    button.glyph=glyph;
    button.ink=Tint(ink);
    button.caption=line(title,size,ink,.28);
    button.detail=subtitle?line(subtitle,std::max<CGFloat>(11,size*.68),primary || focused?ink:p.muted,0):nil;
#ifdef PAL4_IOS
    button.accessibilityLabel=title;button.accessibilityHint=subtitle;
    [button setNeedsDisplay];
#else
    [button setAccessibilityLabel:title];
    button.needsDisplay=YES;
#endif
}
void OpenSite(const char *address) {
    NSURL *url=[NSURL URLWithString:@(address)];
#ifdef PAL4_IOS
    [UIApplication.sharedApplication openURL:url options:@{} completionHandler:nil];
#else
    [NSWorkspace.sharedWorkspace openURL:url];
#endif
}
void CopyGroup() {
#ifdef PAL4_IOS
    UIPasteboard.generalPasteboard.string=@(ui::qq);
#else
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:@(ui::qq) forType:NSPasteboardTypeString];
#endif
}
}
#ifdef PAL4_IOS
@interface PAL4Launcher : UIViewController <UIDocumentPickerDelegate>
#else
@interface PAL4Launcher : NSViewController <NSWindowDelegate>
#endif
{
    DataLocations _locations;
    pal4::launcher::Flow _flow;
    Label *_heading, *_disclaimer, *_message, *_title, *_hint, *_storage;
    PAL4SettingsView *_settings;
    PAL4LanController *_lan;
    Scroll *_body;
    View *_content;
    Scroll *_reader;
    View *_document;
    int _arrangement;
    BOOL _canResume, _exporting, _credits;
    int _theme;
    BOOL _systemLight;
    View *_status, *_progress, *_shade, *_dialog;
    NSMutableArray<Button *> *_buttons, *_choices;
    NSUInteger _checkSerial;
    NSInteger _selection;
    Page _page;
    BOOL _uploading, _overwrite, _saves, _withSaves, _picking, _crash;
    int _lastButtons, _percent;
    NSTimer *_timer;
    id<PAL4UpdateRequest> _task;
    NSDictionary *_asset;
    NSURL *_report;
#ifndef PAL4_IOS
    id _keyMonitor;
#endif
}
@property(nonatomic) BOOL started;
- (instancetype)initWithLocations:(const DataLocations&)locations;
- (void)importPackage:(NSURL *)url;
@end

@implementation PAL4Launcher
- (instancetype)initWithLocations:(const DataLocations&)locations {
    if ((self=[super initWithNibName:nil bundle:nil])) {
        _locations=locations;
        _theme=ui::themeMode(int([Prefs() integerForKey:ThemeKey]));
        _report=[NSURL fileURLWithPath:@((_locations.saveDirectory.parent_path()/"reports/last-interruption.json").c_str())];
        _crash=pal4::apple::HasPendingReport(_report);
    }
    return self;
}
- (Label *)label:(NSString *)title size:(CGFloat)size color:(int)color lines:(int)lines in:(View *)parent {
    Label *label=Text(title,size,color,lines);
    SetText(label,title);
    [parent addSubview:label];
    return label;
}
- (BOOL)busy {
    Phase phase=_flow.State().phase;
    return _uploading || _exporting || phase==Phase::Importing || phase==Phase::Downloading;
}
- (BOOL)checking { return _flow.State().phase==Phase::Checking; }
- (BOOL)systemLight {
#ifdef PAL4_IOS
    return self.view.traitCollection.userInterfaceStyle!=UIUserInterfaceStyleDark;
#else
    NSAppearanceName name=[self.view.effectiveAppearance bestMatchFromAppearancesWithNames:
        @[NSAppearanceNameAqua,NSAppearanceNameDarkAqua]];
    return [name isEqual:NSAppearanceNameAqua];
#endif
}
- (Button *)button:(int)tag in:(View *)parent {
    Button *b=[[PAL4Button alloc] initWithFrame:CGRectZero];
#ifdef PAL4_IOS
    b.opaque=NO;
    b.contentMode=UIViewContentModeRedraw;
    [b addTarget:self action:@selector(tapped:) forControlEvents:UIControlEventTouchUpInside];
#else
    b.bordered=NO;b.target=self;b.action=@selector(tapped:);
    b.focusRingType=NSFocusRingTypeNone;
#endif
    b.tag=tag;[parent addSubview:b];return b;
}
- (void)loadView {
    self.view=[[PAL4Content alloc] initWithFrame:CGRectMake(0,0,960,540)];
    _systemLight=[self systemLight];
    const auto& p=ui::palette(_theme,_systemLight);
    _body=[Scroll new];[self.view addSubview:_body];
    _content=[PAL4Content new];
#ifdef PAL4_IOS
    _body.contentInsetAdjustmentBehavior=UIScrollViewContentInsetAdjustmentNever;
    [_body addSubview:_content];
#else
    _body.drawsBackground=NO;_body.hasVerticalScroller=YES;_body.autohidesScrollers=YES;
    _body.scrollerStyle=NSScrollerStyleOverlay;
    _body.documentView=_content;
#endif
    _heading=[self label:@(ui::title) size:28 color:p.text lines:1 in:_content];
    _storage=[self label:@"" size:14 color:p.muted lines:2 in:_content];
    _disclaimer=[self label:@(ui::disclaimer) size:14 color:p.muted lines:2 in:_content];
    _buttons=[NSMutableArray array];
    for(int i=0;i<ActionCount;++i){
        bool pinned=i==SendReport || (i<SendReport && ui::homeItems[i].footer);
        [_buttons addObject:[self button:i in:(pinned?self.view:_content)]];
    }
    _status=[PAL4Content new];[_content addSubview:_status];
    _message=[self label:@"" size:14 color:p.text lines:2 in:_status];
    _progress=[View new];[_status addSubview:_progress];
    _shade=[PAL4Content new];[self.view addSubview:_shade];Paint(_shade,0,0);
    _shade.layer.backgroundColor=[Tint(0) colorWithAlphaComponent:.62].CGColor;
    _dialog=[PAL4Content new];[_shade addSubview:_dialog];
    _title=[self label:@"" size:20 color:p.text lines:1 in:_dialog];
    _reader=[Scroll new];[_dialog addSubview:_reader];
    _document=[PAL4Content new];
#ifdef PAL4_IOS
    [_reader addSubview:_document];
#else
    _reader.drawsBackground=NO;_reader.hasVerticalScroller=YES;_reader.autohidesScrollers=YES;
    _reader.documentView=_document;
#endif
    _hint=[self label:@"" size:15 color:p.text lines:0 in:_document];
    _choices=[NSMutableArray array];
    for(int i=0;i<10;++i)[_choices addObject:[self button:i in:_dialog]];
    for(int i=0;i<int(ui::contributors.size());++i)
        [_choices addObject:[self button:10+i in:_document]];
    __weak PAL4Launcher *lanOwner=self;
    _lan=[[PAL4LanController alloc] initWithLocations:_locations presenter:self changed:^{
        PAL4Launcher *owner=lanOwner;
        // Periodic sync must not dismiss settings or steal gamepad focus.
        if(owner && !owner.started && owner->_page==Home && ![owner busy])
            [owner refreshHomeStatus:NO];
    }];
    [self home];
    __weak PAL4Launcher *weak=self;
    _timer=[NSTimer timerWithTimeInterval:.04 repeats:YES block:^(NSTimer *timer){[weak pollPad];}];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}
#ifdef PAL4_IOS
- (BOOL)prefersStatusBarHidden { return YES; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
    return UIInterfaceOrientationMaskAllButUpsideDown;
}
- (NSArray<NSString *> *)navigationKeys {
    return @[UIKeyInputUpArrow,UIKeyInputDownArrow,@"\r",UIKeyInputEscape,
             UIKeyInputLeftArrow,UIKeyInputRightArrow];
}
- (NSArray<UIKeyCommand *> *)keyCommands {
    if(self.presentedViewController)return @[];
    NSMutableArray *commands=[NSMutableArray array];
    for(NSString *key in self.navigationKeys){
        UIKeyCommand *command=[UIKeyCommand keyCommandWithInput:key modifierFlags:0 action:@selector(key:)];
        if(@available(iOS 15.0,*))command.wantsPriorityOverSystemBehavior=YES;
        [commands addObject:command];
    }
    return commands;
}
- (void)key:(UIKeyCommand *)command {
    NSUInteger index=[self.navigationKeys indexOfObject:command.input];
    if(index!=NSNotFound && !self.presentedViewController)[self input:1<<index scroll:0];
}
- (void)viewDidLayoutSubviews { [super viewDidLayoutSubviews];[self layoutMenu]; }
#else
- (void)viewDidLayout { [super viewDidLayout];[self layoutMenu]; }
#endif
- (void)layoutMenu {
    CGRect bounds=self.view.bounds;
#ifdef PAL4_IOS
    bounds=UIEdgeInsetsInsetRect(bounds,self.view.safeAreaInsets);
#endif
    CGFloat w=bounds.size.width,h=bounds.size.height;
    if(w<=0 || h<=0 || !_reader)return;
    const auto layout=ui::layoutHome(int(w),int(h),_canResume,_crash,_flow.State().available,CanExit);
    using S=ui::HomeSlot;
    const bool resized=_arrangement!=layout.arrangement || _body.frame.size.width!=w;
    _arrangement=layout.arrangement;
    _body.frame=CGRectMake(bounds.origin.x,bounds.origin.y,w,layout.viewport);
    _content.frame=CGRectMake(0,0,w,std::max(layout.viewport,layout.content));
#ifdef PAL4_IOS
    _body.contentSize=_content.frame.size;
#endif
    auto frame=[&](S slot,bool pinned=false) {
        ui::Rect r=layout[slot];
        return CGRectMake(r.x+(pinned?bounds.origin.x:0),r.y+(pinned?bounds.origin.y:0),r.w,r.h);
    };
    _heading.frame=frame(S::TITLE);
    _heading.font=[Font systemFontOfSize:_arrangement==2?22:28 weight:.42];
    _storage.frame=frame(S::STORAGE);
    _storage.hidden=layout[S::STORAGE].w==0;
    _disclaimer.frame=frame(S::DISCLAIMER);
    _buttons[CheckVersion].frame=frame(S::VERSION);
    _buttons[Theme].frame=frame(S::THEME);
    _buttons[NewVersion].frame=frame(S::UPDATE);
    _buttons[Resume].frame=frame(S::RESUME);
    for(int i=0;i<SendReport;++i)
        _buttons[i].frame=frame(ui::actionSlots[i],ui::homeItems[i].footer);
    _status.frame=frame(S::STATUS);
    CGFloat sw=CGRectGetWidth(_status.bounds),sh=CGRectGetHeight(_status.bounds);
#ifdef PAL4_IOS
    _message.frame=CGRectMake(12,0,sw-24,sh-(self.busy?5:0));
#else
    NSSize textSize=[_message.attributedStringValue boundingRectWithSize:CGSizeMake(sw-24,sh)
        options:NSStringDrawingUsesLineFragmentOrigin|NSStringDrawingUsesFontLeading].size;
    const CGFloat messageTop=std::max<CGFloat>(0,(sh-textSize.height-4)/2);
    _message.frame=CGRectMake(12,messageTop,sw-24,sh-messageTop);
#endif
    if(_page!=Update)_progress.frame=CGRectMake(12,sh-6,(sw-24)*_percent/100.,3);
    _buttons[SendReport].frame=frame(S::CRASH,true);
    _settings.frame=self.view.bounds;
    _shade.frame=self.view.bounds;
    CGFloat dw=std::min(w-16,CGFloat(650));
    CGFloat dh=std::min(h-8,CGFloat(_page==About?486:_page==ImportMenu?308:_page==Help || _page==Update?342:250));
    _dialog.frame=CGRectMake(CGRectGetMidX(bounds)-dw/2,CGRectGetMidY(bounds)-dh/2,dw,dh);
    _title.frame=CGRectMake(20,10,dw-40,26);
    CGFloat dy=42;
    CGFloat bottom=dh-51;
    if(_page==Update && self.busy){
        _progress.frame=CGRectMake(14,dh-8,(dw-28)*_percent/100.,3);
    }
    _choices[8].frame=CGRectMake(dw-254,bottom,100,44);
    _choices[9].frame=CGRectMake(dw-148,bottom,136,44);
    if(_page==About){
        int columns=dw<490?3:5;
        CGFloat gap=(dw-16)/columns;
        if(columns==3)bottom-=50;
        for(int i=0;i<5;++i){
            int col=i%columns;
            CGFloat rowGap=columns==3 && i>=3?(dw-16)/2:gap;
            _choices[i==4?8:i].frame=CGRectMake(12+col*rowGap,bottom+(i/columns)*50,rowGap-8,44);
        }
    }else if(_page==Help){
        _choices[8].frame=CGRectMake(dw-148,bottom,136,44);
    }else if(_page==ImportMenu){
        _choices[8].frame=CGRectMake(dw-148,bottom,136,44);
        bottom-=52;
        _choices[3].frame=CGRectMake(12,bottom,dw-24,44);
        bottom-=52;
        _choices[ui::dataIndex(true)].frame=CGRectMake(12,bottom,(dw-32)/2,44);
        _choices[2].frame=CGRectMake(20+(dw-32)/2,bottom,(dw-32)/2,44);
        if(_locations.publish){
            bottom-=52;
            _choices[ui::dataIndex(false)].frame=CGRectMake(12,bottom,dw-24,44);
        }
    }else if(_page==Data || _page==Saves){
        bottom-=52;_choices[0].frame=CGRectMake(10,bottom,dw-20,44);
    }else if(_page==Reports){
        CGFloat step=(dw-16)/3;
        for(int i=0;i<3;++i)_choices[i?i+7:0].frame=CGRectMake(12+i*step,bottom,step-8,44);
    }
    _reader.frame=CGRectMake(20,dy,dw-40,std::max<CGFloat>(1,bottom-dy-6));
    CGFloat width=dw-56;
#ifdef PAL4_IOS
    CGFloat height=[_hint sizeThatFits:CGSizeMake(width,CGFLOAT_MAX)].height;
#else
    CGFloat height=[_hint.attributedStringValue boundingRectWithSize:NSMakeSize(width,CGFLOAT_MAX)
        options:NSStringDrawingUsesLineFragmentOrigin|NSStringDrawingUsesFontLeading].size.height+6;
#endif
    CGFloat top=0;
    if(_page==About && !_credits){
        int columns=std::min(width>=680?4:width>=340?2:1,int(ui::contributors.size()));
        CGFloat cell=(width+8)/columns;
        for(int i=0;i<int(ui::contributors.size());++i)
            _choices[10+i].frame=CGRectMake((i%columns)*cell,(i/columns)*68,cell-8,60);
        top=68*((int(ui::contributors.size())+columns-1)/columns);
    }
    _hint.frame=CGRectMake(0,top,width,height);
    _document.frame=CGRectMake(0,0,width,top+height);
#ifdef PAL4_IOS
    _reader.contentSize=_document.frame.size;
#endif
    if(resized)[self styleMenu];
}
- (void)refresh {
    [self layoutMenu];
    [self styleMenu];
}
- (void)styleMenu {
    const auto& p=ui::palette(_theme,_systemLight);
    Paint(self.view,p.background,0);
    _heading.textColor=Tint(p.text);_disclaimer.textColor=Tint(p.muted);
    Box(_status,p.panel,p.border);_message.textColor=Tint(p.text);
    Paint(_progress,p.accent,2);
    Box(_dialog,p.panel,p.border);
    _title.textColor=Tint(p.accent);_hint.textColor=Tint(p.text);_storage.textColor=Tint(p.muted);
    [_settings applyTheme:_theme systemLight:_systemLight];
    NSString *version=NSBundle.mainBundle.infoDictionary[@"CFBundleShortVersionString"] ?: @"";
    const auto versions=ui::homeVersions(PAL4_CORE_VERSION,Port.UTF8String,version.UTF8String);
    for(Button *b in _buttons){
        int i=int(b.tag);
        b.hidden=(i==SendReport && !_crash) || (i==NewVersion && !_flow.State().available);
        if((i==Quit && !CanExit) || (i==Resume && !_canResume))b.hidden=YES;
        b.enabled=!self.busy && _page==Home && !((i==CheckVersion || i==NewVersion) && self.checking);
        bool selected=_selection==i && _page==Home;
        CGFloat size=15;
        b.leading=i==Resume || (i<SendReport && !ui::homeItems[i].footer);
        if(i<SendReport){
            const auto& item=ui::homeItems[i];
            if(item.footer)StyleButton(b,p,@(item.title),selected,size);
            else StyleButton(b,p,@(item.title),selected,17,
                             @(item.hint),item.action==ui::HomeAction::Play);
        }else if(i==Resume){
            StyleButton(b,p,@(ui::resumeGame),selected,18,@(ui::resumeHint),true);
        }else if(i==SendReport){
            StyleButton(b,p,@(ui::upload),selected,size,nil,false,true);
        }else if(i==CheckVersion){
            NSString *core=@(versions[0].c_str()), *platform=@(versions[1].c_str());
            StyleButton(b,p,core,selected,13,platform);
            b.accessibilityLabel=[NSString stringWithFormat:@"%@，%@",core,platform];
#ifdef PAL4_IOS
            b.accessibilityHint=@"检查更新";
#else
            b.toolTip=@"检查更新";
#endif
        }else if(i==Theme){
            b.automatic=!_theme;
            StyleButton(b,p,@(ui::themeAuto),selected,10,nil,false,false,_theme?:(_systemLight?1:2));
            b.layer.cornerRadius=24;
#ifdef PAL4_IOS
            b.accessibilityLabel=@(ui::themeLabel(_theme));b.accessibilityHint=@"切换主题";
#else
            b.toolTip=@(ui::themeLabel(_theme));
#endif
        }else{
            StyleButton(b,p,@"↓",selected,25,nil,true);
#ifdef PAL4_IOS
            b.accessibilityLabel=@"发现新版本";
#else
            b.toolTip=@"发现新版本";
#endif
        }
    }
    View *progressParent=_page==Update?_dialog:_status;
    if(_progress.superview!=progressParent){
        [_progress removeFromSuperview];[progressParent addSubview:_progress];
    }
    _progress.hidden=!self.busy || _uploading;
    _shade.hidden=_page==Home || _page==Settings;
    for(Button *b in _choices)b.hidden=YES;
    if(_page!=Home && _page!=Settings){
        auto show=[&](int i,NSString *name,bool enabled=true){
            Button *b=self->_choices[i];b.hidden=NO;b.enabled=enabled && !self.busy;
            StyleButton(b,p,name,i==self->_selection,16,nil,i==9);
            if(!enabled)b.layer.opacity=.45f;
            else b.layer.opacity=1;
        };
        auto check=[](bool on,NSString *name){return [(on?@"☑  ":@"☐  ") stringByAppendingString:name];};
        if(_page==ImportMenu){
            for(int i=0;i<int(ui::dataChoices.size());++i){
                const auto& choice=ui::dataChoices[i];
                if(choice.saves || _locations.publish)
                    show(i,choice.saves?@(ui::saveImportAction):@(choice.title));
            }
            show(2,@(ui::saveExportAction));
            show(3,@"局域网共享与存档同步");
        }else if(_page==Saves)show(0,check(_overwrite,@"覆盖同编号存档（先备份旧档和预览图）"));
        else if(_page==Data)show(0,check(_withSaves,@"同时导入数据包里的游戏存档（不会覆盖现有存档）"));
        if(_page==About){
            show(0,@"GitHub");show(1,@"CNB");show(2,@(ui::copyGroup));
            show(3,_credits?@(ui::teamLabel):@(ui::creditsLabel));
            if(!_credits)for(int i=0;i<int(ui::contributors.size());++i){
                const auto& person=ui::contributors[i];
                auto *b=_choices[10+i];
                b.hidden=NO;b.enabled=YES;
                StyleButton(b,p,@(person.name),_selection==10+i,16,@(person.role));
            }
        }else if(_page==Reports)show(0,@"导出报告");
        if(_page==About)show(8,@"关闭");
        else if(_page==Help || _page==ImportMenu)show(8,@"返回");
        else{
            show(8,_page==Guide || _page==Update?@"稍后":@"取消");
            show(9,_page==Guide?@(ui::importData):_page==Reports?@"确认上传":_page==Update?@"更新":@"选择文件");
        }
    }
}
- (void)home {
    _flow.DismissDetails();
    _page=Home;
    _saves=_overwrite=_withSaves=NO;
    [self refreshHomeStatus:YES];
}
- (void)refreshHomeStatus:(BOOL)resetFocus {
    auto error=DataReadinessError(_locations);
    _canResume=error.empty() && pal4::launcher::HasBackgroundSave(_locations.saveDirectory.parent_path());
    if(resetFocus || (_selection==Resume && !_canResume))_selection=_canResume?Resume:Play;
    NSDictionary *attrs=[NSFileManager.defaultManager attributesOfFileSystemForPath:
        @(_locations.saveDirectory.parent_path().c_str()) error:nil];
    NSString *freeSpace=[NSByteCountFormatter stringFromByteCount:[attrs[NSFileSystemFreeSize] longLongValue]
        countStyle:NSByteCountFormatterCountStyleFile];
    SetText(_storage,attrs?[NSString stringWithFormat:@"本机存储 · 可用 %@",freeSpace]:@"本机存储");
    NSString *status=error.empty()?@"游戏数据已就绪。":@(error.c_str());
#ifdef PAL4_IOS
    if (!error.empty() && !DocumentsShared())
        status=[status stringByAppendingString:@"。文件共享未开启，请从「下载」选择 .pal4data。"];
#endif
    SetText(_message,status);
    [self refresh];
}
- (void)scrollReader:(CGFloat)offset {
    CGFloat limit=std::max<CGFloat>(0,CGRectGetHeight(_document.frame)-CGRectGetHeight(_reader.bounds));
    CGFloat y=0;
#ifdef PAL4_IOS
    if(offset)y=std::clamp(_reader.contentOffset.y+offset,CGFloat(0),limit);
    _reader.contentOffset=CGPointMake(0,y);
#else
    if(offset)y=std::clamp(_reader.contentView.bounds.origin.y+offset,CGFloat(0),limit);
    [_document scrollPoint:NSMakePoint(0,y)];
#endif
}
- (void)dialog:(Page)page title:(NSString *)title hint:(NSString *)hint {
    _page=page;
    if(page==ImportMenu)_selection=ui::dataIndex(!_locations.publish);
    else _selection=page==Data || page==Saves?0:8;
    SetText(_title,title);SetText(_hint,hint);[self refresh];[self scrollReader:0];
}
- (void)pickData:(BOOL)saves {
    _saves=saves;_withSaves=_overwrite=NO;
    NSString *dataHint=@"请选择自己制作的 .pal4data 文件。若只需要游戏资源，保持下方选项关闭。";
#ifdef PAL4_IOS
    dataHint=@"轻点 .pal4data 文件，系统会先复制再导入。大文件可能需要等待，请预留复制和解包空间。";
    if (DocumentsShared())
        dataHint=[dataHint stringByAppendingFormat:@"通过 USB 传入的文件请在「我的 iPhone」下的「%@」文件夹中选择。",SharedFolderName()];
#endif
    [self dialog:saves?Saves:Data title:saves?@(ui::importSaves):@(ui::importData)
        hint:saves?@"请选择制作器生成的 .pal4save 存档包。默认跳过已有槽位，不改动游戏资源。":dataHint];
}
- (void)pollPad {
    [_lan poll];
    if([_lan presenting])return;
    if(_page==Home && [_lan busy] && !self.busy){SetText(_message,[_lan status]);[self layoutMenu];}
    if(!_theme){
        BOOL light=[self systemLight];
        if(light!=_systemLight){_systemLight=light;[self refresh];}
    }
    if(_crash && _page==Home && !self.busy){
        const auto& p=ui::palette(_theme,_systemLight);
        auto ms=static_cast<unsigned long long>(NSProcessInfo.processInfo.systemUptime*1000);
        // The timer only animates the prompt. Nothing is sent without confirmation.
        _buttons[SendReport].layer.backgroundColor=Tint(ui::warningFill(p,ms)).CGColor;
    }
    if(_flow.State().phase==Phase::Downloading && _task){
        auto total=_flow.State().update.size;
        auto done=std::max<int64_t>(0,_task.countOfBytesReceived);
        _flow.ReportProgress(done,total);
        int value=total?int(100*_flow.State().done/total):0;
        if(value!=_percent){
            _percent=value;
            SetText(_title,[NSString stringWithFormat:@"正在下载更新  ·  %d%%",value]);
            [self layoutMenu];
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
    if(self.busy || _picking || self.started)return;
#ifdef PAL4_IOS
    if(self.presentedViewController)return;
#endif
    CGFloat scroll=pad.rightThumbstick.yAxis.value;
    [self input:down scroll:-scroll*12];
}
- (void)reveal:(View *)view {
    if(view.superview!=_content)return;
#ifdef PAL4_IOS
    [_body scrollRectToVisible:CGRectInset(view.frame,0,-4) animated:NO];
#else
    [_content scrollRectToVisible:CGRectInset(view.frame,0,-4)];
#endif
}
- (void)input:(int)down scroll:(CGFloat)deltaY {
    if(self.busy || _picking || self.started)return;
    if(_settings){[_settings input:down scroll:deltaY];return;}
    if(std::abs(deltaY)>3){
        if(_page!=Home)[self scrollReader:deltaY];
        else {
            CGFloat limit=std::max<CGFloat>(0,_content.frame.size.height-_body.bounds.size.height);
#ifdef PAL4_IOS
            _body.contentOffset=CGPointMake(0,std::clamp(_body.contentOffset.y+deltaY,CGFloat(0),limit));
#else
            [_content scrollPoint:NSMakePoint(0,std::clamp(_body.contentView.bounds.origin.y+deltaY,CGFloat(0),limit))];
#endif
        }
    }
    if(!down)return;
    NSArray<Button *> *items=_page==Home?_buttons:_choices;
    if(down&51){
        int delta=(down&17)?-1:1;
        NSInteger index=_selection;
        if(_page==Home){
            index=Target(int(index),(down&48)?delta:0,(down&3)?delta:0,
                {bool(_crash),bool(items[CheckVersion].enabled),
                 bool(!items[NewVersion].hidden && items[NewVersion].enabled),CanExit,bool(_canResume),bool(_arrangement)});
            if(!items[index].enabled || items[index].hidden)index=Theme;
        }else{
            NSInteger count=NSInteger(items.count);
            for(NSInteger i=0;i<count;++i){
                index=(index+delta+count)%count;
                if(items[index].enabled && !items[index].hidden)break;
            }
        }
        _selection=index;[self refresh];
        if(_page==Home)[self reveal:items[index]];
        else if(items[index].superview==_document){
#ifdef PAL4_IOS
            [_reader scrollRectToVisible:items[index].frame animated:NO];
#else
            [_document scrollRectToVisible:items[index].frame];
#endif
        }
    }else if(down&4) [self tapped:items[_selection]];
    else if((down&8) && _page!=Home) [self back];
}
- (void)showAbout:(BOOL)credits {
    _credits=credits;
    [self dialog:About title:@(ui::aboutLabel) hint:pal4::apple::AboutText(
        Port,Version(),@(PAL4_CORE_VERSION),@(PAL4_BUILD_DAY),@(PAL4_BUILD_REV),credits)];
}
- (void)back {
    if(_page==About && _credits)[self showAbout:NO];
    else if(_page==Data || _page==Saves)[self showImports];
    else [self home];
}
- (void)showImports {
    NSString *hint=_locations.publish?@"选择 .pal4data 导入游戏数据，或用 .pal4save 迁移存档。":
        @"此版本已内置游戏资源，可直接导入或导出 .pal4save 存档包。";
    [self dialog:ImportMenu title:@(ui::homeItem(ui::HomeAction::Data).title)
        hint:[hint stringByAppendingFormat:@"\n%@  %@",@(ui::saveExportAction),@(ui::saveExportHint)]];
}
- (void)exportSaves {
    [self home];
    _exporting=YES;
    _percent=0;
    SetText(_message,@"正在打包存档…");
    [self refresh];[self reveal:_status];
    pal4::apple::ExportSaves(self,_locations,^(int percent){
        self->_percent=percent;
        SetText(self->_message,[NSString stringWithFormat:@"正在导出存档  ·  %d%%",percent]);
        [self layoutMenu];
    },^(NSString *message){
        self->_exporting=NO;
        SetText(self->_message,message);
        [self refresh];[self reveal:self->_status];
    });
}
- (void)showSettings {
    _page=Settings;
    _settings=[PAL4SettingsView new];
    _settings.frame=self.view.bounds;
    [self.view addSubview:_settings];
    __weak PAL4Launcher *weak=self;
#ifdef PAL4_IOS
    _settings.editPad=^{
        PAL4Launcher *owner=weak;
        if(owner && !owner.presentedViewController)
            pal4::ios::PresentPadEditor(owner,owner->_theme);
    };
#endif
    [_settings begin:^{
        PAL4Launcher *owner=weak;
        if(!owner)return;
        [owner->_settings removeFromSuperview];
        owner->_settings=nil;
        [owner home];
        owner->_selection=Options;
        [owner refresh];
        [owner reveal:owner->_buttons[Options]];
    }];
    [self refresh];
}
- (void)tapped:(Button *)sender {
    if (self.busy || _picking || self.started || _settings || !sender.enabled || sender.hidden) return;
    int i=int(sender.tag);
    if(_page!=Home){
        if(i==8){if(_page==About)[self home];else [self back];return;}
        _selection=i;
        if(_page==ImportMenu){
            if(i==2)[self exportSaves];
            else if(i==3)[_lan show];
            else [self pickData:ui::dataChoices.at(i).saves];
            return;
        }
        if(_page==About){
            if(i>=10)OpenSite(ui::contributors.at(i-10).url);
            else if(i==3)[self showAbout:!_credits];
            else if(i==0 || i==1)OpenSite(i==0?ui::github:ui::cnb);
            else {CopyGroup();SetText(_title,[NSString stringWithFormat:@"已复制 QQ 群号：%@",@(ui::qq)]);}
            return;
        }
        if(_page==Reports && i==0){[self home];[self share:_report sender:_buttons[SendReport]];return;}
        if(i!=9){
            if(_page==Saves)_overwrite=!_overwrite;
            else if(_page==Data)_withSaves=!_withSaves;
            [self refresh];return;
        }
        switch(_page){
        case Guide:[self pickData:NO];return;
        case Data: case Saves:
            _page=Home;_selection=Play;[self refresh];[self choose:_saves];return;
        case Reports:[self home];[self uploadReport];return;
        case Update:[self download];return;
        default:return;
        }
    }
    switch(i){
    case Resume: case Play:{
        auto error=DataReadinessError(_locations);
        if(!error.empty()){
            [self dialog:Guide title:@"需要导入游戏数据" hint:
                pal4::apple::DataErrorText(error.c_str())];
            return;
        }
        if(i==Resume && !pal4::launcher::HasBackgroundSave(_locations.saveDirectory.parent_path())){
            [self home];SetText(_message,@"恢复点已不可用，请启动游戏后读取普通存档。");return;
        }
        if(![_lan pause]){SetText(_message,@"无法暂停局域网传输，请稍后重试。");return;}
        appleSettings.continueBackground=i==Resume;
        self.started=YES;
#ifndef PAL4_IOS
        [NSApp stopModal];
#endif
        break;
    }
    case Options:[self showSettings];break;
    case Imports:[self showImports];break;
    case ShowAbout:[self showAbout:NO];break;
    case ShowHelp:[self dialog:Help title:@(ui::helpLabel) hint:@(ui::help)];break;
#ifndef PAL4_IOS
    case Quit:[NSApp stopModal];break;
#endif
    case SendReport:
        [self dialog:Reports title:@(ui::upload) hint:
            @"上次运行中断，也可能是系统回收了应用。报告包含设备与内存信息、加载状态和部分日志，不含存档或截图。\n"
             "仅在你确认后上传。也可以先导出查看。"];
        break;
    case Theme:
        _theme=ui::nextTheme(_theme);[Prefs() setInteger:_theme forKey:ThemeKey];
        _systemLight=[self systemLight];_selection=Theme;[self refresh];break;
    case CheckVersion:[self checkUpdates:YES];break;
    case NewVersion:[self updateDetails];break;
    }
}
- (void)uploadReport {
    if(!_crash || self.busy)return;
    _uploading=YES;[self refresh];SetText(_message,@"正在上传崩溃记录…");
    __weak PAL4Launcher *weak=self;
    pal4::apple::UploadReport(_report,^(BOOL ok,NSString *message){
        PAL4Launcher *owner=weak;
        if(!owner || owner.started)return;
        owner->_uploading=NO;
        owner->_crash=!ok && pal4::apple::HasPendingReport(owner->_report);
        SetText(owner->_message,message ?: (ok?@"崩溃记录已上传。":@"上传失败，请重试。"));
        [owner refresh];
    });
}
- (void)choose:(BOOL)saves {
    _saves=saves;
    if (!saves && !_locations.publish) {
        SetText(_message,@"本版本使用内置资源，只支持单独导入存档。");return;
    }
    _picking=YES;
#ifdef PAL4_IOS
    // Sharing our Documents directory says nothing about opening a provider's
    // file in place. Ask iOS to deliver a local copy for both package types.
    UIDocumentPickerViewController *picker=[[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:@[UTTypeData] asCopy:YES];
    picker.delegate=self;
    [self presentViewController:picker animated:YES completion:nil];
#else
    NSURL *file=pal4::macos::ChoosePackage(saves);
    _picking=NO;
    if (file) [self importPackage:file];
#endif
}
#ifdef PAL4_IOS
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller { _picking=NO; }
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    _picking=NO;
    if (urls.count)[self importPackage:urls.firstObject];
}
#else
- (BOOL)windowShouldClose:(NSWindow *)window {
    if (self.busy || _picking) return NO;
    [NSApp stopModal];return NO;
}
#endif
- (void)importPackage:(NSURL *)url {
    if (self.busy || self.started) return;
#ifdef PAL4_IOS
    // A provider URL or a transfer in Documents always belongs to the user.
    const bool temporaryCopy=IsTemporaryCopy(url);
#endif
    if (![url.pathExtension.lowercaseString isEqualToString:_saves?@"pal4save":@"pal4data"]){
#ifdef PAL4_IOS
        if (temporaryCopy) unlink(url.fileSystemRepresentation);
#endif
        SetText(_message,_saves?@"请选择 .pal4save 存档包。":@"请选择 .pal4data 资源包。");return;
    }
    BOOL cancelCheck=self.checking;
    if(!_flow.BeginImport(_withSaves))return;
    if(![_lan pause]){_flow.FinishImport("局域网传输未停止");SetText(_message,@"无法暂停局域网传输，请稍后重试。");return;}
    if(cancelCheck){++_checkSerial;[_task cancel];_task=nil;}
    _percent=0;[self refresh];[self reveal:_status];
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
                                self->_flow.ReportProgress(done,total);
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
                        auto missing=DataReadinessError(self->_locations);
                        if(!missing.empty())throw std::runtime_error(missing);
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
                self->_flow.FinishImport((failure ?: error.localizedDescription).UTF8String ?: "");
                [self->_lan resume];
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
    pal4::macos::RevealFile(file);
#endif
}
- (void)begin {
#ifdef PAL4_IOS
    if (_locations.publish && DocumentsShared()) {
        // Keep the shared folder visible in Files without scanning for packages.
        NSURL *documents=[NSFileManager.defaultManager URLForDirectory:NSDocumentDirectory
            inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
        if (documents) {
            NSURL *guide=[documents URLByAppendingPathComponent:@"OpenPAL4-导入说明.txt"];
            NSString *text=@"将 .pal4data 文件放在本目录，无需解压。打开启动器，点「数据与存档」→「导入游戏数据」→「选择文件」，手动选择资源包。确认导入成功后可删除传入的资源包。\n";
            [[text dataUsingEncoding:NSUTF8StringEncoding] writeToURL:guide options:NSDataWritingWithoutOverwriting error:nil];
        }
    }
#endif
#ifndef PAL4_IOS
    __weak PAL4Launcher *weak=self;
    _keyMonitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *event) {
        PAL4Launcher *owner=weak;
        if(!owner || owner->_picking || owner.busy || event.window!=owner.view.window ||
           event.window.attachedSheet || (event.modifierFlags & NSEventModifierFlagCommand))return event;
        int down=0;
        switch(event.keyCode){
            case 126:down=1;break; case 125:down=2;break;
            case 36:case 76:down=4;break; case 53:down=8;break;
            case 123:down=16;break; case 124:down=32;break;
            default:return event;
        }
        if(!event.isARepeat || !(down&12))[owner input:down scroll:0];
        return nil;
    }];
#endif
    [self checkUpdates:NO];
}
- (void)finish {
#ifndef PAL4_IOS
    if(_keyMonitor)[NSEvent removeMonitor:_keyMonitor];
#endif
    [_timer invalidate];[_task cancel];[_lan pause];_lan=nil;
}
- (void)checkUpdates:(BOOL)manual {
    if(self.checking || self.busy)return;
    if(!pal4::apple::ManifestURL(pal4::apple::UpdatePlatform)){
        if(manual)SetText(_message,@"此版本未配置在线更新。");
        return;
    }
    if(!_flow.BeginCheck())return;
    NSUInteger serial=++_checkSerial;
    if(manual)SetText(_message,@"正在检查更新…");
    [self refresh];
    __weak PAL4Launcher *weak=self;
    _task=pal4::apple::UpdateTask(nil, ^(NSURL *file, NSDictionary *manifest, NSInteger status) {
        NSInteger installed=[NSBundle.mainBundle.infoDictionary[@"CFBundleVersion"] integerValue];
        dispatch_async(dispatch_get_main_queue(), ^{
            PAL4Launcher *owner=weak;
            if(!owner || owner.started || serial!=owner->_checkSerial)return;
            bool available=pal4::apple::UpdateAvailable(manifest,installed);
            pal4::launcher::Update info;
            if(available){
                info.version=[manifest[@"portVersion"] UTF8String];
                info.notes=[manifest[@"releaseNotes"] UTF8String];
                info.size=[manifest[@"size"] unsignedLongLongValue];
            }
            bool failed=!manifest && status!=404;
            if(!owner->_flow.FinishCheck(std::move(info),available,failed?"检查更新失败，请稍后重试。":""))return;
            owner->_task=nil;
            if(!failed)owner->_asset=available?manifest:nil;
            if(owner->_page==Home && !owner->_asset && owner->_selection==NewVersion)owner->_selection=CheckVersion;
            [owner refresh];
            if(!manual || owner->_page!=Home || owner.busy || owner->_picking)return;
            if(failed)SetText(owner->_message,@(owner->_flow.State().message.c_str()));
            else if(owner->_asset)[owner updateDetails];
            else if(status==404)SetText(owner->_message,@"该平台暂未发布更新。");
            else SetText(owner->_message,@"未发现适用于此设备的新版本。");
        });
    });
    [_task resume];
}
- (void)updateDetails {
    if(!_asset || !_flow.ShowUpdateDetails())return;
    NSString *size=[NSByteCountFormatter stringFromByteCount:[_asset[@"size"] longLongValue] countStyle:NSByteCountFormatterCountStyleFile];
#ifdef PAL4_IOS
    NSString *install=@"可交给 SideStore / AltStore Classic 自签，或保存 IPA 手动安装。";
#else
    NSString *install=@"点「更新」后将校验、替换应用并重新启动。存档及游戏数据不变。";
#endif
    NSString *core=[_asset[@"coreVersion"] length]
        ? [NSString stringWithFormat:@"  ·  核心 %@",_asset[@"coreVersion"]] : @"";
    [self dialog:Update title:@"发现新版本" hint:[NSString stringWithFormat:@"版本 %@ (c%@)%@  ·  %@\n%@\n%@",
        _asset[@"portVersion"],_asset[@"versionCode"],core,size,install,_asset[@"releaseNotes"]]];
}
- (void)download {
    NSDictionary *asset=_asset;
    if(!asset || self.busy || !_flow.BeginDownload())return;
    _percent=0;SetText(_title,@"正在下载更新  ·  0%");[self refresh];
    __weak PAL4Launcher *weak=self;
    _task=pal4::apple::UpdateTask(asset, ^(NSURL *file, NSDictionary *verified, NSInteger status) {
        NSURL *result=nil;
        if(file && verified){
            NSURL *folder=[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
            folder=[folder URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
            NSURL *target=[folder URLByAppendingPathComponent:asset[@"file"]];
            if([NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil] &&
               [NSFileManager.defaultManager moveItemAtURL:file toURL:target error:nil])result=target;
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            PAL4Launcher *owner=weak;
            if(!owner || owner.started)return;
            owner->_task=nil;
            if(!result){
                owner->_flow.FinishDownload("下载或校验失败，请重试。");
                [owner home];
                SetText(owner->_message,@(owner->_flow.State().message.c_str()));return;
            }
#ifdef PAL4_IOS
            owner->_flow.FinishDownload();
            [owner home];
            SetText(owner->_message,@"已验证安装包，请手动完成安装。");
            pal4::ios::PresentSelfSignedUpdate(owner,owner->_buttons[NewVersion],result,verified);
            owner->_flow.CancelInstall();
#else
            // Keep the launcher busy through staging and the atomic handoff:
            // neither a game start nor a close may race the bundle exchange.
            owner->_percent=100;
            SetText(owner->_title,@"正在验证并安装更新…");
            [owner layoutMenu];
            using pal4::macos::UpdateResult;
            pal4::macos::InstallUpdate(result,asset,^(UpdateResult outcome,NSURL *file){
                if(outcome==UpdateResult::relaunched){
                    owner->_flow.FinishDownload();
                    [NSApp stopModal]; // The old launcher exits without starting the game.
                    return;
                }
                if(outcome==UpdateResult::recovery){
                    pal4::macos::RevealFile(file);
                    NSAlert *alert=[NSAlert new];
                    alert.messageText=@"新版启动失败，无法自动恢复";
                    alert.informativeText=[NSString stringWithFormat:@"旧版已保留，请手动恢复：%@",file.path];
                    [alert runModal];[NSApp stopModal];return;
                }
                owner->_flow.FinishDownload("自动安装未完成");
                [owner home];
                NSString *message=outcome==UpdateResult::invalid?@"应用校验失败，未安装。请重新下载。":
                    outcome==UpdateResult::rolledBack?@"新版未能启动，已恢复旧版。可在 Finder 中手动安装。":
                    @"无法自动替换，请关闭其他实例或在 Finder 中手动安装。";
                SetText(owner->_message,message);
                if(file)pal4::macos::RevealFile(file);
            });
#endif
        });
    });
    [_task resume];
}
@end

namespace pal4::apple {
bool PresentLauncher(const DataLocations& locations,void *scene) {
    @autoreleasepool {
#ifndef PAL4_IOS
        static dispatch_once_t launchOnce;
        dispatch_once(&launchOnce, ^{
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            [NSApp finishLaunching];
        });
        if (@available(macOS 14.0,*)) [NSApp activate];
        else [NSApp activateIgnoringOtherApps:YES];
#endif
        LoadSettings(Version().UTF8String);
        appleSettings.continueBackground=false;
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
        window.styleMask=NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable;
        window.contentMinSize=NSMakeSize(360,320);
        window.title=@(ui::title);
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
