/* mac.m - the Mac application: first-run setup from the player's own game
 * files, a start window, and the game itself as a child process (so "Restart
 * now" and "Back to Start Menu" work as they do with the Windows launcher).
 * With arguments the program is the bare game: or2 Jennifer_VGA [...] */
#import <Cocoa/Cocoa.h>
#import <CommonCrypto/CommonDigest.h>
#import <copyfile.h>
#import <sys/stat.h>
#import <spawn.h>
#import <sys/wait.h>
#import <signal.h>
#include "port.h"
int or2_main(int argc, char **argv);
extern char **environ;

void port_mac_activate(void)
{
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [NSApp activateIgnoringOtherApps:YES];
}

enum { EXIT_RESTART = 75, EXIT_MENU = 76 };
static NSString *data(NSString *sub) { return [@(port_data_dir()) stringByAppendingPathComponent:sub]; }
static NSString *game(void) { return data(@"test/disk0/Jennifer"); }
static BOOL installed(void) { return [NSFileManager.defaultManager fileExistsAtPath:data(@"installed.txt")]; }

/* ---- setup ---- */
static NSString *find_game(NSString *dir)
{
    for (NSString *s in @[ @"", @"Jennifer", @"disk0/Jennifer", @"or2g/disk0/Jennifer" ]) {
        NSString *d = [dir stringByAppendingPathComponent:s];
        if ([NSFileManager.defaultManager fileExistsAtPath:[d stringByAppendingPathComponent:@"Jennifer_VGA"]]) return d;
    }
    return nil;
}
static NSString *sha256(NSString *file)
{
    FILE *f = fopen(file.fileSystemRepresentation, "rb");
    if (!f) return nil;
    CC_SHA256_CTX c; CC_SHA256_Init(&c);
    unsigned char h[32]; size_t n; unsigned char *b = malloc(1 << 20);
    while ((n = fread(b, 1, 1 << 20, f)) > 0) CC_SHA256_Update(&c, b, (CC_LONG)n);
    free(b); fclose(f); CC_SHA256_Final(h, &c);
    NSMutableString *s = [NSMutableString string];
    for (int i = 0; i < 32; i++) [s appendFormat:@"%02x", h[i]];
    return s;
}
/* Copies what game.lock lists (a clone on the same APFS volume takes no room)
 * and checks every file. The original folder is only read. nil, or what is wrong. */
static NSString *install(NSString *from, void (^progress)(double))
{
    NSString *lock = [NSBundle.mainBundle pathForResource:@"game" ofType:@"lock"];
    NSArray *rows = [[NSString stringWithContentsOfFile:lock ?: @"" encoding:NSUTF8StringEncoding error:nil]
                     componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet];
    NSFileManager *fm = NSFileManager.defaultManager;
    __block NSString *bad = nil; __block int done = 0;
    NSObject *guard = [NSObject new];
    NSMutableArray *files = [NSMutableArray array];
    for (NSString *r in rows) if (r.length > 66) [files addObject:r];
    if (files.count != 2063) return @"The list of game files is missing from the app.";
    dispatch_apply(files.count, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t i) {
        @autoreleasepool {
            @synchronized (guard) { if (bad) return; }
            NSString *row = files[i];
            NSRange sp = [row rangeOfString:@" " options:0 range:NSMakeRange(65, row.length - 65)];
            NSString *rel = [row substringFromIndex:sp.location + 1], *src = [from stringByAppendingPathComponent:rel],
                     *dst = [game() stringByAppendingPathComponent:rel], *why = nil;
            [fm createDirectoryAtPath:dst.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
            if (![fm fileExistsAtPath:src]) why = [NSString stringWithFormat:@"%@ is missing from the folder you chose.", rel];
            else if (copyfile(src.fileSystemRepresentation, dst.fileSystemRepresentation, NULL, COPYFILE_CLONE | COPYFILE_UNLINK))
                why = [NSString stringWithFormat:@"%@ could not be copied: %s.", rel, strerror(errno)];
            else if (![sha256(dst) isEqualToString:[row substringToIndex:64]])
                why = [rel isEqualToString:@"Jennifer_VGA"] ? @"This is a different version of the game. SDX 1.003 with its original Jennifer_VGA is needed."
                    : [NSString stringWithFormat:@"%@ differs from the original SDX 1.003 file.", rel];
            else chmod(dst.fileSystemRepresentation, 0644);
            @synchronized (guard) {
                if (why) bad = why;
                if (++done % 40 == 0) progress(done / (double)files.count);
            }
        }
    });
    if (bad) return bad;
    for (NSString *d in @[ @"test/disk1/rankingdata", @"test/disk1/recordedata", @"win64", @"Custom Radio", @"Photos" ])
        [fm createDirectoryAtPath:data(d) withIntermediateDirectories:YES attributes:nil error:nil];
    [@"SDX 1.003\n" writeToFile:data(@"installed.txt") atomically:YES encoding:NSUTF8StringEncoding error:nil];
    return nil;
}

/* ---- the game process ---- */
static pid_t child;
static BOOL playing;
static int run_game(NSArray<NSString *> *args)
{
    NSMutableDictionary *env = [NSMutableDictionary dictionary];
    for (char **p = environ; *p; p++) { char *q = strchr(*p, '='); if (q) env[[[NSString alloc] initWithBytes:*p length:(NSUInteger)(q - *p) encoding:NSUTF8StringEncoding]] = @(q + 1); }
    NSDictionary *set = @{ @"OR2_DATA": @(port_data_dir()), @"OR2_LAUNCHED": @"1", @"LINDBERGH_ARB_GLSL": @"0", @"LINDBERGH_RAW_MOUSE": @"0" };
    [env addEntriesFromDictionary:set];
    for (NSString *k in @[ @"LINDBERGH_REGION", @"LINDBERGH_COUNTRY" ]) if (!env[k]) env[k] = @"1";
    char **e = calloc(env.count + 1, sizeof *e); int n = 0;
    for (NSString *k in env) e[n++] = strdup([NSString stringWithFormat:@"%@=%@", k, env[k]].UTF8String);
    NSString *me = NSBundle.mainBundle.executablePath;
    char *v[8] = { strdup(me.fileSystemRepresentation), "Jennifer_VGA" }; int a = 2;
    for (NSString *s in args) if (a < 7) v[a++] = strdup(s.UTF8String);
    posix_spawn_file_actions_t f; posix_spawn_file_actions_init(&f);
    posix_spawn_file_actions_addopen(&f, 1, data(@"play.log").fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_addopen(&f, 2, data(@"runtime.log").fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_addchdir_np(&f, game().fileSystemRepresentation);
    int st = -1, r = posix_spawn(&child, v[0], &f, NULL, v, e);
    posix_spawn_file_actions_destroy(&f);
    if (r) return -1;
    while (waitpid(child, &st, 0) < 0 && errno == EINTR) {}
    child = 0;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

/* ---- the start window ---- */
@interface Start : NSObject <NSApplicationDelegate>
@end
@implementation Start { NSWindow *win; NSTextField *text; NSProgressIndicator *bar; NSButton *play; NSPopUpButton *style, *res; NSStackView *options; }
- (NSButton *)button:(NSString *)t action:(SEL)a { return [NSButton buttonWithTitle:t target:self action:a]; }
- (NSPopUpButton *)popup:(NSArray *)items { NSPopUpButton *p = [NSPopUpButton new]; [p addItemsWithTitles:items]; return p; }
- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    NSMenu *bar0 = [NSMenu new], *app = [NSMenu new]; NSMenuItem *top = [NSMenuItem new];
    [app addItemWithTitle:@"Quit OutRun 2 SP" action:@selector(terminate:) keyEquivalent:@"q"];
    top.submenu = app; [bar0 addItem:top]; NSApp.mainMenu = bar0;
    win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 460, 330) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                                        backing:NSBackingStoreBuffered defer:NO];
    win.title = @"OutRun 2 SP SDX"; win.releasedWhenClosed = NO;
    NSTextField *title = [NSTextField labelWithString:@"OutRun 2 SP SDX"];
    title.font = [NSFont systemFontOfSize:28 weight:NSFontWeightBlack];
    text = [NSTextField wrappingLabelWithString:@""]; text.alignment = NSTextAlignmentCenter; text.preferredMaxLayoutWidth = 400;
    bar = [NSProgressIndicator new]; bar.indeterminate = NO; bar.maxValue = 1; bar.hidden = YES;
    [bar.widthAnchor constraintEqualToConstant:380].active = YES;
    play = [self button:@"Play" action:@selector(play:)]; play.controlSize = NSControlSizeLarge; play.keyEquivalent = @"\r";
    [play.widthAnchor constraintGreaterThanOrEqualToConstant:200].active = YES;
    style = [self popup:@[ @"Graphics: keep my settings", @"Arcade Original", @"Arcade Plus", @"Deluxe", @"Sunset Edition" ]];
    res = [self popup:@[ @"Resolution: keep my settings", @"1280 x 720", @"1600 x 900", @"1920 x 1080", @"2560 x 1440", @"3200 x 1800", @"3840 x 2160" ]];
    options = [NSStackView stackViewWithViews:@[ style, res,
        [NSStackView stackViewWithViews:@[ [self button:@"Custom Radio…" action:@selector(radio:)], [self button:@"Photos…" action:@selector(photos:)] ]] ]];
    options.orientation = NSUserInterfaceLayoutOrientationVertical;
    NSStackView *all = [NSStackView stackViewWithViews:@[ title, text, bar, play, options ]];
    all.orientation = NSUserInterfaceLayoutOrientationVertical; all.spacing = 14; all.translatesAutoresizingMaskIntoConstraints = NO;
    [win.contentView addSubview:all];
    [NSLayoutConstraint activateConstraints:@[ [all.centerXAnchor constraintEqualToAnchor:win.contentView.centerXAnchor],
                                               [all.centerYAnchor constraintEqualToAnchor:win.contentView.centerYAnchor] ]];
    [win center]; [self show];
    /* OR2_APP_TEST=folder: set up from there and start, without a click */
    const char *t = getenv("OR2_APP_TEST");
    if (t) { if (installed()) [self play:nil]; else [self setup:@(t)]; }
}
- (void)show
{
    BOOL ok = installed();
    text.stringValue = ok ? @"Arrow keys steer and drive, Return starts, Esc opens the pit stop." :
        @"Choose your own SDX 1.003 game folder (the one with disk0 or Jennifer in it). It is copied and checked once.";
    play.title = ok ? @"Play" : @"Choose Game Folder…"; play.enabled = YES; options.hidden = !ok; bar.hidden = YES;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [win makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
}
- (void)alert:(NSString *)t info:(NSString *)i
{
    if (getenv("OR2_APP_TEST")) { fprintf(stderr, "[app] %s %s\n", t.UTF8String, i.UTF8String); exit(1); }
    NSAlert *a = [NSAlert new]; a.messageText = t; a.informativeText = i; [a runModal];
}
- (void)setup:(NSString *)dir
{
    NSString *from = find_game(dir);
    if (!from) { [self alert:@"Jennifer_VGA was not found" info:@"Choose the extracted folder that contains disk0 or Jennifer. A ZIP or disc image has to be extracted first."]; return; }
    play.enabled = NO; bar.hidden = NO; bar.doubleValue = 0; text.stringValue = @"Copying and checking your game files…";
    NSProgressIndicator *b = bar;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *bad = install(from, ^(double x) { dispatch_async(dispatch_get_main_queue(), ^{ b.doubleValue = x; }); });
        dispatch_async(dispatch_get_main_queue(), ^{
            [self show];
            if (bad) [self alert:@"These game files cannot be used" info:bad];
            else if (getenv("OR2_APP_TEST")) [self play:nil];
        });
    });
}
- (void)play:(id)sender
{
    if (!installed()) {
        NSOpenPanel *p = [NSOpenPanel openPanel];
        p.canChooseDirectories = YES; p.canChooseFiles = NO; p.message = @"Choose your extracted OutRun 2 SP SDX folder"; p.prompt = @"Use Folder";
        if ([p runModal] == NSModalResponseOK) [self setup:p.URL.path];
        return;
    }
    NSInteger s = style.indexOfSelectedItem - 1, r = res.indexOfSelectedItem - 1;
    [style selectItemAtIndex:0]; [res selectItemAtIndex:0];
    playing = YES; play.enabled = NO; [win orderOut:nil];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];       /* the game's process has the Dock icon now */
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        int code = 0;
        if (s >= 0 || r >= 0) code = run_game(@[ @"--configure", @(s).stringValue, @(r).stringValue, @"-1" ]);
        if (!code) while ((code = run_game(@[])) == EXIT_RESTART) { unsetenv("OR2_MENU_TEST"); unsetenv("OR2_UI_SCRIPT"); }
        dispatch_async(dispatch_get_main_queue(), ^{
            playing = NO;
            if (!code) { [NSApp terminate:nil]; return; }
            [self show];
            if (code != EXIT_MENU) [self alert:@"The game stopped unexpectedly" info:[NSString stringWithFormat:@"Code %d. Details are in %@.", code, data(@"runtime.log")]];
        });
    });
}
- (void)radio:(id)s { [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:data(@"Custom Radio")]]; }
- (void)photos:(id)s { [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:data(@"Photos")]]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { return !playing; }
- (void)applicationWillTerminate:(NSNotification *)n { if (child) kill(child, SIGTERM); }
@end

static void ended(int s) { if (child) kill(child, SIGTERM); _exit(128 + s); }
int main(int argc, char **argv)
{
    @autoreleasepool {
        /* no accent popup when a driving key is held; no window restoring */
        [NSUserDefaults.standardUserDefaults registerDefaults:@{ @"ApplePressAndHoldEnabled": @NO, @"NSQuitAlwaysKeepsWindows": @NO }];
    }
    if (argc > 1 && argv[1][0] != '-') return or2_main(argc, argv);
    signal(SIGTERM, ended);
    @autoreleasepool {
        static Start *s; s = [Start new];
        [NSApplication sharedApplication].delegate = s;
        [NSApp run];
    }
    return 0;
}
