static int gTapAction = 0;

static BOOL tapActionRun(int i) {
    static const char *pw[7] = { "TryToActivateHoverboard", "HandlePogostickPickedUp", "HandleMagnetPickedUp",
        "HandleJetpackPickedUp", "HandleSuperSneakersPickedUp", "HandleDoubleScorePickedUp", "HandleMysteryPowerupPickedUp" };
    if (i >= 0 && i < 7) return callPowerup(pw[i]);
    void *mo = cachedMotor();
    if (!mo) return NO;
    BOOL ok = NO;
    gMacFiring = YES;
    if (i == 7) ok = callOK(mJump, mo, NULL);
    else if (i == 8) ok = callOK(il2cpp_class_get_method_from_name(kMotor, "Dive", 0), mo, NULL);
    else {
        int v = i == 9 ? -1 : 1;
        void *a[1] = { &v };
        ok = callOK(il2cpp_class_get_method_from_name(kMotor, "ChangeLane", 1), mo, a);
    }
    gMacFiring = NO;
    return ok;
}

static NSArray<NSString *> *tapActions(void) {
    return @[@"Hoverboard", @"Pogostick", @"Magnet", @"Jetpack", @"Super sneakers", @"Double score",
             @"Mystery box", @"Jump", @"Dive / roll", @"Move left", @"Move right"];
}

// ---- Rail snap: 3-finger press moves the character onto the rail between two lanes ----
static BOOL gRailOn = NO, gRailRight = NO, gRailPullForced = NO, gRailBusy = NO;
static float gRailLaneW = 0;
static float gRailNudge = 0.04f;      // extra shift to the left, as a fraction of a lane
static float gRailYaw = 25.f;         // degrees the character faces to the right while on the rail
static BOOL gRailSnapped = NO;
static BOOL gNP2Bound = NO;           // 'No boundary impact' was switched on by the separate no-pullback switch
static BOOL gRailBounceEn = NO, gRailBounceRun = NO;   // menu switch / currently bouncing
static float gRailPace = 0.17f;                        // seconds per full up-and-down cycle
static int gBounceStep = 0, gBounceCalls = 0, gBounceFails = 0, gBouncePresses = 0;
static BOOL gRailHopMode = NO;       // YES = move the character up and down by position; NO (default) = game jump + dive
static float gRailHopH = 0, gHopBaseY = 0;
static float gHopUsedH = 0;
static CFTimeInterval gBounceNext = 0, gRailLastSnapT = 0;
static BOOL gRailUseX = NO;          // a custom X position is set
static float gRailCustomX = 0;
static float gRailSnapX = 0;
static BOOL gRailForced[3];           // NOPULL, GOD1, CLIPTRAIN were switched on by rail snap
static const int kRailFlags[3] = { F_NOPULL, F_GOD1, F_CLIPTRAIN };

static float railConfigWidth(void) {
    void *cfg = motorConfig();
    if (!cfg) return 0;
    void *k = il2cpp_object_get_class(cfg);
    static const char *names[] = { "LaneWidth", "LaneDistance", "LaneSize", "LaneSpacing",
        "DistanceBetweenLanes", "LaneSeparation", NULL };
    for (int i = 0; names[i]; i++) {
        void *f = il2cpp_class_get_field_from_name(k, names[i]);
        if (!f) continue;
        float v = 0;
        il2cpp_field_get_value(cfg, f, &v);
        if (isfinite(v) && v > 0.05f && v < 1000.f) return v;
    }
    return 0;
}

static void railChangeLane(int dir) {
    void *mo = cachedMotor();
    if (!mo) return;
    int v = dir;
    void *a[1] = { &v };
    gMacFiring = YES;
    callOK(il2cpp_class_get_method_from_name(kMotor, "ChangeLane", 1), mo, a);
    gMacFiring = NO;
}

// Measures the lane width by changing lane once, then settles on the rail between the two lanes.
static void railCalibrate(int dir, int attempt, float x0, void (^done)(NSString *)) {
    railChangeLane(dir);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.55 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        void *mo = activeMotor();
        float p[3];
        float d = (mo && motorPos(mo, p)) ? fabsf(p[0] - x0) : 0;
        if (d > 0.05f) {
            gRailLaneW = d;
            // we are one full lane away from where we started; step back half a lane
            float rel = -(float)dir * d * 0.5f - gRailNudge * d;
            NSString *r = teleportTo(0, rel, YES);
            gRailSnapX = p[0] + rel;
            gRailSnapped = YES;
            gRailBusy = NO;
            done([@"Rail snap: " stringByAppendingString:r]);
        } else if (attempt == 0) {
            railCalibrate(-dir, 1, x0, done);   // edge lane: try the other side
        } else {
            gRailBusy = NO;
            done(@"Rail snap: could not measure lanes, set Lane width");
        }
    });
}

static void railTick(void) {
    if (!gRailOn || !gRailSnapped) return;
    if (!il2cppReady() || !unityInit()) return;
    void *mo = cachedMotor();
    float p[3];
    float w = gRailLaneW > 0 ? gRailLaneW : 1.f;
    if (!mo || !motorPos(mo, p) || fabsf(p[0] - gRailSnapX) > 0.3f * w) {
        gRailSnapped = NO;          // changed lane, pulled back, or the run ended
        if (!gSpin) spinRestore();
        return;
    }
    if (gSpin || gRailYaw == 0) return;
    void *tr = modelTr();
    if (!tr || !gHaveRot) return;
    float h = gRailYaw * (float)M_PI / 360.f;
    float sy = sinf(h), cy = cosf(h);
    float q[4] = {
        cy * gOrigRot[0] + sy * gOrigRot[2],
        cy * gOrigRot[1] + sy * gOrigRot[3],
        cy * gOrigRot[2] - sy * gOrigRot[0],
        cy * gOrigRot[3] - sy * gOrigRot[1]
    };
    void *a[1] = { q };
    if (!callOK(mSetLocRot, tr, a)) modelFree();
}

static float railHopHeight(void) {
    if (gRailHopH > 0) return gRailHopH;
    float w = gRailLaneW > 0 ? gRailLaneW : railConfigWidth();
    return w > 0 ? w * 0.6f : 30.f;
}

static void railBounceTick(void) {
    if (!gRailOn || !gRailBounceEn || !gRailBounceRun) return;
    if (!il2cppReady() || !unityInit()) return;
    void *mo = cachedMotor();
    if (!mo) return;
    CFTimeInterval now = CACurrentMediaTime();
    if (now < gBounceNext) return;
    float half = gRailPace * 0.5f;
    BOOL ok = NO;
    if (gRailHopMode) {
        float p[3];
        if (motorPos(mo, p)) {
            if (gBounceStep == 0) { gHopBaseY = p[1]; gHopUsedH = railHopHeight(); p[1] = gHopBaseY + gHopUsedH; }   // up
            else p[1] = gHopBaseY;                                                                                     // down
            void *args[1] = { p };
            ok = callOK(mTeleport, mo, args);
        }
    } else {
        static void *mDive;
        if (!mDive) mDive = il2cpp_class_get_method_from_name(kMotor, "Dive", 0);
        gMacFiring = YES;
        if (gBounceStep == 0) {
            if (mResetJump) callOK(mResetJump, mo, NULL);
            ok = callOK(mJump, mo, NULL);        // up
        } else {
            ok = mDive && callOK(mDive, mo, NULL);   // down
        }
        gMacFiring = NO;
    }
    gBounceCalls++;
    if (!ok) gBounceFails++;
    gBounceStep ^= 1;
    gBounceNext += half;
    if (gBounceNext < now - half) gBounceNext = now + half;   // fell behind: do not burst
}

static void railSnap(float manualW, void (^done)(NSString *)) {
    if (gRailBusy) return;
    if (!il2cppReady() || !unityInit()) { done(@"Rail snap: game not ready"); return; }
    void *mo = activeMotor();
    if (!mo) { done(@"Rail snap: start a run first"); return; }
    if (gRailUseX) {
        NSString *r = teleportTo(0, gRailCustomX, NO);
        gRailSnapX = gRailCustomX;
        gRailSnapped = YES;
        done([@"Rail snap: " stringByAppendingString:r]);
        return;
    }
    int dir = gRailRight ? 1 : -1;
    float w = manualW > 0 ? manualW : (gRailLaneW > 0 ? gRailLaneW : railConfigWidth());
    if (w > 0) {
        if (manualW <= 0) gRailLaneW = w;
        float p0[3];
        if (!motorPos(mo, p0)) { done(@"Rail snap: position unavailable"); return; }
        float rel = (float)dir * w * 0.5f - gRailNudge * w;
        NSString *r = teleportTo(0, rel, YES);
        gRailSnapX = p0[0] + rel;
        gRailSnapped = YES;
        done([@"Rail snap: " stringByAppendingString:r]);
        return;
    }
    float p[3];
    if (!motorPos(mo, p)) { done(@"Rail snap: position unavailable"); return; }
    gRailBusy = YES;
    railCalibrate(dir, 0, p[0], done);
}

static void audioTick(void) {
    if (!gAudOn && !gAudVolOn) return;
    if (!il2cppReady() || !unityInit()) return;
    if (gAudVolOn) {
        float v = gAudVol;
        void *a[1] = { &v };
        callOK(meth("UnityEngine", "AudioListener", "set_volume", 1), NULL, a);
    }
    if (!gAudOn) return;
    void *k = cls("UnityEngine", "AudioSource");
    if (!k) return;
    uint64_t len;
    void **items = findAll(k, &len);
    for (uint64_t i = 0; i < len; i++) if (items[i]) audioSet(items[i]);
}

static void audioRestore(void) {
    if (!il2cppReady() || !unityInit()) return;
    void *m = meth("UnityEngine", "AudioSource", "set_pitch", 1);
    void *k = cls("UnityEngine", "AudioSource");
    if (!k || !m) return;
    float p = 1.f;
    uint64_t len;
    void **items = findAll(k, &len);
    for (uint64_t i = 0; i < len; i++) {
        void *a[1] = { &p };
        if (items[i]) callOK(m, items[i], a);
    }
}
#define KBN UIKeyboardTypeNumbersAndPunctuation
#define KBT UIKeyboardTypeDefault

static float clampf(float v, float lo, float hi) { return MAX(lo, MIN(hi, v)); }
static BOOL gFpsOn = NO, gHudList = YES;

@interface FZJoystick : UIView
@end

@implementation FZJoystick {
    UIView *_knob;
}

- (instancetype)initWithFrame:(CGRect)f {
    self = [super initWithFrame:f];
    if (self) {
        self.backgroundColor = UC(0x000000, 0.35);
        self.layer.cornerRadius = f.size.width / 2;
        self.layer.borderWidth = 2;
        self.layer.borderColor = UC(0xFFFFFF, 0.5).CGColor;
        _knob = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 50, 50)];
        _knob.backgroundColor = UC(0xFFFFFF, 0.85);
        _knob.layer.cornerRadius = 25;
        _knob.userInteractionEnabled = NO;
        _knob.center = CGPointMake(f.size.width / 2, f.size.height / 2);
        [self addSubview:_knob];
    }
    return self;
}

- (void)moveTo:(CGPoint)p {
    CGFloat r = self.bounds.size.width / 2;
    CGFloat dx = p.x - r, dy = p.y - r, d = hypot(dx, dy);
    if (d > r) { dx *= r / d; dy *= r / d; }
    _knob.center = CGPointMake(r + dx, r + dy);
    gJoy[0] = (float)(dx / r);
    gJoy[1] = (float)(dy / r);
}

- (void)reset {
    CGFloat r = self.bounds.size.width / 2;
    _knob.center = CGPointMake(r, r);
    gJoy[0] = gJoy[1] = 0;
}

- (void)touchesBegan:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self moveTo:[t.anyObject locationInView:self]]; }
- (void)touchesMoved:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self moveTo:[t.anyObject locationInView:self]]; }
- (void)touchesEnded:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self reset]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self reset]; }
@end

// ---- Scrolling credits in the menu header ----
static __weak CALayer *gMarqLayer;
static CGFloat gMarqUnit = 0;

static void marqueeStart(void) {
    CALayer *l = gMarqLayer;
    if (!l || gMarqUnit <= 0) return;
    [l removeAnimationForKey:@"marq"];
    CABasicAnimation *a = [CABasicAnimation animationWithKeyPath:@"transform.translation.x"];
    a.fromValue = @0;
    a.toValue = @(-gMarqUnit);
    a.duration = gMarqUnit / 38.0;                      // 38 points per second
    a.repeatCount = HUGE_VALF;
    a.timingFunction = [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionLinear];
    a.removedOnCompletion = NO;
    [l addAnimation:a forKey:@"marq"];
}

static UIView *marqueeView(CGRect f) {
    NSString *credits = @"Tutel - First iOS no coin, Creator Of Menu"
        @"        \u2022        Zelda - Revived iOS TAS and bundles"
        @"        \u2022        Mystic - Moral Support"
        @"        \u2022        Adrlon - Pretty Cool Guy"
        @"        \u2022        Erlik - Inspired Me To Create iOS Mods"
        @"        \u2022        ";
    UIFont *font = [UIFont systemFontOfSize:11 weight:UIFontWeightMedium];
    CGFloat uw = ceil([credits sizeWithAttributes:@{ NSFontAttributeName: font }].width);
    int copies = (int)ceil(f.size.width / uw) + 1;
    if (copies < 2) copies = 2;

    UIView *clip = [[UIView alloc] initWithFrame:f];
    clip.clipsToBounds = YES;
    clip.userInteractionEnabled = NO;
    UIView *strip = [[UIView alloc] initWithFrame:CGRectMake(0, 0, uw * copies, f.size.height)];
    for (int i = 0; i < copies; i++) {
        UILabel *l = [[UILabel alloc] initWithFrame:CGRectMake(uw * i, 0, uw, f.size.height)];
        l.text = credits;
        l.font = font;
        l.textColor = UIColor.whiteColor;
        l.numberOfLines = 1;
        l.lineBreakMode = NSLineBreakByClipping;
        [strip addSubview:l];
    }
    [clip addSubview:strip];

    CAGradientLayer *fade = [CAGradientLayer layer];
    fade.frame = clip.bounds;
    fade.colors = @[ (id)UIColor.clearColor.CGColor, (id)UIColor.whiteColor.CGColor,
                     (id)UIColor.whiteColor.CGColor, (id)UIColor.clearColor.CGColor ];
    fade.locations = @[ @0, @0.06, @0.94, @1 ];
    fade.startPoint = CGPointMake(0, 0.5);
    fade.endPoint = CGPointMake(1, 0.5);
    clip.layer.mask = fade;

    gMarqLayer = strip.layer;
    gMarqUnit = uw;
    marqueeStart();
    [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification
        object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { marqueeStart(); }];
    return clip;
}

// ---- Finger counter: reports how many fingers are held shortly after a press starts ----
#import <UIKit/UIGestureRecognizerSubclass.h>

@interface FZTouchWatch : UIGestureRecognizer
@property (nonatomic, copy) void (^onPress)(int fingers);
@end

@implementation FZTouchWatch {
    NSMutableSet<UITouch *> *_t;
    BOOL _fired;
    int _gen;
}
- (instancetype)initWithTarget:(id)target action:(SEL)action {
    self = [super initWithTarget:target action:action];
    if (self) {
        _t = [NSMutableSet set];
        self.cancelsTouchesInView = NO;
        self.delaysTouchesBegan = NO;
        self.delaysTouchesEnded = NO;
    }
    return self;
}
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    BOOL first = _t.count == 0;
    [_t unionSet:touches];
    if (!first || _fired) return;
    int g = ++_gen;
    __weak FZTouchWatch *ws = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.2 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        FZTouchWatch *me = ws;
        if (!me || g != me->_gen || me->_fired || me->_t.count == 0) return;
        me->_fired = YES;                       // one report per press
        if (me.onPress) me.onPress((int)me->_t.count);
    });
}
- (void)finish:(NSSet<UITouch *> *)touches {
    [_t minusSet:touches];
    if (_t.count == 0) {
        _fired = NO;
        _gen++;
        self.state = UIGestureRecognizerStateFailed;
    }
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self finish:touches]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self finish:touches]; }
- (void)reset {
    [_t removeAllObjects];
    _fired = NO;
    _gen++;
}
@end

// ---- Current seed without hooks: read the game's own seed getter ----
static int gDirectSeed = 0, gSeedState = 0;      // state: 0 nothing yet, 3 read directly, 4 changes on every read, 5 no getter
static void curSeedPoll(void) {
    if (!il2cppReady() || !seedSetup()) return;
    static void *mGet;
    if (!mGet) mGet = il2cpp_class_get_method_from_name(kRoute, "get_Seed", 0);
    if (!mGet) { gSeedState = 5; return; }
    uint64_t len = 0;
    void **items = findAll(kRoute, &len);
    BOOL sawRandom = NO;
    for (uint64_t i = 0; i < len; i++) {
        void *cfg = items[i];
        if (!cfg) continue;
        void *r1 = callM(mGet, cfg, NULL);
        void *r2 = callM(mGet, cfg, NULL);
        if (!r1 || !r2) continue;
        int a = intOf(r1), b = intOf(r2);
        if (a == b && a != 0) { gDirectSeed = a; gSeedState = 3; return; }   // stable value: this is the seed
        if (a != b) sawRandom = YES;
    }
    gSeedState = sawRandom ? 4 : 0;
}

// ---- Theme (changed from the Settings tab) ----
static int gThAcc = 0x7C4DDB, gThHi = 0xB79CFF, gThDeep = 0x201439;
static float gThAlpha = 0.86f;
static BOOL gThBlur = YES;

static int mixHex(int a, int b, float t) {
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
    int g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
    int bl = (int)((a & 255) * (1 - t) + (b & 255) * t);
    return (r << 16) | (g << 8) | bl;
}
static BOOL thParseHex(NSString *s, int *out) {
    NSString *t = [[s stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] lowercaseString];
    if ([t hasPrefix:@"#"]) t = [t substringFromIndex:1];
    else if ([t hasPrefix:@"0x"]) t = [t substringFromIndex:2];
    if (t.length != 6) return NO;
    unsigned v = 0;
    NSScanner *sc = [NSScanner scannerWithString:t];
    if (![sc scanHexInt:&v] || !sc.isAtEnd) return NO;
    *out = (int)v;
    return YES;
}
static id themed(id v, NSString *role) { ((UIView *)v).accessibilityIdentifier = role; return v; }

// surfaces are tinted with the accent so a theme change is easy to see
#define TH_CARD_BG C(PUR_ACC, 0.16)
#define TH_CARD_BD C(PUR_HI, 0.30)
#define TH_ROW_BG  C(PUR_ACC, 0.22)
#define TH_ROW_BD  C(PUR_HI, 0.24)
#define TH_LIT_BG  C(PUR_MID, 0.92)
#define TH_LIT_BD  C(PUR_HI, 0.75)
#define TH_SIDE_BG C(PUR_ACC, 0.18)
#define TH_SIDE_BD C(PUR_HI, 0.34)
#define TH_OFF     C(mixHex(gThAcc, 0x000000, 0.7f), 1)
#define PUR_ACC  gThAcc                      // switches, selection, buttons
#define PUR_MID  mixHex(gThAcc, 0x000000, 0.28f)   // lit rows
#define PUR_HI   gThHi                       // borders and accents
#define PUR_DEEP gThDeep                     // window tint
#define PUR_TXT  mixHex(gThHi, 0xB4B4BE, 0.5f)     // secondary text

@interface FZTrainingMenu : NSObject <UITextFieldDelegate, UIGestureRecognizerDelegate>
+ (instancetype)shared;
- (void)install;
@end

@implementation FZTrainingMenu {
    UIButton *_icon;
    UIView *_panel;
    NSMutableArray<UIButton *> *_nav;
    NSMutableDictionary<NSString *, UIView *> *_rowBg;
    UIView *_card;
    CGFloat _cardTop, _pageX, _pageY;
    BOOL _wide;
    int _curTab;
    UIView *_tintView;
    UIView *_blurView;
    NSMutableArray<UIScrollView *> *_pages;
    UIScrollView *_cur;
    CGFloat _y, _pw;
    NSMutableDictionary<NSString *, UITextField *> *_fields;
    NSMutableDictionary<NSString *, UILabel *> *_status;
    NSMutableDictionary *_blocks;
    NSMutableDictionary *_switches;
    FZOverlay *_esp;
    UILabel *_hud;
    UIView *_hudBox;
    UIButton *_tapBtn;
    UIView *_joy;
    NSArray *_fcBtns;
    UIPanGestureRecognizer *_camPan;
    UILongPressGestureRecognizer *_railGR;
    FZTouchWatch *_railBounceGR;
    BOOL _hudOn;
    CADisplayLink *_link;
    int _tapCount, _fpsFrames, _frame;
    CFTimeInterval _lastTap, _t10, _t2, _fpsLast;
    float _fps;
}

+ (instancetype)shared {
    static FZTrainingMenu *m;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ m = [FZTrainingMenu new]; });
    return m;
}

- (NSString *)fv:(NSString *)key { return _fields[key].text ?: @""; }

- (float)ff:(NSString *)key def:(float)d {
    NSString *s = [[self fv:key] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!s.length) return d;
    float v = s.floatValue;
    return isfinite(v) ? v : d;
}

- (void)st:(NSString *)key set:(NSString *)t { _status[key].text = t; }

- (void)bind:(UIControl *)c event:(UIControlEvents)e block:(void (^)(id))b {
    _blocks[@((uintptr_t)(__bridge void *)c)] = [b copy];
    [c addTarget:self action:@selector(fire:) forControlEvents:e];
}

- (void)fire:(id)s {
    void (^b)(id) = _blocks[@((uintptr_t)(__bridge void *)s)];
    if (b) b(s);
}

- (void)beginPage {
    NSArray *titles = @[@"Run", @"Player", @"World", @"Visual", @"Mods", @"Settings"];
    NSArray *subs = @[@"Seed, teleport, timing and macros", @"Physics, movement and rail snap",
                      @"Maps, trains, pickups and camera", @"ESP, chams and HUD", @"God mode, challenges and audio",
                      @"Menu colors and look"];
    NSUInteger idx = MIN(_pages.count, (NSUInteger)5);
    UIScrollView *s = [[UIScrollView alloc] initWithFrame:CGRectMake(_pageX, _pageY, _pw, _panel.bounds.size.height - _pageY - 10)];
    s.alwaysBounceVertical = YES;
    s.showsVerticalScrollIndicator = NO;
    s.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
    s.hidden = _pages.count != 0;
    [_panel addSubview:s];
    [_pages addObject:s];
    _cur = s;
    [s addSubview:label(titles[idx], CGRectMake(16, 0, _pw - 32, 28), 24, UIFontWeightBold, UIColor.whiteColor)];
    [s addSubview:themed(label(subs[idx], CGRectMake(16, 28, _pw - 32, 16), 12, UIFontWeightMedium, C(PUR_TXT, 1)), @"th.note")];
    _y = 56;
    _card = nil;
}

// A section is a rounded card; the rows that follow sit inside it until the next section starts.
- (void)closeCard {
    if (!_card) return;
    _card.frame = CGRectMake(4, _cardTop, _pw - 8, _y - _cardTop + 6);
    _card = nil;
}

- (void)endPage {
    [self closeCard];
    _cur.contentSize = CGSizeMake(_pw, _y + 320);
}

- (void)section:(NSString *)t {
    [self closeCard];
    if (_y > 60) _y += 10;
    // "TITLE (details)" becomes a heading with a small caption under it
    NSString *head = t, *cap = nil;
    NSRange r = [t rangeOfString:@" ("];
    if (r.location != NSNotFound && [t hasSuffix:@")"]) {
        head = [t substringToIndex:r.location];
        cap = [t substringWithRange:NSMakeRange(r.location + 2, t.length - r.location - 3)];
    }
    _cardTop = _y;
    _card = [[UIView alloc] initWithFrame:CGRectMake(4, _y, _pw - 8, 40)];
    _card.backgroundColor = TH_CARD_BG;
    _card.layer.cornerRadius = 20;
    _card.layer.borderWidth = 1;
    _card.layer.borderColor = TH_CARD_BD.CGColor;
    themed(_card, @"th.card");
    [_cur addSubview:_card];
    UIView *bar = [[UIView alloc] initWithFrame:CGRectMake(18, _y + 16, 4, 16)];
    bar.backgroundColor = C(PUR_HI, 1);
    bar.layer.cornerRadius = 2;
    themed(bar, @"th.bar");
    [_cur addSubview:bar];
    [_cur addSubview:label(head.capitalizedString, CGRectMake(30, _y + 12, _pw - 52, 24), 16, UIFontWeightSemibold, UIColor.whiteColor)];
    _y += 44;
    if (cap.length) {
        UILabel *c = themed(label(cap, CGRectMake(30, _y - 8, _pw - 52, 14), 11, UIFontWeightMedium, C(PUR_TXT, 1)), @"th.note");
        [_cur addSubview:c];
        _y += 10;
    }
}

- (UIView *)rowBg:(CGFloat)h {
    UIView *r = [[UIView alloc] initWithFrame:CGRectMake(12, _y, _pw - 24, h)];
    r.backgroundColor = TH_ROW_BG;
    r.layer.cornerRadius = 14;
    r.layer.borderWidth = 1;
    r.layer.borderColor = TH_ROW_BD.CGColor;
    themed(r, @"th.row");
    [_cur addSubview:r];
    return r;
}

// Switch rows light up purple while their switch is on.
- (void)tintRows {
    for (NSString *k in _switches) {
        UIView *r = _rowBg[k];
        UISwitch *sw = _switches[k];
        if (!r || !sw) continue;
        NSInteger want = sw.isOn ? 1 : 2;
        if (r.tag == want) continue;
        r.tag = want;
        r.backgroundColor = sw.isOn ? TH_LIT_BG : TH_ROW_BG;
        r.layer.borderColor = (sw.isOn ? TH_LIT_BD : TH_ROW_BD).CGColor;
    }
}

- (UILabel *)note:(NSString *)t key:(NSString *)key {
    UILabel *l = themed(label(t, CGRectMake(22, _y, _pw - 44, 18), 12, UIFontWeightMedium, C(PUR_TXT, 1)), @"th.note");
    [_cur addSubview:l];
    if (key) _status[key] = l;
    _y += 24;
    return l;
}

- (UITextField *)makeField:(CGRect)f key:(NSString *)key text:(NSString *)text kb:(UIKeyboardType)kb {
    UITextField *t = [[UITextField alloc] initWithFrame:f];
    t.backgroundColor = C(0x07040D, 0.9);
    t.textColor = UIColor.whiteColor;
    t.font = [UIFont systemFontOfSize:14];
    t.layer.cornerRadius = 10;
    t.layer.borderWidth = 1;
    t.layer.borderColor = C(PUR_HI, 0.45).CGColor;
    t.delegate = self;
    t.leftView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 10, 10)];
    t.leftViewMode = UITextFieldViewModeAlways;
    t.autocorrectionType = UITextAutocorrectionTypeNo;
    t.autocapitalizationType = UITextAutocapitalizationTypeNone;
    t.returnKeyType = UIReturnKeyDone;
    t.keyboardType = kb;
    t.text = text;
    t.accessibilityIdentifier = key;
    [_cur addSubview:t];
    _fields[key] = t;
    return t;
}

- (UITextField *)fld:(NSString *)title key:(NSString *)key text:(NSString *)text kb:(UIKeyboardType)kb {
    CGFloat fw = _pw - 24, lw = fw * 0.5;
    [self rowBg:44];
    UILabel *l = label(title, CGRectMake(22, _y + 5, lw - 14, 34), 13, UIFontWeightMedium, UIColor.whiteColor);
    l.adjustsFontSizeToFitWidth = YES;
    l.minimumScaleFactor = 0.7;
    l.numberOfLines = 2;
    [_cur addSubview:l];
    UITextField *t = [self makeField:CGRectMake(12 + lw, _y + 6, fw - lw - 10, 32) key:key text:text kb:kb];
    _y += 50;
    return t;
}

- (UIButton *)btn:(NSString *)t color:(int)hex slot:(int)i of:(int)n block:(void (^)(void))blk {
    BOOL accentBtn = hex == 0x3B7DDD;                      // default buttons follow the accent colour
    if (accentBtn) hex = gThAcc;
    CGFloat fw = _pw - 24, gap = 8, w = (fw - gap * (n - 1)) / n;
    UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];
    b.frame = CGRectMake(12 + i * (w + gap), _y, w, 38);
    b.backgroundColor = accentBtn ? C(hex, 1) : UC(hex, 1);
    b.layer.cornerRadius = 12;
    b.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
    b.titleLabel.adjustsFontSizeToFitWidth = YES;
    [b setTitle:t forState:UIControlStateNormal];
    CGFloat bw0 = 0;
    [b.backgroundColor getWhite:&bw0 alpha:NULL];
    [b setTitleColor:bw0 > 0.6 ? UIColor.blackColor : UIColor.whiteColor forState:UIControlStateNormal];
    if (accentBtn) themed(b, @"th.btn");
    [_cur addSubview:b];
    [self bind:b event:UIControlEventTouchUpInside block:^(id s) { blk(); }];
    return b;
}

- (void)endRow { _y += 46; }

- (UISwitch *)sw:(NSString *)title block:(void (^)(BOOL))blk {
    UIView *row = [self rowBg:40];
    _rowBg[title] = row;
    UILabel *l = label(title, CGRectMake(22, _y + 4.5, _pw - 22 - 76, 31), 14, UIFontWeightMedium, UIColor.whiteColor);
    l.adjustsFontSizeToFitWidth = YES;
    l.minimumScaleFactor = 0.7;
    [_cur addSubview:l];
    UISwitch *s = [[UISwitch alloc] initWithFrame:CGRectMake(_pw - 73, _y + 4.5, 51, 31)];
    _switches[title] = s;
    s.onTintColor = C(PUR_ACC, 1);
    s.thumbTintColor = C(0xE6E0F5, 1);
    s.backgroundColor = TH_OFF;
    s.layer.cornerRadius = 15.5;
    [_cur addSubview:s];
    [self bind:s event:UIControlEventValueChanged block:^(id x) {
        BOOL on = ((UISwitch *)x).isOn;
        [self syncLive];
        blk(on);
        [self syncLive];
        [self tintRows];
    }];
    _y += 46;
    return s;
}

- (UISegmentedControl *)seg:(NSArray *)items block:(void (^)(int))blk {
    UISegmentedControl *c = [[UISegmentedControl alloc] initWithItems:items];
    c.frame = CGRectMake(12, _y, _pw - 24, 34);
    c.selectedSegmentIndex = 0;
    c.backgroundColor = C(0x07040D, 0.9);
    c.selectedSegmentTintColor = C(PUR_ACC, 1);
    [c setTitleTextAttributes:@{ NSForegroundColorAttributeName: C(0xB9AEDB, 1) } forState:UIControlStateNormal];
    [c setTitleTextAttributes:@{ NSForegroundColorAttributeName: UIColor.whiteColor } forState:UIControlStateSelected];
    [_cur addSubview:c];
    [self bind:c event:UIControlEventValueChanged block:^(id x) {
        [self syncLive];
        blk((int)((UISegmentedControl *)x).selectedSegmentIndex);
    }];
    _y += 44;
    return c;
}

- (void)selectTab:(int)i {
    _curTab = i;
    [_panel endEditing:YES];
    for (NSUInteger k = 0; k < _pages.count; k++) _pages[k].hidden = (k != (NSUInteger)i);
    for (UIButton *b in _nav) {
        BOOL on = b.tag == i;
        UIColor *c = on ? UIColor.whiteColor : C(0x8E86A8, 1);
        b.backgroundColor = on ? C(PUR_ACC, 0.45) : UIColor.clearColor;
        b.layer.borderWidth = on ? 1 : 0;
        b.layer.borderColor = C(PUR_HI, 0.4).CGColor;
        ((UIImageView *)[b viewWithTag:101]).tintColor = c;
        ((UILabel *)[b viewWithTag:102]).textColor = c;
    }
}

- (void)syncLive {
    if (!_fields.count) return;
    gTSValue = gTS ? clampf([self ff:@"ts" def:1], 0.05f, 5.f) : 1.f;
    gRate[0] = clampf([self ff:@"rx" def:0], -3600, 3600);
    gRate[1] = clampf([self ff:@"ry" def:360], -3600, 3600);
    gRate[2] = clampf([self ff:@"rz" def:0], -3600, 3600);
    gScaleV[0] = clampf([self ff:@"sx" def:1], 0.05f, 20);
    gScaleV[1] = clampf([self ff:@"sy" def:1], 0.05f, 20);
    gScaleV[2] = clampf([self ff:@"sz" def:1], 0.05f, 20);
    gFov = clampf([self ff:@"fov" def:0], 0, 170);
    gNear = clampf([self ff:@"near" def:0], 0, 5000);
    gFar = clampf([self ff:@"far" def:0], 0, 20000);
    gFogS = clampf([self ff:@"fogs" def:450], 0, 20000);
    gFogE = clampf([self ff:@"foge" def:680], 0, 20000);
    parseHex([self fv:@"fogc"], gFogCol);
    gTrainSpeed = clampf([self ff:@"trspeed" def:0], -500, 500);
    gPickSpeed = clampf([self ff:@"pkspeed" def:180], -5000, 5000);
    gTrRate[0] = clampf([self ff:@"trx" def:0], -3600, 3600);
    gTrRate[1] = clampf([self ff:@"try" def:90], -3600, 3600);
    gTrRate[2] = clampf([self ff:@"trz" def:0], -3600, 3600);
    float ts = clampf([self ff:@"trs" def:1], 0.05f, 20);
    gTrScaleV[0] = gTrScaleV[1] = gTrScaleV[2] = ts;
    float ps = clampf([self ff:@"pks" def:1], 0.05f, 20);
    gPkScaleV[0] = gPkScaleV[1] = gPkScaleV[2] = ps;
    gEspRange = clampf([self ff:@"espr" def:1500], 100, 5000);
    gEspScale = clampf([self ff:@"esps" def:1], 0.2f, 5);
    gFpsLimit = gFpsOn ? (gFpsUnl ? 1000 : (int)clampf([self ff:@"fps" def:60], 10, 240)) : 0;
    gTurboRate = (int)clampf([self ff:@"trate" def:120], 1, 2000);
    NSString *sq = [[self fv:@"tseq"] uppercaseString];
    snprintf(gTurboSeq, sizeof(gTurboSeq), "%s", sq.length ? sq.UTF8String : "LR");
    gFcSpeed = clampf([self ff:@"fcspeed" def:60], 1, 2000);
    gRCam[0] = [self ff:@"crx" def:0]; if (!gCamBHop && !gCamSpin[1]) gRCam[1] = [self ff:@"cry" def:0]; gRCam[2] = [self ff:@"crz" def:0];
    gCamSpinSpeed = clampf([self ff:@"cspin" def:1], 0.1f, 50);
    gCamOff[0] = [self ff:@"cox" def:0]; gCamOff[1] = [self ff:@"coy" def:0]; gCamOff[2] = [self ff:@"coz" def:0];
    gBHopStr = clampf([self ff:@"bhs" def:20], 0, 360);
    gBHopSpd = clampf([self ff:@"bhsp" def:0.05f], 0.001f, 1);
    gBHopSpinDur = clampf([self ff:@"bhspin" def:1], 0.2f, 10);
    gBend[0] = clampf([self ff:@"bendx" def:-0.0005f], -1, 1);
    gBend[1] = clampf([self ff:@"bendy" def:-0.0003f], -1, 1);
    gAutoBendStr = clampf([self ff:@"abs" def:0.001f], 0, 1);
    gAutoBendSpd = clampf([self ff:@"abspd" def:0.05f], 0.001f, 1);
    gOrthoSize = clampf([self ff:@"orsize" def:20], 1, 500);
    gAspectV = clampf([self ff:@"aspect" def:0], 0, 10);
    gShakeLen = clampf([self ff:@"shl" def:0], 0, 20);
    gShakePow = clampf([self ff:@"shp" def:0], 0, 500);
    gTilt = clampf([self ff:@"tilt" def:0], -300, 300);
    gFpOff[0] = [self ff:@"fpx" def:0]; gFpOff[1] = [self ff:@"fpy" def:10]; gFpOff[2] = [self ff:@"fpz" def:-180];
    gAudPitch = clampf([self ff:@"apitch" def:0.05f], 0.01f, 3);
    gAudVol = clampf([self ff:@"avol" def:1], 0, 1);
    gHbTaps = (int)clampf([self ff:@"taps" def:6], 2, 20);
    gRailNudge = clampf([self ff:@"railn" def:4], -50, 50) / 100.f;
    gRailYaw = clampf([self ff:@"railyaw" def:25], -90, 90);
    gRailPace = clampf([self ff:@"railpace" def:0.17f], 0.05f, 2.f);
    gRailHopH = clampf([self ff:@"railhop" def:0], 0, 1000);
    NSString *rx = [[self fv:@"railx"] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    gRailUseX = rx.length > 0 && isfinite(rx.floatValue);
    gRailCustomX = clampf(rx.floatValue, -1000, 1000);
}

- (void)updateHb {
    NSString *act = tapActions()[MAX(0, MIN((int)tapActions().count - 1, gTapAction))];
    if (gHbMode == 0) [self st:@"hb" set:@"Double tap: game default (hoverboard)"];
    else if (gHbMode == 1) [self st:@"hb" set:@"Double tap: disabled"];
    else [self st:@"hb" set:[NSString stringWithFormat:@"%d taps = %@", gHbTaps, act]];
}

- (void)modSwitch:(NSString *)title flag:(int)f {
    [self sw:title block:^(BOOL on) {
        fl[f] = on;
        if (!on) return;
        int r = hooksEnsure(f);
        [self st:@"mods" set:[NSString stringWithFormat:@"%@ (active hooks: %d)", hookStatus(r), hooksDone()]];
    }];
}

- (void)buildRun {
    [self beginPage];
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    [self section:@"SEED"];
    [self rowBg:40];
    [_cur addSubview:label(@"Current seed", CGRectMake(22, _y + 4.5, 120, 31), 14, UIFontWeightMedium, UIColor.whiteColor)];
    UILabel *curSeed = label(@"-", CGRectMake(_pw - 12 - 10 - 118, _y + 7, 118, 26), 15, UIFontWeightBold, UIColor.whiteColor);
    curSeed.font = [UIFont monospacedDigitSystemFontOfSize:15 weight:UIFontWeightBold];
    curSeed.textAlignment = NSTextAlignmentCenter;
    curSeed.backgroundColor = C(0x07040D, 0.9);
    curSeed.layer.cornerRadius = 10;
    curSeed.layer.borderWidth = 1;
    curSeed.layer.borderColor = C(PUR_HI, 0.25).CGColor;
    curSeed.clipsToBounds = YES;
    themed(curSeed, @"th.pill");
    curSeed.adjustsFontSizeToFitWidth = YES;
    curSeed.minimumScaleFactor = 0.6;
    [_cur addSubview:curSeed];
    _status[@"curseed"] = curSeed;
    _y += 46;
    [self note:@"Start a run to read the seed" key:@"curseednote"];
    [self fld:@"Seed" key:@"seed" text:[NSString stringWithFormat:@"%d", gSeed] kb:KBN];
    [self sw:@"Lock seed" block:^(BOOL on) {
        if (!on) {
            gLock = NO;
            applySeed(NO);
            [self st:@"seed" set:@"Seed: off"];
            return;
        }
        gSeed = [self fv:@"seed"].intValue;
        gLock = YES;
        [NSUserDefaults.standardUserDefaults setInteger:gSeed forKey:@"fz_seed"];
        int n = applySeed(YES);
        if (n < 0) [self st:@"seed" set:@"Seed: il2cpp / RouteConfig not found"];
        else if (n == 0) [self st:@"seed" set:@"Seed: waiting for RouteConfig (start a run)"];
        else [self st:@"seed" set:[NSString stringWithFormat:@"Seed: LOCKED %d", gSeed]];
    }];
    [self note:@"Seed: off" key:@"seed"];

    [self section:@"DOUBLE TAP ACTION"];
    [self seg:@[@"Game default", @"Disable", @"Custom"] block:^(int i) {
        gHbMode = i;
        self->_tapCount = 0;
        applyHbInput();
        [self updateHb];
    }];
    [self fld:@"Taps needed" key:@"taps" text:@"2" kb:KBN];
    self->_tapBtn = [self btn:[NSString stringWithFormat:@"Action: %@", tapActions()[MAX(0, MIN((int)tapActions().count - 1, gTapAction))]] color:0x3B7DDD slot:0 of:1 block:^{ [self showTapActions]; }];
    [self endRow];
    [self note:@"" key:@"hb"];
    [self updateHb];

    [self section:@"TELEPORT"];
    [self fld:@"Forward distance" key:@"dist" text:[ud objectForKey:@"fz_dist"] ? [NSString stringWithFormat:@"%d", (int)[ud integerForKey:@"fz_dist"]] : @"300" kb:KBN];
    [self fld:@"Side X position" key:@"sidex" text:@"0" kb:KBN];
    [self btn:@"Go forward" color:0x8E5BD9 slot:0 of:2 block:^{
        float d = clampf([self ff:@"dist" def:0], -1700, 1700);
        [NSUserDefaults.standardUserDefaults setInteger:(NSInteger)d forKey:@"fz_dist"];
        [self st:@"tp" set:teleportTo(2, d, YES)];
    }];
    [self btn:@"Go X" color:0x8E5BD9 slot:1 of:2 block:^{
        [self st:@"tp" set:teleportTo(0, clampf([self ff:@"sidex" def:0], -200, 200), NO)];
    }];
    [self endRow];
    [self note:@"Teleport: start a run first" key:@"tp"];

    [self section:@"TIME SCALE"];
    [self fld:@"Scale (0.05 - 5)" key:@"ts" text:@"0.5" kb:KBN];
    UISwitch *tsSw = [self sw:@"Enable time scale" block:^(BOOL on) {
        gTS = on;
        [self syncLive];
        fl[F_TS] = on;
        if (on) hooksEnsure(F_TS);
        applyTimeScale();
    }];

    [self section:@"SOUND SPEED (slow-mo recording)"];
    [self fld:@"Audio pitch (0.01 - 3)" key:@"apitch" text:@"0.05" kb:KBN];
    UISwitch *audSw = [self sw:@"Sound speed (pitch of all game sounds)" block:^(BOOL on) {
        gAudOn = on;
        fl[F_AUDIO] = on;
        if (on) hooksEnsure(F_AUDIO);
        else audioRestore();
    }];
    UISwitch *audSyncSw = [self sw:@"Pitch follows time scale" block:^(BOOL on) { gAudSync = on; }];
    [self fld:@"Master volume (0 - 1)" key:@"avol" text:@"1" kb:KBN];
    [self sw:@"Apply master volume" block:^(BOOL on) {
        gAudVolOn = on;
        if (!on) {
            float v = 1.f;
            void *a[1] = { &v };
            if (il2cppReady()) callOK(meth("UnityEngine", "AudioListener", "set_volume", 1), NULL, a);
        }
    }];
    [self btn:@"Record preset 0.05" color:0x1FA971 slot:0 of:2 block:^{
        self->_fields[@"ts"].text = @"0.05";
        self->_fields[@"apitch"].text = @"0.05";
        gTS = YES;
        tsSw.on = YES;
        gAudOn = YES;
        gAudSync = NO;
        audSw.on = YES;
        audSyncSw.on = NO;
        [self syncLive];
        fl[F_TS] = true;
        fl[F_AUDIO] = true;
        hooksEnsure(F_TS);
        hooksEnsure(F_AUDIO);
        applyTimeScale();
        [self st:@"aud" set:@"Time scale 0.05 and sound pitch 0.05 are on"];
    }];
    [self btn:@"Back to normal" color:0xC24A4A slot:1 of:2 block:^{
        gTS = NO;
        tsSw.on = NO;
        gAudOn = NO;
        audSw.on = NO;
        [self syncLive];
        fl[F_TS] = false;
        fl[F_AUDIO] = false;
        applyTimeScale();
        audioRestore();
        [self st:@"aud" set:@"Time scale and sound back to normal"];
    }];
    [self endRow];
    [self note:@"Tip: record at 0.05, then speed the video x20 in CapCut" key:@"aud"];

    [self section:@"RESTART / FPS"];
    [self sw:@"Fast reset (auto restart)" block:^(BOOL on) { gFastReset = on; }];
    [self fld:@"FPS limit" key:@"fps" text:@"60" kb:KBN];
    [self sw:@"Apply FPS limit" block:^(BOOL on) {
        gFpsOn = on;
        [self syncLive];
        fl[F_FPS] = on;
        if (on) hooksEnsure(F_FPS);
        fpsApply();
    }];

    [self section:@"TURBO SWIPES"];
    [self fld:@"Swipes per second" key:@"trate" text:@"120" kb:KBN];
    [self fld:@"Sequence (L R U D)" key:@"tseq" text:@"LR" kb:KBT];
    [self sw:@"Turbo swipes (max rate)" block:^(BOOL on) {
        gTurbo = on;
        gTurboAcc = 0;
        gTurboIdx = 0;
    }];
    [self sw:@"Unlimited FPS (max display rate)" block:^(BOOL on) {
        gFpsUnl = on;
        gFpsOn = on;
        [self syncLive];
        fl[F_FPS] = on;
        if (on) hooksEnsure(F_FPS);
        fpsApply();
    }];

    [self section:@"MACRO (record / replay inputs)"];
    [self sw:@"Record inputs" block:^(BOOL on) {
        gMacRec = on;
        fl[F_MACREC] = on;
        if (on) {
            if (hooksEnsure(F_MACREC) < 0) [self st:@"mac" set:@"No hook engine: use the text macro below"];
            gMacN = 0;
            gMacPrev = 0;
            gMacSeed = gLock ? gSeed : 0;
        }
    }];
    [self sw:@"Play macro" block:^(BOOL on) {
        gMacPlay = on;
        gMacWait = on;
        gMacIdx = 0;
        gMacPrev = 0;
        if (on && gMacSeed) { gSeed = gMacSeed; gLock = YES; applySeed(YES); }
    }];
    [self btn:@"Save" color:0x4A4A5A slot:0 of:3 block:^{ [self st:@"mac" set:macroSave()]; }];
    [self btn:@"Load" color:0x4A4A5A slot:1 of:3 block:^{ [self st:@"mac" set:macroLoad()]; }];
    [self btn:@"Clear" color:0xC24A4A slot:2 of:3 block:^{ gMacN = 0; gMacIdx = 0; [self st:@"mac" set:@"Macro cleared"]; }];
    [self endRow];
    [self fld:@"Macro text (time:U/D/L/R/H)" key:@"mtext" text:@"" kb:KBT];
    [self btn:@"Events to text" color:0x3B7DDD slot:0 of:2 block:^{
        self->_fields[@"mtext"].text = macroToText();
        [self st:@"mac" set:[NSString stringWithFormat:@"%d events", gMacN]];
    }];
    [self btn:@"Text to events" color:0x3B7DDD slot:1 of:2 block:^{ [self st:@"mac" set:macroFromText([self fv:@"mtext"])]; }];
    [self endRow];
    [self note:@"Macro: idle (Record, play a run, then Play)" key:@"mac"];

    [self section:@"CONFIG"];
    [self btn:@"Save fields" color:0x4A4A5A slot:0 of:2 block:^{
        NSMutableDictionary *d = [NSMutableDictionary new];
        for (NSString *k in self->_fields) d[k] = self->_fields[k].text ?: @"";
        [NSUserDefaults.standardUserDefaults setObject:d forKey:@"fz_cfg"];
        [self st:@"cfg" set:[NSString stringWithFormat:@"Saved %d fields", (int)d.count]];
    }];
    [self btn:@"Load fields" color:0x4A4A5A slot:1 of:2 block:^{
        NSDictionary *d = [NSUserDefaults.standardUserDefaults dictionaryForKey:@"fz_cfg"];
        for (NSString *k in d) self->_fields[k].text = d[k];
        [self syncLive];
        [self st:@"cfg" set:[NSString stringWithFormat:@"Loaded %d fields", (int)d.count]];
    }];
    [self endRow];
    [self note:@"" key:@"cfg"];
    [self endPage];
}

- (void)buildPlayer {
    [self beginPage];
    [self section:@"PHYSICS (tap Read during a run)"];
    NSArray *pn = @[@"Speed", @"Gravity", @"Jump height", @"Air jump height", @"Coyote time",
                    @"Dive speed", @"Collider height", @"Lane change time", @"Lane change delay"];
    for (int i = 0; i < PHYS_N; i++) [self fld:pn[i] key:[NSString stringWithFormat:@"p%d", i] text:@"" kb:KBN];
    [self btn:@"Read current values" color:0x4A4A5A slot:0 of:1 block:^{
        float vals[PHYS_N] = { 0 };
        BOOL has[PHYS_N] = { NO };
        NSString *s = physicsOp(0, vals, has);
        if ([s hasPrefix:@"Read"])
            for (int i = 0; i < PHYS_N; i++)
                self->_fields[[NSString stringWithFormat:@"p%d", i]].text = [NSString stringWithFormat:@"%g", vals[i]];
        [self st:@"phys" set:s];
    }];
    [self endRow];
    [self sw:@"Apply custom physics" block:^(BOOL on) {
        float vals[PHYS_N] = { 0 };
        BOOL has[PHYS_N] = { NO };
        if (on) {
            for (int i = 0; i < PHYS_N; i++) {
                NSString *s = [[self fv:[NSString stringWithFormat:@"p%d", i]] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                if (!s.length) continue;
                float v = s.floatValue;
                if (!isfinite(v)) continue;
                vals[i] = clampf(v, -100000, 100000);
                has[i] = YES;
            }
        }
        [self st:@"phys" set:physicsOp(on ? 1 : 2, vals, has)];
    }];
    [self note:@"Physics: -" key:@"phys"];
    [self sw:@"Lane change toward boundaries" block:^(BOOL on) { [self st:@"phys" set:setBoundaryLane(on)]; }];

    [self section:@"MOVEMENT"];
    [self sw:@"Infinite jumps" block:^(BOOL on) { gInfJump = on; }];
    [self sw:@"No boundary impact" block:^(BOOL on) {
        gNoBound = on;
        if (!on) motorBool(mSetBound, false);
    }];
    [self sw:@"Auto jump (bunny hop)" block:^(BOOL on) { gAutoJump = on; }];
    [self section:@"NO PULLBACK"];
    [self modSwitch:@"No pullback (never snap to the nearest lane)" flag:F_NOPULL];

    [self section:@"NO PULLBACK (TRAIN SIDES)"];
    [self sw:@"No pullback: stay next to trains (separate from rail snap)" block:^(BOOL on) {
        fl[F_NOPULL2] = on;
        if (on) {
            // 1) stop the lane pullback hooks, 2) stop the side-impact push, 3) allow lane changes toward boundaries,
            // 4) turn off boundary impact (re-applied every half second while a run is active)
            int r = hooksEnsure(F_NOPULL2);
            if (!gNoBound) { gNoBound = YES; gNP2Bound = YES; }
            NSString *c = setBoundaryLane(YES);
            [self st:@"mods" set:r < 0 ? hookStatus(r)
                : [NSString stringWithFormat:@"No pullback on: hooks %d, %@", hooksDone(), c]];
        } else {
            if (gNP2Bound) { gNoBound = NO; gNP2Bound = NO; motorBool(mSetBound, false); }
            [self st:@"mods" set:setBoundaryLane(NO)];
        }
    }];

    [self section:@"RAIL SNAP"];
    [self sw:@"Rail snap (3-finger press)" block:^(BOOL on) {
        gRailOn = on;
        self->_railGR.enabled = on;
        self->_railBounceGR.enabled = on;
        if (on) {
            // no pullback to the lane, no crash on contact, clip into trains so the character goes over them
            int worst = 0;
            for (int i = 0; i < 3; i++) {
                if (!fl[kRailFlags[i]]) { fl[kRailFlags[i]] = true; gRailForced[i] = YES; }
                int r = hooksEnsure(kRailFlags[i]);
                if (r < 0) worst = -1;
            }
            [self st:@"rail" set:worst < 0 ? @"No hook engine: rail snap works but may not hold"
                                           : @"On: press 3 fingers on the screen during a run"];
        } else {
            for (int i = 0; i < 3; i++) {
                if (gRailForced[i]) { fl[kRailFlags[i]] = false; gRailForced[i] = NO; }
            }
            gRailBounceRun = NO;
            if (gRailSnapped) { gRailSnapped = NO; if (!gSpin) spinRestore(); }
            [self st:@"rail" set:@"Off: 3-finger press does nothing"];
        }
    }];
    [self sw:@"Snap to the right rail (default left)" block:^(BOOL on) { gRailRight = on; }];
    [self sw:@"Auto up and down (2-finger toggle) (fixed)" block:^(BOOL on) {
        gRailBounceEn = on;
        if (!on) gRailBounceRun = NO;
        [self st:@"rail" set:on ? @"Up/down ready: press 2 fingers to start / stop"
                                : @"Up/down off"];
    }];
    [self fld:@"Up/down pace (seconds per cycle)" key:@"railpace" text:@"0.17" kb:KBN];
    [self fld:@"Custom X position (empty = auto)" key:@"railx" text:@"" kb:KBN];
    [self fld:@"Face right (degrees)" key:@"railyaw" text:@"25" kb:KBN];
    [self note:@"Rail snap: off" key:@"rail"];

    [self section:@"MODEL"];
    [self fld:@"Spin X deg/s" key:@"rx" text:@"0" kb:KBN];
    [self fld:@"Spin Y deg/s" key:@"ry" text:@"360" kb:KBN];
    [self fld:@"Spin Z deg/s" key:@"rz" text:@"0" kb:KBN];
    [self sw:@"Spin around itself" block:^(BOOL on) {
        gSpin = on;
        if (!on) spinRestore();
    }];
    [self fld:@"Scale X" key:@"sx" text:@"1" kb:KBN];
    [self fld:@"Scale Y" key:@"sy" text:@"1" kb:KBN];
    [self fld:@"Scale Z" key:@"sz" text:@"1" kb:KBN];
    [self sw:@"Custom scale" block:^(BOOL on) {
        gScaleOn = on;
        if (!on) scaleRestore();
    }];
    [self fld:@"Animation speed" key:@"anim" text:@"1" kb:KBN];
    [self sw:@"Custom animation speed" block:^(BOOL on) {
        [self st:@"model" set:setAnimSpeed(on ? [self ff:@"anim" def:1] : 1.f)];
    }];
    [self note:@"" key:@"model"];

    [self section:@"POWERUPS"];
    NSArray *pw = @[@[@"Magnet", @"HandleMagnetPickedUp"], @[@"Jetpack", @"HandleJetpackPickedUp"],
                    @[@"Super sneakers", @"HandleSuperSneakersPickedUp"], @[@"Double score", @"HandleDoubleScorePickedUp"],
                    @[@"Mystery", @"HandleMysteryPowerupPickedUp"], @[@"Pogostick", @"HandlePogostickPickedUp"],
                    @[@"Hoverboard", @"TryToActivateHoverboard"]];
    for (NSUInteger i = 0; i < pw.count; i += 2) {
        for (int j = 0; j < 2 && i + j < pw.count; j++) {
            NSString *title = pw[i + j][0], *mn = pw[i + j][1];
            [self btn:title color:0x6B5BD9 slot:j of:2 block:^{
                BOOL ok = callPowerup(mn.UTF8String);
                [self st:@"pw" set:[title stringByAppendingString:ok ? @": granted" : @": not available"]];
            }];
        }
        [self endRow];
    }
    [self note:@"" key:@"pw"];
    [self endPage];
}

- (void)buildWorld {
    [self beginPage];
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    [self section:@"MAP CHANGER"];
    [self makeField:CGRectMake(12, _y, _pw - 24 - 74, 38) key:@"city" text:[ud stringForKey:@"fz_city"] ?: @"tokyo" kb:KBT];
    UIButton *lb = [UIButton buttonWithType:UIButtonTypeCustom];
    lb.frame = CGRectMake(_pw - 12 - 66, _y, 66, 38);
    lb.backgroundColor = C(mixHex(gThAcc, 0x000000, 0.45f), 1);
    themed(lb, @"th.btn2");
    lb.layer.cornerRadius = 12;
    lb.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
    [lb setTitle:@"List" forState:UIControlStateNormal];
    [lb setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    [_cur addSubview:lb];
    [self bind:lb event:UIControlEventTouchUpInside block:^(id s) { [self showCities]; }];
    _y += 46;
    [self btn:@"Apply map" color:0x3B7DDD slot:0 of:1 block:^{
        NSString *city = [[self fv:@"city"] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if (!city.length) { [self st:@"map" set:@"Enter a map name"]; return; }
        [NSUserDefaults.standardUserDefaults setObject:city forKey:@"fz_city"];
        [self st:@"map" set:loadCity(city.UTF8String)];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            NSString *c = currentCity();
            if (c.length) [self st:@"map" set:[@"Current map: " stringByAppendingString:c]];
        });
    }];
    [self endRow];
    [self note:@"Map: -" key:@"map"];

    [self section:@"TRAINS"];
    [self fld:@"Speed override" key:@"trspeed" text:@"0" kb:KBN];
    [self sw:@"Override moving train speed" block:^(BOOL on) {
        gTrainOn = on;
        if (!on) restoreTrains();
    }];
    [self fld:@"Spin X deg/s" key:@"trx" text:@"0" kb:KBN];
    [self fld:@"Spin Y deg/s" key:@"try" text:@"90" kb:KBN];
    [self fld:@"Spin Z deg/s" key:@"trz" text:@"0" kb:KBN];
    [self sw:@"Spin trains" block:^(BOOL on) { gTrSpin = on; }];
    [self fld:@"Train scale" key:@"trs" text:@"1" kb:KBN];
    [self sw:@"Scale trains" block:^(BOOL on) {
        gTrScale = on;
        if (!on) tlApply(&gTrains, mSetScale, gOneScale);
    }];

    [self section:@"PICKUPS"];
    [self fld:@"Rotation speed" key:@"pkspeed" text:@"180" kb:KBN];
    [self sw:@"Override pickup rotation" block:^(BOOL on) {
        gPickOn = on;
        if (!on) restorePicks();
    }];
    [self fld:@"Pickup scale" key:@"pks" text:@"1" kb:KBN];
    [self sw:@"Scale pickups" block:^(BOOL on) {
        gPkScale = on;
        if (!on) tlApply(&gPicks, mSetScale, gOneScale);
    }];
    [self sw:@"Hide all coins (no-coin practice)" block:^(BOOL on) { gHideCoins = on; }];

    [self section:@"FOG"];
    [self fld:@"Start distance" key:@"fogs" text:@"450" kb:KBN];
    [self fld:@"End distance" key:@"foge" text:@"680" kb:KBN];
    [self fld:@"Color (hex RRGGBB)" key:@"fogc" text:@"8CBFFF" kb:KBT];
    [self sw:@"Enable fog" block:^(BOOL on) {
        gFog = on;
        fogApply(on);
    }];

    [self section:@"CAMERA (0 = unchanged)"];
    [self fld:@"Field of view" key:@"fov" text:@"0" kb:KBN];
    [self fld:@"Near clip" key:@"near" text:@"0" kb:KBN];
    [self fld:@"Far clip" key:@"far" text:@"0" kb:KBN];
    [self sw:@"Apply camera values" block:^(BOOL on) {
        gCamOn = on;
        fl[F_FOV] = on;
        if (on) hooksEnsure(F_FOV);
    }];

    [self section:@"PRESET: Nearest Eurfex"];
    [self btn:@"Apply preset" color:0x1FA971 slot:0 of:2 block:^{ [self applyEurfex]; }];
    [self btn:@"Camera off" color:0xC24A4A slot:1 of:2 block:^{ [self clearCamSwitches]; }];
    [self endRow];
    [self section:@"FREECAM (needs hooks)"];
    [self fld:@"Speed (units/s)" key:@"fcspeed" text:@"60" kb:KBN];
    [self sw:@"Freecam (joystick = move, drag = look)" block:^(BOOL on) {
        gFreecam = on;
        gFcInit = NO;
        gFcMask = 0;
        gJoy[0] = gJoy[1] = 0;
        self->_joy.hidden = !on;
        for (UIView *v in self->_fcBtns) v.hidden = !on;
        self->_camPan.enabled = on;
        if (on) {
            int r = hooksEnsure(F_CAM);
            [self st:@"cam" set:r < 0 ? hookStatus(r) : @"Freecam on: game input is off"];
        } else if (il2cppReady()) {
            camInputEnable(YES);
            camBendReapply();
            [self st:@"cam" set:@"Freecam off"];
        }
    }];

    [self section:@"CAMERA ROTATION / POSITION (needs hooks)"];
    [self fld:@"Rotation X" key:@"crx" text:@"0" kb:KBN];
    [self fld:@"Rotation Y" key:@"cry" text:@"0" kb:KBN];
    [self fld:@"Rotation Z" key:@"crz" text:@"0" kb:KBN];
    [self sw:@"Custom camera rotation" block:^(BOOL on) { gCamRot = on; if (on) hooksEnsure(F_CAM); }];
    [self fld:@"Spin speed" key:@"cspin" text:@"1" kb:KBN];
    [self sw:@"Spin X" block:^(BOOL on) { gCamSpin[0] = on; if (on) hooksEnsure(F_CAM); }];
    [self sw:@"Spin Y" block:^(BOOL on) { gCamSpin[1] = on; if (on) hooksEnsure(F_CAM); }];
    [self sw:@"Spin Z" block:^(BOOL on) { gCamSpin[2] = on; if (on) hooksEnsure(F_CAM); }];
    [self fld:@"Offset X" key:@"cox" text:@"0" kb:KBN];
    [self fld:@"Offset Y" key:@"coy" text:@"0" kb:KBN];
    [self fld:@"Offset Z" key:@"coz" text:@"0" kb:KBN];
    [self sw:@"Camera follows player with this offset" block:^(BOOL on) { gCamPosOn = on; if (on) hooksEnsure(F_CAM); }];
    [self seg:@[@"2D off", @"2D right", @"2D left"] block:^(int i) {
        gCamRot = i != 0;
        gCamPosOn = i != 0;
        float ry = i == 1 ? 270 : (i == 2 ? 90 : 0), ox = i == 1 ? 90 : (i == 2 ? -90 : 0), oy = i ? 20 : 0, oz = i ? -165 : 0;
        self->_fields[@"crx"].text = @"0";
        self->_fields[@"cry"].text = [NSString stringWithFormat:@"%g", ry];
        self->_fields[@"crz"].text = @"0";
        self->_fields[@"cox"].text = [NSString stringWithFormat:@"%g", ox];
        self->_fields[@"coy"].text = [NSString stringWithFormat:@"%g", oy];
        self->_fields[@"coz"].text = [NSString stringWithFormat:@"%g", oz];
        [self syncLive];
        if (i) hooksEnsure(F_CAM);
    }];
    [self fld:@"Strafe amplitude" key:@"bhs" text:@"20" kb:KBN];
    [self fld:@"Strafe speed" key:@"bhsp" text:@"0.05" kb:KBN];
    [self sw:@"Camera strafing (bhop)" block:^(BOOL on) { gCamBHop = on; if (on) hooksEnsure(F_CAM); }];
    [self fld:@"Spin duration (s)" key:@"bhspin" text:@"1" kb:KBN];
    [self btn:@"Spin 360 now" color:0x3B7DDD slot:0 of:1 block:^{ gBHopSpinReq = YES; }];
    [self endRow];

    [self section:@"FIRST PERSON (needs hooks)"];
    [self fld:@"Offset X" key:@"fpx" text:@"0" kb:KBN];
    [self fld:@"Offset Y" key:@"fpy" text:@"10" kb:KBN];
    [self fld:@"Offset Z" key:@"fpz" text:@"-180" kb:KBN];
    [self sw:@"First person view" block:^(BOOL on) {
        gFirstPerson = on;
        if (on) {
            int r = hooksEnsure(F_CAM);
            [self st:@"cam" set:r < 0 ? hookStatus(r) : @"First person on"];
        } else {
            fpRestore();
            [self st:@"cam" set:@"First person off"];
        }
    }];

    [self section:@"WORLD BEND / LENS"];
    [self fld:@"Bend X" key:@"bendx" text:@"-0.0005" kb:KBN];
    [self fld:@"Bend Y" key:@"bendy" text:@"-0.0003" kb:KBN];
    [self sw:@"Custom world bend" block:^(BOOL on) {
        gCamBendOn = on;
        if (il2cppReady()) camBendReapply();
    }];
    [self fld:@"Auto bend strength" key:@"abs" text:@"0.001" kb:KBN];
    [self fld:@"Auto bend speed" key:@"abspd" text:@"0.05" kb:KBN];
    [self sw:@"Auto bend (swaying curve)" block:^(BOOL on) {
        gCamAutoBend = on;
        if (il2cppReady()) camBendReapply();
    }];
    [self fld:@"Orthographic size" key:@"orsize" text:@"20" kb:KBN];
    [self sw:@"Orthographic camera" block:^(BOOL on) {
        gCamOrtho = on;
        if (!on) camResetSettings();
    }];
    [self fld:@"Aspect ratio (0 = default)" key:@"aspect" text:@"0" kb:KBN];
    [self sw:@"Custom aspect ratio" block:^(BOOL on) {
        gCamAspectOn = on;
        if (!on) camResetSettings();
    }];
    [self sw:@"Deferred rendering path" block:^(BOOL on) {
        gCamDeferred = on;
        if (!on) camResetSettings();
    }];

    [self section:@"CAMERA SHAKE"];
    [self fld:@"Shake duration" key:@"shl" text:@"0" kb:KBN];
    [self fld:@"Shake power" key:@"shp" text:@"0" kb:KBN];
    [self fld:@"Tilt" key:@"tilt" text:@"0" kb:KBN];
    [self sw:@"Apply shake values" block:^(BOOL on) { gCamShakeOn = on; }];
    [self btn:@"Revive effect" color:0x4A4A5A slot:0 of:3 block:^{ [self st:@"cam" set:camEffect("PlayReviveEffect") ? @"Revive effect played" : @"Not available"]; }];
    [self btn:@"Stripes on" color:0x4A4A5A slot:1 of:3 block:^{ [self st:@"cam" set:camEffect("PlaySpeedStripes") ? @"Speed stripes on" : @"Not available"]; }];
    [self btn:@"Stripes off" color:0x4A4A5A slot:2 of:3 block:^{ [self st:@"cam" set:camEffect("StopSpeedStripes") ? @"Speed stripes off" : @"Not available"]; }];
    [self endRow];
    [self note:@"" key:@"cam"];
    [self endPage];
}

- (void)buildVisual {
    [self beginPage];
    [self section:@"ESP (markers, practice only)"];
    [self sw:@"ESP" block:^(BOOL on) {
        gEspOn = on;
        self->_esp.hidden = !on;
        if (on) { hooksEnsure(F_CAM); espRefresh(); }
        else { [self->_esp setDots:NULL count:0]; espClear(); }
    }];
    [self sw:@"Coins" block:^(BOOL on) { gEspCat[0] = on; }].on = YES;
    [self sw:@"Pickups / powerups" block:^(BOOL on) { gEspCat[1] = on; }].on = YES;
    [self sw:@"Trains" block:^(BOOL on) { gEspCat[2] = on; }].on = YES;
    [self sw:@"Police" block:^(BOOL on) { gEspCat[3] = on; }].on = YES;
    [self sw:@"Small boxes (fixed size)" block:^(BOOL on) { gEspSmall = on; }].on = YES;
    [self sw:@"Boxes" block:^(BOOL on) { gEspBoxes = on; }].on = YES;
    [self sw:@"Filled boxes" block:^(BOOL on) { gEspFill = on; }];
    [self sw:@"Lines (top of screen)" block:^(BOOL on) { gEspLines = on; }].on = YES;
    [self sw:@"Names" block:^(BOOL on) { gEspNames = on; }].on = YES;
    [self sw:@"Distance" block:^(BOOL on) { gEspDist = on; }].on = YES;
    [self fld:@"Range ahead" key:@"espr" text:@"1500" kb:KBN];
    [self fld:@"Box size multiplier" key:@"esps" text:@"1" kb:KBN];
    [self note:@"ESP: off" key:@"esp"];

    [self section:@"CHAMS (solid color, experimental)"];
    [self sw:@"Chams" block:^(BOOL on) {
        gChamOn = on;
        if (!gChamRecs) { gChamRecs = [NSMutableArray new]; gChamSeen = [NSMutableSet new]; }
        if (!on) {
            chamRestoreAll();
            chamFreeMats();
            [self st:@"cham" set:@"Chams: off"];
        }
    }];
    [self sw:@"See through walls" block:^(BOOL on) {
        gChamX = on;
        chamRestoreAll();
        chamFreeMats();
    }].on = YES;
    [self sw:@"Player" block:^(BOOL on) { gChamCat[0] = on; chamRestoreAll(); }].on = YES;
    [self sw:@"Trains" block:^(BOOL on) { gChamCat[1] = on; chamRestoreAll(); }].on = YES;
    [self sw:@"Pickups" block:^(BOOL on) { gChamCat[2] = on; chamRestoreAll(); }].on = YES;
    [self sw:@"Police" block:^(BOOL on) { gChamCat[3] = on; chamRestoreAll(); }];
    [self note:@"Chams: off" key:@"cham"];

    [self section:@"HUD"];
    [self sw:@"HUD (FPS / run / position / seed)" block:^(BOOL on) { [self setHud:on]; }];
    [self sw:@"List active features under HUD" block:^(BOOL on) { gHudList = on; }].on = YES;
    [self endPage];
}

// Recolours everything that was tagged with a theme role.
- (void)themeWalk:(UIView *)v {
    NSString *role = v.accessibilityIdentifier;
    if ([v isKindOfClass:UITextField.class]) {
        v.backgroundColor = C(mixHex(gThDeep, 0x000000, 0.4f), 0.9);
        v.layer.borderColor = C(PUR_HI, 0.45).CGColor;
    } else if ([v isKindOfClass:UISwitch.class]) {
        ((UISwitch *)v).onTintColor = C(PUR_ACC, 1);
        v.backgroundColor = TH_OFF;
    } else if ([v isKindOfClass:UISegmentedControl.class]) {
        ((UISegmentedControl *)v).selectedSegmentTintColor = C(PUR_ACC, 1);
        v.backgroundColor = C(mixHex(gThDeep, 0x000000, 0.4f), 0.9);
    } else if ([role hasPrefix:@"th."]) {
        if ([role isEqualToString:@"th.card"]) { v.backgroundColor = TH_CARD_BG; v.layer.borderColor = TH_CARD_BD.CGColor; }
        else if ([role isEqualToString:@"th.bar"]) v.backgroundColor = C(PUR_HI, 1);
        else if ([role isEqualToString:@"th.row"]) { v.backgroundColor = TH_ROW_BG; v.layer.borderColor = TH_ROW_BD.CGColor; }
        else if ([role isEqualToString:@"th.note"]) ((UILabel *)v).textColor = C(PUR_TXT, 1);
        else if ([role isEqualToString:@"th.hi"]) ((UILabel *)v).textColor = C(PUR_HI, 1);
        else if ([role isEqualToString:@"th.btn"]) v.backgroundColor = C(PUR_ACC, 1);
        else if ([role isEqualToString:@"th.btn2"]) v.backgroundColor = C(mixHex(gThAcc, 0x000000, 0.45f), 1);
        else if ([role isEqualToString:@"th.side"]) { v.backgroundColor = TH_SIDE_BG; v.layer.borderColor = TH_SIDE_BD.CGColor; }
        else if ([role isEqualToString:@"th.logo"]) v.layer.borderColor = C(PUR_HI, 0.6).CGColor;
        else if ([role isEqualToString:@"th.close"]) v.backgroundColor = C(PUR_ACC, 0.45);
        else if ([role isEqualToString:@"th.pill"]) { v.backgroundColor = C(mixHex(gThDeep, 0x000000, 0.4f), 0.9); v.layer.borderColor = C(PUR_HI, 0.25).CGColor; }
    }
    for (UIView *c in v.subviews) [self themeWalk:c];
}

- (void)applyTheme {
    _panel.layer.borderColor = C(PUR_HI, 0.55).CGColor;
    _panel.layer.shadowColor = C(PUR_ACC, 1).CGColor;
    _tintView.backgroundColor = C(PUR_DEEP, gThAlpha);
    _blurView.hidden = !gThBlur;
    _icon.backgroundColor = C(mixHex(gThAcc, 0x000000, 0.6f), 0.95);
    _icon.layer.borderColor = C(PUR_HI, 0.65).CGColor;
    [self themeWalk:_panel];
    for (UIView *r in _rowBg.allValues) r.tag = 0;     // let switch rows re-evaluate their lit colour
    [self tintRows];
    [self selectTab:_curTab];
}

- (void)saveTheme {
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    [ud setInteger:gThAcc forKey:@"fz_th2_acc"];
    [ud setInteger:gThHi forKey:@"fz_th2_hi"];
    [ud setInteger:gThDeep forKey:@"fz_th2_deep"];
    [ud setFloat:gThAlpha forKey:@"fz_th2_alpha"];
    [ud setBool:gThBlur forKey:@"fz_th2_blur"];
}

- (void)setThemeAcc:(int)acc hi:(int)hi deep:(int)deep {
    gThAcc = acc; gThHi = hi; gThDeep = deep;
    _fields[@"th_acc"].text = [NSString stringWithFormat:@"%06X", acc];
    _fields[@"th_hi"].text = [NSString stringWithFormat:@"%06X", hi];
    _fields[@"th_deep"].text = [NSString stringWithFormat:@"%06X", deep];
    [self saveTheme];
    [self applyTheme];
}

- (void)buildSettings {
    [self beginPage];
    static const struct { const char *n; int acc, hi, deep; } P[6] = {
        { "Purple", 0x7C4DDB, 0xB79CFF, 0x201439 }, { "Blue",   0x2F7BE0, 0x8FBFFF, 0x0C203A },
        { "Green",  0x1FA971, 0x7EE2B8, 0x082C1D }, { "Red",    0xD8404F, 0xFF9AA3, 0x381115 },
        { "Pink",   0xD6409F, 0xFFA0DD, 0x381129 }, { "Orange", 0xE8832A, 0xFFC48A, 0x3C220B },
    };
    [self section:@"COLOR PRESETS"];
    for (int row = 0; row < 2; row++) {
        for (int j = 0; j < 3; j++) {
            int k = row * 3 + j;
            NSString *name = [NSString stringWithUTF8String:P[k].n];
            UIButton *pb = [self btn:name color:P[k].acc slot:j of:3 block:^{
                [self setThemeAcc:P[k].acc hi:P[k].hi deep:P[k].deep];
                [self st:@"theme" set:[@"Theme: " stringByAppendingString:name]];
            }];
            pb.backgroundColor = C(P[k].acc, 1);
        }
        [self endRow];
    }
    [self note:@"Theme: saved colors" key:@"theme"];

    [self section:@"CUSTOM COLORS (hex, like 7C4DDB)"];
    [self fld:@"Accent: switches, buttons, selection" key:@"th_acc" text:[NSString stringWithFormat:@"%06X", gThAcc] kb:KBT];
    [self fld:@"Highlight: borders, bars, lit rows" key:@"th_hi" text:[NSString stringWithFormat:@"%06X", gThHi] kb:KBT];
    [self fld:@"Menu color: window background" key:@"th_deep" text:[NSString stringWithFormat:@"%06X", gThDeep] kb:KBT];
    [self fld:@"Menu opacity (0.4 to 1)" key:@"th_alpha" text:[NSString stringWithFormat:@"%.2f", gThAlpha] kb:KBN];
    [self btn:@"Apply colors" color:0x3B7DDD slot:0 of:1 block:^{
        int a, h, d;
        if (!thParseHex([self fv:@"th_acc"], &a)) { [self st:@"theme" set:@"Accent must be 6 hex digits, like 7C4DDB"]; return; }
        if (!thParseHex([self fv:@"th_hi"], &h)) { [self st:@"theme" set:@"Highlight must be 6 hex digits, like B79CFF"]; return; }
        if (!thParseHex([self fv:@"th_deep"], &d)) { [self st:@"theme" set:@"Menu color must be 6 hex digits, like 0B0714"]; return; }
        gThAlpha = clampf([self ff:@"th_alpha" def:0.8f], 0.4f, 1.f);
        [self setThemeAcc:a hi:h deep:d];
        [self st:@"theme" set:@"Custom colors applied"];
    }];
    [self endRow];

    [self section:@"WINDOW"];
    UISwitch *bs = [self sw:@"Glass blur" block:^(BOOL on) {
        gThBlur = on;
        [self saveTheme];
        [self applyTheme];
    }];
    bs.on = gThBlur;
    [self btn:@"Reset to default purple" color:0x3B7DDD slot:0 of:1 block:^{
        gThAlpha = 0.86f;
        gThBlur = YES;
        self->_fields[@"th_alpha"].text = @"0.86";
        ((UISwitch *)self->_switches[@"Glass blur"]).on = YES;
        [self setThemeAcc:0x7C4DDB hi:0xB79CFF deep:0x201439];
        [self st:@"theme" set:@"Theme reset to default purple"];
    }];
    [self endRow];
    [self endPage];
}

- (void)buildMods {
    [self beginPage];
    [self note:@"Hooks need JIT enabled (SideStore / JitStreamer) or Substrate / ElleKit" key:@"mods"];
    {
        UILabel *cl = [self note:@"Last run: ..." key:@"crumb"];
        cl.adjustsFontSizeToFitWidth = YES;
        cl.minimumScaleFactor = 0.55f;
        UILabel *il = [self note:@"Hook info: ..." key:@"hookinfo"];
        il.adjustsFontSizeToFitWidth = YES;
        il.minimumScaleFactor = 0.5f;
        UILabel *xl = [self note:@"Crash: ..." key:@"crashinfo"];
        xl.adjustsFontSizeToFitWidth = YES;
        xl.minimumScaleFactor = 0.45f;
        /* read the log file a few seconds after start, never during loading */
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(8 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [self st:@"crumb" set:[NSString stringWithFormat:@"Last run: %s", crumbPrev()]];
            [self st:@"hookinfo" set:[NSString stringWithFormat:@"Hook info: %s", crumbInfoText()]];
            [self st:@"crashinfo" set:[NSString stringWithFormat:@"Crash: %s", crashPrevText()]];
        });
    }
    [self section:@"GOD MODE"];
    [self modSwitch:@"God V1 (no impacts)" flag:F_GOD1];
    [self modSwitch:@"God V2 (cannot die)" flag:F_GOD2];
    [self modSwitch:@"God V3 (auto revive)" flag:F_GOD3];
    [self modSwitch:@"God V5 (edges + no stumble)" flag:F_GOD5];
    [self section:@"MOVEMENT"];
    [self modSwitch:@"No stumble" flag:F_NOSTUMBLE];
    [self modSwitch:@"No gravity" flag:F_NOGRAV];
    [self modSwitch:@"Clip into trains" flag:F_CLIPTRAIN];
    [self modSwitch:@"Dirt trail glitch" flag:F_DIRT];
    [self section:@"CHALLENGES"];
    [self modSwitch:@"No jump" flag:F_NOJUMP];
    [self modSwitch:@"No dive / roll" flag:F_NODIVE];
    [self modSwitch:@"One lane (no lane change)" flag:F_NOLANE];
    [self modSwitch:@"No pickups at all" flag:F_NODET];
    [self section:@"VISUALS OFF"];
    [self modSwitch:@"No particle effects" flag:F_FX];
    [self modSwitch:@"Invisible props" flag:F_PROPS];
    [self modSwitch:@"No speed stripes" flag:F_STRIPES];
    [self modSwitch:@"No camera shake" flag:F_SHAKE];
    [self modSwitch:@"Camera follow" flag:F_CAMFOLLOW];
    [self modSwitch:@"Stop camera" flag:F_CAMSTOP];
    [self modSwitch:@"No character animations" flag:F_ANIM];
    [self modSwitch:@"No lane rotation" flag:F_NOROT];
    [self section:@"AUDIO / POLICE"];
    [self modSwitch:@"Mute character and train sounds" flag:F_SND];
    [self modSwitch:@"Police: 0 reaction delay" flag:F_ZEROREACT];
    [self endPage];
}

- (void)setSwitch:(NSString *)title on:(BOOL)on {
    UISwitch *s = _switches[title];
    if (!s || s.isOn == on) return;
    s.on = on;
    [s sendActionsForControlEvents:UIControlEventValueChanged];
}

- (void)applyEurfex {
    NSDictionary *f = @{ @"fov": @"135", @"cox": @"0", @"coy": @"4", @"coz": @"0",
                         @"crx": @"0", @"cry": @"25", @"crz": @"0",
                         @"bendx": @"0", @"bendy": @"0.004", @"bhs": @"6", @"bhsp": @"0.005",
                         @"ts": @"0.05", @"apitch": @"0.05" };
    for (NSString *k in f) _fields[k].text = f[k];
    [self syncLive];
    NSArray *on = @[@"Apply camera values", @"First person view", @"Camera follows player with this offset",
                    @"Custom camera rotation", @"Custom world bend", @"Camera strafing (bhop)",
                    @"Enable time scale", @"Sound speed (pitch of all game sounds)"];
    for (NSString *t in on) [self setSwitch:t on:YES];
    [self st:@"cam" set:@"Preset applied"];
}

- (void)clearCamSwitches {
    NSArray *off = @[@"Apply camera values", @"First person view", @"Camera follows player with this offset",
                     @"Custom camera rotation", @"Custom world bend", @"Camera strafing (bhop)", @"Freecam (joystick = move, drag = look)"];
    for (NSString *t in off) [self setSwitch:t on:NO];
    [self st:@"cam" set:@"Camera features off"];
}

- (void)showCities {
    [_panel endEditing:YES];
    UIViewController *vc = keyWindow().rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Maps" message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    for (NSString *c in cityIds()) {
        [a addAction:[UIAlertAction actionWithTitle:c style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
            self->_fields[@"city"].text = c;
        }]];
    }
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    a.popoverPresentationController.sourceView = _panel;
    a.popoverPresentationController.sourceRect = _panel.bounds;
    [vc presentViewController:a animated:YES completion:nil];
}

- (void)setHud:(BOOL)on {
    UIWindow *w = keyWindow();
    _hudOn = on;
    if (on && w) {
        if (!_hudBox) {
            _hudBox = [[UIView alloc] initWithFrame:CGRectMake(10, w.safeAreaInsets.top + 4, 224, 60)];
            _hudBox.backgroundColor = UC(0x000000, 0.62);
            _hudBox.layer.cornerRadius = 10;
            _hudBox.layer.borderWidth = 1;
            _hudBox.layer.borderColor = UC(0xFFFFFF, 0.35).CGColor;
            _hudBox.userInteractionEnabled = NO;
            _hud = [[UILabel alloc] initWithFrame:CGRectMake(8, 6, 208, 48)];
            _hud.numberOfLines = 0;
            _hud.font = [UIFont monospacedSystemFontOfSize:11 weight:UIFontWeightSemibold];
            _hud.textColor = UIColor.whiteColor;
            [_hudBox addSubview:_hud];
        }
        [w addSubview:_hudBox];
        hooksEnsure(F_SEED);
    } else {
        [_hudBox removeFromSuperview];
    }
}

- (NSString *)activeList {
    static const char *names[F_COUNT] = {
        "No stumble", "No gravity", "Clip trains", "Dirt glitch", "God V1", "God V2", "God V3", "God V5",
        "No jump", "No dive", "One lane", "No pickups", "No particles", "Invisible props", "No speed stripes",
        "No cam shake", "Muted", "No anims", "No lane rotation", "Police 0 delay", NULL, NULL, NULL,
        "No pullback", NULL, NULL, NULL, NULL, NULL, NULL, NULL, "No pullback (train sides)"
    };
    NSMutableArray *a = [NSMutableArray array];
    if (gLock) [a addObject:[NSString stringWithFormat:@"Seed lock %d", gSeed]];
    if (gHbMode == 1) [a addObject:@"Hoverboard tap off"];
    if (gHbMode == 2) [a addObject:[NSString stringWithFormat:@"Hoverboard %d taps", gHbTaps]];
    if (gTS) [a addObject:[NSString stringWithFormat:@"Time x%.2f", gTSValue]];
    if (gFpsOn) [a addObject:gFpsUnl ? @"Unlimited FPS" : @"FPS limit"];
    if (gFastReset) [a addObject:@"Fast reset"];
    if (gInfJump) [a addObject:@"Infinite jumps"];
    if (gNoBound) [a addObject:@"No boundary impact"];
    if (gAutoJump) [a addObject:@"Auto jump"];
    if (gNoclip) [a addObject:@"Noclip"];
    if (gSpin) [a addObject:@"Spin"];
    if (gScaleOn) [a addObject:@"Scale"];
    if (gTrainOn) [a addObject:@"Train speed"];
    if (gTrSpin) [a addObject:@"Spin trains"];
    if (gTrScale) [a addObject:@"Scale trains"];
    if (gAudOn) [a addObject:gAudSync ? @"Sound follows time" : [NSString stringWithFormat:@"Sound pitch %.2f", gAudPitch]];
    if (gPickOn) [a addObject:@"Pickup rotation"];
    if (gPkScale) [a addObject:@"Scale pickups"];
    if (gHideCoins) [a addObject:@"Hide coins"];
    if (gFog) [a addObject:@"Fog"];
    if (gCamOn) [a addObject:@"Camera values"];
    if (gFirstPerson) [a addObject:@"First person"];
    if (gFreecam) [a addObject:@"Freecam"];
    if (gEspOn) [a addObject:@"ESP"];
    if (gChamOn) [a addObject:@"Chams"];
    if (gTurbo) [a addObject:[NSString stringWithFormat:@"Turbo %d/s", gTurboRate]];
    if (gMacRec) [a addObject:@"Macro record"];
    if (gMacPlay) [a addObject:@"Macro play"];
    for (int i = 0; i < F_COUNT; i++) if (fl[i] && names[i]) [a addObject:[NSString stringWithUTF8String:names[i]]];
    NSMutableString *s = [NSMutableString string];
    for (NSString *x in a) [s appendFormat:@"\n+ %@", x];
    return a.count ? [NSString stringWithFormat:@"\n-- ACTIVE (%d) --%@", (int)a.count, s] : @"";
}

- (void)hudUpdate {
    NSString *pos = @"No run";
    float elapsed = 0;
    void *mo = cachedMotor();
    if (mo) {
        float p[3];
        if (motorPos(mo, p)) {
            pos = [NSString stringWithFormat:@"X %.1f Y %.1f Z %.1f", p[0], p[1], p[2]];
            void *et = mGetElapsed ? callM(mGetElapsed, mo, NULL) : NULL;
            if (et) elapsed = floatOf(et);
        } else {
            dropMotor();
        }
    }
    NSString *seed = gLastSeed ? [NSString stringWithFormat:@"%d", gLastSeed] : (gLock ? [NSString stringWithFormat:@"%d", gSeed] : @"-");
    NSString *text = [NSString stringWithFormat:@"FPS %.0f | RUN %.2fs\n%@\nSEED %@%@", _fps, elapsed, pos, seed, gHudList ? [self activeList] : @""];
    _hud.text = text;
    CGSize s = [_hud sizeThatFits:CGSizeMake(208, 2000)];
    _hud.frame = CGRectMake(8, 6, 208, s.height);
    CGRect f = _hudBox.frame;
    f.size.height = s.height + 12;
    _hudBox.frame = f;
}

- (void)tick10 {
    if (gTS) applyTimeScale();
    motorTick();
    if (gFog) fogApply(YES);
    static int skip = 0;
    if ((skip++ & 1) == 0) hideCoinsTick();
    fastResetTick();
    if (_hudOn) [self hudUpdate];
}

- (void)tick2 {
    if (gLock) {
        int n = applySeed(YES);
        if (n == 0) [self st:@"seed" set:@"Seed: waiting for RouteConfig (start a run)"];
        else if (n > 0) [self st:@"seed" set:[NSString stringWithFormat:@"Seed: LOCKED %d", gSeed]];
    }
    if (gHbMode != 0) applyHbInput();
    if (gFirstPerson) fpHide();
    worldTick();
    if (gFpsOn) fpsApply();
    if (gTrSpin || gTrScale || gPkScale) {
        void *mo = cachedMotor();
        float p[3];
        if (mo && motorPos(mo, p)) {
            if (gTrSpin || gTrScale) tlRefresh(&gTrains, "MovingTrain", p[2], -80, 900);
            if (gPkScale) tlRefresh(&gPicks, "Pickup", p[2], -30, 500);
        }
    }
    if (gRailBounceRun) [self bounceStatus];
    [self tintRows];
    if (fl[F_NOPULL2]) setBoundaryLane(YES);
    // keep the seed the game is actually using up to date (needs the get_Seed hook)
    static BOOL seedHooked = NO;
    static int seedTries = 0;
    if (!seedHooked && seedTries < 120 && il2cppReady()) {
        seedTries++;
        int hr = hooksEnsure(F_SEED);
        if (hr > 0) seedHooked = YES;
        else if (hr < 0) seedTries = 999;                  // no hook engine on this device
    }
    if (gLastSeed) seedHooked = YES;
    {
        NSString *val = @"-", *note = @"Start a run to read the seed";
        if (gLastSeed) { val = [NSString stringWithFormat:@"%d", gLastSeed]; note = @"Seed the game is using"; }
        else if (gLock) { val = [NSString stringWithFormat:@"%d", gSeed]; note = @"Locked seed (the game is using this)"; }
        else {
            static int pollSkip = 0;
            if ((pollSkip++ & 1) == 0) curSeedPoll();
            if (gSeedState == 3) { val = [NSString stringWithFormat:@"%d", gDirectSeed]; note = @"Seed the game is using"; }
            else if (gSeedState == 4) note = @"This build picks a new seed on every read, so it can't be shown. Lock a seed to see it";
            else if (gSeedState == 5) note = @"Seed getter not found in this game version";
        }
        [self st:@"curseed" set:val];
        [self st:@"curseednote" set:note];
    }
    if (gMacRec || gMacPlay) [self st:@"mac" set:gMacPlay ? [NSString stringWithFormat:@"Playing %d / %d", gMacIdx, gMacN] : [NSString stringWithFormat:@"Recording: %d events", gMacN]];
    BOOL camOn = gCamRot || gCamPosOn || gFirstPerson || gFreecam || gCamBHop || gCamSpin[0] || gCamSpin[1] || gCamSpin[2]
        || gEspOn;
    hooksRetry(camOn);
    {
        static NSString *lastHookMsg;
        NSString *hr = hookReport(camOn);
        if (hr && ![hr isEqualToString:lastHookMsg]) {
            [self st:@"mods" set:hr];
            [self st:@"cam" set:hr];
        }
        lastHookMsg = hr;
    }
    if (camOn)
        [self st:@"cam" set:[NSString stringWithFormat:@"Camera hook: %s | calls %d", hookInstalled(F_CAM) ? "installed" : "NOT installed", gCamHookCalls]];
    if (gEspOn) {
        espRefresh();
        [self st:@"esp" set:[NSString stringWithFormat:@"ESP: %d tracked, %d on screen", gEspN, gEspDrawn]];
    }
    if (gChamOn) {
        chamRefresh();
        [self st:@"cham" set:gChamMsg];
    }
}

- (void)frame:(CADisplayLink *)l {
    CFTimeInterval now = CACurrentMediaTime();
    _frame++;
    _fpsFrames++;
    if (_fpsLast == 0) _fpsLast = now;
    if (now - _fpsLast >= 0.5) {
        _fps = _fpsFrames / (float)(now - _fpsLast);
        _fpsFrames = 0;
        _fpsLast = now;
    }
    if (!il2cppReady()) return;
    float dt = (float)(l.targetTimestamp - l.timestamp);
    modelFrame(dt);
    railTick();
    railBounceTick();
    macroFrame();
    turboFrame(dt);
    if (gAudOn || gAudVolOn) {
        static int audSkip = 0;
        if ((audSkip++ & 1) == 0) audioTick();
    }
    if (gCamOn) camTick();
    if (!hookInstalled(F_CAM)) camNoHookTick();
    if (gTrSpin && gTrains.n) {
        float v[3] = { gTrRate[0] * dt, gTrRate[1] * dt, gTrRate[2] * dt };
        tlApply(&gTrains, mRotate, v);
    }
    if (gTrScale && gTrains.n) tlApply(&gTrains, mSetScale, gTrScaleV);
    if (gPkScale && gPicks.n) tlApply(&gPicks, mSetScale, gPkScaleV);
    if (gEspOn && !hookInstalled(F_CAM) && (_frame & 1)) {
        FZDot d[ESP_MAX];
        int n = espProject(d);
        gEspDrawn = n;
        [_esp setDots:d count:n];
    }
    if (now - _t10 >= 0.1) { _t10 = now; [self tick10]; }
    if (now - _t2 >= 0.5) { _t2 = now; [self tick2]; }
}

- (void)railPress:(UILongPressGestureRecognizer *)g {
    if (!gRailOn || g.state != UIGestureRecognizerStateBegan) return;
    [self syncLive];
    gRailLastSnapT = CACurrentMediaTime();
    railSnap([self ff:@"railw" def:0], ^(NSString *msg) { [self st:@"rail" set:msg]; });
}

- (void)bounceToggle {
    [self syncLive];
    gRailBounceRun = !gRailBounceRun;
    if (gRailBounceRun) { gBounceNext = CACurrentMediaTime(); gBounceStep = 0; gBounceCalls = 0; gBounceFails = 0; }
    [self bounceStatus];
}

- (void)bounceStatus {
    if (!gRailBounceRun) { [self st:@"rail" set:@"Up/down: stopped (2 fingers or the button to start)"]; return; }
    [self st:@"rail" set:[NSString stringWithFormat:@"Up/down: RUNNING, %d steps, %d failed, height %.1f",
        gBounceCalls, gBounceFails, gHopUsedH > 0 ? gHopUsedH : railHopHeight()]];
}

- (void)railWatchDummy:(UIGestureRecognizer *)g {}

- (void)railFingers:(int)n {
    if (n != 2) return;                                    // 3 fingers = the lock, handled by its own gesture
    gBouncePresses++;
    if (!gRailOn || !gRailBounceEn) {
        [self st:@"rail" set:@"2 fingers seen, but Rail snap and Auto up and down must both be on"];
        return;
    }
    [self bounceToggle];
}

- (void)screenTap:(UITapGestureRecognizer *)g {
    if (gHbMode != 2) return;
    CFTimeInterval now = CACurrentMediaTime();
    if (now - _lastTap > (gHbTaps <= 3 ? 0.45 : 0.6)) _tapCount = 0;
    _lastTap = now;
    if (++_tapCount < gHbTaps) return;
    _tapCount = 0;
    NSString *an = tapActions()[MAX(0, MIN((int)tapActions().count - 1, gTapAction))];
    [self st:@"hb" set:[an stringByAppendingString:tapActionRun(gTapAction) ? @": done" : @": not available"]];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [self updateHb];
    });
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldReceiveTouch:(UITouch *)touch {
    UIView *v = touch.view;
    if ([v isKindOfClass:UIButton.class] || [v isKindOfClass:FZJoystick.class]) return NO;
    return !([v isDescendantOfView:_panel] || [v isDescendantOfView:_icon]);
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer *)other {
    return YES;
}

- (void)textFieldDidBeginEditing:(UITextField *)tf {
    UIScrollView *sv = (UIScrollView *)tf.superview;
    if ([sv isKindOfClass:UIScrollView.class])
        [sv setContentOffset:CGPointMake(0, MAX(0, tf.frame.origin.y - 70)) animated:YES];
}

- (void)textFieldDidEndEditing:(UITextField *)tf {
    [self syncLive];
    [self updateHb];
}

- (BOOL)textFieldShouldReturn:(UITextField *)tf {
    [tf resignFirstResponder];
    return YES;
}

- (void)panIcon:(UIPanGestureRecognizer *)g { dragView(_icon, g); }
- (void)panPanel:(UIPanGestureRecognizer *)g { dragView(_panel, g); }

- (void)fcDown:(UIButton *)b { gFcMask |= (int)b.tag; }
- (void)fcUp:(UIButton *)b { gFcMask &= ~(int)b.tag; }

- (void)camLook:(UIPanGestureRecognizer *)g {
    CGPoint t = [g translationInView:g.view];
    [g setTranslation:CGPointZero inView:g.view];
    gFcYaw += (float)t.x * 0.15f;
    gFcPitch = clampf(gFcPitch + (float)t.y * 0.15f, -89, 89);
}

- (void)showTapActions {
    [_panel endEditing:YES];
    UIViewController *vc = keyWindow().rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Tap action" message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    NSArray *names = tapActions();
    for (NSUInteger i = 0; i < names.count; i++) {
        NSString *n = names[i];
        [a addAction:[UIAlertAction actionWithTitle:n style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
            gTapAction = (int)i;
            [NSUserDefaults.standardUserDefaults setInteger:gTapAction forKey:@"fz_tapact"];
            [self->_tapBtn setTitle:[@"Action: " stringByAppendingString:n] forState:UIControlStateNormal];
            [self updateHb];
        }]];
    }
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    a.popoverPresentationController.sourceView = _panel;
    a.popoverPresentationController.sourceRect = _panel.bounds;
    [vc presentViewController:a animated:YES completion:nil];
}

- (void)toggle {
    [_panel endEditing:YES];
    _panel.hidden = !_panel.hidden;
    UIView *sv = _icon.superview;
    [sv bringSubviewToFront:_panel];
    [sv bringSubviewToFront:_icon];
    if (!_panel.hidden) {
        NSString *c = currentCity();
        if (c.length) [self st:@"map" set:[@"Current map: " stringByAppendingString:c]];
    }
}

- (void)install {
    UIWindow *w = keyWindow();
    if (!w) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [self install]; });
        return;
    }
    _pages = [NSMutableArray new];
    _fields = [NSMutableDictionary new];
    _status = [NSMutableDictionary new];
    _blocks = [NSMutableDictionary new];
    _switches = [NSMutableDictionary new];
    _rowBg = [NSMutableDictionary new];
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    if ([ud objectForKey:@"fz_th2_acc"]) gThAcc = (int)[ud integerForKey:@"fz_th2_acc"] & 0xFFFFFF;
    if ([ud objectForKey:@"fz_th2_hi"]) gThHi = (int)[ud integerForKey:@"fz_th2_hi"] & 0xFFFFFF;
    if ([ud objectForKey:@"fz_th2_deep"]) gThDeep = (int)[ud integerForKey:@"fz_th2_deep"] & 0xFFFFFF;
    if ([ud objectForKey:@"fz_th2_alpha"]) gThAlpha = clampf([ud floatForKey:@"fz_th2_alpha"], 0.4f, 1.f);
    if ([ud objectForKey:@"fz_th2_blur"]) gThBlur = [ud boolForKey:@"fz_th2_blur"];
    if ([ud objectForKey:@"fz_seed"]) gSeed = (int)[ud integerForKey:@"fz_seed"];
    if ([ud objectForKey:@"fz_tapact"]) gTapAction = (int)[ud integerForKey:@"fz_tapact"];
    if ([ud objectForKey:@"fz_taps"]) gHbTaps = (int)clampf((float)[ud integerForKey:@"fz_taps"], 2, 20);

    _esp = [[FZOverlay alloc] initWithFrame:w.bounds];
    _esp.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _esp.hidden = YES;
    [w addSubview:_esp];

    CGFloat S = 56;
    _icon = [UIButton buttonWithType:UIButtonTypeCustom];
    _icon.frame = CGRectMake(12, 120, S, S);
    _icon.layer.cornerRadius = S / 2;
    _icon.clipsToBounds = YES;
    _icon.backgroundColor = C(0x1A1030, 0.9);
    _icon.layer.borderWidth = 2;
    _icon.layer.borderColor = C(PUR_HI, 0.65).CGColor;
#ifdef FZ_HAS_ICON
    UIImage *img = [UIImage imageWithData:[NSData dataWithBytes:icon_png length:icon_png_len]];
    if (img) {
        [_icon setImage:img forState:UIControlStateNormal];
        _icon.imageView.contentMode = UIViewContentModeScaleAspectFill;
    }
#endif
    if (![_icon imageForState:UIControlStateNormal]) {
        [_icon setTitle:@"T" forState:UIControlStateNormal];
        _icon.titleLabel.font = [UIFont systemFontOfSize:18 weight:UIFontWeightBold];
    }
    [_icon addTarget:self action:@selector(toggle) forControlEvents:UIControlEventTouchUpInside];
    [_icon addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(panIcon:)]];
    [w addSubview:_icon];

    BOOL wide = w.bounds.size.width >= 700;      // iPad / large windows get the wide layout
    CGFloat pw = wide ? MIN(w.bounds.size.width - 48, 780) : MIN(w.bounds.size.width - 16, 430);
    CGFloat ph = MIN(wide ? 640 : 660, w.bounds.size.height - (wide ? 100 : 110));
    CGFloat sbW = wide ? 176 : 58, topH = 56;
    _wide = wide;
    _pageX = sbW + 16;
    _pageY = topH;
    _pw = pw - _pageX - 8;
    _panel = [[UIView alloc] initWithFrame:CGRectMake((w.bounds.size.width - pw) / 2, wide ? 50 : 60, pw, ph)];
    _panel.backgroundColor = UIColor.clearColor;
    _panel.layer.cornerRadius = 28;
    _panel.hidden = YES;
    _panel.layer.borderWidth = 1;
    _panel.layer.borderColor = C(PUR_HI, 0.55).CGColor;
    _panel.layer.shadowColor = C(PUR_ACC, 1).CGColor;
    _panel.layer.shadowOpacity = 0.6;
    _panel.layer.shadowRadius = 22;
    _panel.layer.shadowOffset = CGSizeMake(0, 6);

    // glass background
    UIVisualEffectView *blur = [[UIVisualEffectView alloc] initWithEffect:[UIBlurEffect effectWithStyle:UIBlurEffectStyleDark]];
    blur.frame = _panel.bounds;
    blur.layer.cornerRadius = 28;
    blur.clipsToBounds = YES;
    blur.userInteractionEnabled = NO;
    [_panel addSubview:blur];
    _blurView = blur;
    UIView *tint = [[UIView alloc] initWithFrame:_panel.bounds];
    tint.backgroundColor = C(PUR_DEEP, gThAlpha);
    _tintView = tint;
    blur.hidden = !gThBlur;
    tint.layer.cornerRadius = 28;
    tint.userInteractionEnabled = NO;
    [_panel addSubview:tint];

    // sidebar: logo, name, navigation
    UIView *side = [[UIView alloc] initWithFrame:CGRectMake(8, 8, sbW, ph - 16)];
    side.backgroundColor = TH_SIDE_BG;
    side.layer.cornerRadius = 22;
    side.layer.borderWidth = 1;
    side.layer.borderColor = TH_SIDE_BD.CGColor;
    themed(side, @"th.side");
    [_panel addSubview:side];

    UIImageView *logo = [[UIImageView alloc] initWithFrame:CGRectMake(wide ? 14 : (sbW - 40) / 2, 14, 40, 40)];
    logo.backgroundColor = TH_OFF;
    logo.layer.borderWidth = 1.5;
    logo.layer.borderColor = C(PUR_HI, 0.6).CGColor;
    themed(logo, @"th.logo");
    logo.layer.cornerRadius = 20;
    logo.clipsToBounds = YES;
    logo.contentMode = UIViewContentModeScaleAspectFill;
    logo.image = [_icon imageForState:UIControlStateNormal];
    if (!logo.image) {
        UILabel *t = label(@"T", logo.bounds, 20, UIFontWeightBold, UIColor.whiteColor);
        t.textAlignment = NSTextAlignmentCenter;
        [logo addSubview:t];
    }
    [side addSubview:logo];
    if (wide) {
        UILabel *nm = label(@"Tutel's iOS Menu", CGRectMake(62, 12, sbW - 70, 38), 15, UIFontWeightBold, UIColor.whiteColor);
        nm.numberOfLines = 2;
        [side addSubview:nm];
        [side addSubview:themed(label(@"by Tutel", CGRectMake(62, 50, sbW - 70, 14), 11, UIFontWeightMedium, C(PUR_HI, 1)), @"th.hi")];
    }

    NSArray *navNames = @[@"Run", @"Player", @"World", @"Visual", @"Mods", @"Settings"];
    NSArray *navIcons = @[@"play.fill", @"person.fill", @"globe", @"eye.fill", @"slider.horizontal.3", @"gearshape.fill"];
    _nav = [NSMutableArray new];
    CGFloat ny = wide ? 78 : 66, nh = wide ? 44 : 54, nbw = sbW - (wide ? 16 : 8);
    for (int i = 0; i < 6; i++) {
        UIButton *nb = [UIButton buttonWithType:UIButtonTypeCustom];
        nb.frame = CGRectMake(wide ? 8 : 4, ny + i * (nh + 6), nbw, nh);
        nb.layer.cornerRadius = 14;
        nb.tag = i;
        UIImage *im = [[UIImage systemImageNamed:navIcons[i]] imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate];
        UIImageView *iv = [[UIImageView alloc] initWithImage:im];
        iv.contentMode = UIViewContentModeScaleAspectFit;
        iv.frame = wide ? CGRectMake(14, (nh - 20) / 2, 20, 20) : CGRectMake((nbw - 20) / 2, 8, 20, 20);
        iv.tag = 101;
        [nb addSubview:iv];
        UILabel *tl = label(navNames[i], wide ? CGRectMake(44, 0, nbw - 48, nh) : CGRectMake(0, 31, nbw, 14),
                            wide ? 14 : 10, UIFontWeightMedium, C(0x8E86A8, 1));
        tl.textAlignment = wide ? NSTextAlignmentLeft : NSTextAlignmentCenter;
        tl.adjustsFontSizeToFitWidth = YES;
        tl.minimumScaleFactor = 0.8;
        tl.tag = 102;
        [nb addSubview:tl];
        [side addSubview:nb];
        [_nav addObject:nb];
        [self bind:nb event:UIControlEventTouchUpInside block:^(id s) { [self selectTab:(int)((UIButton *)s).tag]; }];
    }

    // top bar: drag handle, title / credits, close
    UIView *drag = [[UIView alloc] initWithFrame:CGRectMake(0, 0, pw, topH)];
    [drag addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(panPanel:)]];
    [_panel addSubview:drag];
    CGFloat tx = sbW + 20, tw = pw - tx - 56;
    if (wide) {
        [_panel addSubview:marqueeView(CGRectMake(tx, 20, tw, 16))];
    } else {
        [_panel addSubview:label(@"Tutel's iOS Menu", CGRectMake(tx, 9, tw, 22), 17, UIFontWeightBold, UIColor.whiteColor)];
        [_panel addSubview:themed(label(@"by Tutel", CGRectMake(tx, 33, 46, 14), 11, UIFontWeightMedium, C(PUR_HI, 1)), @"th.hi")];
        [_panel addSubview:marqueeView(CGRectMake(tx + 46, 32, tw - 46, 16))];
    }
    UIButton *x = [UIButton buttonWithType:UIButtonTypeCustom];
    x.frame = CGRectMake(pw - 46, 12, 32, 32);
    x.backgroundColor = C(PUR_ACC, 0.45);
    themed(x, @"th.close");
    x.layer.cornerRadius = 16;
    UIImage *xi = [[UIImage systemImageNamed:@"xmark"] imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate];
    if (xi) { [x setImage:xi forState:UIControlStateNormal]; x.tintColor = UIColor.whiteColor; }
    else { [x setTitle:@"X" forState:UIControlStateNormal]; [x setTitleColor:UIColor.whiteColor forState:UIControlStateNormal]; }
    [_panel addSubview:x];
    [self bind:x event:UIControlEventTouchUpInside block:^(id s) { [self toggle]; }];

    [self buildRun];
    [self buildPlayer];
    [self buildWorld];
    [self buildVisual];
    [self buildMods];
    [self buildSettings];
    [self selectTab:0];
    CGFloat WW = w.bounds.size.width, HH = w.bounds.size.height;
    _joy = [[FZJoystick alloc] initWithFrame:CGRectMake(20, HH - 190, 130, 130)];
    _joy.hidden = YES;
    [w addSubview:_joy];
    NSMutableArray *fb = [NSMutableArray array];
    for (int i = 0; i < 2; i++) {
        UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];
        b.frame = CGRectMake(WW - 84, HH - 200 + i * 76, 64, 64);
        b.backgroundColor = UC(0x000000, 0.4);
        b.layer.cornerRadius = 32;
        b.layer.borderWidth = 2;
        b.layer.borderColor = UC(0xFFFFFF, 0.6).CGColor;
        [b setTitle:i == 0 ? @"UP" : @"DN" forState:UIControlStateNormal];
        [b setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
        b.titleLabel.font = [UIFont systemFontOfSize:16 weight:UIFontWeightBold];
        b.tag = i == 0 ? 1 : 2;
        b.hidden = YES;
        [b addTarget:self action:@selector(fcDown:) forControlEvents:UIControlEventTouchDown];
        [b addTarget:self action:@selector(fcUp:) forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel];
        [w addSubview:b];
        [fb addObject:b];
    }
    _fcBtns = fb;
    _camPan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(camLook:)];
    _camPan.cancelsTouchesInView = NO;
    _camPan.delegate = self;
    _camPan.enabled = NO;
    [w addGestureRecognizer:_camPan];
    gEspView = _esp;
    [w addSubview:_panel];

    UITapGestureRecognizer *tap = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(screenTap:)];
    tap.cancelsTouchesInView = NO;
    tap.delaysTouchesBegan = NO;
    tap.delaysTouchesEnded = NO;
    tap.delegate = self;
    [w addGestureRecognizer:tap];

    _railGR = [[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector(railPress:)];
    _railGR.numberOfTouchesRequired = 3;
    _railGR.minimumPressDuration = 0.05;
    _railGR.allowableMovement = 60;
    _railGR.cancelsTouchesInView = NO;
    _railGR.delaysTouchesBegan = NO;
    _railGR.delaysTouchesEnded = NO;
    _railGR.delegate = self;
    _railGR.enabled = NO;
    [w addGestureRecognizer:_railGR];

    _railBounceGR = [[FZTouchWatch alloc] initWithTarget:self action:@selector(railWatchDummy:)];
    __weak FZTrainingMenu *wm = self;
    _railBounceGR.onPress = ^(int n) { [wm railFingers:n]; };
    _railBounceGR.delegate = self;
    _railBounceGR.enabled = NO;
    [w addGestureRecognizer:_railBounceGR];

    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(frame:)];
    [_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}
@end

__attribute__((constructor)) static void fz_init(void) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        [[FZTrainingMenu shared] install];
    });
}
