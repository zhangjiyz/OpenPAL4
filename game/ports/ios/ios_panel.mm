#import <UIKit/UIKit.h>
#include "../apple/apple_player.h"
#include "../apple/story_speed_hint.h"
#include "core/session/party_debug_actions.h"
#include <SDL_syswm.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace pal4::vulkan { std::uint32_t AndroidPresentedFrameCount() noexcept; }

using namespace pal4::sdl_game;
namespace {
// Mirror VulkanActivity.DebugMenu in UIKit points, independent of the Metal
// drawable's resolution. Both the UIKit event pump and SDL_main run on main.
constexpr CGFloat HandleSize = 32, HoldSize = 64, Row = 36, Slop = 8;
constexpr double HoldSeconds = .8;
enum Item { Feedback, Title, Advance, AutoSpeed, Fps, Graph, Hp, Rage, Mana, Money, Lock, Chase, Lethal, Collapse };

CGRect PanelSafeFrame(UIView *view) {
    const CGRect bounds = view.bounds;
    UIEdgeInsets insets = view.safeAreaInsets;
    // SDL can have landscape bounds while UIKit still reports the portrait
    // notch and home indicator insets. Keep either landscape orientation safe.
    if (view.traitCollection.userInterfaceIdiom == UIUserInterfaceIdiomPhone &&
        bounds.size.width > bounds.size.height && !insets.left && !insets.right) {
        const UIEdgeInsets window = view.window.safeAreaInsets;
        const CGFloat top = MAX(insets.top, window.top);
        const CGFloat bottom = MAX(insets.bottom, window.bottom);
        const CGFloat cutout = top > 0 && bottom > 0 ? MAX(top, bottom) : 0;
        insets.left = MAX(window.left, cutout);
        insets.right = MAX(window.right, cutout);
    }
    return UIEdgeInsetsInsetRect(bounds, insets);
}

struct {
    bool feedback{}, title{}, locked{}, noChase{}, oneHit{}, story{}, fast{};
    std::uint64_t movie{}, skip{};
    float hudWidth{}, hudHeight{};
} state;
pal4::portable::PartyDebugQueue debug;

UIColor *Color(unsigned argb) {
    return [UIColor colorWithRed:((argb >> 16) & 255) / 255. green:((argb >> 8) & 255) / 255.
                            blue:(argb & 255) / 255. alpha:(argb >> 24) / 255.];
}
UILabel *Label(NSString *text, CGFloat size, unsigned color) {
    UILabel *label = [UILabel new];
    label.text = text;
    label.textColor = Color(color);
    label.font = [UIFont systemFontOfSize:size];
    label.userInteractionEnabled = NO;
    return label;
}
void Stroke(UIBezierPath *path, CGFloat width, unsigned argb) {
    [Color(argb) setStroke];
    path.lineWidth = width;
    path.lineCapStyle = kCGLineCapRound;
    path.lineJoinStyle = kCGLineJoinRound;
    [path stroke];
}
bool Enabled(Item item) {
    switch (item) {
        case Advance: return appleSettings.advance;
        case AutoSpeed: return appleSettings.speed;
        case Fps: return appleSettings.fps;
        case Graph: return appleSettings.graph;
        case Chase: return state.noChase;
        case Lethal: return state.oneHit;
        default: return false;
    }
}
}

// The panel consumes touches in its padding as well as on buttons. Outside
// the panel the game view must remain the original recipient of each touch.
@interface PAL4MenuButton : UIControl
@property(nonatomic, strong) UILabel *caption;
@property(nonatomic) BOOL option;
- (instancetype)initWithItem:(Item)item title:(NSString *)title;
- (void)refresh;
@end

@implementation PAL4MenuButton
- (instancetype)initWithItem:(Item)item title:(NSString *)title {
    if ((self = [super initWithFrame:CGRectZero])) {
        self.tag = item;
        _option = item == Advance || item == AutoSpeed || item == Fps || item == Graph ||
                  item == Chase || item == Lethal;
        self.opaque = NO;
        self.clipsToBounds = YES;
        self.layer.cornerRadius = 9;
        self.backgroundColor = _option ? UIColor.clearColor : Color(0xff233e49);
        _caption = Label(title, 12, 0xffedf8fa);
        _caption.adjustsFontSizeToFitWidth = YES;
        _caption.minimumScaleFactor = 10. / 12;
        _caption.textAlignment = _option ? NSTextAlignmentLeft : NSTextAlignmentCenter;
        [self addSubview:_caption];
        self.isAccessibilityElement = YES;
        [self refresh];
    }
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat inset = _option ? 32 : 3;
    _caption.frame = CGRectMake(inset, 0, MAX(0, self.bounds.size.width - inset - (_option ? 0 : 3)),
                                self.bounds.size.height);
}
- (void)refresh {
    if (self.tag == Lock) {
        _caption.text = state.locked ? @"取消锁血" : @"锁血 100";
        _caption.textColor = Color(state.locked ? 0xffffd584 : 0xffedf8fa);
    }
    self.accessibilityLabel = _caption.text;
    self.accessibilityTraits = UIAccessibilityTraitButton |
        (Enabled(Item(self.tag)) ? UIAccessibilityTraitSelected : UIAccessibilityTraitNone);
    [self setNeedsDisplay];
}
- (void)drawRect:(CGRect)rect {
    if (!_option) return;
    CGFloat y = CGRectGetMidY(self.bounds);
    UIBezierPath *box = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(8, y-8, 16, 16) cornerRadius:1.5];
    Stroke(box, 2, 0xff8ce6cc);
    if (Enabled(Item(self.tag))) {
        [Color(0xff8ce6cc) setFill];
        [box fill];
        UIBezierPath *check = [UIBezierPath bezierPath];
        [check moveToPoint:CGPointMake(10, y)];
        [check addLineToPoint:CGPointMake(14, y+4)];
        [check addLineToPoint:CGPointMake(22, y-4)];
        Stroke(check, 2, 0xff13232d);
    }
}
- (BOOL)beginTracking:(UITouch *)touch withEvent:(UIEvent *)event {
    CGPoint point = [touch locationInView:self];
    UIView *ripple = [[UIView alloc] initWithFrame:CGRectMake(0,0,2,2)];
    ripple.userInteractionEnabled = NO;
    ripple.center = _option ? CGPointMake(16, CGRectGetMidY(self.bounds)) : point;
    ripple.layer.cornerRadius = 1;
    ripple.backgroundColor = Color(0x668ce6cc);
    [self insertSubview:ripple belowSubview:_caption];
    CGFloat radius = _option ? 18 : hypot(self.bounds.size.width, self.bounds.size.height);
    [UIView animateWithDuration:.27 animations:^{
        ripple.transform = CGAffineTransformMakeScale(radius, radius);
        ripple.alpha = 0;
    } completion:^(BOOL finished){ [ripple removeFromSuperview]; }];
    return YES;
}
@end

@interface PAL4MenuHandle : UIControl {
    CGPoint _down, _origin;
    CGFloat _displayedY;
    BOOL _dragging, _handleDown;
}
@property(nonatomic) BOOL expanded;
- (void)cancelDrag;
@end

@implementation PAL4MenuHandle
- (instancetype)init {
    if ((self = [super initWithFrame:CGRectMake(0,0,HandleSize,HandleSize)])) {
        self.opaque = NO;
        self.multipleTouchEnabled = YES;
        self.isAccessibilityElement = YES;
        self.accessibilityTraits = UIAccessibilityTraitButton;
    }
    return self;
}
- (void)drawRect:(CGRect)rect {
    bool gold = state.locked || state.noChase || state.oneHit;
    [Color(gold ? 0xe6985713 : 0xbb142d35) setFill];
    [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(5,5,22,22)] fill];
    CGFloat dir = (appleSettings.position <= .5f) != _expanded ? 1 : -1;
    UIBezierPath *arrow = [UIBezierPath bezierPath];
    [arrow moveToPoint:CGPointMake(16 - 2*dir, 11)];
    [arrow addLineToPoint:CGPointMake(16 + 3*dir, 16)];
    [arrow addLineToPoint:CGPointMake(16 - 2*dir, 21)];
    Stroke(arrow, 2.5, gold ? 0xffffdc80 : 0xffebfffa);
}
- (void)cancelDrag {
    if (!_handleDown) return;
    _handleDown = NO;
    appleSettings.position = _origin.x;
    appleSettings.height = _origin.y;
    [self.superview setNeedsLayout];
}
- (void)beginAt:(CGPoint)point {
    _handleDown = YES;
    _dragging = NO;
    _down = point;
    _origin = CGPointMake(appleSettings.position, appleSettings.height);
    CGRect safe = PanelSafeFrame(self.superview);
    _displayedY = (self.frame.origin.y-safe.origin.y) / MAX(1, safe.size.height-HandleSize);
}
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if ([event touchesForView:self].count != 1) { [self cancelDrag]; return; }
    [self beginAt:[touches.anyObject locationInView:self.superview]];
}
- (void)moveTo:(CGPoint)point ending:(BOOL)ending {
    if (!_handleDown) return;
    CGFloat dx = point.x - _down.x, dy = point.y - _down.y;
    if (dx*dx + dy*dy > Slop*Slop) _dragging = YES;
    if (_dragging) {
        CGRect safe = PanelSafeFrame(self.superview);
        appleSettings.position = std::clamp(_origin.x + dx / MAX(1, safe.size.width-HandleSize), 0., 1.);
        appleSettings.height = std::clamp(_displayedY + dy / MAX(1, safe.size.height-HandleSize), 0., 1.);
        [self.superview setNeedsLayout];
    }
    if (!ending) return;
    _handleDown = NO;
    if (_dragging) SavePanelSettings();
    else [self sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
}
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self moveTo:[touches.anyObject locationInView:self.superview] ending:NO];
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self moveTo:[touches.anyObject locationInView:self.superview] ending:YES];
}
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self cancelDrag]; }
- (BOOL)accessibilityActivate {
    [self sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
    return YES;
}
@end

// A press belongs to one movie id or one continuous period of eligibility for
// story fast-forward. Releasing a submitted movie skip must not erase the request.
@interface PAL4HoldButton : UIControl {
    NSTimeInterval _start;
    StorySpeedHint _hint;
    CGFloat _progress;
    BOOL _holding, _submitted;
    UILabel *_label;
}
@property(nonatomic) uint64_t movie;
- (void)resetPress;
- (void)updateAt:(NSTimeInterval)now;
@end

@implementation PAL4HoldButton
- (instancetype)init {
    if ((self = [super initWithFrame:CGRectMake(0,0,HoldSize,HoldSize)])) {
        self.opaque = NO;
        self.isAccessibilityElement = YES;
        self.accessibilityTraits = UIAccessibilityTraitButton;
        _label = Label(@"10×", 19, 0xffffffff);
        _label.textAlignment = NSTextAlignmentCenter;
        _label.frame = self.bounds;
        [self addSubview:_label];
        self.movie = 0;
    }
    return self;
}
- (void)setMovie:(uint64_t)movie {
    [self resetPress];
    _movie = movie;
    _submitted = NO;
    _label.text = movie ? @"跳过" : @"10×";
    _label.font = [UIFont boldSystemFontOfSize:movie ? 16 : 19];
    _label.transform = movie ? CGAffineTransformIdentity : CGAffineTransformMakeScale(.5,.5);
    _label.alpha = movie ? 1 : 0;
    [self setNeedsDisplay];
    self.accessibilityLabel = movie ? @"长按跳过影片" : @"按住以十倍速推进剧情";
}
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent *)event {
    return hypot(p.x-32, p.y-32) <= 32;
}
- (BOOL)beginTrackingWithTouch:(UITouch *)touch withEvent:(UIEvent *)event {
    if (_submitted || (!_movie && !state.story)) return NO;
    _start = NSProcessInfo.processInfo.systemUptime;
    _holding = YES;
    if (!_movie) {
        _label.alpha = 1;
        [self setNeedsDisplay];
    }
    return YES;
}
- (BOOL)continueTrackingWithTouch:(UITouch *)touch withEvent:(UIEvent *)event {
    if ([self pointInside:[touch locationInView:self] withEvent:event]) return YES;
    [self resetPress];
    return NO;
}
- (void)resetPress {
    if (_holding && !_movie) _hint.Reveal(NSProcessInfo.processInfo.systemUptime);
    _holding = NO;
    _progress = 0;
    state.fast = false;
    [self setNeedsDisplay];
}
- (void)endTrackingWithTouch:(UITouch *)touch withEvent:(UIEvent *)event { [self resetPress]; }
- (void)cancelTrackingWithEvent:(UIEvent *)event { [self resetPress]; }
- (void)updateAt:(NSTimeInterval)now {
    if (!_movie && !self.hidden && !_holding) {
        const CGFloat opacity = _hint.Opacity(now);
        if (_label.alpha != opacity) {
            _label.alpha = opacity;
            [self setNeedsDisplay];
        }
    }
    if (!_holding || _submitted || state.fast) return;
    _progress = std::clamp((now-_start)/HoldSeconds, 0., 1.);
    if (_progress >= 1) {
        if (_movie && _movie == state.movie) {
            _submitted = YES;
            state.skip = _movie;
        } else if (!_movie && state.story && !state.movie) {
            state.fast = true;
        }
    }
    [self setNeedsDisplay];
}
- (void)drawRect:(CGRect)rect {
    // Only scale and fade the artwork. An invisible UIControl wouldn't hit-test.
    if (!_movie) {
        if (_label.alpha <= 0) return;
        CGContextRef context = UIGraphicsGetCurrentContext();
        CGContextSetAlpha(context, _label.alpha);
        CGContextTranslateCTM(context, HoldSize / 4, HoldSize / 4);
        CGContextScaleCTM(context, .5, .5);
    }
    CGRect ring = CGRectInset(self.bounds,3,3);
    UIBezierPath *circle = [UIBezierPath bezierPathWithOvalInRect:ring];
    [Color((_submitted || state.fast) ? 0xeb4a341d : 0xd01c2028) setFill];
    [circle fill];
    Stroke(circle, 3, 0x55ffffff);
    if (_progress > 0) {
        UIBezierPath *arc = [UIBezierPath bezierPathWithArcCenter:CGPointMake(32,32) radius:29
            startAngle:-M_PI_2 endAngle:-M_PI_2 + 2*M_PI*_progress clockwise:YES];
        Stroke(arc, 3, 0xffffd98d);
    }
}
@end

@interface PAL4FrameRate : UIView {
    std::vector<float> _history;
    NSTimeInterval _last;
    uint32_t _frames;
    UILabel *_label;
}
- (void)configure:(BOOL)visible;
- (void)sampleAt:(NSTimeInterval)now;
@end
@implementation PAL4FrameRate
- (instancetype)init {
    if ((self = [super initWithFrame:CGRectZero])) {
        self.userInteractionEnabled = NO;
        self.accessibilityElementsHidden = YES;
        self.backgroundColor = Color(0x99000000);
        self.opaque = NO;
        _label = Label(@"— FPS", 14, 0xffffffff);
        [self addSubview:_label];
    }
    return self;
}
- (void)configure:(BOOL)visible {
    self.hidden = !visible || !(appleSettings.fps || appleSettings.graph);
    _label.hidden = !appleSettings.fps;
    if (self.hidden) {
        _last = 0;
        _history.clear();
        _label.text = @"— FPS";
    }
    [self setNeedsDisplay];
    [self.superview setNeedsLayout];
}
- (CGSize)sizeThatFits:(CGSize)size {
    return CGSizeMake(14 + (appleSettings.graph ? 128 : ceil(_label.intrinsicContentSize.width)),
                      6 + (appleSettings.fps ? 17 : 0) + (appleSettings.graph ? 39 : 0));
}
- (void)layoutSubviews {
    [super layoutSubviews];
    _label.frame = CGRectMake(7,3,self.bounds.size.width-14,17);
}
- (void)sampleAt:(NSTimeInterval)now {
    if (self.hidden || (_last && now-_last < .5)) return;
    uint32_t frames = pal4::vulkan::AndroidPresentedFrameCount();
    if (_last) {
        float fps = (frames-_frames)/(now-_last);
        if (_history.size() == 60) _history.erase(_history.begin());
        _history.push_back(fps);
        _label.text = [NSString stringWithFormat:@"%.1f FPS",fps];
        [self.superview setNeedsLayout];
        [self setNeedsDisplay];
    }
    _frames = frames;
    _last = now;
}
- (void)drawRect:(CGRect)rect {
    if (!appleSettings.graph) return;
    int ceiling = 60;
    for (float v : _history) ceiling = std::max(ceiling, int(ceil(v/30))*30);
    CGFloat top = 3 + (appleSettings.fps ? 17 : 0) + 5;
    NSDictionary *attrs = @{NSFontAttributeName:[UIFont systemFontOfSize:9], NSForegroundColorAttributeName:Color(0xbbe4f1fa)};
    for (int i=0; i<3; ++i) {
        CGFloat y = top + 31*i/2.;
        [[NSString stringWithFormat:@"%d",ceiling*(2-i)/2] drawAtPoint:CGPointMake(7,y-6) withAttributes:attrs];
        UIBezierPath *grid = [UIBezierPath bezierPath];
        [grid moveToPoint:CGPointMake(28,y)];
        [grid addLineToPoint:CGPointMake(133,y)];
        Stroke(grid, 1, 0x55e4f1fa);
    }
    UIBezierPath *line = [UIBezierPath bezierPath];
    for (size_t i=0; i<_history.size(); ++i) {
        CGPoint p = CGPointMake(28 + 105*(60-_history.size()+i)/59., top + 31*(1-_history[i]/ceiling));
        if (i) [line addLineToPoint:p]; else [line moveToPoint:p];
        if (i+1 == _history.size()) {
            [Color(0xff8ce6cc) setFill];
            [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(p.x-1,p.y-1,2,2)] fill];
        }
    }
    Stroke(line, 1.5, 0xff8ce6cc);
}
@end

@interface PAL4FloatingPanel : UIView {
    PAL4MenuHandle *_arrow;
    UIControl *_menu;
    NSArray<NSArray<PAL4MenuButton *> *> *_rows;
    PAL4HoldButton *_hold;
    PAL4FrameRate *_fps;
    UIControl *_shade;
    UILabel *_tip;
    BOOL _paused, _feedback, _story;
}
- (void)updateWithFeedback:(BOOL)feedback;
- (void)pause:(BOOL)paused;
- (void)syncVisibility;
@end

@implementation PAL4FloatingPanel
- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        _fps = [PAL4FrameRate new];
        [self addSubview:_fps];
        // The menu and its handle must stay tappable over the story hold button.
        _hold = [PAL4HoldButton new];
        [self addSubview:_hold];
        _menu = [UIControl new];
        _menu.backgroundColor = Color(0xed13232d);
        _menu.layer.cornerRadius = 9;
        [self addSubview:_menu];
        _arrow = [PAL4MenuHandle new];
        [_arrow addTarget:self action:@selector(toggle) forControlEvents:UIControlEventPrimaryActionTriggered];
        [self addSubview:_arrow];

        auto button = [self](Item item, NSString *title) {
            PAL4MenuButton *b = [[PAL4MenuButton alloc] initWithItem:item title:title];
            [b addTarget:self action:@selector(activate:) forControlEvents:UIControlEventTouchUpInside];
            [self->_menu addSubview:b];
            return b;
        };
        PAL4MenuButton *autoSpeed = button(AutoSpeed,@"自动10倍速");
        autoSpeed.accessibilityHint = @"同时勾选自动剧情推进时生效";
        [autoSpeed addGestureRecognizer:[[UILongPressGestureRecognizer alloc]
            initWithTarget:self action:@selector(showHint:)]];
        _rows = @[@[button(Feedback,@"问题反馈"),button(Title,@"返回主界面"),button(Collapse,@"收起")],
                  @[button(Advance,@"自动剧情推进")], @[autoSpeed],
                  @[button(Fps,@"显示帧率"),button(Graph,@"帧率曲线")],
                  @[button(Hp,@"精 +100"),button(Rage,@"气 +100"),button(Mana,@"神 +100")],
                  @[button(Money,@"加钱 +1000"),button(Lock,@"锁血 100")],
                  @[button(Chase,@"怪物不再追击"),button(Lethal,@"1击毙命")]];
        for (int i=4; i<7; ++i)
            for (PAL4MenuButton *b in _rows[i]) b.hidden = !appleSettings.debug;
        [self syncVisibility];
    }
    return self;
}
- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event {
    UIView *target = [super hitTest:point withEvent:event];
    return target == self ? nil : target;
}
- (void)safeAreaInsetsDidChange {
    [super safeAreaInsetsDidChange];
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGRect safe = PanelSafeFrame(self);
    CGFloat w = safe.size.width, h = safe.size.height;
    if (w < HandleSize || h < HandleSize) return;
    CGFloat x = safe.origin.x + appleSettings.position*(w-HandleSize);
    CGFloat y = safe.origin.y + appleSettings.height*(h-HandleSize);
    // The minimap reports viewport fractions, not safe-area fractions.
    // Avoid it only while visible, retaining the user's saved drag position.
    CGFloat right = state.hudWidth*self.bounds.size.width + 6;
    CGFloat lower = state.hudHeight*self.bounds.size.height + 6;
    _fps.frame = (CGRect){CGPointMake(MAX(safe.origin.x+12,right),safe.origin.y+12),[_fps sizeThatFits:safe.size]};
    if (state.hudWidth > 0) {
        if (x < right) y = MAX(y,lower);
        if (!_fps.hidden && CGRectIntersectsRect(CGRectMake(x,y,HandleSize,HandleSize),_fps.frame))
            y = CGRectGetMaxY(_fps.frame)+6;
        y = MIN(y,CGRectGetMaxY(safe)-HandleSize);
    }
    _arrow.frame = CGRectMake(x,y,HandleSize,HandleSize);
    [_arrow setNeedsDisplay];
    int count = appleSettings.debug ? 7 : 4;
    CGFloat pw = MIN(appleSettings.debug ? 220 : 184, (w-HandleSize)/2);
    CGFloat ph = MIN(4 + count*Row,h);
    CGFloat px = appleSettings.position <= .5f ? x+HandleSize : x-pw;
    CGFloat py = std::clamp(y+(HandleSize-ph)/2, safe.origin.y, CGRectGetMaxY(safe)-ph);
    _menu.frame = CGRectMake(px,py,pw,ph);
    CGFloat rh = (ph-4)/count;
    for (int i=0; i<count; ++i) {
        NSArray<PAL4MenuButton *> *row = _rows[i];
        const CGFloat collapseWidth = 36;
        CGFloat col = i == 0 ? (pw-4-collapseWidth)/2 : (pw-4)/row.count;
        for (NSUInteger j=0; j<row.count; ++j) {
            CGFloat width = row[j].tag == Collapse ? collapseWidth : col;
            CGRect frame = CGRectMake(2+j*col,2+i*rh,width,rh);
            row[j].frame = row[j].option ? frame : CGRectInset(frame,2,2);
        }
    }
    _hold.frame = CGRectMake(CGRectGetMaxX(safe)-HoldSize-(_hold.movie ? 16 : 12),
                             safe.origin.y+(_hold.movie ? 14 : 12),HoldSize,HoldSize);
    if (_shade) {
        _shade.frame = self.bounds;
        _shade.subviews.firstObject.center = CGPointMake(CGRectGetMidX(safe),CGRectGetMidY(safe));
    }
}
- (void)syncVisibility {
    BOOL active = !_paused && !_shade;
    _arrow.hidden = !active || _feedback || state.movie;
    _menu.hidden = _arrow.hidden || !_arrow.expanded;
    if (_arrow.hidden) [_arrow cancelDrag];
    _arrow.accessibilityLabel = [NSString stringWithFormat:@"%@反馈、返回主界面、自动剧情推进、自动10倍速%@%@，可拖动",
        _arrow.expanded ? @"收起" : @"展开",appleSettings.debug ? @"与调试" : @"",state.locked ? @"，已锁血" : @""];
    [_arrow setNeedsDisplay];
    if (state.movie != _hold.movie) _hold.movie = state.movie;
    if (_story != state.story && !_hold.movie) [_hold resetPress];
    _story = state.story;
    _hold.hidden = !active || _feedback || (!state.movie && !_story);
    if (_hold.hidden) [_hold resetPress];
    [_fps configure:active];
    if (_menu.hidden) { [_tip removeFromSuperview]; _tip = nil; }
    [self setNeedsLayout];
}
- (void)showHint:(UILongPressGestureRecognizer *)gesture {
    if (gesture.state != UIGestureRecognizerStateBegan) return;
    [_tip removeFromSuperview];
    _tip = Label(gesture.view.accessibilityHint,12,0xffedf8fa);
    _tip.backgroundColor = Color(0xf013232d);
    _tip.textAlignment = NSTextAlignmentCenter;
    _tip.layer.cornerRadius = 6;
    _tip.clipsToBounds = YES;
    CGRect safe = PanelSafeFrame(self);
    _tip.frame = CGRectMake(CGRectGetMidX(safe)-101,CGRectGetMaxY(safe)-37,202,30);
    [self addSubview:_tip];
    UILabel *label = _tip;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2*NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        [label removeFromSuperview];
    });
}
- (void)toggle {
    _arrow.expanded = !_arrow.expanded;
    [self syncVisibility];
}
- (void)activate:(PAL4MenuButton *)button {
    switch (Item(button.tag)) {
        case Feedback: state.feedback = true; _arrow.expanded = NO; break;
        case Title: [self confirmReturn]; return;
        case Collapse: _arrow.expanded = NO; break;
        case Advance: appleSettings.advance = !appleSettings.advance; SavePanelSettings(); break;
        case AutoSpeed: appleSettings.speed = !appleSettings.speed; SavePanelSettings(); break;
        case Fps: appleSettings.fps = !appleSettings.fps; SavePanelSettings(); break;
        case Graph: appleSettings.graph = !appleSettings.graph; SavePanelSettings(); break;
        case Hp: debug.Submit(1); break;
        case Rage: debug.Submit(2); break;
        case Mana: debug.Submit(3); break;
        case Money: debug.Submit(7); break;
        case Lock: state.locked = !state.locked; debug.Submit(state.locked ? 4 : 5); break;
        case Chase: state.noChase = !state.noChase; debug.Submit(state.noChase ? 8 : 9); break;
        case Lethal: state.oneHit = !state.oneHit; debug.Submit(state.oneHit ? 10 : 11); break;
    }
    [button refresh];
    [self syncVisibility];
}
- (void)confirmReturn {
    if (_shade || _paused) return;
    _shade = [UIControl new];
    _shade.backgroundColor = Color(0x99000000);
    _shade.accessibilityViewIsModal = YES;
    [_shade addTarget:self action:@selector(dismissConfirmation) forControlEvents:UIControlEventTouchUpInside];
    UIControl *dialog = [[UIControl alloc] initWithFrame:CGRectMake(0,0,344,124)];
    dialog.backgroundColor = Color(0xff424242);
    dialog.layer.cornerRadius = 3;
    UILabel *message = Label(@"返回游戏主界面？未保存的进度将丢失。",16,0xffffffff);
    message.adjustsFontSizeToFitWidth = YES;
    message.frame = CGRectMake(24,18,296,36);
    [dialog addSubview:message];
    for (int i=0; i<2; ++i) {
        UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];
        b.frame = CGRectMake(i ? 236 : 155,68,i ? 100 : 80,48);
        [b setTitle:i ? @"返回主界面" : @"取消" forState:UIControlStateNormal];
        [b setTitleColor:Color(0xff80cbc4) forState:UIControlStateNormal];
        [b addTarget:self action:i ? @selector(returnToTitle) : @selector(dismissConfirmation)
            forControlEvents:UIControlEventTouchUpInside];
        [dialog addSubview:b];
    }
    [_shade addSubview:dialog];
    [self addSubview:_shade];
    [self syncVisibility];
}
- (void)dismissConfirmation {
    [_shade removeFromSuperview];
    _shade = nil;
    [self syncVisibility];
}
- (void)returnToTitle {
    if (_paused || !_shade) return;
    state.title = true;
    _arrow.expanded = NO;
    [self dismissConfirmation];
}
- (void)pause:(BOOL)paused {
    if (_paused == paused) return;
    _paused = paused;
    if (paused) [self dismissConfirmation]; else [self syncVisibility];
}
- (void)updateWithFeedback:(BOOL)feedback {
    if (_feedback != feedback || state.movie != _hold.movie || _story != state.story) {
        _feedback = feedback;
        [self syncVisibility];
    }
    NSTimeInterval now = NSProcessInfo.processInfo.systemUptime;
    [_hold updateAt:now];
    [_fps sampleAt:now];
}
@end

namespace pal4::sdl_game {
bool TakeAppleFeedbackRequest() { return std::exchange(state.feedback,false); }
bool StoryAutoAdvanceEnabled() noexcept { return appleSettings.advance; }
bool StoryAutoSpeedEnabled() noexcept { return appleSettings.speed; }
bool TakeReturnToTitleRequest() noexcept { return std::exchange(state.title,false); }
portable::PartyDebugActions TakePartyDebugActions() noexcept { return debug.Take(); }

struct ApplePanel::Impl {
    PAL4FloatingPanel *view;
    Impl() {
        state = {};
        debug.Reset();
        view = [[PAL4FloatingPanel alloc] initWithFrame:CGRectZero];
    }
    ~Impl() { [view removeFromSuperview]; state = {}; debug.Reset(); }
};
static __weak PAL4FloatingPanel *currentPanel;

ApplePanel::ApplePanel():impl(std::make_unique<Impl>()) { currentPanel = impl->view; }
ApplePanel::~ApplePanel() = default;
bool ApplePanel::HandleEvent(const SDL_Event& event,SDL_Window*) {
    if (event.type == SDL_APP_WILLENTERBACKGROUND ||
        (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST))
        [impl->view pause:YES];
    if (event.type == SDL_APP_DIDENTERFOREGROUND ||
        (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED))
        [impl->view pause:NO];
    return false; // UIKit has already intercepted just the touches on controls.
}
void ApplePanel::Draw(int,int,SDL_Window *window,bool feedbackOpen,bool) {
    // SDL swaps in a Metal view during Vulkan initialization. Attach to the
    // finished game view, never to the launcher or the temporary SDL view.
    if (!impl->view.window) {
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window,&info)) return;
        UIView *root = info.info.uikit.window.rootViewController.view;
        impl->view.frame = root.bounds;
        [root addSubview:impl->view];
    }
    [impl->view updateWithFeedback:feedbackOpen];
}
void ApplePlayerHost::ReserveHudCorner(float width, float height) {
    if (state.hudWidth == width && state.hudHeight == height) return;
    state.hudWidth = width;
    state.hudHeight = height;
    [currentPanel setNeedsLayout];
}
void ApplePlayerHost::PresentMovieSkip(std::uint64_t id) {
    if (state.movie == id) return;
    state.movie = id;
    state.skip = 0;
    state.fast = false;
    [currentPanel syncVisibility];
}
bool ApplePlayerHost::ConsumeMovieSkip(std::uint64_t id) {
    return id && id == state.movie && std::exchange(state.skip,0) == id;
}
void ApplePlayerHost::PresentStorySpeed(bool available) {
    if (state.story == available) return;
    state.story = available;
    state.fast = false;
    [currentPanel syncVisibility];
}
bool ApplePlayerHost::StorySpeedHeld() const { return state.fast && state.story && !state.movie; }
}
