static UIColor *C(int hex, CGFloat a) {
    return [UIColor colorWithRed:((hex >> 16) & 255) / 255.0 green:((hex >> 8) & 255) / 255.0
                            blue:(hex & 255) / 255.0 alpha:a];
}

static UIColor *UC(int hex, CGFloat a) {
    CGFloat r = ((hex >> 16) & 255) / 255.0, g = ((hex >> 8) & 255) / 255.0, b = (hex & 255) / 255.0;
    CGFloat l = 0.299 * r + 0.587 * g + 0.114 * b;
    CGFloat mx = MAX(r, MAX(g, b)), mn = MIN(r, MIN(g, b));
    CGFloat sat = mx > 0 ? (mx - mn) / mx : 0;
    if (sat > 0.35 && mx > 0.5) l = 1.0;
    return [UIColor colorWithWhite:l alpha:a];
}

static UIWindow *keyWindow(void) {
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes)
        if ([s isKindOfClass:UIWindowScene.class])
            for (UIWindow *w in ((UIWindowScene *)s).windows) if (w.isKeyWindow) return w;
    return UIApplication.sharedApplication.windows.firstObject;
}

static void dragView(UIView *v, UIPanGestureRecognizer *g) {
    UIView *sv = v.superview;
    if (!sv) return;
    CGPoint t = [g translationInView:sv];
    CGPoint c = CGPointMake(v.center.x + t.x, v.center.y + t.y);
    CGFloat hw = v.bounds.size.width / 2, hh = v.bounds.size.height / 2;
    c.x = MAX(hw, MIN(sv.bounds.size.width - hw, c.x));
    c.y = MAX(hh, MIN(sv.bounds.size.height - hh, c.y));
    v.center = c;
    [g setTranslation:CGPointZero inView:sv];
}

static UILabel *label(NSString *text, CGRect f, CGFloat size, UIFontWeight w, UIColor *col) {
    UILabel *l = [[UILabel alloc] initWithFrame:f];
    l.text = text;
    l.font = [UIFont systemFontOfSize:size weight:w];
    l.textColor = col;
    return l;
}

@interface FZOverlay : UIView
- (void)setDots:(const FZDot *)d count:(int)n;
@end

@implementation FZOverlay {
    CAShapeLayer *_stroke[4], *_fill[4], *_lines[4];
    UILabel *_labels[ESP_MAX];
}

- (instancetype)initWithFrame:(CGRect)f {
    self = [super initWithFrame:f];
    if (self) {
        self.backgroundColor = UIColor.clearColor;
        self.opaque = NO;
        self.userInteractionEnabled = NO;
        static const int kCol[4] = { 0xFFD60A, 0x40E0FF, 0xFF453A, 0x4C8DFF };
        for (int i = 0; i < 4; i++) {
            _fill[i] = [CAShapeLayer layer];
            _fill[i].fillColor = C(kCol[i], 0.16).CGColor;
            _fill[i].strokeColor = nil;
            _stroke[i] = [CAShapeLayer layer];
            _stroke[i].fillColor = nil;
            _stroke[i].strokeColor = C(kCol[i], 1).CGColor;
            _stroke[i].lineWidth = 1.5;
            _lines[i] = [CAShapeLayer layer];
            _lines[i].fillColor = nil;
            _lines[i].strokeColor = C(kCol[i], 0.8).CGColor;
            _lines[i].lineWidth = 1;
            [self.layer addSublayer:_fill[i]];
            [self.layer addSublayer:_lines[i]];
            [self.layer addSublayer:_stroke[i]];
        }
    }
    return self;
}

- (void)setDots:(const FZDot *)d count:(int)n {
    n = MAX(0, MIN(n, ESP_MAX));
    CGFloat W = self.bounds.size.width, H = self.bounds.size.height;
    UIBezierPath *ps[4], *pf[4], *pl[4];
    for (int i = 0; i < 4; i++) { ps[i] = [UIBezierPath bezierPath]; pf[i] = [UIBezierPath bezierPath]; pl[i] = [UIBezierPath bezierPath]; }
    for (int i = 0; i < n; i++) {
        int cat = MAX(0, MIN(3, d[i].cat));
        CGFloat x1 = d[i].x1 * W, y1 = d[i].y1 * H, x2 = d[i].x2 * W, y2 = d[i].y2 * H;
        CGFloat cx = (x1 + x2) / 2, cy = (y1 + y2) / 2;
        if (gEspSmall) {
            CGFloat s = MAX(10.f, MIN(46.f, 2600.f / MAX(d[i].depth, 1.f)));
            x1 = cx - s / 2; x2 = cx + s / 2; y1 = cy - s / 2; y2 = cy + s / 2;
        } else {
            if (x2 - x1 < 10) { x1 = cx - 5; x2 = cx + 5; }
            if (y2 - y1 < 10) { y1 = cy - 5; y2 = cy + 5; }
        }
        CGRect r = CGRectMake(x1, y1, x2 - x1, y2 - y1);
        if (gEspFill) [pf[cat] appendPath:[UIBezierPath bezierPathWithRect:r]];
        if (gEspBoxes) [ps[cat] appendPath:[UIBezierPath bezierPathWithRect:r]];
        if (gEspLines) { [pl[cat] moveToPoint:CGPointMake(W / 2, 0)]; [pl[cat] addLineToPoint:CGPointMake(cx, y1)]; }
        UILabel *l = _labels[i];
        if (!l) {
            l = [UILabel new];
            l.font = [UIFont systemFontOfSize:10 weight:UIFontWeightBold];
            l.textColor = UIColor.whiteColor;
            l.shadowColor = UIColor.blackColor;
            l.shadowOffset = CGSizeMake(0, 1);
            l.textAlignment = NSTextAlignmentCenter;
            l.userInteractionEnabled = NO;
            [self addSubview:l];
            _labels[i] = l;
        }
        if (gEspNames || gEspDist) {
            NSMutableString *t = [NSMutableString string];
            if (gEspNames) [t appendFormat:@"%s", d[i].name];
            if (gEspDist) [t appendFormat:@"%@%.0f", t.length ? @" " : @"", d[i].depth];
            l.text = t;
            l.frame = CGRectMake(cx - 70, y1 - 14, 140, 13);
            l.hidden = NO;
        } else {
            l.hidden = YES;
        }
    }
    for (int i = n; i < ESP_MAX; i++) if (_labels[i]) _labels[i].hidden = YES;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (int i = 0; i < 4; i++) {
        _stroke[i].path = ps[i].CGPath;
        _fill[i].path = pf[i].CGPath;
        _lines[i].path = pl[i].CGPath;
    }
    [CATransaction commit];
}
@end

enum {
    F_NOSTUMBLE, F_NOGRAV, F_CLIPTRAIN, F_DIRT, F_GOD1, F_GOD2, F_GOD3, F_GOD5,
    F_NOJUMP, F_NODIVE, F_NOLANE, F_NODET, F_FX, F_PROPS, F_STRIPES, F_SHAKE,
    F_SND, F_ANIM, F_NOROT, F_ZEROREACT, F_FOV, F_TS, F_FPS, F_NOPULL, F_MACREC, F_FREETP, F_SEED, F_CAM, F_AUDIO, F_CAMFOLLOW, F_CAMSTOP, F_NOPULL2, F_COUNT
};
static bool fl[F_COUNT];
#define B(f) (1ULL << (f))
static BOOL gFirstPerson = NO;
static FZOverlay *gEspView;
static int gLastSeed = 0;

typedef void (*MSHookFn)(void *symbol, void *replace, void **result);
static MSHookFn gMSHook;


/* ---------- breadcrumbs: last risky step is kept in a file so a crash can be located ---------- */
#include <fcntl.h>
#include <unistd.h>
static int gCrumbFd = -2;
static char gCrumbPrev[96];
static char gInfo[96];
static char gCrashPrev[96];
static void crashInstall(void);
static const char *gCrumbLast;
static void crumbWrite(const char *s) {
    if (gCrumbFd < 0) return;
    char buf[96];
    memset(buf, ' ', sizeof buf);
    size_t l = strlen(s);
    if (l > 94) l = 94;
    memcpy(buf, s, l);
    buf[94] = '\n'; buf[95] = 0;
    pwrite(gCrumbFd, buf, 95, 0);
}
static void crumbInit(void) {
    if (gCrumbFd != -2) return;
    gCrumbFd = -1;
    strcpy(gCrumbPrev, "(log file unavailable)");
    int fd = -1;
    NSSearchPathDirectory dirs[2] = { NSDocumentDirectory, NSCachesDirectory };
    for (int i = 0; i < 2 && fd < 0; i++) {
        NSArray *d = NSSearchPathForDirectoriesInDomains(dirs[i], NSUserDomainMask, YES);
        if (!d.count) continue;
        const char *path = [[d[0] stringByAppendingPathComponent:@"fz_crumb.txt"] fileSystemRepresentation];
        fd = open(path, O_RDWR | O_CREAT, 0644);
    }
    if (fd < 0) return;
    char buf[96] = { 0 };
    ssize_t n = pread(fd, buf, 94, 0);
    strcpy(gCrumbPrev, "(first run, nothing recorded yet)");
    if (n > 0) {
        buf[n] = 0;
        for (int i = (int)n - 1; i >= 0 && (buf[i] == ' ' || buf[i] == '\n'); i--) buf[i] = 0;
        if (strcmp(buf, "clean exit") == 0) strcpy(gCrumbPrev, "(previous run closed normally)");
        else snprintf(gCrumbPrev, sizeof gCrumbPrev, "%s", buf);
    }
    {
        char ib[96] = { 0 };
        ssize_t m = pread(fd, ib, 94, 96);
        if (m > 0) {
            ib[m] = 0;
            for (int i = (int)m - 1; i >= 0 && (ib[i] == ' ' || ib[i] == '\n'); i--) ib[i] = 0;
            snprintf(gInfo, sizeof gInfo, "%s", ib);
        }
    }
    {
        char cb[96] = { 0 };
        ssize_t m = pread(fd, cb, 94, 192);
        snprintf(gCrashPrev, sizeof gCrashPrev, "%s", "(none recorded)");
        if (m > 0) {
            cb[m] = 0;
            for (int i = (int)m - 1; i >= 0 && (cb[i] == ' ' || cb[i] == '\n'); i--) cb[i] = 0;
            if (cb[0]) snprintf(gCrashPrev, sizeof gCrashPrev, "%s", cb);
        }
        char blank[96];
        memset(blank, ' ', sizeof blank);
        blank[94] = '\n'; blank[95] = 0;
        pwrite(fd, blank, 95, 192);
    }
    gCrumbFd = fd;
    /* crashInstall() is intentionally not called: signal handlers at startup were not worth the risk */
    crumbWrite("clean exit");
    void (^clean)(NSNotification *) = ^(NSNotification *n2) { crumbWrite("clean exit"); gCrumbLast = NULL; };
    [[NSNotificationCenter defaultCenter] addObserverForName:UIApplicationDidEnterBackgroundNotification object:nil queue:nil usingBlock:clean];
    [[NSNotificationCenter defaultCenter] addObserverForName:UIApplicationWillTerminateNotification object:nil queue:nil usingBlock:clean];
}
static void crumbInfo(const char *s) {
    crumbInit();
    snprintf(gInfo, sizeof gInfo, "%s", s);
    if (gCrumbFd < 0) return;
    char buf[96];
    memset(buf, ' ', sizeof buf);
    size_t l = strlen(s);
    if (l > 94) l = 94;
    memcpy(buf, s, l);
    buf[94] = '\n'; buf[95] = 0;
    pwrite(gCrumbFd, buf, 95, 96);
}
static const char *crumbPrev(void) { crumbInit(); return gCrumbPrev; }
static const char *crumbInfoText(void) { crumbInit(); return gInfo; }
static const char *gJitName = "";

/* ---------- crash recorder: writes signal, fault address, pc and lr to the log file ---------- */
#include <signal.h>
#include <sys/ucontext.h>
#include <mach/mach.h>
static struct sigaction gOldSA[32];
static BOOL gCrashInstalled = NO;
static void *gPoolLookup(uint64_t a, uint64_t *off);   /* defined with the JIT pools below */
static void crashFmt(uint64_t a, char *out, size_t n) {
    uint64_t off;
    if (gPoolLookup(a, &off)) { snprintf(out, n, "jit+%llx", (unsigned long long)off); return; }
    Dl_info di;
    if (a && dladdr((void *)(uintptr_t)a, &di) && di.dli_fname && di.dli_fbase) {
        const char *b = strrchr(di.dli_fname, '/');
        snprintf(out, n, "%s+%llx", b ? b + 1 : di.dli_fname, (unsigned long long)(a - (uint64_t)(uintptr_t)di.dli_fbase));
        return;
    }
    snprintf(out, n, "%llx", (unsigned long long)a);
}
static void crashHandler(int sig, siginfo_t *si, void *uc) {
    ucontext_t *u = (ucontext_t *)uc;
    uint64_t pc = (uint64_t)(uintptr_t)arm_thread_state64_get_pc(u->uc_mcontext->__ss);
    uint64_t lr = (uint64_t)(uintptr_t)arm_thread_state64_get_lr(u->uc_mcontext->__ss);
    char spc[48], slr[48], b[96];
    crashFmt(pc, spc, sizeof spc);
    crashFmt(lr, slr, sizeof slr);
    snprintf(b, sizeof b, "SIG%d fa=%llx pc=%s lr=%s", sig, (unsigned long long)(uintptr_t)si->si_addr, spc, slr);
    if (gCrumbFd >= 0) {
        char rec[96];
        memset(rec, ' ', sizeof rec);
        size_t l = strlen(b);
        if (l > 94) l = 94;
        memcpy(rec, b, l);
        rec[94] = '\n'; rec[95] = 0;
        pwrite(gCrumbFd, rec, 95, 192);
    }
    struct sigaction *o = &gOldSA[sig];
    if ((o->sa_flags & SA_SIGINFO) && o->sa_sigaction) { o->sa_sigaction(sig, si, uc); return; }
    if (!(o->sa_flags & SA_SIGINFO) && o->sa_handler && o->sa_handler != SIG_DFL && o->sa_handler != SIG_IGN) { o->sa_handler(sig); return; }
    signal(sig, SIG_DFL);
}
__attribute__((unused)) static void crashInstall(void) {
    if (gCrashInstalled) return;
    gCrashInstalled = YES;
    static char altStack[65536];
    stack_t ss = { .ss_sp = altStack, .ss_size = sizeof altStack, .ss_flags = 0 };
    sigaltstack(&ss, NULL);
    int sigs[5] = { SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGABRT };
    for (int i = 0; i < 5; i++) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = crashHandler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(sigs[i], &sa, &gOldSA[sigs[i]]);
    }
}
static const char *crashPrevText(void) { crumbInit(); return gCrashPrev; }
/* s must be a string literal (compared by pointer to skip repeats) */
static void crumb(const char *s) {
    crumbInit();
    if (s == gCrumbLast) return;
    gCrumbLast = s;
    crumbWrite(s);
}
static void crumbN(const char *fmt, int n) {
    crumbInit();
    char b[96];
    snprintf(b, sizeof b, fmt, n);
    gCrumbLast = NULL;
    crumbWrite(b);
}
static void crumbF(const char *fmt, const char *a) {
    crumbInit();
    char b[96];
    snprintf(b, sizeof b, fmt, a);
    gCrumbLast = NULL;
    crumbWrite(b);
}

/* ---------- JIT inline-hook engine (used when no Substrate / ElleKit) ----------
   Needs the process to be debugged (CS_DEBUGGED), which is what "enable JIT"
   (SideStore / AltStore / JitStreamer / etc.) does. Then code pages may be
   patched and RWX memory may be created. */
#include <mach/mach.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
extern int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);

static int gEngineKind = 0;            /* 0 none, 1 Substrate/ElleKit, 2 JIT */
static const char *gJitErr = "";

static BOOL jitAvailable(void) {
    uint32_t f = 0;
    if (csops(getpid(), 0, &f, sizeof f) != 0) return NO;
    return (f & 0x10000000u) != 0;     /* CS_DEBUGGED */
}

typedef struct { uintptr_t base; size_t used, size; } JitPool;
static JitPool gJitPools[24];
static int gJitPoolN = 0;
#define JIT_CHUNK 0x4000
static void *gPoolLookup(uint64_t a, uint64_t *off) {
    for (int i = 0; i < gJitPoolN; i++)
        if (a >= gJitPools[i].base && a < gJitPools[i].base + gJitPools[i].size) {
            *off = a - gJitPools[i].base;
            return (void *)(uintptr_t)gJitPools[i].base;
        }
    return NULL;
}

static BOOL jitRWX(uintptr_t a, size_t n) {
    return vm_protect(mach_task_self(), (vm_address_t)a, n, FALSE,
                      VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE) == KERN_SUCCESS;
}

static char gJitMemKind = '?';   /* v = vm_allocate, m = mmap(MAP_JIT) */

static uintptr_t jitChunk(uintptr_t nearTo) {
    if (nearTo) {
        uintptr_t base = nearTo & ~(uintptr_t)(JIT_CHUNK - 1);
        BOOL vmOk = YES;
        for (int k = 1; k < 1750 && vmOk; k++) {
            for (int s = 0; s < 2; s++) {
                uintptr_t a = s ? base - (uintptr_t)k * 0x10000 : base + (uintptr_t)k * 0x10000;
                vm_address_t va = (vm_address_t)a;
                if (vm_allocate(mach_task_self(), &va, JIT_CHUNK, VM_FLAGS_FIXED) != KERN_SUCCESS) continue;
                if (va == (vm_address_t)a && jitRWX(a, JIT_CHUNK)) { gJitMemKind = 'v'; return a; }
                vm_deallocate(mach_task_self(), va, JIT_CHUNK);
                vmOk = NO;      /* this kind of memory can't be made executable here */
                break;
            }
        }
        /* second way: ask for MAP_JIT memory at a hint address (never MAP_FIXED, so nothing is overwritten) */
        for (int k = 1; k < 1750; k++) {
            for (int s = 0; s < 2; s++) {
                uintptr_t a = s ? base - (uintptr_t)k * 0x10000 : base + (uintptr_t)k * 0x10000;
                void *p = mmap((void *)a, JIT_CHUNK, PROT_READ | PROT_WRITE | PROT_EXEC,
                               MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
                if (p == MAP_FAILED) continue;
                intptr_t d = (intptr_t)p - (intptr_t)nearTo;
                if (d < 0x7000000 && d > -0x7000000) { gJitMemKind = 'm'; return (uintptr_t)p; }
                munmap(p, JIT_CHUNK);
            }
        }
        return 0;
    }
    vm_address_t va = 0;
    if (vm_allocate(mach_task_self(), &va, JIT_CHUNK, VM_FLAGS_ANYWHERE) == KERN_SUCCESS) {
        if (jitRWX(va, JIT_CHUNK)) { gJitMemKind = 'v'; return va; }
        vm_deallocate(mach_task_self(), va, JIT_CHUNK);
    }
    void *p = mmap(NULL, JIT_CHUNK, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    if (p != MAP_FAILED) gJitMemKind = 'm';
    return p == MAP_FAILED ? 0 : (uintptr_t)p;
}

/* nearTo != 0: result must be within +-112 MB of nearTo (reachable by a B) */
static void *jitAlloc(size_t n, uintptr_t nearTo) {
    n = (n + 15) & ~(size_t)15;
    for (int i = 0; i < gJitPoolN; i++) {
        JitPool *p = &gJitPools[i];
        if (p->size - p->used < n) continue;
        if (nearTo) {
            intptr_t d = (intptr_t)(p->base + p->used) - (intptr_t)nearTo;
            if (d > 0x7000000 || d < -0x7000000) continue;
        }
        void *r = (void *)(p->base + p->used);
        p->used += n;
        return r;
    }
    if (gJitPoolN >= 24) return NULL;
    uintptr_t b = jitChunk(nearTo);
    if (!b) return NULL;
    JitPool *p = &gJitPools[gJitPoolN++];
    p->base = b; p->used = n; p->size = JIT_CHUNK;
    return (void *)b;
}

static void jitMov64(uint32_t *o, int *n, int rd, uint64_t v) {
    for (int i = 0; i < 4; i++)
        o[(*n)++] = (i == 0 ? 0xD2800000u : 0xF2800000u) | ((uint32_t)i << 21)
                  | ((uint32_t)((v >> (16 * i)) & 0xFFFF) << 5) | (uint32_t)rd;
}

/* LDR X16,#8 ; BR X16 ; .quad target   (quad kept 8-byte aligned) */
static void jitAbsJump(uint32_t *o, int *n, uint64_t t) {
    if (((uintptr_t)(o + *n)) & 7) o[(*n)++] = 0xD503201Fu;
    o[(*n)++] = 0x58000050u;
    o[(*n)++] = 0xD61F0200u;
    memcpy(&o[*n], &t, 8);
    *n += 2;
}

/* Copy one instruction to o[*n...], fixing it up if it is PC-relative.
   Returns 0 when it cannot be relocated. */
static int jitReloc(uint32_t in, uintptr_t pc, uint32_t *o, int *n) {
    if ((in & 0x9F000000u) == 0x90000000u) {            /* ADRP */
        int64_t imm = (int64_t)((((in >> 5) & 0x7FFFFu) << 2) | ((in >> 29) & 3u));
        if (imm & 0x100000) imm -= 0x200000;
        jitMov64(o, n, (int)(in & 31), (uint64_t)((int64_t)(pc & ~(uintptr_t)0xFFF) + imm * 4096));
        return 1;
    }
    if ((in & 0x9F000000u) == 0x10000000u) {            /* ADR */
        int64_t imm = (int64_t)((((in >> 5) & 0x7FFFFu) << 2) | ((in >> 29) & 3u));
        if (imm & 0x100000) imm -= 0x200000;
        jitMov64(o, n, (int)(in & 31), (uint64_t)((int64_t)pc + imm));
        return 1;
    }
    if ((in & 0x3B000000u) == 0x18000000u) {            /* LDR (literal) */
        uint32_t opc = in >> 30;
        if (opc == 3 || (in & (1u << 26))) return 0;    /* PRFM / SIMD */
        int64_t imm = (int64_t)((in >> 5) & 0x7FFFFu);
        if (imm & 0x40000) imm -= 0x80000;
        uint32_t rt = in & 31;
        jitMov64(o, n, 16, (uint64_t)((int64_t)pc + imm * 4));
        uint32_t base = opc == 0 ? 0xB9400000u : (opc == 1 ? 0xF9400000u : 0xB9800000u);
        o[(*n)++] = base | (16u << 5) | rt;
        return 1;
    }
    if ((in & 0xFC000000u) == 0x14000000u) {            /* B (tail jump) */
        int64_t imm = (int64_t)(in & 0x3FFFFFFu);
        if (imm & 0x2000000) imm -= 0x4000000;
        jitAbsJump(o, n, (uint64_t)((int64_t)pc + imm * 4));
        return 1;
    }
    if ((in & 0xFC000000u) == 0x94000000u) return 0;    /* BL */
    if ((in & 0xFF000010u) == 0x54000000u) return 0;    /* B.cond */
    if ((in & 0x7E000000u) == 0x34000000u) return 0;    /* CBZ / CBNZ */
    if ((in & 0x7E000000u) == 0x36000000u) return 0;    /* TBZ / TBNZ */
    o[(*n)++] = in;
    return 1;
}

static thread_act_array_t gSusp;
static mach_msg_type_number_t gSuspN;
/* Freeze every other thread while code is rewritten, so nothing can run half-patched code. */
static void jitStop(void) {
    gSusp = NULL; gSuspN = 0;
    if (task_threads(mach_task_self(), &gSusp, &gSuspN) != KERN_SUCCESS) { gSusp = NULL; gSuspN = 0; return; }
    thread_t me = mach_thread_self();
    for (mach_msg_type_number_t i = 0; i < gSuspN; i++) if (gSusp[i] != me) thread_suspend(gSusp[i]);
    mach_port_deallocate(mach_task_self(), me);
}
static void jitGo(void) {
    if (!gSusp) return;
    thread_t me = mach_thread_self();
    for (mach_msg_type_number_t i = 0; i < gSuspN; i++) {
        if (gSusp[i] != me) thread_resume(gSusp[i]);
        mach_port_deallocate(mach_task_self(), gSusp[i]);
    }
    mach_port_deallocate(mach_task_self(), me);
    vm_deallocate(mach_task_self(), (vm_address_t)gSusp, gSuspN * sizeof(thread_t));
    gSusp = NULL; gSuspN = 0;
}

static BOOL jitPatch(uintptr_t addr, const void *data, size_t len) {
    uintptr_t ps = (uintptr_t)vm_page_size;
    uintptr_t pg = addr & ~(ps - 1);
    size_t span = (size_t)(((addr + len + ps - 1) & ~(ps - 1)) - pg);
    jitStop();
    /* keep the page executable while writing so running threads don't fault */
    kern_return_t kr = vm_protect(mach_task_self(), (vm_address_t)pg, span, FALSE,
                                  VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE | VM_PROT_COPY);
    if (kr != KERN_SUCCESS)
        kr = vm_protect(mach_task_self(), (vm_address_t)pg, span, FALSE,
                        VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
    if (kr != KERN_SUCCESS) { jitGo(); return NO; }
    if (len == 4) {
        uint32_t w; memcpy(&w, data, 4);
        __atomic_store_n((uint32_t *)addr, w, __ATOMIC_RELEASE);
    } else {
        memcpy((void *)addr, data, len);
    }
    sys_icache_invalidate((void *)addr, len);
    vm_protect(mach_task_self(), (vm_address_t)pg, span, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    jitGo();
    return YES;
}

/* 4 KB-aligned veneer slots for the 8-byte ADRP+BR patch (reaches +-4 GB) */
static JitPool gVen[16];
static int gVenN = 0;
static BOOL jitPageNear(uintptr_t a, uintptr_t t) {
    intptr_t pg = ((intptr_t)a >> 12) - ((intptr_t)t >> 12);
    return pg > -0xF0000 && pg < 0xF0000;
}
static void *jitVeneerPage(uintptr_t t) {
    for (int i = 0; i < gVenN; i++) {
        JitPool *p = &gVen[i];
        if (p->used >= p->size) continue;
        uintptr_t a = p->base + p->used;
        if (jitPageNear(a, t)) { p->used += 0x1000; return (void *)a; }
    }
    for (int tries = 0; tries < 4 && gVenN < 16; tries++) {
        uintptr_t b = jitChunk(0);
        if (!b || (b & 0xFFF)) break;
        JitPool *p = &gVen[gVenN++];
        p->base = b; p->used = 0; p->size = JIT_CHUNK;
        if (jitPageNear(b, t)) { p->used = 0x1000; return (void *)b; }
    }
    return NULL;
}

/* Same contract as MSHookFunction(symbol, replace, &original). */
static void jitHook(void *sym, void *rep, void **res) {
    *res = NULL;
    if (!sym || !rep) { gJitErr = "bad target"; return; }
    uintptr_t t = (uintptr_t)sym;
    const uint32_t *code = (const uint32_t *)t;
    crumb("jit: allocating");
    uint32_t *tr = (uint32_t *)jitAlloc(160, 0);
    uint32_t *vn = (uint32_t *)jitAlloc(16, t);        /* NULL => long patch */
    if (!tr) { gJitErr = "no executable memory (is JIT enabled?)"; return; }
    uint32_t *vp = vn ? NULL : (uint32_t *)jitVeneerPage(t);   /* NULL => long patch */
    int disp = vn ? 1 : (vp ? 2 : 4);
    int n = 0;
    for (int i = 0; i < disp; i++) {
        if (!jitReloc(code[i], t + 4 * (uintptr_t)i, tr, &n)) {
            gJitErr = "function start can't be relocated"; return;
        }
    }
    jitAbsJump(tr, &n, (uint64_t)(t + 4 * (uintptr_t)disp));
    sys_icache_invalidate(tr, (size_t)n * 4);

    uint32_t patch[4];
    size_t plen;
    if (vn) {
        vn[0] = 0x58000050u; vn[1] = 0xD61F0200u;
        uint64_t r = (uint64_t)(uintptr_t)rep;
        memcpy(&vn[2], &r, 8);
        sys_icache_invalidate(vn, 16);
        int64_t off = ((int64_t)(intptr_t)vn - (int64_t)t) / 4;
        patch[0] = 0x14000000u | ((uint32_t)off & 0x3FFFFFFu);
        plen = 4;
    } else if (vp) {
        vp[0] = 0x58000050u; vp[1] = 0xD61F0200u;
        uint64_t r = (uint64_t)(uintptr_t)rep;
        memcpy(&vp[2], &r, 8);
        sys_icache_invalidate(vp, 16);
        int64_t pg = ((int64_t)(intptr_t)vp >> 12) - ((int64_t)t >> 12);
        uint32_t im = (uint32_t)pg & 0x1FFFFFu;
        patch[0] = 0x90000000u | ((im & 3u) << 29) | ((im >> 2) << 5) | 16u;   /* ADRP X16, veneer page */
        patch[1] = 0xD61F0200u;                                                  /* BR X16 */
        plen = 8;
    } else {
        plen = 16;
    }
    if (!vn && !vp) {
        /* absolute jump written in place: LDR/BR at t, quad at t+8 */
        patch[0] = 0x58000050u; patch[1] = 0xD61F0200u;
        uint64_t r = (uint64_t)(uintptr_t)rep;
        memcpy(&patch[2], &r, 8);
    }
    {
        char ib[96];
        snprintf(ib, sizeof ib, "%s %s%c %08X %08X %08X %08X", gJitName, vn ? "near" : (vp ? "ADRP" : "FAR"), gJitMemKind,
                 code[0], code[1], code[2], code[3]);
        crumbInfo(ib);
    }
    crumb("jit: writing code");
    *res = tr;   /* valid before the patch goes live, so a call right after patching can't see NULL */
    if (!jitPatch(t, patch, plen)) { *res = NULL; gJitErr = "can't write code page (JIT not active?)"; return; }
    crumb("jit: hook written");
}

static const char *engineName(void) {
    return gEngineKind == 1 ? "Substrate / ElleKit" : (gEngineKind == 2 ? "JIT patcher" : "none");
}

static NSString *hookStatus(int r) {
    if (r < 0) return @"No hook engine: enable JIT (debugger attached) or use Substrate / ElleKit";
    if (r == 0 && gEngineKind == 2 && gJitErr[0])
        return [NSString stringWithFormat:@"JIT hook failed: %s", gJitErr];
    return [NSString stringWithFormat:@"Hook engine: %s, new hooks: %d", engineName(), r];
}

static BOOL hookEngine(void) {
    if (gMSHook) return YES;
    /* A sideloaded app may carry a Substrate stub that exports MSHookFunction but
       can't patch anything. When JIT is on, our own patcher is the reliable choice. */
    if (jitAvailable()) { gMSHook = jitHook; gEngineKind = 2; return YES; }
    gMSHook = (MSHookFn)dlsym(RTLD_DEFAULT, "MSHookFunction");
    if (gMSHook) { gEngineKind = 1; return YES; }
    const char *paths[] = {
        "/var/jb/usr/lib/libsubstrate.dylib", "/usr/lib/libsubstrate.dylib",
        "/var/jb/Library/Frameworks/CydiaSubstrate.framework/CydiaSubstrate",
        "/Library/Frameworks/CydiaSubstrate.framework/CydiaSubstrate",
        "/var/jb/usr/lib/libellekit.dylib", "/usr/lib/libellekit.dylib"
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        void *h = dlopen(paths[i], RTLD_NOW);
        if (!h) continue;
        gMSHook = (MSHookFn)dlsym(h, "MSHookFunction");
        if (gMSHook) { gEngineKind = 1; return YES; }
    }
    if (jitAvailable()) { gMSHook = jitHook; gEngineKind = 2; return YES; }
    return NO;
}

#define HV(N, COND) \
    static void (*o_##N)(void *, void *, void *, void *); \
    static void h_##N(void *a, void *b, void *c, void *d) { if (COND) return; o_##N(a, b, c, d); }
#define HB(N, COND, RET) \
    static bool (*o_##N)(void *, void *, void *, void *); \
    static bool h_##N(void *a, void *b, void *c, void *d) { if (COND) return RET; return o_##N(a, b, c, d); }

HV(Stumble, fl[F_NOSTUMBLE] || fl[F_GOD5])
HV(Kill, fl[F_GOD2])
HV(ApplyGravity, fl[F_NOGRAV])
HV(CancelLaneChanging, fl[F_CLIPTRAIN] || fl[F_NOPULL] || fl[F_NOPULL2])
HV(AbortLane, fl[F_NOPULL] || fl[F_NOPULL2])
HV(HandleRollingEnded, fl[F_DIRT])
HB(IsAutoRevive, fl[F_GOD3], true)
HB(CheckFrontal, fl[F_GOD1], false)
HB(CheckSide, fl[F_GOD1] || fl[F_NOPULL2], false)
typedef struct { float t; uint8_t type; int8_t arg; } MEv;
#define MAC_MAX 6000
static MEv gMac[MAC_MAX];
static int gMacN = 0, gMacIdx = 0, gMacSeed = 0;
