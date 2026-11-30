/*
 * ClevoCtl.kext r7
 *
 * Keyboard backlight control for this Clevo laptop (P95x, board family of the P950HR) through the
 * firmware's own WMI methods, the same path Clevo Control Center uses on Windows. Fan readings
 * since r6 (read-only); fan control is planned for a later revision. Hackintosh report
 * section 8.16 (problem 14).
 *
 * Based on what ClevoControl (github.com/datasone/ClevoControl, 2017) and ClevoService
 * (github.com/FreeJHack/ClevoService, 2019, BSD 3-Clause) found, checked against the Linux driver
 * tuxedo-drivers (clevo_leds.h, clevo_interfaces.h) and a P950HR DSDT:
 *  - Command 0x67 (argument 32 bits, the top nibble selects the function):
 *      0xE007F001 on, 0xE0003001 off (both tested by all three projects);
 *      0xF0bbrrgg, 0xF1.., 0xF2.. colour of the left, centre, right zone (blue, red, green bytes);
 *      0xF40000LL brightness 0..255;
 *      0x10000000 static colour; 0x1002A000 breathe, 0x33010000 cycle, 0x80000000 dance,
 *      0xA0000000 flash, 0x70000000 random colour, 0x90000000 tempo, 0xB0000000 wave (datasone).
 *  - Command 0x27: brightness of a white-only keyboard, 0..5 on Intel 7th gen and older
 *    (tuxedo-drivers: devices <= 7th gen have 5 levels plus off).
 *  - Command 0x52 (get): bit 0x40000000 white-only keyboard, bit 0x00400000 3-zone RGB keyboard.
 * The calls go through SSDT-CLVK (device \_SB.CLVK, _CID "HACK0C1E"): KCAP says which firmware
 * methods exist, KSET passes only 0x67 and 0x27 to \_SB.WMI.WMBB, KGET only 0x52, 0x7A and 0x3D;
 * both return 0xFFFFFFFE for anything else. This machine's DSDT (dsdt/DSDT.aml, 2026-11-30) has
 * the same WMBB, SCMD and GCMD code as the P950HR DSDT; SCMD answers 0x67 for command 0x67 and
 * Ones for 0x27 (no Return in that block). Both checked with acpiexec on that DSDT.
 *
 * What r1 does:
 *  - At start it only reads: KCAP, 0x52 and 0x7A. It decides the keyboard type from 0x52 (or from
 *    KeyboardType in Info.plist) and changes nothing on the keyboard.
 *  - Commands come from root through sysctl, for example
 *      sudo sysctl debug.clevoctl_cmd="color 00ff00"
 *    on | off | level N | color RRGGBB [RRGGBB RRGGBB] | mode NAME | raw 67|27 HEX | refresh.
 *    Each command sends at most 5 firmware calls; the answer is in debug.clevoctl_cmd and
 *    debug.clevoctl (status).
 *  - After a wake (kIOMessageSystemHasPoweredOn, WakeDelayMs later) it sends the last state again
 *    if a command was given since boot and RestoreOnWake is true (the EC may lose it in S3).
 *  - It never sends anything on its own before the first command or key press.
 *
 * New in r2: the backlight keys. r1 ran on the target on 2026-11-30 (all sysctl commands worked
 * on a 3-zone RGB keyboard, 0x52 = 0x00600000), but Fn with the keypad /, *, -, + did nothing:
 * the DSDT's _Q50 forwards them only when \_SB.WMI.HKDR is 1. SSDT-CLVQ (with the ACPI patch
 * _Q50 to XQ50) now notifies \_SB.CLVK with the key code, and r2 acts on it like Control Center:
 *    0x9F (Fn *) on/off, 0x81 (Fn -) one step darker, 0x82 (Fn +) one step brighter,
 *    0x80 (Fn /) next colour of ColorCycle (RGB keyboards).
 *  The notification only queues the code (at most 16); the firmware calls are made on the work
 *  loop. Steps come from KeyLevels (RGB, 0..255) or are 1..5 (white keyboards). With the light
 *  off, darker and brighter are ignored and the colour key does nothing, as in ClevoService.
 *  Before any command the light is assumed on, at the top level, with no colour known.
 *  Hotkeys false in Info.plist turns this off. The status shows the key counts and \_SB.CLVK.KQ50
 *  (how many _Q50 queries reached SSDT-CLVQ, and the last code), to tell "no event from the EC"
 *  from "event not handled".
 *
 * Results: sysctl debug.clevoctl, or ioreg -rw0 -c ClevoCtl -l -d 1 (Version, Status, Keyboard).
 * Kernel log lines start with "ClevoCtl:" (dmesg; kexts injected by OpenCore may not reach the
 * unified log).
 *
 * r2 ran on the target on 2026-11-30 (with SSDT-CLVQ and the _Q50 rename): 63 _Q50 queries,
 * Fn/ 40, Fn- 9, Fn+ 12, Fn* 2 handled, 183 firmware calls, 0 failures; the state survived a wake.
 *
 * New in r3: ColorCycle entries may also be "mode NAME" (an effect from the mode command), so Fn /
 * can step through effects too. The default cycle is the 8 colours of r2 followed by breathe,
 * cycle, wave and random. "mode static" in the cycle sends the last colours again.
 * r3 ran on the target on 2026-11-30: the effects in the Fn / cycle worked. After a shutdown and
 * power-on the light showed the last colour until macOS loaded, then went back to its old state
 * (the user's report). Which component resets it is not known; the firmware's own _REG writes the
 * EC only for OSYS 0x03E8, and ClevoCtl only reads at start.
 *
 * New in r4: the state is kept across a shutdown, as ClevoService does. 3 s after the last change
 * (command or key) it is written to the NVRAM variable ClevoCtlState (36 bytes, only if it changed);
 * at start the variable is read and, BootDelayMs (default 5000) later, sent to the keyboard with the
 * same calls as after a wake. RestoreOnBoot false turns this off; the command "forget" deletes the
 * variable. The status shows the NVRAM result and the number of boot restores.
 * r4 ran on the target on 2026-11-30: saving worked (nvram ClevoCtlState showed the 36 bytes,
 * check included), but at start "/options" did not exist yet (ClevoCtl starts before the NVRAM
 * driver publishes it), so nothing was loaded and the light stayed at the EC default. (The rainbow
 * shown before macOS loads is the firmware's own boot effect, not a kept state.)
 *
 * New in r5: the saved state is loaded once /options exists: tried at start, then every
 * second for up to 120 s; BootDelayMs after loading it is sent to the keyboard. If a command or a
 * key changes the light before that, the saved state is not applied (the newer change wins).
 * r5 ran on the target on 2026-11-30: "NVRAM loaded, restored at boot", boot restores 1.
 *
 * New in r6: fan and temperature readings, read-only (fan control comes later, after the
 * readings are understood). Needs SSDT-CLVK r2 (KGET passes the fan reads, new method KFAN);
 * with SSDT-CLVK r1 the readings say "blocked" or "no KFAN" and the rest works as in r5.
 *  - sysctl debug.clevoctl_fans (any user) returns one line: the KFAN bytes (EC RAM mapped at
 *    0xFF700100: TMP, VGAT, 0x92..0x97, DUT1, DUT2, RPM1..RPM4) and the answers of the WMI get
 *    commands 0x63, 0x64, 0x6E, 0x6F, 0x70, 0x71.
 *  - Decoding shown next to the raw values (all to be checked on the target):
 *      RPM = 2156220 / value, value high byte first (ClevoService VEN1..VEN3: 0xD0/0xD1 CPU fan,
 *      0xD2/0xD3 GPU fan 1, 0xE0/0xE1 GPU fan 2);
 *      0x63/0x64/0x6E: bits 0-7 duty 0..255, bits 8-15 temp1, bits 16-23 temp2
 *      (tuxedo-control-center tuxedo_io_api.hh, ClevoDevice::GetFanInfo / GetFanTemperature);
 *      DUT1/DUT2 shown as value * 100 / 255 (inferred from the name only).
 *  - The firmware is asked at most once per FanMinIntervalMs (default 1000 ms); a read sooner
 *    gets the last line again. Each read is 1 KFAN (memory only) and 6 KGET; each KGET makes the
 *    firmware write FDAT and FCMD 0xC0, read the answer and write FCMD 0 (the BIOS's own code,
 *    the same that Control Center runs on Windows). No read while the system goes to sleep.
 *  - ClevoCtl reads nothing about the fans on its own; only reading the sysctl triggers it.
 * r6 ran on the target on 2026-11-30/12-01: both paths agree on every reading (0x63 bits 0-7 =
 * DUT1, bits 16-23 = TMP, 0x70 = the RPM1 raw value). With the same 60 s load the EC kept the
 * CPU fan at its lowest duty (0x47) up to about 69 C on AC, but raised it from 50 C to 0x99 on
 * battery, where macOS Low Power Mode kept the CPU at 53 C.
 *
 * New in r7: quieter CPU fan on battery ("FanQuietOnBattery", default true). Needs SSDT-CLVK r3
 * (KSET passes 0x68 and 0x69, new method KPWR); with an older table the control stays off.
 *  - Every FanPollMs (default 2000) the work loop reads KPWR (EC ADP bit) and KFAN (memory only).
 *    On AC nothing is sent: the EC's own curve runs.
 *  - On battery the CPU fan duty is set from TMP with a curve no steeper than the EC's AC
 *    behaviour: QuietMinDuty (default 0x47 = 71, the EC's own lowest) up to QuietStartC (60 C),
 *    rising linearly to QuietMaxDuty (153, 60 %) at QuietFullC (76 C). Up at once, down by at most
 *    6 per poll; a write only when the duty changes by 3 or more, or every 30 s.
 *    A write is KSET 0x68 (fan 1 byte = duty, others 0) followed by KSET 0x69 0x0E (fans 2-4 back
 *    to automatic), both through the firmware's SCMD.
 *  - Back to automatic (KSET 0x69 0x0F) at once: on AC; at TMP >= HandBackC (default 80 C, until
 *    it is 8 C lower again); when a reading is missing or out of 20..105 C; before sleep, power
 *    off and restart; when the kext stops; on the command "fan auto".
 *  - Giving up (automatic, control off until "fan quiet"): a 0x68 or 0x69 answer other than the
 *    firmware's; DUT1 more than 8 away from the set duty 3 polls in a row (the EC does not keep the
 *    setting); RPM1 raw 0 (fan stopped) 3 polls in a row.
 *  - Commands: "fan quiet" (turn on, clears a give-up), "fan auto" (turn off until "fan quiet" or a
 *    restart). The state is in debug.clevoctl ("fans: ...") and at the end of debug.clevoctl_fans.
 *  r7 has been compiled and linked on another Mac; it has not run on the target.
 */

#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <IOKit/acpi/IOACPITypes.h>
#include <libkern/c++/OSArray.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOMessage.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/libkern.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <kern/clock.h>
#include <stdarg.h>

#define CCT_VERSION "r7"
#define CCT_LOG(fmt, ...) IOLog("ClevoCtl: " fmt "\n", ##__VA_ARGS__)

namespace {

constexpr UInt32 kCmdRGB = 0x67;
constexpr UInt32 kCmdWhite = 0x27;
constexpr UInt32 kGetFeatures1 = 0x52;
constexpr UInt32 kGetFeatures2 = 0x7A;
constexpr UInt32 kGetWhiteLevel = 0x3D;
constexpr UInt32 kFeatWhiteOnly = 0x40000000;
constexpr UInt32 kFeat3ZoneRGB = 0x00400000;
constexpr UInt32 kRGBOn = 0xE007F001;
constexpr UInt32 kRGBOff = 0xE0003001;
constexpr UInt32 kRGBZone[3] = {0xF0000000, 0xF1000000, 0xF2000000};
constexpr UInt32 kRGBBrightness = 0xF4000000;
constexpr UInt32 kRGBStatic = 0x10000000;
constexpr UInt32 kWhiteMax = 5;
constexpr UInt32 kAnswerNone = 0xFFFFFFFF;    // also the firmware's Ones (truncated to 32 bits)
constexpr UInt32 kAnswerBlocked = 0xFFFFFFFE; // SSDT-CLVK: command not allowed or WMBB missing

struct ModeName {
    const char *name;
    UInt32 arg;
};
const ModeName kModes[] = {
    {"static", 0x10000000}, {"breathe", 0x1002A000}, {"cycle", 0x33010000}, {"dance", 0x80000000},
    {"flash", 0xA0000000},  {"random", 0x70000000},  {"tempo", 0x90000000}, {"wave", 0xB0000000},
};

enum KeyboardType { kTypeUnknown = 0, kTypeWhite, kTypeRGB };

// Fan readings (r6, read-only). The WMI get commands passed by SSDT-CLVK r2 KGET:
const UInt32 kFanCmds[6] = {0x63, 0x64, 0x6E, 0x6F, 0x70, 0x71};
// KFAN package (SSDT-CLVK r2): ECOK, then these EC RAM offsets, then the layout version 2.
constexpr unsigned kFanBytes = 18;
constexpr unsigned kFanPackage = kFanBytes + 2;
constexpr unsigned kFanLayout = 2;
enum {
    kFB_TMP = 0, kFB_VGAT, kFB_92, kFB_93, kFB_94, kFB_95, kFB_96, kFB_97,
    kFB_DUT1, kFB_DUT2, kFB_D0, kFB_D1, kFB_D2, kFB_D3, kFB_D4, kFB_D5, kFB_E0, kFB_E1,
};
constexpr UInt32 kRPMFactor = 2156220;       // ClevoService VEN1..VEN3 (0x0020E6BC)
constexpr size_t kFanTextSize = 1100;
constexpr UInt32 kCmdFanDuty = 0x68;
constexpr UInt32 kCmdFanAuto = 0x69;
constexpr UInt32 kFanAutoAll = 0x0F;
constexpr UInt32 kFanAutoOthers = 0x0E;      // fans 2-4 (GPU), fan 1 stays manual

UInt32 rpmOf(UInt32 hi, UInt32 lo)
{
    UInt32 raw = ((hi & 0xFF) << 8) | (lo & 0xFF);
    return raw == 0 ? 0 : kRPMFactor / raw;
}

// Appends to out (size bytes, *len used so far); stops quietly when full.
__attribute__((format(printf, 4, 5)))
void appendf(char *out, size_t size, size_t *len, const char *fmt, ...)
{
    if (*len >= size)
        return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out + *len, size - *len, fmt, ap);
    va_end(ap);
    if (n > 0)
        *len += static_cast<size_t>(n);
}

UInt64 uptimeMS()
{
    uint64_t abs = 0, ns = 0;
    clock_get_uptime(&abs);
    absolutetime_to_nanoseconds(abs, &ns);
    return ns / 1000000ULL;
}

// NVRAM variable ClevoCtlState (r4), little endian, 36 bytes.
constexpr const char *kNVKey = "ClevoCtlState";
constexpr UInt32 kNVMagic = 0x31544343;      // "CCT1"
constexpr UInt32 kSaveDelayMS = 3000;
struct __attribute__((packed)) SavedState {
    UInt32 magic;
    UInt8 on, levelSet, colorsSet, modeSet;
    UInt32 level;
    UInt32 colors[3];
    UInt32 modeArg;
    UInt8 cycleIndex, cycleUsed, type, reserved;
    UInt32 check;                            // sum of the words above, plus 1
};
static_assert(sizeof(SavedState) == 36, "SavedState layout");

UInt32 stateCheck(const SavedState &st)
{
    const UInt32 *w = reinterpret_cast<const UInt32 *>(&st);
    UInt32 sum = 1;
    for (unsigned i = 0; i < sizeof(SavedState) / 4 - 1; i++)
        sum += w[i];
    return sum;
}

constexpr UInt32 kKeyColor = 0x80;           // Fn /
constexpr UInt32 kKeyDown = 0x81;            // Fn -
constexpr UInt32 kKeyUp = 0x82;              // Fn +
constexpr UInt32 kKeyToggle = 0x9F;          // Fn *
constexpr unsigned kQueueSize = 16;
constexpr unsigned kMaxLevels = 8;
constexpr unsigned kMaxCycle = 12;
const UInt32 kDefaultLevels[] = {32, 64, 128, 192, 255};
const char *const kDefaultCycle[] = {"ffffff", "ff0000", "00ff00", "0000ff", "ffff00",
                                     "00ffff", "ff00ff", "ff0000 00ff00 0000ff",
                                     "mode breathe", "mode cycle", "mode wave", "mode random"};

const char *typeName(KeyboardType t)
{
    return t == kTypeWhite ? "white" : (t == kTypeRGB ? "rgb-3zone" : "unknown");
}

bool parseHex(const char *s, UInt32 *out, unsigned maxDigits)
{
    if (s == nullptr || *s == '\0')
        return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    UInt32 v = 0;
    unsigned n = 0;
    for (; *s != '\0'; s++, n++) {
        char c = *s;
        UInt32 d;
        if (c >= '0' && c <= '9') d = static_cast<UInt32>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<UInt32>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<UInt32>(c - 'A' + 10);
        else return false;
        if (n >= maxDigits)
            return false;
        v = (v << 4) | d;
    }
    if (n == 0)
        return false;
    *out = v;
    return true;
}

bool parseDec(const char *s, UInt32 *out)
{
    if (s == nullptr || *s == '\0')
        return false;
    UInt32 v = 0;
    for (unsigned n = 0; *s != '\0'; s++, n++) {
        if (*s < '0' || *s > '9' || n >= 4)
            return false;
        v = v * 10 + static_cast<UInt32>(*s - '0');
    }
    *out = v;
    return true;
}

// Splits in place on spaces; returns the number of words (at most max).
unsigned splitWords(char *s, char *words[], unsigned max)
{
    unsigned n = 0;
    while (*s != '\0' && n < max) {
        while (*s == ' ' || *s == '\t' || *s == '\n')
            *s++ = '\0';
        if (*s == '\0')
            break;
        words[n++] = s;
        while (*s != '\0' && *s != ' ' && *s != '\t' && *s != '\n')
            s++;
    }
    return n;
}

// 0xRRGGBB to the firmware's byte order: blue, red, green.
UInt32 toFirmwareColor(UInt32 rgb)
{
    UInt32 r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return (b << 16) | (r << 8) | g;
}

}  // namespace

class ClevoCtl : public IOService {
    OSDeclareDefaultStructors(ClevoCtl);

public:
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    void free() APPLE_KEXT_OVERRIDE;
    IOReturn message(UInt32 type, IOService *provider, void *argument) APPLE_KEXT_OVERRIDE;

    // Called by the sysctl handlers (any thread).
    void runCommand(const char *text, char *answer, size_t size);
    void statusText(char *out, size_t size);
    void fanText(char *out, size_t size);        // r6, read-only

private:
    IOACPIPlatformDevice *acpi {nullptr};
    IOLock *lock {nullptr};
    IOWorkLoop *workLoop {nullptr};
    IOTimerEventSource *wakeTimer {nullptr};
    IOTimerEventSource *keyTimer {nullptr};
    IOSimpleLock *queueLock {nullptr};
    UInt8 queue[kQueueSize] {};
    unsigned queueHead {0}, queueCount {0};
    UInt32 queueDropped {0};
    IONotifier *powerNotifier {nullptr};
    bool sysctlRegistered {false};

    // Options (Info.plist)
    bool restoreOnWake {true};
    UInt32 wakeDelayMS {1500};
    bool restoreOnBoot {true};
    UInt32 bootDelayMS {5000};
    IOTimerEventSource *saveTimer {nullptr};
    IOTimerEventSource *bootTimer {nullptr};
    SavedState lastSaved {};
    bool lastSavedValid {false};
    UInt32 bootRestores {0};
    bool bootApplyPending {false};       // bootTimer: false = still looking for /options
    unsigned nvTries {0};
    UInt32 nvWrites {0};
    char nvStatus[64] {"not read"};
    KeyboardType configuredType {kTypeUnknown};   // from KeyboardType; unknown = auto
    bool hotkeys {true};
    UInt32 keyLevels[kMaxLevels] {};
    unsigned keyLevelCount {0};
    UInt32 cycle[kMaxCycle][3] {};
    UInt32 cycleMode[kMaxCycle] {};      // 0: colours in cycle[]; else a 0x67 effect argument
    unsigned cycleCount {0};
    unsigned cycleIndex {0};
    bool cycleUsed {false};
    UInt32 keyCount[4] {};               // colour, down, up, toggle
    UInt32 keyOther {0};

    // Fan readings (r6), under lock
    UInt32 fanMinIntervalMS {1000};
    volatile bool sleeping {false};
    UInt64 fanLastMS {0};
    UInt32 fanReads {0};
    char fanLast[kFanTextSize] {};
    void readFans(char *out, size_t size);

    // Fan control on battery (r7), under lock
    bool fanQuiet {true};                // FanQuietOnBattery, then "fan quiet" / "fan auto"
    UInt32 fanPollMS {2000};
    UInt32 quietStartC {60}, quietFullC {76}, quietMinDuty {71}, quietMaxDuty {153}, handBackC {80};
    IOTimerEventSource *fanTimer {nullptr};
    bool fanManual {false};              // we hold fan 1 at fanSetDuty
    bool fanHot {false};
    bool fanGaveUp {false};
    UInt32 fanSetDuty {0};
    UInt64 fanWriteMS {0};
    unsigned fanMismatch {0}, fanStopped {0};
    UInt32 fanWrites {0}, fanReleases {0}, fanTicks {0};
    int fanLastTemp {-1}, fanLastDuty {-1}, fanLastAC {-1};
    char fanCtlState[96] {"not started"};
    static void fanTimerFired(OSObject *owner, IOTimerEventSource *sender);
    void fanTick();
    bool readFanBytes(UInt32 b[], UInt32 *ecok);
    bool fanSend(UInt32 cmd, UInt32 arg);
    void fanRelease(const char *why);
    void fanGiveUp(const char *why);
    void fanControlText(char *out, size_t size);

    // Found at start
    UInt32 caps {0};
    UInt32 features1 {kAnswerNone};
    UInt32 features2 {kAnswerNone};
    KeyboardType type {kTypeUnknown};
    bool typeFromConfig {false};

    // Last state set by a command (all under lock)
    bool haveState {false};
    bool stateOn {true};
    bool levelSet {false};
    UInt32 level {0};
    bool colorsSet {false};
    UInt32 colors[3] {};               // 0xRRGGBB
    bool modeSet {false};
    UInt32 modeArg {kRGBStatic};
    UInt32 calls {0};
    UInt32 failures {0};
    UInt32 wakeRestores {0};
    char lastCommand[96] {};
    char lastAnswer[160] {};

    void readOptions();
    void probe();
    IOReturn acpiCall(const char *method, UInt32 cmd, UInt32 arg, UInt32 *answer);
    bool sendSet(UInt32 cmd, UInt32 arg, char *answer, size_t size);
    bool applyState(char *answer, size_t size);
    void publishStatus();
    void releaseResources();
    void handleKey(UInt32 code);
    bool sendColors(const UInt32 c[3], char *answer, size_t size);

    static void keyTimerFired(OSObject *owner, IOTimerEventSource *sender);
    static void saveTimerFired(OSObject *owner, IOTimerEventSource *sender);
    static void bootTimerFired(OSObject *owner, IOTimerEventSource *sender);
    bool loadSaved();                    // false: /options not there yet
    void scheduleSave();
    void fillSaved(SavedState &st);
    static void wakeTimerFired(OSObject *owner, IOTimerEventSource *sender);
    static IOReturn powerMessage(void *target, void *refCon, UInt32 messageType,
                                 IOService *provider, void *messageArgument, vm_size_t argSize);
};

OSDefineMetaClassAndStructors(ClevoCtl, IOService);

// ---- sysctl: debug.clevoctl (status, read-only) and debug.clevoctl_cmd (root writes a command) ----

static ClevoCtl *gInstance = nullptr;
static char gCmdAnswer[256] = "no command yet";

static int statusHandler(struct sysctl_oid *oidp, void *arg1, int arg2, struct sysctl_req *req)
{
    (void)oidp; (void)arg1; (void)arg2;
    char buf[1200];
    ClevoCtl *self = gInstance;
    if (self == nullptr)
        strlcpy(buf, "ClevoCtl stopped", sizeof(buf));
    else
        self->statusText(buf, sizeof(buf));
    return SYSCTL_OUT(req, buf, strlen(buf) + 1);
}

static int commandHandler(struct sysctl_oid *oidp, void *arg1, int arg2, struct sysctl_req *req)
{
    (void)oidp; (void)arg1; (void)arg2;
    if (req->newptr != USER_ADDR_NULL) {
        char text[96];
        size_t len = req->newlen;
        if (len >= sizeof(text))
            return EINVAL;
        int err = SYSCTL_IN(req, text, len);
        if (err != 0)
            return err;
        text[len] = '\0';
        ClevoCtl *self = gInstance;
        if (self == nullptr)
            strlcpy(gCmdAnswer, "ClevoCtl stopped", sizeof(gCmdAnswer));
        else
            self->runCommand(text, gCmdAnswer, sizeof(gCmdAnswer));
    }
    return SYSCTL_OUT(req, gCmdAnswer, strlen(gCmdAnswer) + 1);
}

SYSCTL_PROC(_debug, OID_AUTO, clevoctl, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0,
            statusHandler, "A", "ClevoCtl status");
SYSCTL_PROC(_debug, OID_AUTO, clevoctl_cmd, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0,
            commandHandler, "A", "ClevoCtl command (root)");

static int fansHandler(struct sysctl_oid *oidp, void *arg1, int arg2, struct sysctl_req *req)
{
    (void)oidp; (void)arg1; (void)arg2;
    char buf[kFanTextSize];
    ClevoCtl *self = gInstance;
    if (self == nullptr)
        strlcpy(buf, "ClevoCtl stopped", sizeof(buf));
    else
        self->fanText(buf, sizeof(buf));
    return SYSCTL_OUT(req, buf, strlen(buf) + 1);
}

SYSCTL_PROC(_debug, OID_AUTO, clevoctl_fans, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0,
            fansHandler, "A", "ClevoCtl fan readings (read-only)");

// ---- life cycle ----

bool ClevoCtl::start(IOService *provider)
{
    if (gInstance != nullptr) {
        CCT_LOG("another instance is running, not starting");
        return false;
    }
    acpi = OSDynamicCast(IOACPIPlatformDevice, provider);
    if (acpi == nullptr || !IOService::start(provider))
        return false;
    lock = IOLockAlloc();
    workLoop = IOWorkLoop::workLoop();
    if (workLoop != nullptr)
        wakeTimer = IOTimerEventSource::timerEventSource(this, &ClevoCtl::wakeTimerFired);
    if (workLoop != nullptr) {
        keyTimer = IOTimerEventSource::timerEventSource(this, &ClevoCtl::keyTimerFired);
        saveTimer = IOTimerEventSource::timerEventSource(this, &ClevoCtl::saveTimerFired);
        bootTimer = IOTimerEventSource::timerEventSource(this, &ClevoCtl::bootTimerFired);
        fanTimer = IOTimerEventSource::timerEventSource(this, &ClevoCtl::fanTimerFired);
    }
    queueLock = IOSimpleLockAlloc();
    if (lock == nullptr || queueLock == nullptr || wakeTimer == nullptr || keyTimer == nullptr ||
        saveTimer == nullptr || bootTimer == nullptr || fanTimer == nullptr ||
        workLoop->addEventSource(wakeTimer) != kIOReturnSuccess ||
        workLoop->addEventSource(keyTimer) != kIOReturnSuccess ||
        workLoop->addEventSource(saveTimer) != kIOReturnSuccess ||
        workLoop->addEventSource(bootTimer) != kIOReturnSuccess ||
        workLoop->addEventSource(fanTimer) != kIOReturnSuccess) {
        CCT_LOG("could not create the lock or the work loop");
        releaseResources();
        IOService::stop(provider);
        return false;
    }
    readOptions();
    probe();

    powerNotifier = registerPrioritySleepWakeInterest(&ClevoCtl::powerMessage, this, nullptr);
    if (powerNotifier == nullptr)
        CCT_LOG("could not register for wake messages; no restore after a wake");

    gInstance = this;
    sysctl_register_oid(&sysctl__debug_clevoctl);
    sysctl_register_oid(&sysctl__debug_clevoctl_cmd);
    sysctl_register_oid(&sysctl__debug_clevoctl_fans);
    sysctlRegistered = true;

    setProperty("Version", CCT_VERSION);
    if (restoreOnBoot && bootTimer != nullptr)
        bootTimer->setTimeoutMS(1);          // first attempt to load the saved state
    else
        strlcpy(nvStatus, "not read (RestoreOnBoot false)", sizeof(nvStatus));
    fanTimer->setTimeoutMS(bootDelayMS);     // r7: first fan check, then every fanPollMS
    publishStatus();
    registerService();
    char buf[1200];
    statusText(buf, sizeof(buf));
    CCT_LOG("%s", buf);
    return true;
}

void ClevoCtl::stop(IOService *provider)
{
    releaseResources();
    IOService::stop(provider);
}

void ClevoCtl::free()
{
    releaseResources();
    if (lock != nullptr) {
        IOLockFree(lock);
        lock = nullptr;
    }
    if (queueLock != nullptr) {
        IOSimpleLockFree(queueLock);
        queueLock = nullptr;
    }
    IOService::free();
}

void ClevoCtl::releaseResources()
{
    if (fanTimer != nullptr)
        fanTimer->cancelTimeout();
    if (lock != nullptr && acpi != nullptr) {
        IOLockLock(lock);
        fanRelease("kext stopping");     // r7: never leave the fan on a fixed duty
        IOLockUnlock(lock);
    }
    if (sysctlRegistered) {
        sysctl_unregister_oid(&sysctl__debug_clevoctl_fans);
        sysctl_unregister_oid(&sysctl__debug_clevoctl_cmd);
        sysctl_unregister_oid(&sysctl__debug_clevoctl);
        sysctlRegistered = false;
    }
    if (gInstance == this)
        gInstance = nullptr;
    if (powerNotifier != nullptr) {
        powerNotifier->remove();
        powerNotifier = nullptr;
    }
    IOTimerEventSource **extra[3] = {&saveTimer, &bootTimer, &fanTimer};
    for (IOTimerEventSource **t : extra) {
        if (*t != nullptr) {
            (*t)->cancelTimeout();
            if (workLoop != nullptr)
                workLoop->removeEventSource(*t);
            (*t)->release();
            *t = nullptr;
        }
    }
    if (keyTimer != nullptr) {
        keyTimer->cancelTimeout();
        if (workLoop != nullptr)
            workLoop->removeEventSource(keyTimer);
        keyTimer->release();
        keyTimer = nullptr;
    }
    if (wakeTimer != nullptr) {
        wakeTimer->cancelTimeout();
        if (workLoop != nullptr)
            workLoop->removeEventSource(wakeTimer);
        wakeTimer->release();
        wakeTimer = nullptr;
    }
    if (workLoop != nullptr) {
        workLoop->release();
        workLoop = nullptr;
    }
}

void ClevoCtl::readOptions()
{
    OSBoolean *flag = OSDynamicCast(OSBoolean, getProperty("RestoreOnWake"));
    if (flag != nullptr)
        restoreOnWake = flag->isTrue();
    flag = OSDynamicCast(OSBoolean, getProperty("RestoreOnBoot"));
    if (flag != nullptr)
        restoreOnBoot = flag->isTrue();
    OSNumber *bootDelay = OSDynamicCast(OSNumber, getProperty("BootDelayMs"));
    if (bootDelay != nullptr) {
        UInt32 v = bootDelay->unsigned32BitValue();
        bootDelayMS = v < 500 ? 500 : (v > 30000 ? 30000 : v);
    }
    OSNumber *number = OSDynamicCast(OSNumber, getProperty("WakeDelayMs"));
    if (number != nullptr) {
        UInt32 v = number->unsigned32BitValue();
        wakeDelayMS = v < 200 ? 200 : (v > 10000 ? 10000 : v);
    }
    flag = OSDynamicCast(OSBoolean, getProperty("Hotkeys"));
    if (flag != nullptr)
        hotkeys = flag->isTrue();
    flag = OSDynamicCast(OSBoolean, getProperty("FanQuietOnBattery"));
    if (flag != nullptr)
        fanQuiet = flag->isTrue();
    auto num = [this](const char *key, UInt32 lo, UInt32 hi, UInt32 *out) {
        OSNumber *n = OSDynamicCast(OSNumber, getProperty(key));
        if (n != nullptr) {
            UInt32 v = n->unsigned32BitValue();
            *out = v < lo ? lo : (v > hi ? hi : v);
        }
    };
    num("FanPollMs", 1000, 10000, &fanPollMS);
    num("QuietStartC", 40, 85, &quietStartC);
    num("QuietFullC", 45, 90, &quietFullC);
    num("QuietMinDuty", 0x40, 0xFF, &quietMinDuty);
    num("QuietMaxDuty", 0x40, 0xFF, &quietMaxDuty);
    num("HandBackC", 60, 95, &handBackC);
    if (quietFullC <= quietStartC)
        quietFullC = quietStartC + 1;
    if (quietMaxDuty < quietMinDuty)
        quietMaxDuty = quietMinDuty;
    if (handBackC <= quietStartC)
        handBackC = quietStartC + 1;
    OSNumber *fanInterval = OSDynamicCast(OSNumber, getProperty("FanMinIntervalMs"));
    if (fanInterval != nullptr) {
        UInt32 v = fanInterval->unsigned32BitValue();
        fanMinIntervalMS = v < 500 ? 500 : (v > 60000 ? 60000 : v);
    }
    keyLevelCount = 0;
    OSArray *levels = OSDynamicCast(OSArray, getProperty("KeyLevels"));
    for (unsigned i = 0; levels != nullptr && i < levels->getCount() && keyLevelCount < kMaxLevels; i++) {
        OSNumber *l = OSDynamicCast(OSNumber, levels->getObject(i));
        UInt32 v = l != nullptr ? l->unsigned32BitValue() : 0;
        if (v >= 1 && v <= 255 && (keyLevelCount == 0 || v > keyLevels[keyLevelCount - 1]))
            keyLevels[keyLevelCount++] = v;          // rising, 1..255
    }
    if (keyLevelCount == 0)
        for (UInt32 v : kDefaultLevels)
            keyLevels[keyLevelCount++] = v;
    cycleCount = 0;
    OSArray *colorList = OSDynamicCast(OSArray, getProperty("ColorCycle"));
    unsigned listed = colorList != nullptr ? colorList->getCount() : 0;
    unsigned total = listed > 0 ? listed : sizeof(kDefaultCycle) / sizeof(kDefaultCycle[0]);
    for (unsigned i = 0; i < total && cycleCount < kMaxCycle; i++) {
        char text[40];
        if (listed > 0) {
            OSString *str = OSDynamicCast(OSString, colorList->getObject(i));
            if (str == nullptr)
                continue;
            strlcpy(text, str->getCStringNoCopy(), sizeof(text));
        } else {
            strlcpy(text, kDefaultCycle[i], sizeof(text));
        }
        char *w[3] = {};
        unsigned n = splitWords(text, w, 3);
        if (n == 2 && strcmp(w[0], "mode") == 0) {
            for (const ModeName &e : kModes)
                if (strcmp(w[1], e.name) == 0) {
                    cycleMode[cycleCount++] = e.arg;
                    break;
                }
            continue;
        }
        UInt32 c[3];
        bool good = n == 1 || n == 3;
        for (unsigned z = 0; good && z < 3; z++)
            good = parseHex(w[n == 1 ? 0 : z], &c[z], 6);
        if (good) {
            for (unsigned z = 0; z < 3; z++)
                cycle[cycleCount][z] = c[z];
            cycleMode[cycleCount] = 0;
            cycleCount++;
        }
    }
    OSString *kb = OSDynamicCast(OSString, getProperty("KeyboardType"));
    if (kb != nullptr) {
        if (kb->isEqualTo("white"))
            configuredType = kTypeWhite;
        else if (kb->isEqualTo("rgb"))
            configuredType = kTypeRGB;
    }
}

IOReturn ClevoCtl::acpiCall(const char *method, UInt32 cmd, UInt32 arg, UInt32 *answer)
{
    OSNumber *p0 = OSNumber::withNumber(cmd, 32);
    OSNumber *p1 = OSNumber::withNumber(arg, 32);
    IOReturn ret = kIOReturnNoMemory;
    UInt32 value = kAnswerNone;
    if (p0 != nullptr && p1 != nullptr) {
        OSObject *params[2] = {p0, p1};
        ret = acpi->evaluateInteger(method, &value, params, 2);
    }
    if (p0 != nullptr) p0->release();
    if (p1 != nullptr) p1->release();
    if (answer != nullptr)
        *answer = value;
    return ret;
}

// Read-only, at start.
void ClevoCtl::probe()
{
    UInt32 v = 0;
    if (acpi->evaluateInteger("KCAP", &v) == kIOReturnSuccess)
        caps = v;
    else
        CCT_LOG("SSDT-CLVK method KCAP not found");
    if (caps & 0x1) {
        if (acpiCall("KGET", kGetFeatures1, 0, &v) == kIOReturnSuccess)
            features1 = v;
        if (acpiCall("KGET", kGetFeatures2, 0, &v) == kIOReturnSuccess)
            features2 = v;
    }
    if (configuredType != kTypeUnknown) {
        type = configuredType;
        typeFromConfig = true;
    } else if (features1 != kAnswerNone && (features1 & kFeat3ZoneRGB)) {
        type = kTypeRGB;
    } else if (features1 != kAnswerNone && (features1 & kFeatWhiteOnly)) {
        type = kTypeWhite;
    }
}

// Under lock.
bool ClevoCtl::sendSet(UInt32 cmd, UInt32 arg, char *answer, size_t size)
{
    UInt32 value = kAnswerNone;
    IOReturn ret = acpiCall("KSET", cmd, arg, &value);
    calls++;
    // What SCMD answers when it took the command (this machine's DSDT): 0x67 returns 0x67; the
    // 0x27 block has no Return, so SCMD falls through to its final Return (Ones).
    UInt32 expected = cmd == kCmdWhite ? kAnswerNone : cmd;
    if (ret != kIOReturnSuccess || value != expected) {
        failures++;
        snprintf(answer, size, "error: 0x%02x 0x%08x: ACPI 0x%08x, answer 0x%08x%s", cmd, arg,
                 static_cast<UInt32>(ret), value, value == kAnswerBlocked ? " (blocked by SSDT-CLVK)" : "");
        CCT_LOG("%s", answer);
        return false;
    }
    return true;
}

// Sends the whole remembered state again (after a wake). Under lock.
bool ClevoCtl::applyState(char *answer, size_t size)
{
    if (type == kTypeWhite) {
        UInt32 l = stateOn ? (levelSet ? level : kWhiteMax) : 0;
        return sendSet(kCmdWhite, l, answer, size);
    }
    if (type != kTypeRGB)
        return false;
    if (stateOn) {
        if (modeSet && modeArg != kRGBStatic) {
            if (!sendSet(kCmdRGB, modeArg, answer, size))
                return false;
        } else if (colorsSet) {
            if (!sendSet(kCmdRGB, kRGBStatic, answer, size))
                return false;
            for (unsigned z = 0; z < 3; z++)
                if (!sendSet(kCmdRGB, kRGBZone[z] | toFirmwareColor(colors[z]), answer, size))
                    return false;
        }
        if (levelSet && !sendSet(kCmdRGB, kRGBBrightness | level, answer, size))
            return false;
    }
    return sendSet(kCmdRGB, stateOn ? kRGBOn : kRGBOff, answer, size);
}

void ClevoCtl::runCommand(const char *text, char *answer, size_t size)
{
    char buf[96];
    strlcpy(buf, text, sizeof(buf));
    char *w[5] = {};
    unsigned n = splitWords(buf, w, 5);
    if (n == 0) {
        snprintf(answer, size, "usage: on | off | level N | color RRGGBB [RRGGBB RRGGBB] | mode NAME | raw 67|27 HEX | refresh | forget | fan quiet|auto");
        return;
    }

    IOLockLock(lock);
    strlcpy(lastCommand, text, sizeof(lastCommand));
    bool ok = false;
    bool rgb = type == kTypeRGB;
    bool white = type == kTypeWhite;
    if (!(caps & 0x1)) {
        snprintf(answer, size, "error: no \\_SB.WMI.WMBB (KCAP 0x%x); nothing sent", caps);
    } else if (strcmp(w[0], "forget") == 0 && n == 1) {
        bool removed = false;
        IORegistryEntry *nv = IORegistryEntry::fromPath("/options", gIODTPlane);
        if (nv != nullptr) {
            nv->removeProperty(kNVKey);
            OSObject *left = nv->copyProperty(kNVKey);
            removed = left == nullptr;
            if (left != nullptr)
                left->release();
            nv->release();
        }
        lastSavedValid = false;
        if (saveTimer != nullptr)
            saveTimer->cancelTimeout();
        strlcpy(nvStatus, removed ? "deleted (forget)" : "delete failed", sizeof(nvStatus));
        snprintf(answer, size, removed ? "ok: NVRAM state deleted; the next change is saved again"
                                       : "error: could not delete the NVRAM variable");
        ok = removed;
    } else if (strcmp(w[0], "fan") == 0 && n == 2 && strcmp(w[1], "auto") == 0) {
        fanQuiet = false;
        fanRelease("fan auto");
        strlcpy(fanCtlState, "off (fan auto)", sizeof(fanCtlState));
        snprintf(answer, size, "ok: fan control off, the EC's own control until 'fan quiet' or a restart");
        ok = true;
    } else if (strcmp(w[0], "fan") == 0 && n == 2 && strcmp(w[1], "quiet") == 0) {
        fanQuiet = true;
        fanGaveUp = false;
        fanMismatch = fanStopped = 0;
        strlcpy(fanCtlState, "on, waiting for the next check", sizeof(fanCtlState));
        if (fanTimer != nullptr && !sleeping)
            fanTimer->setTimeoutMS(1);
        snprintf(answer, size, "ok: quiet fan on battery on (QuietStartC %u, QuietFullC %u, duty %u..%u, HandBackC %u)",
                 quietStartC, quietFullC, quietMinDuty, quietMaxDuty, handBackC);
        ok = true;
    } else if (strcmp(w[0], "refresh") == 0 && n == 1) {
        UInt32 v;
        if (acpiCall("KGET", kGetFeatures1, 0, &v) == kIOReturnSuccess) features1 = v;
        if (acpiCall("KGET", kGetFeatures2, 0, &v) == kIOReturnSuccess) features2 = v;
        UInt32 wl = kAnswerNone;
        acpiCall("KGET", kGetWhiteLevel, 0, &wl);
        snprintf(answer, size, "ok: features1 0x%08x features2 0x%08x white-level 0x%08x", features1, features2, wl);
        ok = true;
    } else if (strcmp(w[0], "raw") == 0 && n == 3) {
        UInt32 cmd = 0, arg = 0;
        if (!parseHex(w[1], &cmd, 2) || (cmd != kCmdRGB && cmd != kCmdWhite) || !parseHex(w[2], &arg, 8)) {
            snprintf(answer, size, "error: raw takes 67 or 27 and a hex argument of up to 8 digits");
        } else if (sendSet(cmd, arg, answer, size)) {
            snprintf(answer, size, "ok: raw 0x%02x 0x%08x (not remembered for wake)", cmd, arg);
            ok = true;
        }
    } else if (!rgb && !white) {
        snprintf(answer, size, "error: keyboard type unknown (features1 0x%08x); set KeyboardType in Info.plist", features1);
    } else if ((strcmp(w[0], "on") == 0 || strcmp(w[0], "off") == 0) && n == 1) {
        bool on = w[0][1] == 'n';
        if (white) {
            ok = sendSet(kCmdWhite, on ? (levelSet ? level : kWhiteMax) : 0, answer, size);
        } else {
            ok = sendSet(kCmdRGB, on ? kRGBOn : kRGBOff, answer, size);
        }
        if (ok) {
            stateOn = on;
            snprintf(answer, size, "ok: %s", on ? "on" : "off");
        }
    } else if (strcmp(w[0], "level") == 0 && n == 2) {
        UInt32 l = 0;
        UInt32 max = white ? kWhiteMax : 255;
        if (!parseDec(w[1], &l) || l > max) {
            snprintf(answer, size, "error: level is 0 to %u on this keyboard", max);
        } else {
            ok = white ? sendSet(kCmdWhite, l, answer, size) : sendSet(kCmdRGB, kRGBBrightness | l, answer, size);
            if (ok) {
                level = l;
                levelSet = true;
                if (white)
                    stateOn = l != 0;
                snprintf(answer, size, "ok: level %u of %u", l, max);
            }
        }
    } else if (white) {
        snprintf(answer, size, "error: '%s' needs an RGB keyboard; this one is white-only", w[0]);
    } else if (strcmp(w[0], "color") == 0 && (n == 2 || n == 4)) {
        UInt32 c[3];
        bool good = true;
        for (unsigned z = 0; z < 3; z++)
            good = good && parseHex(w[n == 2 ? 1 : 1 + z], &c[z], 6);
        if (!good) {
            snprintf(answer, size, "error: colours are RRGGBB in hex, one for all zones or three (left centre right)");
        } else {
            ok = sendSet(kCmdRGB, kRGBStatic, answer, size);
            for (unsigned z = 0; ok && z < 3; z++)
                ok = sendSet(kCmdRGB, kRGBZone[z] | toFirmwareColor(c[z]), answer, size);
            if (ok) {
                for (unsigned z = 0; z < 3; z++)
                    colors[z] = c[z];
                colorsSet = true;
                modeSet = true;
                modeArg = kRGBStatic;
                snprintf(answer, size, "ok: colours %06x %06x %06x", c[0], c[1], c[2]);
            }
        }
    } else if (strcmp(w[0], "mode") == 0 && n == 2) {
        const ModeName *m = nullptr;
        for (const ModeName &e : kModes)
            if (strcmp(w[1], e.name) == 0)
                m = &e;
        if (m == nullptr) {
            snprintf(answer, size, "error: modes are static breathe cycle dance flash random tempo wave");
        } else if (sendSet(kCmdRGB, m->arg, answer, size)) {
            if (m->arg == kRGBStatic && colorsSet) {
                ok = true;
                for (unsigned z = 0; ok && z < 3; z++)
                    ok = sendSet(kCmdRGB, kRGBZone[z] | toFirmwareColor(colors[z]), answer, size);
            } else {
                ok = true;
            }
            if (ok) {
                modeSet = true;
                modeArg = m->arg;
                snprintf(answer, size, "ok: mode %s", m->name);
            }
        }
    } else {
        snprintf(answer, size, "error: unknown command '%s'", text);
    }
    bool changed = ok && strcmp(w[0], "raw") != 0 && strcmp(w[0], "refresh") != 0 && strcmp(w[0], "forget") != 0 &&
                   strcmp(w[0], "fan") != 0;
    if (changed) {
        haveState = true;
        scheduleSave();
    }
    strlcpy(lastAnswer, answer, sizeof(lastAnswer));
    IOLockUnlock(lock);
    publishStatus();
}

void ClevoCtl::statusText(char *out, size_t size)
{
    // Read-only, outside our lock (a firmware read, like at start).
    char q50[64];
    UInt32 kq = 0;
    if (acpi != nullptr && acpi->evaluateInteger("KQ50", &kq) == kIOReturnSuccess)
        snprintf(q50, sizeof(q50), "_Q50 seen %u times, last code 0x%02x", kq >> 8, kq & 0xFF);
    else
        strlcpy(q50, "SSDT-CLVQ not loaded", sizeof(q50));
    IOLockLock(lock);
    char fanCtl[200];
    fanControlText(fanCtl, sizeof(fanCtl));
    char state[200];
    if (!haveState) {
        snprintf(state, sizeof(state), "untouched since boot");
    } else if (type == kTypeWhite) {
        snprintf(state, sizeof(state), "%s, level %u", stateOn ? "on" : "off", levelSet ? level : kWhiteMax);
    } else {
        const char *mode = "not set";
        for (const ModeName &e : kModes)
            if (modeSet && e.arg == modeArg)
                mode = e.name;
        char lv[16];
        if (levelSet) snprintf(lv, sizeof(lv), "%u", level); else strlcpy(lv, "not set", sizeof(lv));
        char cl[40];
        if (colorsSet) snprintf(cl, sizeof(cl), "%06x %06x %06x", colors[0], colors[1], colors[2]);
        else strlcpy(cl, "not set", sizeof(cl));
        snprintf(state, sizeof(state), "%s, mode %s, level %s, colours %s", stateOn ? "on" : "off", mode, lv, cl);
    }
    snprintf(out, size,
             "ClevoCtl %s | firmware WMBB %s, CMDG %s, GCMD %s | features1 0x%08x features2 0x%08x | "
             "keyboard %s (%s) | state: %s | calls %u, failures %u, wake restores %u (RestoreOnWake %s) | "
             "keys %s: Fn/ %u, Fn- %u, Fn+ %u, Fn* %u, other %u, dropped %u; %s | "
             "boot: RestoreOnBoot %s, NVRAM %s, writes %u, boot restores %u | "
             "fans: reads %u (sysctl debug.clevoctl_fans), %s | "
             "last: %s -> %s",
             CCT_VERSION, (caps & 1) ? "yes" : "no", (caps & 2) ? "yes" : "no", (caps & 4) ? "yes" : "no",
             features1, features2, typeName(type), typeFromConfig ? "from Info.plist" : "from 0x52",
             state, calls, failures, wakeRestores, restoreOnWake ? "yes" : "no",
             hotkeys ? "on" : "off (Hotkeys false)", keyCount[0], keyCount[1], keyCount[2], keyCount[3],
             keyOther, queueDropped, q50,
             restoreOnBoot ? "yes" : "no", nvStatus, nvWrites, bootRestores, fanReads, fanCtl,
             lastCommand[0] ? lastCommand : "-", lastAnswer[0] ? lastAnswer : "-");
    IOLockUnlock(lock);
}

// ---- fan readings (r6, read-only) ----

// sysctl thread. At most one firmware read per fanMinIntervalMS; otherwise the last line.
void ClevoCtl::fanText(char *out, size_t size)
{
    IOLockLock(lock);
    UInt64 now = uptimeMS();
    bool fresh = fanReads > 0 && now - fanLastMS < fanMinIntervalMS;
    if (sleeping && fanReads == 0) {
        strlcpy(out, "fans: not read yet (system going to sleep)", size);
    } else if (sleeping || fresh) {
        snprintf(out, size, "%s | cached %u ms (%s)", fanLast, static_cast<UInt32>(now - fanLastMS),
                 sleeping ? "sleep" : "FanMinIntervalMs");
    } else {
        readFans(fanLast, sizeof(fanLast));
        fanLastMS = now;
        fanReads++;
        char ctl[200];
        fanControlText(ctl, sizeof(ctl));
        snprintf(out, size, "%s | %s", fanLast, ctl);
    }
    IOLockUnlock(lock);
}

// Under lock. One KFAN (memory reads) and six KGET.
void ClevoCtl::readFans(char *out, size_t size)
{
    size_t len = 0;
#define add(...) appendf(out, size, &len, __VA_ARGS__)
    add("ClevoCtl %s fans, read %u", CCT_VERSION, fanReads + 1);

    // KFAN
    UInt32 b[kFanBytes] = {};
    bool haveBytes = false;
    UInt32 ecok = kAnswerNone;
    OSObject *obj = nullptr;
    IOReturn ret = acpi->evaluateObject("KFAN", &obj);
    OSArray *pkg = OSDynamicCast(OSArray, obj);
    if (ret != kIOReturnSuccess) {
        add(" | KFAN: ACPI 0x%08x (SSDT-CLVK r1 has no KFAN)", static_cast<UInt32>(ret));
    } else if (pkg == nullptr || pkg->getCount() != kFanPackage) {
        add(" | KFAN: unexpected answer (%u elements)", pkg != nullptr ? pkg->getCount() : 0);
    } else {
        bool good = true;
        UInt32 v[kFanPackage] = {};
        for (unsigned i = 0; i < kFanPackage; i++) {
            OSNumber *n = OSDynamicCast(OSNumber, pkg->getObject(i));
            if (n == nullptr)
                good = false;
            else
                v[i] = n->unsigned32BitValue();
        }
        if (!good || v[kFanPackage - 1] != kFanLayout) {
            add(" | KFAN: unexpected elements (layout %u)", v[kFanPackage - 1]);
        } else {
            ecok = v[0];
            for (unsigned i = 0; i < kFanBytes; i++)
                b[i] = v[i + 1] & 0xFF;
            haveBytes = true;
        }
    }
    if (obj != nullptr)
        obj->release();
    if (haveBytes) {
        add(" | ECOK %s", ecok == kAnswerNone ? "missing" : (ecok ? "1" : "0 (EC not ready, WMI reads give Ones)"));
        add(" | TMP %u C, VGAT %u, 0x92-0x97 %02x %02x %02x %02x %02x %02x",
            b[kFB_TMP], b[kFB_VGAT], b[kFB_92], b[kFB_93], b[kFB_94], b[kFB_95], b[kFB_96], b[kFB_97]);
        add(" | DUT1 0x%02x (%u%%) DUT2 0x%02x (%u%%)", b[kFB_DUT1], b[kFB_DUT1] * 100 / 255,
            b[kFB_DUT2], b[kFB_DUT2] * 100 / 255);
        add(" | rpm 2156220/(hi,lo): RPM1 %u (%02x%02x) RPM2 %u (%02x%02x) RPM3 %u (%02x%02x) RPM4 %u (%02x%02x)",
            rpmOf(b[kFB_D0], b[kFB_D1]), b[kFB_D0], b[kFB_D1], rpmOf(b[kFB_D2], b[kFB_D3]), b[kFB_D2], b[kFB_D3],
            rpmOf(b[kFB_E0], b[kFB_E1]), b[kFB_E0], b[kFB_E1], rpmOf(b[kFB_D4], b[kFB_D5]), b[kFB_D4], b[kFB_D5]);
    }

    // KGET 0x63 .. 0x71
    if (!(caps & 0x2) && !(caps & 0x1)) {
        add(" | WMI: no CMDG or WMBB (KCAP 0x%x), not read", caps);
    } else {
        for (unsigned i = 0; i < sizeof(kFanCmds) / sizeof(kFanCmds[0]); i++) {
            UInt32 cmd = kFanCmds[i], val = kAnswerNone;
            IOReturn r = acpiCall("KGET", cmd, 0, &val);
            if (r != kIOReturnSuccess) {
                add(" | 0x%02x ACPI 0x%08x", cmd, static_cast<UInt32>(r));
            } else if (val == kAnswerBlocked) {
                add(" | 0x%02x blocked (SSDT-CLVK r1)", cmd);
            } else if (val == kAnswerNone) {
                add(" | 0x%02x Ones", cmd);
            } else if (i < 3) {
                add(" | 0x%02x 0x%08x (duty %u = %u%%, t1 %u, t2 %u)", cmd, val, val & 0xFF,
                    (val & 0xFF) * 100 / 255, (val >> 8) & 0xFF, (val >> 16) & 0xFF);
            } else {
                add(" | 0x%02x 0x%08x", cmd, val);
            }
        }
    }
#undef add
    if (len >= size && size > 4)
        strlcpy(out + size - 4, "...", 4);
}

// ---- quiet CPU fan on battery (r7) ----

// Under lock. KFAN into b[kFanBytes]; false if missing or not layout 2.
bool ClevoCtl::readFanBytes(UInt32 b[], UInt32 *ecok)
{
    OSObject *obj = nullptr;
    bool good = acpi->evaluateObject("KFAN", &obj) == kIOReturnSuccess;
    OSArray *pkg = OSDynamicCast(OSArray, obj);
    good = good && pkg != nullptr && pkg->getCount() == kFanPackage;
    UInt32 v[kFanPackage] = {};
    for (unsigned i = 0; good && i < kFanPackage; i++) {
        OSNumber *n = OSDynamicCast(OSNumber, pkg->getObject(i));
        if (n == nullptr)
            good = false;
        else
            v[i] = n->unsigned32BitValue();
    }
    good = good && v[kFanPackage - 1] == kFanLayout;
    if (good) {
        *ecok = v[0];
        for (unsigned i = 0; i < kFanBytes; i++)
            b[i] = v[i + 1] & 0xFF;
    }
    if (obj != nullptr)
        obj->release();
    return good;
}

// Under lock. One KSET; true when the firmware gave its normal answer (0x68 / 0x69).
bool ClevoCtl::fanSend(UInt32 cmd, UInt32 arg)
{
    UInt32 value = kAnswerNone;
    IOReturn ret = acpiCall("KSET", cmd, arg, &value);
    calls++;
    if (ret != kIOReturnSuccess || value != cmd) {
        failures++;
        CCT_LOG("fan: 0x%02x 0x%08x failed: ACPI 0x%08x, answer 0x%08x%s", cmd, arg, static_cast<UInt32>(ret),
                value, value == kAnswerBlocked ? " (blocked by SSDT-CLVK)" : "");
        return false;
    }
    return true;
}

// Under lock. Hands all fans back to the EC if we hold fan 1.
void ClevoCtl::fanRelease(const char *why)
{
    if (!fanManual)
        return;
    bool ok = fanSend(kCmdFanAuto, kFanAutoAll);
    fanManual = false;
    fanReleases++;
    snprintf(fanCtlState, sizeof(fanCtlState), "automatic (%s)%s", why, ok ? "" : ", 0x69 failed");
    CCT_LOG("fan: back to automatic (%s)%s", why, ok ? "" : ", 0x69 failed");
}

// Under lock. Automatic, and no more control until "fan quiet".
void ClevoCtl::fanGiveUp(const char *why)
{
    fanSend(kCmdFanAuto, kFanAutoAll);   // always, even if 0x68 itself failed half way
    if (fanManual)
        fanReleases++;
    fanManual = false;
    fanGaveUp = true;
    snprintf(fanCtlState, sizeof(fanCtlState), "gave up: %s (automatic; 'fan quiet' to retry)", why);
    CCT_LOG("fan: gave up: %s", why);
}

void ClevoCtl::fanControlText(char *out, size_t size)
{
    char last[64] = "";
    if (fanLastTemp >= 0)
        snprintf(last, sizeof(last), ", last %s %d C duty %d", fanLastAC == 1 ? "AC" : (fanLastAC == 0 ? "battery" : "?"),
                 fanLastTemp, fanLastDuty);
    snprintf(out, size, "control %s: %s%s, set %u, writes %u, releases %u",
             fanQuiet ? "quiet-on-battery" : "off", fanCtlState, last, fanManual ? fanSetDuty : 0,
             fanWrites, fanReleases);
}

void ClevoCtl::fanTimerFired(OSObject *owner, IOTimerEventSource *sender)
{
    ClevoCtl *self = OSDynamicCast(ClevoCtl, owner);
    if (self == nullptr || self->sleeping)
        return;                          // the wake starts the checks again
    IOLockLock(self->lock);
    self->fanTick();
    IOLockUnlock(self->lock);
    if (!self->sleeping)
        sender->setTimeoutMS(self->fanPollMS);
}

// Work loop, under lock.
void ClevoCtl::fanTick()
{
    fanTicks++;
    if (!fanQuiet || fanGaveUp) {
        fanRelease("control off");
        return;
    }
    UInt32 ac = 2;
    if (acpi->evaluateInteger("KPWR", &ac) != kIOReturnSuccess) {
        strlcpy(fanCtlState, "needs SSDT-CLVK r3 (no KPWR); nothing sent", sizeof(fanCtlState));
        return;
    }
    if (!(caps & 0x1)) {
        strlcpy(fanCtlState, "no WMBB; nothing sent", sizeof(fanCtlState));
        return;
    }
    UInt32 b[kFanBytes] = {}, ecok = 0;
    bool good = readFanBytes(b, &ecok);
    fanLastAC = ac == 1 ? 1 : (ac == 0 ? 0 : -1);
    if (good) {
        fanLastTemp = static_cast<int>(b[kFB_TMP]);
        fanLastDuty = static_cast<int>(b[kFB_DUT1]);
    }
    if (!good || ecok != 1 || b[kFB_TMP] < 20 || b[kFB_TMP] > 105) {
        fanRelease("reading missing or out of range");
        strlcpy(fanCtlState, "automatic (reading missing or out of range)", sizeof(fanCtlState));
        return;
    }
    if (ac != 0) {
        fanRelease("on AC");
        if (!fanManual)
            strlcpy(fanCtlState, "automatic (on AC)", sizeof(fanCtlState));
        return;
    }
    UInt32 t = b[kFB_TMP];
    if (t >= handBackC)
        fanHot = true;
    else if (fanHot && t + 8 <= handBackC)
        fanHot = false;
    if (fanHot) {
        fanRelease("hot");
        snprintf(fanCtlState, sizeof(fanCtlState), "automatic (TMP %u C, HandBackC %u)", t, handBackC);
        return;
    }

    // Checks of what we set before.
    UInt64 now = uptimeMS();
    if (fanManual && now - fanWriteMS >= 4000) {
        UInt32 d = b[kFB_DUT1];
        UInt32 diff = d > fanSetDuty ? d - fanSetDuty : fanSetDuty - d;
        fanMismatch = diff > 8 ? fanMismatch + 1 : 0;
        UInt32 raw = (b[kFB_D0] << 8) | b[kFB_D1];
        fanStopped = raw == 0 ? fanStopped + 1 : 0;
        if (fanMismatch >= 3) {
            fanGiveUp("the EC does not keep the set duty");
            return;
        }
        if (fanStopped >= 3) {
            fanGiveUp("CPU fan reads 0 rpm");
            return;
        }
    }

    UInt32 target = quietMinDuty;
    if (t >= quietFullC)
        target = quietMaxDuty;
    else if (t > quietStartC)
        target = quietMinDuty + (t - quietStartC) * (quietMaxDuty - quietMinDuty) / (quietFullC - quietStartC);
    if (fanManual && target + 6 < fanSetDuty)
        target = fanSetDuty - 6;         // down slowly
    UInt32 diff = target > fanSetDuty ? target - fanSetDuty : fanSetDuty - target;
    if (fanManual && diff < 3 && now - fanWriteMS < 30000) {
        snprintf(fanCtlState, sizeof(fanCtlState), "holding %u (TMP %u C, on battery)", fanSetDuty, t);
        return;
    }
    bool first = !fanManual;
    if (!fanSend(kCmdFanDuty, target)) {   // fan 1 = target, fans 2-4 = 0 ...
        fanGiveUp("0x68 failed");
        return;
    }
    fanManual = true;
    if (!fanSend(kCmdFanAuto, kFanAutoOthers)) {   // ... and fans 2-4 back to automatic at once
        fanGiveUp("0x69 for the GPU fans failed");
        return;
    }
    fanSetDuty = target;
    fanWriteMS = now;
    fanWrites++;
    if (first) {
        fanMismatch = fanStopped = 0;
        CCT_LOG("fan: on battery, CPU fan duty %u at %u C (EC had %u)", target, t, b[kFB_DUT1]);
    }
    snprintf(fanCtlState, sizeof(fanCtlState), "holding %u (TMP %u C, on battery)", target, t);
}

void ClevoCtl::publishStatus()
{
    char buf[1200];
    statusText(buf, sizeof(buf));
    setProperty("Status", buf);
    setProperty("Keyboard", typeName(type));
}

// ---- wake ----

IOReturn ClevoCtl::powerMessage(void *target, void *refCon, UInt32 messageType,
                                IOService *provider, void *messageArgument, vm_size_t argSize)
{
    (void)refCon; (void)provider; (void)messageArgument; (void)argSize;
    ClevoCtl *self = static_cast<ClevoCtl *>(target);
    if (self != nullptr && (messageType == kIOMessageSystemWillSleep ||
                            messageType == kIOMessageSystemWillPowerOff ||
                            messageType == kIOMessageSystemWillRestart)) {
        self->sleeping = true;               // r6: no fan reads until the wake
        if (self->fanTimer != nullptr)
            self->fanTimer->cancelTimeout();
        IOLockLock(self->lock);              // r7: the EC's own control while asleep or off
        self->fanRelease(messageType == kIOMessageSystemWillSleep ? "sleep" : "power off or restart");
        IOLockUnlock(self->lock);
    }
    if (self != nullptr && (messageType == kIOMessageSystemHasPoweredOn ||
                            messageType == kIOMessageSystemWillNotSleep)) {
        self->sleeping = false;
        if (self->fanTimer != nullptr)
            self->fanTimer->setTimeoutMS(self->wakeDelayMS);   // r7: resume the fan checks
    }
    if (self != nullptr && messageType == kIOMessageSystemHasPoweredOn && self->restoreOnWake &&
        self->wakeTimer != nullptr)
        self->wakeTimer->setTimeoutMS(self->wakeDelayMS);
    return kIOReturnSuccess;        // acknowledged at once
}

void ClevoCtl::wakeTimerFired(OSObject *owner, IOTimerEventSource *sender)
{
    (void)sender;
    ClevoCtl *self = OSDynamicCast(ClevoCtl, owner);
    if (self == nullptr)
        return;
    IOLockLock(self->lock);
    bool done = false;
    char answer[160];
    answer[0] = '\0';
    if (self->haveState && (self->caps & 1)) {
        done = self->applyState(answer, sizeof(answer));
        self->wakeRestores++;
    }
    IOLockUnlock(self->lock);
    if (self->haveState)
        CCT_LOG("wake restore %s%s%s", done ? "done" : "failed", answer[0] ? ": " : "", answer);
    self->publishStatus();
}

// ---- backlight keys (r2) ----

// ACPI notification thread: only queue the code and wake the work loop.
IOReturn ClevoCtl::message(UInt32 msgType, IOService *provider, void *argument)
{
    if (msgType == kIOACPIMessageDeviceNotification && argument != nullptr && queueLock != nullptr) {
        UInt32 code = *static_cast<UInt32 *>(argument);
        IOSimpleLockLock(queueLock);
        if (queueCount < kQueueSize) {
            queue[(queueHead + queueCount) % kQueueSize] = static_cast<UInt8>(code);
            queueCount++;
        } else {
            queueDropped++;
        }
        IOSimpleLockUnlock(queueLock);
        IOTimerEventSource *t = keyTimer;
        if (t != nullptr)
            t->setTimeoutMS(1);
        return kIOReturnSuccess;
    }
    return IOService::message(msgType, provider, argument);
}

void ClevoCtl::keyTimerFired(OSObject *owner, IOTimerEventSource *sender)
{
    (void)sender;
    ClevoCtl *self = OSDynamicCast(ClevoCtl, owner);
    if (self == nullptr)
        return;
    for (;;) {
        UInt32 code = 0;
        bool have = false;
        IOSimpleLockLock(self->queueLock);
        if (self->queueCount > 0) {
            code = self->queue[self->queueHead];
            self->queueHead = (self->queueHead + 1) % kQueueSize;
            self->queueCount--;
            have = true;
        }
        IOSimpleLockUnlock(self->queueLock);
        if (!have)
            break;
        self->handleKey(code);
    }
    self->publishStatus();
}

// Under lock.
bool ClevoCtl::sendColors(const UInt32 c[3], char *answer, size_t size)
{
    if (!sendSet(kCmdRGB, kRGBStatic, answer, size))
        return false;
    for (unsigned z = 0; z < 3; z++)
        if (!sendSet(kCmdRGB, kRGBZone[z] | toFirmwareColor(c[z]), answer, size))
            return false;
    return true;
}

// Work loop.
void ClevoCtl::handleKey(UInt32 code)
{
    IOLockLock(lock);
    char answer[160];
    answer[0] = '\0';
    const char *what = nullptr;
    bool ok = false;
    bool rgb = type == kTypeRGB;
    bool white = type == kTypeWhite;
    UInt32 top = white ? kWhiteMax : keyLevels[keyLevelCount - 1];
    UInt32 cur = levelSet ? level : top;
    switch (code) {
    case kKeyToggle: keyCount[3]++; break;
    case kKeyDown: keyCount[1]++; break;
    case kKeyUp: keyCount[2]++; break;
    case kKeyColor: keyCount[0]++; break;
    default: keyOther++; break;
    }
    if (!hotkeys || !(caps & 0x1) || (!rgb && !white)) {
        what = "ignored (Hotkeys off, no WMBB or keyboard type unknown)";
    } else if (code == kKeyToggle) {
        bool on = !stateOn;
        ok = white ? sendSet(kCmdWhite, on ? (cur != 0 ? cur : kWhiteMax) : 0, answer, sizeof(answer))
                   : sendSet(kCmdRGB, on ? kRGBOn : kRGBOff, answer, sizeof(answer));
        if (ok)
            stateOn = on;
        what = on ? "on" : "off";
    } else if ((code == kKeyDown || code == kKeyUp) && !stateOn) {
        what = "ignored, the light is off";
    } else if (code == kKeyDown || code == kKeyUp) {
        UInt32 next = cur;
        if (white) {
            next = code == kKeyUp ? (cur < kWhiteMax ? cur + 1 : kWhiteMax) : (cur > 1 ? cur - 1 : 1);
        } else if (code == kKeyUp) {
            next = top;
            for (unsigned i = 0; i < keyLevelCount; i++)
                if (keyLevels[i] > cur) { next = keyLevels[i]; break; }
        } else {
            next = keyLevels[0];
            for (unsigned i = keyLevelCount; i-- > 0;)
                if (keyLevels[i] < cur) { next = keyLevels[i]; break; }
        }
        ok = white ? sendSet(kCmdWhite, next, answer, sizeof(answer)) : sendSet(kCmdRGB, kRGBBrightness | next, answer, sizeof(answer));
        if (ok) {
            level = next;
            levelSet = true;
        }
        snprintf(answer + strlen(answer), sizeof(answer) - strlen(answer), "%slevel %u", answer[0] ? ", " : "", next);
        what = code == kKeyUp ? "brighter" : "darker";
    } else if (code == kKeyColor && white) {
        what = "ignored, white-only keyboard";
    } else if (code == kKeyColor && !stateOn) {
        what = "ignored, the light is off";
    } else if (code == kKeyColor && cycleCount > 0) {
        cycleIndex = cycleUsed ? (cycleIndex + 1) % cycleCount : 0;
        cycleUsed = true;
        UInt32 m = cycleMode[cycleIndex];
        const char *name = "colours";
        if (m == 0) {
            ok = sendColors(cycle[cycleIndex], answer, sizeof(answer));
            if (ok) {
                for (unsigned z = 0; z < 3; z++)
                    colors[z] = cycle[cycleIndex][z];
                colorsSet = true;
                modeSet = true;
                modeArg = kRGBStatic;
            }
        } else {
            for (const ModeName &e : kModes)
                if (e.arg == m)
                    name = e.name;
            if (m == kRGBStatic && colorsSet)
                ok = sendColors(colors, answer, sizeof(answer));
            else
                ok = sendSet(kCmdRGB, m, answer, sizeof(answer));
            if (ok) {
                modeSet = true;
                modeArg = m;
            }
        }
        snprintf(answer + strlen(answer), sizeof(answer) - strlen(answer), "%sstep %u of %u (%s%s)",
                 answer[0] ? ", " : "", cycleIndex + 1, cycleCount, m == 0 ? "" : "mode ", name);
        what = "colour";
    } else {
        what = "ignored, not a backlight key";
    }
    if (ok) {
        haveState = true;
        scheduleSave();
    }
    char line[200];
    snprintf(line, sizeof(line), "key 0x%02x: %s%s%s", code, what, answer[0] ? ": " : "", answer);
    strlcpy(lastCommand, "(key)", sizeof(lastCommand));
    strlcpy(lastAnswer, line, sizeof(lastAnswer));
    IOLockUnlock(lock);
    CCT_LOG("%s", line);
}

// ---- state across a shutdown (r4) ----

// Under lock.
void ClevoCtl::fillSaved(SavedState &st)
{
    bzero(&st, sizeof(st));
    st.magic = kNVMagic;
    st.on = stateOn;
    st.levelSet = levelSet;
    st.colorsSet = colorsSet;
    st.modeSet = modeSet;
    st.level = level;
    for (unsigned z = 0; z < 3; z++)
        st.colors[z] = colors[z];
    st.modeArg = modeArg;
    st.cycleIndex = static_cast<UInt8>(cycleIndex);
    st.cycleUsed = cycleUsed;
    st.type = static_cast<UInt8>(type);
    st.check = stateCheck(st);
}

// Under lock.
void ClevoCtl::scheduleSave()
{
    if (bootApplyPending) {
        bootApplyPending = false;            // a newer change wins over the saved state
        if (bootTimer != nullptr)
            bootTimer->cancelTimeout();
        strlcpy(nvStatus, "loaded, not applied (changed since boot)", sizeof(nvStatus));
    }
    if (restoreOnBoot && saveTimer != nullptr)
        saveTimer->setTimeoutMS(kSaveDelayMS);   // the last change in 3 s wins (key repeat)
}

// Work loop (bootTimer), under lock. Returns false while /options does not exist yet.
bool ClevoCtl::loadSaved()
{
    IORegistryEntry *nv = IORegistryEntry::fromPath("/options", gIODTPlane);
    if (nv == nullptr) {
        snprintf(nvStatus, sizeof(nvStatus), "waiting for /options (%u s)", nvTries);
        return false;
    }
    OSObject *obj = nv->copyProperty(kNVKey);
    nv->release();
    OSData *data = OSDynamicCast(OSData, obj);
    SavedState st {};
    if (data == nullptr) {
        strlcpy(nvStatus, "nothing saved yet", sizeof(nvStatus));
    } else if (data->getLength() != sizeof(st)) {
        snprintf(nvStatus, sizeof(nvStatus), "ignored, %u bytes", data->getLength());
    } else {
        bcopy(data->getBytesNoCopy(), &st, sizeof(st));
        if (st.magic != kNVMagic || st.check != stateCheck(st) || st.type != static_cast<UInt8>(type)) {
            strlcpy(nvStatus, "ignored, not valid for this keyboard", sizeof(nvStatus));
        } else if (haveState) {
            strlcpy(nvStatus, "loaded, not applied (changed since boot)", sizeof(nvStatus));
            lastSaved = st;
            lastSavedValid = true;
        } else {
            stateOn = st.on != 0;
            levelSet = st.levelSet != 0;
            colorsSet = st.colorsSet != 0;
            modeSet = st.modeSet != 0;
            level = st.level > 255 ? 255 : st.level;
            for (unsigned z = 0; z < 3; z++)
                colors[z] = st.colors[z] & 0xFFFFFF;
            modeArg = st.modeArg;
            cycleIndex = st.cycleIndex < cycleCount ? st.cycleIndex : 0;
            cycleUsed = st.cycleUsed != 0;
            haveState = true;
            lastSaved = st;
            lastSavedValid = true;
            strlcpy(nvStatus, "loaded, restore pending", sizeof(nvStatus));
            bootApplyPending = (caps & 1) != 0;
        }
    }
    if (obj != nullptr)
        obj->release();
    return true;
}

void ClevoCtl::saveTimerFired(OSObject *owner, IOTimerEventSource *sender)
{
    (void)sender;
    ClevoCtl *self = OSDynamicCast(ClevoCtl, owner);
    if (self == nullptr)
        return;
    IOLockLock(self->lock);
    SavedState st;
    self->fillSaved(st);
    bool same = self->lastSavedValid && memcmp(&st, &self->lastSaved, sizeof(st)) == 0;
    IOLockUnlock(self->lock);
    if (same)
        return;
    bool ok = false;
    IORegistryEntry *nv = IORegistryEntry::fromPath("/options", gIODTPlane);
    OSData *data = OSData::withBytes(&st, sizeof(st));
    if (nv != nullptr && data != nullptr)
        ok = nv->setProperty(kNVKey, data);
    if (data != nullptr)
        data->release();
    if (nv != nullptr)
        nv->release();
    IOLockLock(self->lock);
    if (ok) {
        self->lastSaved = st;
        self->lastSavedValid = true;
        self->nvWrites++;
    }
    strlcpy(self->nvStatus, ok ? "saved" : "write failed", sizeof(self->nvStatus));
    IOLockUnlock(self->lock);
    if (!ok)
        CCT_LOG("could not write the NVRAM variable %s", kNVKey);
    self->publishStatus();
}

void ClevoCtl::bootTimerFired(OSObject *owner, IOTimerEventSource *sender)
{
    ClevoCtl *self = OSDynamicCast(ClevoCtl, owner);
    if (self == nullptr)
        return;
    IOLockLock(self->lock);
    if (!self->bootApplyPending) {
        // Phase 1: wait for the NVRAM driver (it publishes /options after ClevoCtl starts).
        self->nvTries++;
        bool found = self->loadSaved();
        bool again = !found && self->nvTries < 120;
        if (!found && !again)
            strlcpy(self->nvStatus, "no /options after 120 s (no NVRAM)", sizeof(self->nvStatus));
        UInt32 next = again ? 1000 : (self->bootApplyPending ? self->bootDelayMS : 0);
        IOLockUnlock(self->lock);
        if (next != 0)
            sender->setTimeoutMS(next);
        if (found)
            CCT_LOG("NVRAM after %u s: %s", self->nvTries - 1, self->nvStatus);
        self->publishStatus();
        return;
    }
    // Phase 2: send the loaded state, unless something changed it meanwhile.
    self->bootApplyPending = false;
    char answer[160];
    answer[0] = '\0';
    bool done = self->haveState && (self->caps & 1) && self->applyState(answer, sizeof(answer));
    self->bootRestores++;
    strlcpy(self->nvStatus, done ? "loaded, restored at boot" : "loaded, boot restore failed", sizeof(self->nvStatus));
    IOLockUnlock(self->lock);
    CCT_LOG("boot restore %s%s%s", done ? "done" : "failed", answer[0] ? ": " : "", answer);
    self->publishStatus();
}
