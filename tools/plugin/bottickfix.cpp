// bottickfix.dll -- runs a BOT's command as short commands on a dedicated MW3 server.
// The Bot Tick Fix: gameplay name for it, since it fixes a bot's fire rate as well as its
// jump. botstep.dll before that; the dvars keep their names, bots_step_ms and bots_step_hook.
//
// WHAT IT IS FOR
// The engine rounds a body's velocity to whole numbers at the end of every movement
// step (": a jump's height depends on how often the jumper's
// movement is stepped"). A bot's command is one step of 50 ms; a person's client sends
// a command every few ms. So a bot's jump tops at 39 u and a person's at about 46, a
// bot falls faster, and a bot's weapon timer moves in 50 ms strokes. This plugin runs a
// bot's 50 ms command as pieces of `bots_step_ms` (3: sixteen of 3 ms and one of 2),
// which is line for line what the server does for a person whose client sends that many.
//
// HOW IT HOOKS, AND WHY THERE
// The server thinks one command in 0x4f90b0. It is called at 0x4f97c9 from 0x4f9750,
// which first copies the client's command over its previous command and fetches the new
// one (": the road a bot's command takes..."). That one call's
// distance is rewritten to land here; nothing else in the image changes, no byte is
// stolen and there is no trampoline. For a bot this calls the engine's own think once a
// piece, with the command's time stepped, and copies the command over the previous
// command between pieces exactly as 0x4f9750 does between two commands of a person.
// Everything that is not a bot's ordinary command goes to the engine's think once,
// untouched.
// Not at 0x4f93f2 (the movement call inside the think): the engine reads its event queue
// of four once a think, and seventeen steps in one think can push a fire event out.
// Not at 0x424189 (the step's call): that function is also a game client's prediction.
//
// WHO IS A BOT
// The client slot whose [cl+0x28] is 0 and whose state is not 0: the test the engine's
// own loops make before they build a bot's command (0x57725b, 0x57747b). The slot is
// found from the body's own number (ps+0x150) and must lead back, through its entity
// (cl+0x21428), to the entity being thought. Anything else is not a bot.
//
// RULES THIS FILE EXISTS TO KEEP
//   * It never reads a command line. on_startup only asks Plutonium for two callbacks:
//     its first (on_after_dvar_init) and its level-load one (on_game_init). The second
// is the one SEEN not to be made in a game client ("In a game
//     CLIENT Plutonium takes nothing a plugin hands the SDK": the level initialised, the
//     scripts compiled, on_game_init never fired). The game is rewritten only there.
//   * In the first callback, in this order, each a refusal that leaves the game
//     untouched: the image at its own base; the three places it will use as the file
//     has them (the call site, the think's first two instructions, the dvar getter,
//     which Plutonium may have detoured); `net_port` not 0; the switch file
//     `bottickfix/on.<net_port>` beside this DLL, last written no more than 120 s before
//     this process began (a job places its files and starts its servers within seconds;
//     a file left by a job that died is older than anything started later and counts
//     as absent); and NO `weapontime_probe.on` beside it
//     (that plugin's measurement writes a row a movement step: seventeen times its rows
//     here, its 400,000-row stop in two minutes). Passing all of them is READY, not ARMED.
//   * ITS OWN TEST FOR A DEDICATED SERVER (third pin), made at the level-load callback
//     before anything is rewritten, of two signs by two makers: the engine's (no
//     Direct3D object and no device in this process; a window or a sound driver held
//     refuses too) and Plutonium's (its `ret` at the renderer's start 0x48eea0 and at the
// sound's start 0x5c6f90, as read on three servers of). Each place knows
//     the file's bytes and that one cut; anything else refuses and prints its bytes. A
//     refusal names every leg that failed. Made again at every later level load: an armed
//     DLL whose test no longer holds puts the call's bytes back and says DISARMED.
//     There is no flag in this game that says "dedicated server" on a Plutonium server:
//     no dvar named `dedicated` is registered (the first pin asked it and read its own
//     default), and com_svDedicated reads 0 there. Both are still printed, with the
//     renderer's two pointers, at both callbacks; neither decides anything.
//   * The switch ships off twice over: without the file nothing is patched, and with it
//     the dvar `bots_step_ms` is 0 until a job sets it: at 0 the hook passes every
//     command through. Values held to 0 or 2..25.
//   * Operands, not verdicts, in its own file `bottickfix_<pid>.log`, first line
//     `# bottickfix pid <pid> port <port>` so a job of several servers can tell the files
//     apart. Rows are written only with `bottickfix/log.<net_port>`.
//   * on_shutdown puts the call's own five bytes back.
//
// WHAT RUNS SEVENTEEN TIMES BECAUSE OF IT, AND IS NOT READ
// Plutonium has a jump of its own inside the think, at 0x4f93d7 where the file sets a
// body's speed to 190 (the live reads of). What it does is in its
// packed module. Speed over a measured stretch, on beside off, is its measure.

#include <plutonium_sdk.hpp>

#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "fast_move_abi.hpp"
#include "botnav_aim_curve.hpp"
#include "botnav_offhand.hpp"
#include "bot_hold_crouch.hpp"

// Compile-time proof of exact POD ABI parity between bot_body_abi.hpp (V5) and botnav_offhand.hpp.
static_assert(sizeof(botbody::OffhandCmdAbi) == sizeof(botoffhand::OffhandCmd), "OffhandCmd ABI size mismatch");
static_assert(sizeof(botbody::OffhandExecStateAbi) == sizeof(botoffhand::OffhandExecState), "OffhandExecState ABI size mismatch");
static_assert(offsetof(botbody::OffhandCmdAbi, aim_yaw) == offsetof(botoffhand::OffhandCmd, aim_yaw), "OffhandCmd ABI layout drift");
static_assert(offsetof(botbody::OffhandExecStateAbi, throws_released) == offsetof(botoffhand::OffhandExecState, throws_released), "OffhandExecState ABI layout drift");

namespace {

// ---------------------------------------------------------------- addresses
constexpr std::uintptr_t kPreferredBase = 0x00400000;
constexpr std::uintptr_t kCallSite      = 0x004F97C9;   // call 0x4f90b0, in 0x4f9750
constexpr std::uintptr_t kThink         = 0x004F90B0;   // one command's whole think
constexpr std::uintptr_t kDvarGetString = 0x005BDE50;   // (name, default) -> text
constexpr std::uintptr_t kLevelTime     = 0x01C6D980;
constexpr std::uintptr_t kClientCount   = 0x04B5CF8C;
constexpr std::uintptr_t kClients       = 0x04B5CF90;
constexpr std::uint32_t  kClientSize    = 0x78698;
constexpr std::uint32_t  kClState       = 0x0;
constexpr std::uint32_t  kClKind        = 0x28;         // 0: the engine's own mark of a bot
constexpr std::uint32_t  kClEntity      = 0x21428;
constexpr std::uintptr_t kEntities      = 0x01A66E28;
constexpr std::uint32_t  kEntSize       = 0x274;
constexpr std::uint32_t  kEntClient     = 0x158;
constexpr std::uint32_t  kPsTime        = 0x0;          // the body's command time
constexpr std::uint32_t  kPsPmType      = 0x04;         // pm_type (>= 8: dead / spectator / intermission)
constexpr std::uint32_t  kPsFlags       = 0x0C;         // pm_flags (0x4000 sprint, 0x4/0x8 mantle/ladder)
constexpr std::uint32_t  kPsOtherFlags  = 0x14;         // otherFlags (bit 2 = 0x4 remote/linked)
constexpr std::uint32_t  kPsOrigin      = 0x1C;
constexpr std::uint32_t  kPsVelocity    = 0x28;
constexpr std::uint32_t  kPsGrenadeTimeLeft = 0x34;       // int32_t grenadeTimeLeft ms (State 18 cook)
constexpr std::uint32_t  kPsThrowbackTime   = 0x3C;       // int32_t throwBackGrenadeTimeLeft ms
constexpr std::uint32_t  kPsDeltaAngles = 0x60;         // float[3] delta_angles (DB3 0x420670, s1host.cpp:755)
constexpr std::uint32_t  kPsGround      = 0x6C;         // 0x7ff: in the air
constexpr std::uint32_t  kPsEFlags      = 0xF8;         // eFlags (0x3800 turret / remote / linked)
constexpr std::uint32_t  kPsEventSeq    = 0xFC;         // uint32_t eventSequence (& 0xFFFFFF; DB3 0x41c1e0)
constexpr std::uint32_t  kPsEvents      = 0x100;        // int32_t events[4] (42..45 = EV_FIRE_WEAPON*; DB3 0x42ac40)
constexpr std::uint32_t  kPsNumber      = 0x150;
constexpr std::uint32_t  kPsViewAngles  = 0x158;        // float[3] live viewangles (pitch, yaw, roll)
constexpr std::uint32_t  kPsCursorHintEnt = 0x1E8;      // uint32_t cursorHintEntIndex (0x7ff == none)
constexpr std::uint32_t  kPsMoveScale   = 0x228;        // float moveSpeedScale
constexpr std::uint32_t  kPsWeapTimeR   = 0x240;        // int32_t weaponTime right
constexpr std::uint32_t  kPsWeapDelayR  = 0x244;        // int32_t weaponDelay right (EV_FIRE_OFFHAND at 0 in State 19)
constexpr std::uint32_t  kPsWeapStateR  = 0x24C;        // int32_t weaponState right (0 == READY; 16..21 offhand)
constexpr std::uint32_t  kPsWeapTimeL   = 0x25C;        // int32_t weaponTime left
constexpr std::uint32_t  kPsWeapStateL  = 0x268;        // int32_t weaponState left
constexpr std::uint32_t  kPsWeapFlags   = 0x374;        // uint32_t weapFlags (0x100 = akimbo; 0x1080 blocks 0x42dc10)
constexpr std::uint32_t  kPsAdsFrac     = 0x378;        // float fWeaponPosFrac (1.0f == full ADS; DB3 0x4283c0)
constexpr std::uint32_t  kPsPerks0      = 0x4EC;        // uint32_t perks0 (0x80000 = Quickdraw Pro)
constexpr std::uint32_t  kPsPerks1      = 0x4F0;        // uint32_t perks1 (0x100 = holding breath; DB3 0x4722f0)
constexpr std::uint32_t  kCmd           = 0x333C;       // the client's command
constexpr std::uint32_t  kOldCmd        = 0x3368;       // its previous command
constexpr std::uint32_t  kCmdBytes      = 44;

const unsigned char kExpectCall[5]   = {0xe8, 0xe2, 0xf8, 0xff, 0xff};
const unsigned char kExpectThink[14] = {0x81, 0xec, 0x88, 0x02, 0x00, 0x00, 0x53,
                                        0x8b, 0x9c, 0x24, 0x90, 0x02, 0x00, 0x00};
const unsigned char kExpectDvar[12]  = {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8,
                                        0xe6, 0xfd, 0xff, 0xff, 0x85, 0xc0};

// Read for the operand line only, never to decide: where the file registers
// `com_svDedicated` (push description, 0, 0, the table of its three names, its name;
// call 0x5becd0; ...; mov [0x59ba920], eax) and the pointer that lands in.
constexpr std::uintptr_t kSvDedReg = 0x005540F0;
constexpr std::uintptr_t kSvDedPtr = 0x059BA920;
const unsigned char kExpectSvDed[47] = {
    0x68, 0x38, 0x5e, 0x80, 0x00, 0x6a, 0x00, 0x6a, 0x00, 0x68, 0xe8, 0xd2, 0x8a, 0x00, 0x68, 0x28,
    0x5e, 0x80, 0x00, 0xe8, 0xc8, 0xab, 0x06, 0x00, 0x68, 0x10, 0x5e, 0x80, 0x00, 0x6a, 0x00, 0x6a,
    0x64, 0x6a, 0x00, 0x6a, 0x55, 0x68, 0x04, 0x5e, 0x80, 0x00, 0xa3, 0x20, 0xa9, 0x9b, 0x05};

// Also for the operand line only: the renderer's two Direct3D pointers. The file makes the
// first at 0x66ec14 (cmp [0x5fc0c24], 0; ...; push 0x20; call Direct3DCreate9's thunk;
// mov [0x5fc0c24], eax) and hands the second's address to CreateDevice at 0x66e406
// (mov eax, [0x5fc0c24]; mov ecx, [eax]; push 0x5fc0c28). A process that draws holds both:
// 92 places in the file use the device with no test for null. A process that never
// starts a renderer has no code that fills either. Unlike a flag, nothing sets them to
// say something; they are there because something is drawn.
constexpr std::uintptr_t kD3dMake    = 0x0066EC14;
constexpr std::uintptr_t kD3dDevMake = 0x0066E406;
constexpr std::uintptr_t kD3dPtr     = 0x05FC0C24;      // IDirect3D9*
constexpr std::uintptr_t kD3dDevPtr  = 0x05FC0C28;      // IDirect3DDevice9*
const unsigned char kExpectD3dMake[26] = {
    0x83, 0x3d, 0x24, 0x0c, 0xfc, 0x05, 0x00, 0x56, 0x75, 0x10, 0x6a, 0x20, 0xe8,
    0x8b, 0xb8, 0x05, 0x00, 0xa3, 0x24, 0x0c, 0xfc, 0x05, 0x85, 0xc0, 0x74, 0x22};
const unsigned char kExpectD3dDevMake[12] = {0xa1, 0x24, 0x0c, 0xfc, 0x05, 0x8b, 0x08, 0x68, 0x28, 0x0c, 0xfc, 0x05};

// THE TEST FOR A DEDICATED SERVER (third pin). Read on three headless servers of
// by the coordinator's captures and in the file: a Plutonium dedicated server
// is, to the engine's own flags, a LISTEN server (com_svDedicated reads 0, the local
// client's block is in use with state 5, no dvar named `dedicated` exists). What makes it
// a dedicated server is that Plutonium cut two functions at their first byte, a `ret` in
// place of the opcode: the renderer's start 0x48eea0 (file: 68 58 69 fb 00) and the
// sound's start 0x5c6f90 (file: 68 58 6d 81 00). The file calls the renderer's start from
// its start-up function (0x556314) and from every fresh level's spawn (0x5752cd, before
// the level's init at 0x575470), and that start does not return without a device
// (0x66ebf0 loops on the DirectX error box): so a process of this game that reaches a
// level's init with the file's own bytes there holds a Direct3D object and device.
// A game client's bytes are the FILE's by the file's word: its renderer and its sound
// must start. No client was read for this and none will be.
constexpr std::uintptr_t kWindowA     = 0x05AA3170;     // CreateWindowExA's result, 0x5cf397
constexpr std::uintptr_t kWindowB     = 0x05AA305C;     // the second window, 0x5ce96b
constexpr std::uintptr_t kSoundDriver = 0x05A91608;     // AIL_open_digital_driver's result, 0x5c6dbd
constexpr std::uintptr_t kRenderStart = 0x0048EEA0;
constexpr std::uintptr_t kSoundStart  = 0x005C6F90;
const unsigned char kFileRenderStart[5] = {0x68, 0x58, 0x69, 0xfb, 0x00};
const unsigned char kCutRenderStart[5]  = {0xc3, 0x58, 0x69, 0xfb, 0x00};
const unsigned char kFileSoundStart[5]  = {0x68, 0x58, 0x6d, 0x81, 0x00};
const unsigned char kCutSoundStart[5]   = {0xc3, 0x58, 0x6d, 0x81, 0x00};

// A switch file counts only if it was last written no more than this many seconds BEFORE
// this process began: the queue places a job's files and starts its servers within
// seconds (2 s between servers), so a file left behind by a job that died is older than
// any process started later, and arms nothing.
constexpr long long kMaxSwitchAge = 120;

constexpr int kMinStep = 2;
constexpr int kMaxStep = 25;
constexpr int kLongestCommand = 200;    // the think's own cap; a longer command is not cut
constexpr int kMaxPieces = 110;
constexpr long kMaxRows = 3000000;

using think_fn = void(__cdecl*)(void*, void*);
using dvar_fn = const char*(__cdecl*)(const char*, const char*);

plutonium::sdk::iinterface* g_iface = nullptr;
HMODULE g_module = nullptr;
HANDLE g_out = INVALID_HANDLE_VALUE;
std::string g_buf;
bool g_patched = false;
bool g_rows = false;
bool g_guards_ok = false;       // the three places are as the file has them: the getter may be called
bool g_ready = false;           // every refusal of the first callback passed; the level load may rewrite
std::string g_switch;           // the switch file that made it ready, for the ARMED line
int g_port = 0;

int g_step = 0;                 // bots_step_ms as last read, already held to 0 or 2..25
int g_step_raw = 0;             // as the dvar gave it
int g_step_read_at = -1;        // the level time it was read at
int g_frames = 0;

int g_fast_move = 0;                    // bots_fast_move: 0 default (OFF), 1 ON
int g_fast_move_raw = 0;
int g_native_body = 0;                  // bots_native_body: 0 default (OFF), 1 ON (BotBodyApiV5)
int g_native_body_raw = 0;

// single-owner cross-DLL ABI (FastMoveApiV1).
// Single static array owned by bottickfix.dll; zero heap allocations; armed=0 & zeroed on shutdown.
fastmove::FastMoveSlot g_fm_slots[fastmove::kFastMoveMaxSlots] = {};
fastmove::FastMoveApiV1 g_fm_api = {
    fastmove::kFastMoveAbiVersion,
    static_cast<std::uint32_t>(sizeof(fastmove::FastMoveApiV1)),
    static_cast<std::uint32_t>(sizeof(fastmove::FastMoveSlot)),
    0u,
    g_fm_slots,
    fastmove::kFastMoveMaxSlots,
};

// / Step 3 / Native Offhands single-owner cross-DLL ABI (BotBodyApiV5, bot_body_abi.hpp).
// Runs alongside intact FastMoveApiV2; armed=0 & zeroed on level_load / shutdown.
botbody::BotBodySlot g_body_slots[botbody::kBotBodyMaxSlots] = {};
botbody::BotBodyApiV5 g_body_api = {
    botbody::kBotBodyAbiVersion,
    static_cast<std::uint32_t>(sizeof(botbody::BotBodyApiV5)),
    static_cast<std::uint32_t>(sizeof(botbody::BotBodySlot)),
    0u,
    g_body_slots,
    botbody::kBotBodyMaxSlots,
};

long g_bot_cmds = 0, g_other_cmds = 0, g_stepped = 0, g_pieces = 0;
long g_faults = 0, g_foreign = 0, g_rows_out = 0, g_other_rows = 0;
long g_capped = 0;

// ------------------------------------------------------------------ plumbing
void log_info(const std::string& m) {
    if (g_iface) g_iface->logging()->info("[bottickfix] " + m);
}

void out_flush() {
    if (g_out == INVALID_HANDLE_VALUE || g_buf.empty()) return;
    DWORD written = 0;
    WriteFile(g_out, g_buf.data(), static_cast<DWORD>(g_buf.size()), &written, nullptr);
    g_buf.clear();
}

void out_fmt(const char* fmt, ...) {
    if (g_out == INVALID_HANDLE_VALUE) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_buf += buf;
    g_buf += "\r\n";
    if (g_buf.size() >= 8192) out_flush();
}

// A line both in the console and, when the file is open, in the file.
void say(const std::string& m) {
    log_info(m);
    out_fmt("%s", m.c_str());
    out_flush();
}

std::string dll_dir() {
    char path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(g_module, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::string();
    std::string s(path, n);
    const auto cut = s.find_last_of("\\/");
    if (cut == std::string::npos) return std::string();
    return s.substr(0, cut + 1);
}

bool exists(const std::string& p) {
    return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// How many seconds before this process began the file was last written; negative: after.
bool written_before_start(const std::string& p, long long* seconds) {
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &d)) return false;
    FILETIME began = {}, ended = {}, kernel = {}, user = {};
    if (!GetProcessTimes(GetCurrentProcess(), &began, &ended, &kernel, &user)) return false;
    ULARGE_INTEGER f, s;
    f.LowPart = d.ftLastWriteTime.dwLowDateTime;
    f.HighPart = d.ftLastWriteTime.dwHighDateTime;
    s.LowPart = began.dwLowDateTime;
    s.HighPart = began.dwHighDateTime;
    *seconds = (static_cast<long long>(s.QuadPart) - static_cast<long long>(f.QuadPart)) / 10000000LL;
    return true;
}

bool read_bytes(std::uintptr_t a, void* out, std::size_t n) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string hex(const unsigned char* b, std::size_t n) {
    std::string s;
    char t[4];
    for (std::size_t i = 0; i < n; ++i) {
        std::snprintf(t, sizeof(t), i ? " %02x" : "%02x", b[i]);
        s += t;
    }
    return s;
}

// Digits only, at most six of them; anything else is -1.
int whole_number(const char* s) {
    if (!s || !*s) return -1;
    int v = 0, n = 0;
    for (; *s; ++s, ++n) {
        if (*s < '0' || *s > '9' || n >= 6) return -1;
        v = v * 10 + (*s - '0');
    }
    return v;
}

// ------------------------------------------------------------------- guards
// 0 as the file has it, 1 an entry jump of Plutonium's with the rest the file's, 2 neither.
int held_against(const char* name, std::uintptr_t va, const unsigned char* want, std::size_t n,
                 bool detour_allowed) {
    unsigned char got[48] = {};
    if (n > sizeof(got)) n = sizeof(got);
    const bool readable = read_bytes(va, got, n);
    const bool same = readable && std::memcmp(got, want, n) == 0;
    const bool detoured = readable && !same && detour_allowed && n > 5 && got[0] == 0xE9 &&
                          std::memcmp(got + 5, want + 5, n - 5) == 0;
    char buf[320];
    std::snprintf(buf, sizeof(buf), "guard %s 0x%08x %s [%s]", name, static_cast<unsigned>(va),
                  same ? "OK" : detoured ? "DETOURED" : readable ? "MISMATCH" : "UNREADABLE",
                  readable ? hex(got, n).c_str() : "");
    log_info(buf);
    return same ? 0 : detoured ? 1 : 2;
}

// ------------------------------------------------------------- the reading
struct who {
    bool readable;      // every read below came back
    bool bot;           // the engine's mark, and the slot leads back to this entity
    std::uint32_t client;
    int number;
    int state;
    int kind;
    int t0;             // the body's command time
    int t1;             // the command's time, held to the level's
    int level;
    float x, y;
};

// Everything the hook needs to know before it decides, read under one guard. A fault
// here is counted and the command goes to the engine once, as if this DLL were absent.
bool look(void* ent, void* cmd, who* w) {
    __try {
        const auto e = reinterpret_cast<std::uintptr_t>(ent);
        w->client = *reinterpret_cast<const std::uint32_t*>(e + kEntClient);
        if (!w->client) return false;
        const std::uintptr_t c = w->client;
        w->number = *reinterpret_cast<const int*>(c + kPsNumber);
        const int count = *reinterpret_cast<const int*>(kClientCount);
        w->level = *reinterpret_cast<const int*>(kLevelTime);
        w->t0 = *reinterpret_cast<const int*>(c + kPsTime);
        w->t1 = *reinterpret_cast<const int*>(cmd);
        if (w->t1 > w->level) w->t1 = w->level;
        w->x = *reinterpret_cast<const float*>(c + kPsOrigin);
        w->y = *reinterpret_cast<const float*>(c + kPsOrigin + 4);
        w->state = -1;
        w->kind = -1;
        w->bot = false;
        if (w->number >= 0 && w->number < count && count <= 64) {
            const std::uintptr_t cl = kClients + static_cast<std::uintptr_t>(w->number) * kClientSize;
            w->state = *reinterpret_cast<const int*>(cl + kClState);
            w->kind = *reinterpret_cast<const int*>(cl + kClKind);
            const auto linked = *reinterpret_cast<const std::uint32_t*>(cl + kClEntity);
            w->bot = w->state != 0 && w->kind == 0 && linked == e;
        }
        w->readable = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct after {
    float x, y, z, vz;
    int ground;
};

bool look_after(std::uint32_t client, after* a) {
    __try {
        const std::uintptr_t c = client;
        a->x = *reinterpret_cast<const float*>(c + kPsOrigin);
        a->y = *reinterpret_cast<const float*>(c + kPsOrigin + 4);
        a->z = *reinterpret_cast<const float*>(c + kPsOrigin + 8);
        a->vz = *reinterpret_cast<const float*>(c + kPsVelocity + 8);
        a->ground = *reinterpret_cast<const int*>(c + kPsGround);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The dvar, read once a server frame (the level's time moves once a frame).
void read_step(int level) {
    if (level == g_step_read_at) return;
    g_step_read_at = level;
    ++g_frames;
    const char* s = reinterpret_cast<dvar_fn>(kDvarGetString)("bots_step_ms", "0");
    const int raw = whole_number(s);
    const int held = (raw >= kMinStep && raw <= kMaxStep) ? raw : 0;
    if (raw != g_step_raw || held != g_step) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "step: bots_step_ms reads [%.24s], in force %d (0 or %d..%d) at level time %d",
                      s ? s : "<null>", held, kMinStep, kMaxStep, level);
        say(buf);
    }
    g_step_raw = raw;
    g_step = held;
    const char* fms = reinterpret_cast<dvar_fn>(kDvarGetString)("bots_fast_move", "0");
    const int fmraw = whole_number(fms);
    const int fmheld = (fmraw == 1) ? 1 : 0;
    if (fmheld != g_fast_move) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "fastmove: bots_fast_move reads [%.24s], in force %d at level time %d",
                      fms ? fms : "<null>", fmheld, level);
        say(buf);
    }
    g_fast_move_raw = fmraw;
    g_fast_move = fmheld;
    const char* nbs = reinterpret_cast<dvar_fn>(kDvarGetString)("bots_native_body", "0");
    const int nbraw = whole_number(nbs);
    const int nbheld = (nbraw == 1) ? 1 : 0;
    if (nbheld != g_native_body) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "body: bots_native_body reads [%.24s], in force %d at level time %d",
                      nbs ? nbs : "<null>", nbheld, level);
        say(buf);
    }
    g_native_body_raw = nbraw;
    g_native_body = nbheld;
    if ((g_frames % 100) == 0) {
        out_fmt("count t %d frames %d botcmds %ld othercmds %ld stepped %ld pieces %ld foreign %ld faults %ld rows %ld sw %d",
                level, g_frames, g_bot_cmds, g_other_cmds, g_stepped, g_pieces, g_foreign, g_faults,
                g_rows_out, g_step);
        out_flush();
    }
}

// One row a command (with bottickfix/log.<port>), after its last piece.
void write_row(const who& w, int d, int pieces) {
    if (!g_rows) return;
    if (!w.bot) {
        // a person's client sends a hundred commands a second and more: the first fifty
        // rows whole, then one in a thousand
        const long n = ++g_other_rows;
        if (n > 50 && (n % 1000) != 0) return;
    }
    if (g_rows_out >= kMaxRows) {
        if (InterlockedCompareExchange(&g_capped, 1, 0) == 0) {
            say("ROW CAP REACHED -- rows stop here. EVERYTHING AFTER THIS IS MISSING, NOT ABSENT.");
        }
        return;
    }
    after a = {};
    const bool seen = look_after(w.client, &a);
    const double dx = a.x - w.x, dy = a.y - w.y;
    char moved[24];
    std::snprintf(moved, sizeof(moved), "%.2f", seen ? std::sqrt(dx * dx + dy * dy) : -1.0);
    out_fmt("st t %d ent %d bot %d state %d kind %d d %d pieces %d sw %d z %.2f vz %.0f moved %s gnd %d",
            w.level, w.number, w.bot ? 1 : 0, w.state, w.kind, d, pieces, g_step,
            seen ? a.z : 0.0f, seen ? a.vz : 0.0f, moved, seen ? (a.ground == 0x7ff ? 0 : 1) : -1);
    ++g_rows_out;
}

#ifdef BOTTICKFIX_FASTPROBE
// Stage 1a uses the single C1 capture bot in slot 0 and the ordinary mode-0 think loop.
constexpr int kFastProbeSlot = 0;
constexpr int kFastProbeSpanMs = 40 * 50;
constexpr int kJumpCooldown = 500; // DB3 pm_check_jump, 0x4168d0
constexpr std::uint32_t kJumpButton = 0x400;
int g_fast_probe_start = -1;
int g_fast_probe_last_press = -kJumpCooldown;

bool probe_can_press(const who& w, int time) {
    const auto ps = reinterpret_cast<const unsigned char*>(w.client);
    const int type = *reinterpret_cast<const int*>(ps + 0x4);
    const auto flags = *reinterpret_cast<const std::uint32_t*>(ps + 0xc);
    const int ground = *reinterpret_cast<const int*>(ps + kPsGround);
    const int last_jump = *reinterpret_cast<const int*>(ps + 0x7c);
    const int stance = *reinterpret_cast<const int*>(ps + 0x164); // pm_move_state, 0x41d1e0
    return type == 0 && !(flags & (0x40000 | 0x400 | 4)) && ground != 0x7ff &&
           stance != 0xb && stance != 0x16 && stance != 0x28 &&
           time - last_jump >= kJumpCooldown && time - g_fast_probe_last_press >= kJumpCooldown;
}

void fast_probe_piece(const who& w, void* cmd, int piece, std::uint32_t frame_yaw) {
    auto bytes = static_cast<unsigned char*>(cmd);
    auto& buttons = *reinterpret_cast<std::uint32_t*>(bytes + 4);
    const int time = *reinterpret_cast<const int*>(bytes);
    buttons &= ~kJumpButton;
    if (piece == 6 && probe_can_press(w, time)) {
        buttons |= kJumpButton;
        g_fast_probe_last_press = time;
    }
    bytes[0x1d] = piece < 9 ? 64 : 0xc0; // signed right stick, +64 then -64
    *reinterpret_cast<std::uint32_t*>(bytes + 0xc) = frame_yaw + (piece < 12 ? 0u : 1024u);
}
#endif

#ifdef BOTTICKFIX_S21_PROBE
// .1 live ClientThink parity loader (v2): drives slot 0 through the unmodified.0
// fast_move_apply_piece() executor (FM_APPROACH_B -> FM_TAIL or FM_TAIL) over up to 3 binary windows
// read from bottickfix\s21.<port>.
constexpr int kS21Slot = 0;
constexpr std::uint32_t kS21MaxWins = 3u;

struct S21FileHdr {
    char magic[4];
    std::uint32_t version;
    std::uint32_t count;
};
struct S21WinHdr {
    std::int32_t start_ms;
    std::int32_t end_ms;
    std::uint32_t mode;
    std::uint32_t want_sprint;
    std::uint32_t tail_len;
    std::uint32_t tail_ground_limit;
    std::uint32_t preserve_air_stick;
    float target_x, target_y, target_z;
    float axis_x, axis_y, axis_yaw, target_speed;
    float want_pitch, want_yaw;
    float land_x, land_y, land_z, move_scale;
    std::uint32_t air_enabled, tg_enabled;
    float seed_pitch, seed_yaw;
};
static_assert(sizeof(S21FileHdr) == 12, "S21FileHdr size mismatch");
static_assert(sizeof(S21WinHdr) == 96, "S21WinHdr size mismatch");
static_assert(sizeof(fastmove::TailCmd) == 16, "TailCmd size mismatch");

struct S21Window {
    S21WinHdr h;
    fastmove::TailCmd cmds[fastmove::kFastMoveMaxTail];
};

S21Window g_s21_wins[kS21MaxWins] = {};
std::uint32_t g_s21_count = 0u;
int g_s21_active = -1;
std::uint32_t g_s21_gen = 0u;

void s21_update_slot(const who& w) {
    if (g_s21_count == 0u || w.number != kS21Slot || w.state != 5) return;
    int hit = -1;
    for (std::uint32_t i = 0u; i < g_s21_count; ++i) {
        if (w.level >= g_s21_wins[i].h.start_ms && w.level <= g_s21_wins[i].h.end_ms) {
            hit = static_cast<int>(i);
            break;
        }
    }
    if (hit == g_s21_active) return;
    fastmove::FastMoveSlot& slot = g_fm_slots[kS21Slot];
    if (g_s21_active >= 0) {
        out_fmt("s21: end win %d t %d link_moves %u ho %u r1 %u r9 %u",
                g_s21_active, w.level, slot.executor_link_moves, slot.handed_off_tail,
                slot.rule1_viol, slot.rule9_snap_viol);
        out_flush();
        slot.mode = fastmove::FM_OFF;
    }
    g_s21_active = hit;
    if (hit < 0) return;
    const S21Window& win = g_s21_wins[hit];
    const S21WinHdr& wh = win.h;
    std::memset(&slot, 0, sizeof(slot));
    ++g_s21_gen;
    slot.mode = wh.mode;
    slot.generation = g_s21_gen;
    slot.combat_aim_active = 0u;
    slot.spring_seed_seq = g_s21_gen;
    slot.seed_spring = fastmove::SpringState{wh.seed_pitch, wh.seed_yaw, 0.0f, 0.0f};
    slot.spring_params = fastmove::SpringParams{4.0f, 0.2f, 0.7f, 0.0f};
    slot.approach = fastmove::ApproachTarget{
        wh.target_x, wh.target_y, wh.target_z,
        wh.axis_x, wh.axis_y, wh.axis_yaw, wh.target_speed,
        wh.move_scale, wh.want_pitch, wh.want_yaw, 0u,
        wh.want_sprint != 0u, wh.mode == fastmove::FM_APPROACH_B,
        24.0f, 0.65f, 0.06f, 0.0f};
    slot.tail_ground = fastmove::TailGroundTarget{
        wh.target_x, wh.target_y, wh.axis_x, wh.axis_y, wh.axis_yaw, wh.target_speed,
        0.65f, wh.tg_enabled != 0u, false};
    slot.air = fastmove::AirTarget{
        wh.land_x, wh.land_y, wh.land_z, wh.axis_x, wh.axis_y, 10.0f, 0, wh.air_enabled != 0u};
    slot.move_scale = wh.move_scale;
    slot.tail_len = wh.tail_len;
    slot.tail_ground_limit = wh.tail_ground_limit;
    slot.preserve_air_stick = wh.preserve_air_stick;
    std::memcpy(slot.tail_cmds, win.cmds, wh.tail_len * sizeof(fastmove::TailCmd));
    out_fmt("s21: start win %d t %d mode %u spr %u tail %u pr %u air %u tg %u",
            hit, w.level, wh.mode, wh.want_sprint, wh.tail_len, wh.tail_ground_limit,
            wh.air_enabled, wh.tg_enabled);
    out_flush();
}
#endif

static_assert(sizeof(botbody::OffhandCmdAbi) == sizeof(botoffhand::OffhandCmd) &&
              alignof(botbody::OffhandCmdAbi) == alignof(botoffhand::OffhandCmd),
              "OffhandCmdAbi / OffhandCmd layout mismatch");
static_assert(sizeof(botbody::OffhandExecStateAbi) == sizeof(botoffhand::OffhandExecState) &&
              alignof(botbody::OffhandExecStateAbi) == alignof(botoffhand::OffhandExecState),
              "OffhandExecStateAbi / OffhandExecState layout mismatch");
static_assert(offsetof(botbody::OffhandCmdAbi, aim_pitch) == offsetof(botoffhand::OffhandCmd, aim_pitch) &&
              offsetof(botbody::OffhandCmdAbi, aim_yaw) == offsetof(botoffhand::OffhandCmd, aim_yaw) &&
              offsetof(botbody::OffhandExecStateAbi, suppress_state21) == offsetof(botoffhand::OffhandExecState, suppress_state21),
              "Offhand ABI field offset mismatch");

// Merged 3 ms per-piece SEH snapshot (Track 1A.8): replaces 4 separate SEH __try blocks
// (body, offhand, fast_move, event_seq) and eliminates duplicate reads of pm_flags, delta_angles,
// ground_entity, eflags, weapon_flags, weapon_state_r, and weapon_time_r.
// Strictly zero reads on the OFF path (never called when !body_on && !fm_on).
struct PiecePsSnap {
    bool has_body = false;
    bool has_offhand = false;
    bool has_fm = false;
    bool has_ev_seq = false;
    botbody::AimPieceIn body_in{};
    botoffhand::OffhandPlayerState offhand_ps{};
    fastmove::BodyState fm_st{};
    float fm_delta_p = 0.0f;
    float fm_delta_y = 0.0f;
    float fm_move_scale = 0.0f;
    std::uint32_t ev_seq0 = 0u;
};

bool read_piece_ps_snap(std::uint32_t client, bool need_body, bool need_offhand, bool need_fm, PiecePsSnap* out) {
    __try {
        const auto c = static_cast<std::uintptr_t>(client);
        const std::uint32_t pm_flags = *reinterpret_cast<const std::uint32_t*>(c + kPsFlags);
        const float delta_p = *reinterpret_cast<const float*>(c + kPsDeltaAngles);
        const float delta_y = *reinterpret_cast<const float*>(c + kPsDeltaAngles + 4);
        const std::int32_t ground_ent =
            (need_fm || (need_body && need_offhand)) ? *reinterpret_cast<const std::int32_t*>(c + kPsGround) : 0;

        bool remote_or_dead = false;
        if (need_body) {
            const int pm_type = *reinterpret_cast<const int*>(c + kPsPmType);
            const std::uint32_t other_flags = *reinterpret_cast<const std::uint32_t*>(c + kPsOtherFlags);
            const std::uint32_t eflags = *reinterpret_cast<const std::uint32_t*>(c + kPsEFlags);
            const std::uint32_t wflags = *reinterpret_cast<const std::uint32_t*>(c + kPsWeapFlags);
            const std::int32_t weap_time_r = *reinterpret_cast<const std::int32_t*>(c + kPsWeapTimeR);
            const std::int32_t weap_state_r = *reinterpret_cast<const std::int32_t*>(c + kPsWeapStateR);

            botbody::AimPieceIn& in = out->body_in;
            in.delta_pitch = delta_p;
            in.delta_yaw = delta_y;
            in.live_pitch = *reinterpret_cast<const float*>(c + kPsViewAngles);
            in.live_yaw = *reinterpret_cast<const float*>(c + kPsViewAngles + 4);
            in.full_ads = (*reinterpret_cast<const float*>(c + kPsAdsFrac) >= 1.0f);
            remote_or_dead = (pm_type >= 8) || ((other_flags & 0x4u) != 0u) || ((eflags & 0x3800u) != 0u);
            in.remote_or_dead = remote_or_dead;
            in.mantle_or_ladder = (pm_flags & 0xCu) != 0u;
            in.is_prone = (pm_flags & 0x1u) != 0u;
            const bool akimbo = (wflags & 0x100u) != 0u;
            const bool ready_r = (weap_time_r <= 0) && (weap_state_r == 0);
            const bool ready_l = (*reinterpret_cast<const std::int32_t*>(c + kPsWeapTimeL) <= 0) &&
                                 (*reinterpret_cast<const std::int32_t*>(c + kPsWeapStateL) == 0);
            in.weapon_ready = akimbo ? (ready_r || ready_l) : ready_r;
            in.hold_breath_active = (*reinterpret_cast<const std::uint32_t*>(c + kPsPerks1) & 0x100u) != 0u;
            out->has_body = true;

            out->ev_seq0 = *reinterpret_cast<const std::uint32_t*>(c + kPsEventSeq);
            out->has_ev_seq = true;

            if (need_offhand && !remote_or_dead) {
                botoffhand::OffhandPlayerState& oh = out->offhand_ps;
                oh.weapon_state = static_cast<std::uint32_t>(weap_state_r);
                oh.weapon_time_ms = weap_time_r;
                oh.weapon_delay_ms = *reinterpret_cast<const std::int32_t*>(c + kPsWeapDelayR);
                oh.grenade_time_left_ms = *reinterpret_cast<const std::int32_t*>(c + kPsGrenadeTimeLeft);
                oh.pm_flags = pm_flags;
                oh.ps_f8_flags = eflags;
                oh.ps_374_flags = wflags;
                oh.perks_4ec = *reinterpret_cast<const std::uint32_t*>(c + kPsPerks0);
                oh.throwback_time_ms = *reinterpret_cast<const std::int32_t*>(c + kPsThrowbackTime);
                oh.cursor_hint_ent = *reinterpret_cast<const std::uint32_t*>(c + kPsCursorHintEnt);
                oh.on_ground = (ground_ent != static_cast<std::int32_t>(botbody::kEntityNumNone));
                out->has_offhand = true;
            }
        }

        if (need_fm && !remote_or_dead) {
            fastmove::BodyState& st = out->fm_st;
            st.pm_flags = pm_flags;
            st.x = *reinterpret_cast<const float*>(c + kPsOrigin);
            st.y = *reinterpret_cast<const float*>(c + kPsOrigin + 4);
            st.z = *reinterpret_cast<const float*>(c + kPsOrigin + 8);
            st.vx = *reinterpret_cast<const float*>(c + kPsVelocity);
            st.vy = *reinterpret_cast<const float*>(c + kPsVelocity + 4);
            st.vz = *reinterpret_cast<const float*>(c + kPsVelocity + 8);
            st.ground_entity = ground_ent;
            out->fm_delta_p = delta_p;
            out->fm_delta_y = delta_y;
            out->fm_move_scale = *reinterpret_cast<const float*>(c + kPsMoveScale);
            st.prev_buttons = *reinterpret_cast<const std::uint32_t*>(c + kOldCmd + 4);
            st.view_pitch = 0.0f;
            st.view_yaw = 0.0f;
            out->has_fm = true;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint32_t body_drain_fire_events(std::uint32_t client, std::uint32_t seq0) {
    __try {
        const auto c = static_cast<std::uintptr_t>(client);
        const std::uint32_t seq1 = *reinterpret_cast<const std::uint32_t*>(c + kPsEventSeq);
        const std::uint32_t delta = (seq1 - seq0) & 0xFFFFFFu;
        if (delta == 0u) return 0u;
        const std::uint32_t n = (delta > 4u) ? 4u : delta;
        const std::uint32_t start = (seq1 - n) & 0xFFFFFFu;
        std::uint32_t fired = 0u;
        for (std::uint32_t k = 0u; k < n; ++k) {
            const std::uint32_t slot = (start + k) & 3u;
            const std::int32_t ev = *reinterpret_cast<const std::int32_t*>(c + kPsEvents + slot * 4u);
            if (ev >= 42 && ev <= 45) ++fired;
        }
        return fired;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++g_faults;
        return 0u;
    }
}

struct BodyPieceApplyResult {
    bool body_owns_view = false;
    bool remote_or_dead = false;
    bool can_hold_crouch = false;  // the read worked, and the bot is not dead, in a remote, mantling or on a ladder
    bool suppress_sprint = false;
    std::uint32_t buttons = 0u;
};

BodyPieceApplyResult body_apply_piece(const who& w, void* cmd, const PiecePsSnap& snap, std::uint32_t incoming_buttons,
                                      int dt_ms, int piece_idx, bool fm_tail_active) {
    BodyPieceApplyResult res{};
    res.buttons = incoming_buttons;
    if (w.number < 0 || w.number >= static_cast<int>(botbody::kBotBodyMaxSlots)) return res;
    botbody::BotBodySlot& slot = g_body_slots[w.number];
    if (!slot.enabled || !snap.has_body) return res;

    botbody::AimPieceIn in = snap.body_in;
    const int eff_dt_ms = (dt_ms > 0) ? dt_ms : 3;
    in.dt_s = static_cast<float>(eff_dt_ms) * 0.001f;
    in.piece_idx = static_cast<std::uint32_t>(piece_idx >= 0 ? piece_idx : 0);
    in.fm_tail_active = fm_tail_active;
    in.incoming_buttons = incoming_buttons;

    const bool slot_reset = (slot.applied_slot_gen != slot.slot_gen);
    if (!in.remote_or_dead && slot_reset) {
        botbody::reset_offhand_exec(slot.offhand_exec);
    }
    // Capture current view BEFORE step_body_piece so an active Tier-2 offhand slew
    // advances smoothly each 3 ms piece without gun aim pulling live_view backward.
    const bool pre_oh_valid = (slot.aim_state.last_cmd_valid != 0u) && !slot_reset;
    const float pre_oh_p = pre_oh_valid ? slot.aim_state.live_view.pitch : in.live_pitch;
    const float pre_oh_y = pre_oh_valid ? slot.aim_state.live_view.yaw : in.live_yaw;

    res.remote_or_dead = in.remote_or_dead;
    res.can_hold_crouch = !in.remote_or_dead && !in.mantle_or_ladder;
    const botbody::AimPieceOut out = botbody::step_body_piece(slot, in);

    auto* bytes = static_cast<unsigned char*>(cmd);
    if (out.write_angles) {
        *reinterpret_cast<std::int32_t*>(bytes + 0x08) = out.cmd_p;
        *reinterpret_cast<std::int32_t*>(bytes + 0x0C) = out.cmd_y;
        res.body_owns_view = true;
    }
    if (out.write_buttons) {
        *reinterpret_cast<std::uint32_t*>(bytes + 0x04) = out.out_buttons;
        res.buttons = out.out_buttons;
    }
    if (out.write_melee_ent) {
        *reinterpret_cast<std::uint16_t*>(bytes + 0x20) = out.out_melee_ent;
        *(bytes + 0x22) = out.out_melee_dist;
    }

    // Native Offhands (BotBodyApiV5): 3 ms edge/cook/release/State-21 executor.
    // Strictly gated on active!=0 || suppress_state21!=0 so idle GSC mines/C4/gear/bombs
    // pass 0x4000, 0x8000, and 0x8 straight through untouched! Direct in-place refs (0 memcpy).
    if (snap.has_offhand && !in.remote_or_dead &&
        (slot.offhand_cmd.active != 0u || slot.offhand_exec.suppress_state21 != 0u)) {
        const auto& oh_cmd = *reinterpret_cast<const botoffhand::OffhandCmd*>(&slot.offhand_cmd);
        auto& oh_exec = *reinterpret_cast<botoffhand::OffhandExecState*>(&slot.offhand_exec);

        std::uint32_t oh_buttons = res.buttons;
        bool oh_view_lock = false;
        float oh_pitch = oh_cmd.aim_pitch;
        float oh_yaw = oh_cmd.aim_yaw;
        botoffhand::step_offhand_3ms(oh_cmd, oh_exec, snap.offhand_ps, res.buttons,
                                     oh_buttons, oh_view_lock, oh_pitch, oh_yaw,
                                     true, pre_oh_p, pre_oh_y);

        // Tier-2 view lock (VIEW_HANDS_HARD_OVERRIDE): yields only to Tier 0 (remote_or_dead)
        // and Tier 1 (mantle/ladder/fm_tail); releases immediately at weaponState==19 && weaponDelay==0!
        // Smooth rate-limited slew during States 16-19 putaway/pull/cook/windup (no 3 ms 180-deg teleport).
        if (oh_view_lock && !in.mantle_or_ladder && !in.fm_tail_active) {
            float hp = 0.0f;
            float hy = 0.0f;
            botoffhand::slew_offhand_view_3ms(pre_oh_p, pre_oh_y, oh_pitch, oh_yaw,
                                              slot.aim_plan.spring_params.wmax, in.dt_s, hp, hy);
            const std::int32_t cp = fastmove::angle_to_cmd(hp, in.delta_pitch);
            const std::int32_t cy = fastmove::angle_to_cmd(hy, in.delta_yaw);
            *reinterpret_cast<std::int32_t*>(bytes + 0x08) = cp;
            *reinterpret_cast<std::int32_t*>(bytes + 0x0C) = cy;
            slot.aim_state.live_view.pitch = hp;
            slot.aim_state.live_view.yaw = hy;
            slot.aim_state.live_view.wp = 0.0f;
            slot.aim_state.live_view.wy = 0.0f;
            slot.aim_state.phase = botbody::AIM_PHASE_PURSUIT;
            slot.aim_state.initialized = 1u;
            slot.aim_state.last_cmd_p = cp;
            slot.aim_state.last_cmd_y = cy;
            slot.aim_state.last_cmd_valid = 1u;
            res.body_owns_view = true;
            // Suppress gun fire/ADS and sprint (0x2) during active offhand pin-pull/cook/windup
            // so sprint clears cleanly for 0x42dc10 and gun fire does not fight hands!
            oh_buttons &= ~(botbody::kCombatBtnAttack | botbody::kCombatBtnAds |
                            botbody::kCombatBtnDualLeft | 0x2u);
            res.suppress_sprint = true;
        }
        *reinterpret_cast<std::uint32_t*>(bytes + 0x04) = oh_buttons;
        res.buttons = oh_buttons;
    }
    return res;
}

// Crouch or bit-31 prone held at a standstill (bot_hold_crouch.hpp: arrival crouch + dropshot prone).
// Only called while the bot's FastMove slot is off: a slot that is on owns the stance. With no limit set, nothing is
// read or written. Otherwise it writes the piece's buttons every time so release takes effect immediately.
void body_hold_crouch(const who& w, void* cmd, const BodyPieceApplyResult& br) {
    const std::uint32_t until = g_body_slots[w.number].hold_crouch_until_ms;
    if (until == 0u) return;
    *reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(cmd) + 0x04) =
        holdcrouch::apply(br.buttons, until, w.level, br.can_hold_crouch);
}

void fast_move_apply_piece(const who& w, void* cmd, const PiecePsSnap& snap, std::uint32_t incoming_buttons, int dt_ms,
                           int piece_idx, int piece_time_ms, bool body_owns_view = false) {
    if (w.number < 0 || w.number >= static_cast<int>(fastmove::kFastMoveMaxSlots)) return;
    fastmove::FastMoveSlot& slot = g_fm_slots[w.number];
    const std::uint32_t true_phase = static_cast<std::uint32_t>((piece_idx >= 0 ? piece_idx : 0) % 17);
    slot.piece_phase = true_phase;
    if (slot.mode == fastmove::FM_OFF) {
        slot.spring_initialized = 0u;
        slot.handed_off_tail = 0u;
        slot.handoff_delay_pieces = 0u;
        slot.handoff_wait_origin = 0u;
        slot.approach_samples = 0u;
        return;
    }
    if (!snap.has_fm) return;

    auto* bytes = static_cast<unsigned char*>(cmd);
    const std::int32_t raw_p = *reinterpret_cast<const std::int32_t*>(bytes + 0x08);
    const std::int32_t raw_y = *reinterpret_cast<const std::int32_t*>(bytes + 0x0C);

    fastmove::BodyState st = snap.fm_st;
    const float delta_p = snap.fm_delta_p;
    const float delta_y = snap.fm_delta_y;
    float move_scale = snap.fm_move_scale;
    const float cur_pitch = fastmove::angle_clamp_180(static_cast<float>(raw_p & 0xFFFF) * (360.0f / 65536.0f) + delta_p);
    const float cur_yaw = fastmove::angle_clamp_180(static_cast<float>(raw_y & 0xFFFF) * (360.0f / 65536.0f) + delta_y);
    st.view_pitch = cur_pitch;
    st.view_yaw = cur_yaw;
    if (move_scale <= 0.05f || move_scale > 3.0f) {
        move_scale = (slot.move_scale > 0.05f) ? slot.move_scale : 1.0f;
    }

    if (slot.generation != slot.applied_generation) {
        slot.approach.integ = 0.0f;
        slot.handed_off_tail = 0u;
        slot.tail_idx = 0u;
        slot.left_ground = 0u;
        slot.air_ticks = 0u;
        slot.handoff_delay_pieces = 0u;
        slot.handoff_wait_origin = 0u;
        slot.approach_samples = 0u;
        std::memset(&slot.receipt, 0, sizeof(slot.receipt));
        slot.applied_generation = slot.generation;
    }

    const bool combat_owns_view = (slot.combat_aim_active != 0u) || body_owns_view;
    if (!combat_owns_view) {
        if (slot.spring_seed_seq != slot.applied_seed_seq) {
            slot.live_spring = slot.seed_spring;
            slot.spring_initialized = 1u;
            slot.applied_seed_seq = slot.spring_seed_seq;
        } else if (!slot.spring_initialized) {
            slot.live_spring = fastmove::SpringState{cur_pitch, cur_yaw, 0.0f, 0.0f};
            slot.spring_initialized = 1u;
        }
    }

    const int eff_dt_ms = (dt_ms > 0) ? dt_ms : 3;
    const float dt_s = static_cast<float>(eff_dt_ms) * 0.001f;
    const std::uint32_t safe_tail_len =
        (slot.tail_len <= fastmove::kFastMoveMaxTail) ? slot.tail_len : fastmove::kFastMoveMaxTail;
    slot.approach.form_b = (slot.mode == fastmove::FM_APPROACH_B);
    slot.approach.move_scale = move_scale;
    if (slot.mode == fastmove::FM_APPROACH_B && !slot.handed_off_tail) {
        if (slot.receipt.state >= fastmove::HANDOFF_REFUSE_SPEED) {
            return;  // latched entry refusal: wait cleanly for 50 ms GSC poll without firing tail
        }
        const float spd = std::sqrt(st.vx * st.vx + st.vy * st.vy);
        if (slot.approach_samples == 0u || spd < slot.receipt.vmin_approach) {
            slot.receipt.vmin_approach = spd;
        }
        if (spd <= 1.0f) {
            slot.receipt.still_ms += static_cast<std::uint32_t>(eff_dt_ms);
        }
        ++slot.approach_samples;

        const float across = (st.x - slot.approach.target_x) * (-slot.approach.axis_y) +
                             (st.y - slot.approach.target_y) * slot.approach.axis_x;
        const float vel_yaw = spd > 1.0f ? (std::atan2(st.vy, st.vx) * fastmove::kRad2Deg) : slot.approach.axis_yaw;
        const float herr = (slot.approach.target_speed > 1.0f)
                               ? fastmove::angle_clamp_180(vel_yaw - slot.approach.axis_yaw)
                               : 0.0f;
        auto stamp_receipt = [&](fastmove::HandoffState hs, std::uint32_t dly, bool unk) {
            slot.receipt.state = static_cast<std::uint32_t>(hs);
            slot.receipt.phase = true_phase;
            slot.receipt.delay_pieces = dly;
            slot.receipt.was_unknown = unk ? 1u : 0u;
            slot.receipt.t_ms = piece_time_ms;
            slot.receipt.ex = st.x;
            slot.receipt.ey = st.y;
            slot.receipt.ez = st.z;
            slot.receipt.ev = spd;
            slot.receipt.eyaw = vel_yaw;
            slot.receipt.herr = herr;
            slot.receipt.across = across;
        };
        auto start_tail = [&]() {
            slot.handed_off_tail = 1u;
            slot.tail_idx = 0u;
            slot.left_ground = 0u;
            slot.air_ticks = 0u;
        };
        const bool speed_allows_wait =
            (slot.approach.target_speed <= 1.0f) ||
            (slot.wait_speed_pct > 0.0f &&
             std::fabs(spd - slot.approach.target_speed) <= slot.approach.target_speed * (slot.wait_speed_pct * 0.01f));

        if (slot.handoff_delay_pieces > 0u) {
            --slot.handoff_delay_pieces;
            if (slot.handoff_delay_pieces == 0u) {
                fastmove::HandoffState ws = fastmove::eval_entry_window(
                    spd, herr, across, slot.approach.target_speed,
                    slot.speed_lo, slot.speed_hi, slot.heading_lo, slot.heading_hi, slot.max_across);
                if (ws == fastmove::HANDOFF_OK && slot.handoff_wait_origin == 2u && !speed_allows_wait) {
                    ws = fastmove::HANDOFF_REFUSE_SPEED;
                }
                const std::uint32_t waited = slot.receipt.delay_pieces;
                const bool unk = (slot.receipt.was_unknown != 0u);
                stamp_receipt(ws, waited, unk);
                if (ws != fastmove::HANDOFF_OK) return;
                start_tail();
            }
        } else if (safe_tail_len > 0u && fastmove::should_handoff_entry(st, slot.approach)) {
            if (slot.enforce_entry_window == 0u) {
                stamp_receipt(fastmove::HANDOFF_OK, 0u, false);
                start_tail();
            } else {
                const fastmove::HandoffState ws = fastmove::eval_entry_window(
                    spd, herr, across, slot.approach.target_speed,
                    slot.speed_lo, slot.speed_hi, slot.heading_lo, slot.heading_hi, slot.max_across);
                if (ws != fastmove::HANDOFF_OK) {
                    stamp_receipt(ws, 0u, false);
                    return;
                }
                const fastmove::PhaseDecision pd = fastmove::eval_c2_phase(
                    slot.phase_back_mask, slot.phase_fwd_and_known, true_phase,
                    slot.allow_unknown_phase != 0u, speed_allows_wait);
                if (!pd.admit) {
                    stamp_receipt(fastmove::HANDOFF_REFUSE_PHASE, 0u, pd.was_unknown);
                    return;
                }
                if (pd.delay_pieces == 0u) {
                    stamp_receipt(fastmove::HANDOFF_OK, 0u, pd.was_unknown);
                    start_tail();
                } else {
                    slot.handoff_delay_pieces = pd.delay_pieces;
                    slot.handoff_wait_origin = pd.is_forward ? 1u : 2u;
                    slot.receipt.delay_pieces = pd.delay_pieces;
                    slot.receipt.was_unknown = pd.was_unknown ? 1u : 0u;
                }
            }
        }
    }

    const std::uint32_t eff_mode =
        (slot.mode == fastmove::FM_APPROACH_B && slot.handed_off_tail) ? fastmove::FM_TAIL : slot.mode;

    // When combat owns view (combat_aim_active != 0), do NOT step or mutate slot.live_spring;
    // rotate movement sticks relative to exact live cmd view (cur_pitch, cur_yaw).
    fastmove::SpringState combat_pin{cur_pitch, cur_yaw, 0.0f, 0.0f};
    fastmove::SpringState& active_spr = combat_owns_view ? combat_pin : slot.live_spring;
    const float before_yaw = active_spr.yaw;
    const float before_wy = active_spr.wy;
    float want_yaw = before_yaw;
    fastmove::PieceCmd out = {};

    if (eff_mode == fastmove::FM_APPROACH_A || eff_mode == fastmove::FM_APPROACH_B) {
        fastmove::ApproachTarget tgt = slot.approach;
        tgt.hold_buttons &= ~fastmove::kBtnSprint;  // sanitize so Rule 1 sprint guard stays airtight
        if (combat_owns_view) {
            tgt.want_pitch = cur_pitch;
            tgt.want_yaw = cur_yaw;
        }
        want_yaw = tgt.want_yaw;
        out = fastmove::step_ground_approach(st, tgt, active_spr, dt_s, slot.spring_params);
        slot.approach.integ = tgt.integ;
        if (eff_mode == fastmove::FM_APPROACH_A) ++slot.executor_moves;
        else ++slot.executor_link_moves;
    } else if (eff_mode == fastmove::FM_TAIL) {
        if (safe_tail_len == 0u) return;
        const std::uint32_t idx = (slot.tail_idx < safe_tail_len) ? slot.tail_idx : (safe_tail_len - 1u);
        const fastmove::TailCmd& rc = slot.tail_cmds[idx];
        const bool on_ground = (st.ground_entity != fastmove::kEntityNone);
        if (!on_ground) {
            ++slot.air_ticks;
            slot.left_ground = 1u;
        } else {
            slot.air_ticks = 0u;
        }
        fastmove::TailGroundTarget tg = slot.tail_ground;
        tg.enabled = tg.enabled && (slot.tail_idx < slot.tail_ground_limit) && !slot.left_ground;
        fastmove::AirTarget air = slot.air;
        air.air_ticks = static_cast<int>(slot.air_ticks);
        std::int8_t in_fwd = rc.fwd, in_right = rc.right;
        const bool on_special = (st.pm_flags & fastmove::kPmfMantleOrLadder) != 0u;
        if (combat_owns_view && on_ground && !on_special && !tg.enabled) {
            fastmove::rotate_recorded_ground_stick(rc.fwd, rc.right, rc.yaw, cur_yaw, move_scale,
                                                   (st.pm_flags & fastmove::kPmfSprinting) != 0u, in_fwd, in_right);
        }
        const float rec_p = combat_owns_view ? cur_pitch : rc.pitch;
        const float rec_y = combat_owns_view ? cur_yaw : rc.yaw;
        want_yaw = rec_y;
        const bool preserve_air = (slot.preserve_air_stick != 0u) || ((rc.flags & 1u) != 0u);
        out = fastmove::step_tail_piece(st, in_fwd, in_right, rc.buttons, rec_p, rec_y, move_scale,
                                        tg, air, active_spr, dt_s, slot.spring_params, preserve_air);
        // S2 FastMoveApiV2: uncap tail_idx so tail_ground_limit > 511 (e.g. long_flat_walk) works losslessly;
        // idx at top of FM_TAIL stays clamped to safe_tail_len - 1.
        if (slot.tail_idx < 0xFFFFFFFEu) ++slot.tail_idx;
        ++slot.executor_link_moves;
    } else {
        return;
    }

    const bool is_sprinting = (st.pm_flags & fastmove::kPmfSprinting) != 0u;
    if (is_sprinting &&
        ((out.keep_sprint && out.fwd <= 105) ||
         ((out.buttons & fastmove::kBtnSprint) && !(st.prev_buttons & fastmove::kBtnSprint)))) {
        ++slot.rule1_viol;
    }
    if (!combat_owns_view &&
        !fastmove::spring_continuity_ok(before_yaw, before_wy, want_yaw, slot.live_spring.wy, dt_s, slot.spring_params)) {
        ++slot.rule9_snap_viol;
    }

    // Write movement stick + movement-only button bits (preserving attack/ads/reload/use/melee/frag/smoke).
    bytes[0x1C] = static_cast<unsigned char>(out.fwd);
    bytes[0x1D] = static_cast<unsigned char>(out.right);
    *reinterpret_cast<std::uint32_t*>(bytes + 0x04) = fastmove::merge_move_buttons(incoming_buttons, out.buttons);

    // View write: ONLY when combat_aim_active == 0 (when combat owns aim, leave cmd.angles untouched).
    if (!combat_owns_view) {
        *reinterpret_cast<std::int32_t*>(bytes + 0x08) = fastmove::angle_to_cmd(out.pitch, delta_p);
        *reinterpret_cast<std::int32_t*>(bytes + 0x0C) = fastmove::angle_to_cmd(out.yaw, delta_y);
    }
}

// ------------------------------------------------------------------ the hook
// Entered directly where the engine's own `call 0x4f90b0` stood, with its two arguments: the
// entity and the client's command. A plain cdecl function, as the one it stands in for.
extern "C" void __cdecl think_hook(void* ent, void* cmd) {
    const auto think = reinterpret_cast<think_fn>(kThink);
    who w = {};
    if (!look(ent, cmd, &w)) {
        ++g_faults;
        think(ent, cmd);
        return;
    }
    read_step(w.level);

    const bool ours = reinterpret_cast<std::uintptr_t>(cmd) == w.client + kCmd;
    if (!ours) ++g_foreign;
    const int d = w.t1 - w.t0;
    int pieces = 1;
    if (w.bot && ours && g_step >= kMinStep && d > g_step && d <= kLongestCommand) {
        int* const time = reinterpret_cast<int*>(cmd);
        const int whole = *time;                       // as it came, for the last piece
        // Snapshot incoming_buttons ONCE before the 17-piece loop:
        // combat bits (attack/ads/reload/use/melee/frag/smoke) survive all 17 pieces untouched,
        // and movement bits mutated on piece k never leak into piece k+1.
        const std::uint32_t incoming_buttons =
            *reinterpret_cast<const std::uint32_t*>(static_cast<const unsigned char*>(cmd) + 4);
        const bool fm_gate = (g_fast_move == 1 && g_step == 3 && d == 50 &&
                              w.number >= 0 && w.number < static_cast<int>(fastmove::kFastMoveMaxSlots));
        const bool body_gate = (g_native_body == 1 && g_step == 3 && d == 50 &&
                                w.number >= 0 && w.number < static_cast<int>(botbody::kBotBodyMaxSlots));
#ifdef BOTTICKFIX_S21_PROBE
        if (fm_gate) s21_update_slot(w);
#endif
        if (fm_gate && g_fm_slots[w.number].mode == fastmove::FM_OFF) {
            g_fm_slots[w.number].spring_initialized = 0u;
            g_fm_slots[w.number].handed_off_tail = 0u;
            g_fm_slots[w.number].handoff_delay_pieces = 0u;
            g_fm_slots[w.number].handoff_wait_origin = 0u;
            g_fm_slots[w.number].approach_samples = 0u;
        }
        const bool fm_on = fm_gate && (g_fm_slots[w.number].mode != fastmove::FM_OFF);
        const bool body_on = body_gate && (g_body_slots[w.number].enabled != 0u);
#ifdef BOTTICKFIX_FASTPROBE
        const bool probe = g_fast_probe_start >= 0 && w.level >= g_fast_probe_start &&
                           w.level < g_fast_probe_start + kFastProbeSpanMs &&
                           w.number == kFastProbeSlot && w.state == 5 && g_step == 3 && d == 50;
        const auto frame_yaw = *reinterpret_cast<const std::uint32_t*>(static_cast<const unsigned char*>(cmd) + 0xc);
#endif
        pieces = 0;
        int prev_t = w.t0;
        for (int next_t = w.t0 + g_step; ; next_t += g_step) {
            const bool is_last = !(next_t < w.t1 && pieces < kMaxPieces);
            const int piece_t = is_last ? whole : next_t;
            if (is_last) {
                *time = whole;
            } else {
                *time = next_t;
            }
            PiecePsSnap snap{};
            const bool need_oh = body_on &&
                (g_body_slots[w.number].offhand_cmd.active != 0u ||
                 g_body_slots[w.number].offhand_exec.suppress_state21 != 0u);
            bool snap_ok = false;
            if (body_on || fm_on) {
                snap_ok = read_piece_ps_snap(w.client, body_on, need_oh, fm_on, &snap);
                if (!snap_ok) ++g_faults;
            }
            std::uint32_t cur_buttons = incoming_buttons;
            bool body_owns_view = false;
            bool body_remote_yield = false;
            bool body_suppress_sprint = false;
            if (body_on && snap_ok) {
                const bool fm_tail = fm_on &&
                    (g_fm_slots[w.number].mode == fastmove::FM_TAIL ||
                     (g_fm_slots[w.number].mode == fastmove::FM_APPROACH_B && g_fm_slots[w.number].handed_off_tail != 0u));
                const BodyPieceApplyResult br = body_apply_piece(w, cmd, snap, incoming_buttons, piece_t - prev_t, pieces, fm_tail);
                cur_buttons = br.buttons;
                body_owns_view = br.body_owns_view;
                body_remote_yield = br.remote_or_dead;
                body_suppress_sprint = br.suppress_sprint;
                if (!fm_on) body_hold_crouch(w, cmd, br);
            }
            if (fm_on && snap_ok && !body_remote_yield) {
                fast_move_apply_piece(w, cmd, snap, cur_buttons, piece_t - prev_t, pieces, piece_t, body_owns_view);
                if (body_suppress_sprint) {
                    *reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(cmd) + 0x04) &= ~0x2u;
                }
            }
#ifdef BOTTICKFIX_FASTPROBE
            if (probe) fast_probe_piece(w, cmd, pieces + 1, frame_yaw);
#endif
            const bool ev_track = body_on && snap_ok && snap.has_ev_seq;
            think(ent, cmd);
            if (ev_track) {
                const std::uint32_t fired = body_drain_fire_events(w.client, snap.ev_seq0);
                if (fired > 0u) {
                    g_body_slots[w.number].recoil_state.pending_shots += fired;
                    g_body_slots[w.number].recoil_state.total_shots_fired += fired;
                }
            }
            ++pieces;
            if (is_last) break;
            // what 0x4f9750 does between two commands of a person: 0x4f9785..0x4f9796
            std::memcpy(reinterpret_cast<void*>(w.client + kOldCmd),
                        reinterpret_cast<const void*>(w.client + kCmd), kCmdBytes);
            prev_t = next_t;
        }
        ++g_stepped;
    } else {
        think(ent, cmd);
    }
    if (w.bot) ++g_bot_cmds; else ++g_other_cmds;
    g_pieces += pieces;
    write_row(w, d, pieces);
}

// ----------------------------------------------------------------- patching
bool patch(bool put_hook) {
    unsigned char bytes[5] = {0xE8};
    if (put_hook) {
        const std::int64_t rel64 = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(&think_hook)) -
                                   static_cast<std::int64_t>(kCallSite + 5);
        if (rel64 < INT32_MIN || rel64 > INT32_MAX) {
            say("REFUSED: the hook is out of the call's reach -- nothing patched");
            return false;
        }
        const std::int32_t rel = static_cast<std::int32_t>(rel64);
        std::memcpy(bytes + 1, &rel, 4);
    } else {
        std::memcpy(bytes, kExpectCall, 5);
    }
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(kCallSite), 5, PAGE_EXECUTE_READWRITE, &old)) {
        say("REFUSED: VirtualProtect failed at the call site -- nothing patched");
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(kCallSite), bytes, 5);
    VirtualProtect(reinterpret_cast<void*>(kCallSite), 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(kCallSite), 5);
    return true;
}

// What this process reads for the two things that might say "dedicated server": operands
// for a real load to settle, and nothing here is decided from them. Only after the guards.
std::string operands() {
    const auto dvar = reinterpret_cast<dvar_fn>(kDvarGetString);
    // asked twice with two defaults: both handed back means the name is not registered
    const char* a = dvar("dedicated", "?a");
    const char* b = dvar("dedicated", "?b");
    char buf[400];
    std::snprintf(buf, sizeof(buf), "dedicated by name [%.24s] [%.24s] (asked with the defaults ?a and ?b)",
                  a ? a : "<null>", b ? b : "<null>");
    const std::string s = buf;
    static int reg = -1;
    if (reg < 0) reg = held_against("svded", kSvDedReg, kExpectSvDed, sizeof(kExpectSvDed), false);
    if (reg != 0) return s + " | com_svDedicated: its registration is not as the file has it -- not read";
    std::uint32_t p = 0, name_at = 0;
    int value = 0;
    if (!read_bytes(kSvDedPtr, &p, 4)) return s + " | com_svDedicated: its pointer cannot be read";
    if (!p) return s + " | com_svDedicated: its pointer is 0";
    if (!read_bytes(p, &name_at, 4) || !read_bytes(p + 0xC, &value, 4)) {
        return s + " | com_svDedicated: what its pointer leads to cannot be read";
    }
    char name[25] = {};
    for (int i = 0; i < 24; ++i) {
        char c = 0;
        if (!name_at || !read_bytes(name_at + i, &c, 1) || !c) break;
        name[i] = (c >= 32 && c < 127) ? c : '?';
    }
    std::snprintf(buf, sizeof(buf), " | com_svDedicated by its pointer 0x%08x: name [%s] value %d",
                  static_cast<unsigned>(p), name, value);
    return s + buf;
}

// The third operand: does this process hold a renderer. Plain data of the image, read
// whatever the two places that fill it look like; those are printed beside it.
std::string renderer() {
    static int make = -1, dev_make = -1;
    if (make < 0) make = held_against("d3d", kD3dMake, kExpectD3dMake, sizeof(kExpectD3dMake), false);
    if (dev_make < 0) dev_make = held_against("d3ddev", kD3dDevMake, kExpectD3dDevMake, sizeof(kExpectD3dDevMake), false);
    std::uint32_t d3d = 0, dev = 0;
    if (!read_bytes(kD3dPtr, &d3d, 4) || !read_bytes(kD3dDevPtr, &dev, 4)) {
        return " | renderer: its two pointers cannot be read";
    }
    char buf[200];
    std::snprintf(buf, sizeof(buf), " | renderer: IDirect3D9 0x%08x device 0x%08x (the places that fill them: %s, %s)",
                  static_cast<unsigned>(d3d), static_cast<unsigned>(dev),
                  make == 0 ? "as the file" : "NOT as the file", dev_make == 0 ? "as the file" : "NOT as the file");
    return buf;
}

// What was said of the switch files before this DLL's own file was open; written into it
// when it opens, so a job of several servers reads each server's ages in that server's log.
std::string g_switch_notes[4];
int g_switch_note_count = 0;

void switch_note(const std::string& m) {
    log_info(m);
    if (g_switch_note_count < 4) g_switch_notes[g_switch_note_count++] = m;
}

// A switch file that is there AND was written for this process: see kMaxSwitchAge.
bool switch_on(const std::string& p) {
    if (!exists(p)) return false;
    long long age = 0;
    if (!written_before_start(p, &age)) {
        switch_note("STALE: [" + p + "] cannot be timed against this process -- it counts as absent");
        return false;
    }
    char buf[120];
    std::snprintf(buf, sizeof(buf), "] was written %lld s before this process began (a job's: at most %lld)",
                  age, kMaxSwitchAge);
    if (age > kMaxSwitchAge) {
        switch_note("STALE: [" + p + buf + " -- it counts as absent");
        return false;
    }
    switch_note("switch [" + p + buf);
    return true;
}

#ifdef BOTTICKFIX_FASTPROBE
// The lab supplies the level time of the first of the 40 captured frames.
int read_fast_probe_start(const std::string& path) {
    if (!switch_on(path)) return -1;
    const HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return -1;
    char value[10] = {};
    DWORD size = 0;
    const BOOL ok = ReadFile(file, value, sizeof(value) - 1, &size, nullptr);
    CloseHandle(file);
    if (!ok || size > sizeof(value) - 2 || std::memchr(value, '\0', size)) return -1;
    while (size && (value[size - 1] == '\r' || value[size - 1] == '\n')) --size;
    value[size] = '\0';
    return whole_number(value);
}
#endif

#ifdef BOTTICKFIX_S21_PROBE
bool read_exact(HANDLE f, void* dst, DWORD n) {
    DWORD got = 0;
    return ReadFile(f, dst, n, &got, nullptr) && got == n;
}

bool load_s21_windows(const std::string& path) {
    g_s21_count = 0u;
    g_s21_active = -1;
    g_s21_gen = 0u;
    if (!switch_on(path)) return false;
    const HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    S21FileHdr fh = {};
    bool ok = read_exact(file, &fh, sizeof(fh)) &&
              std::memcmp(fh.magic, "S21W", 4) == 0 && fh.version == 2u &&
              fh.count >= 1u && fh.count <= kS21MaxWins;
    for (std::uint32_t i = 0u; ok && i < fh.count; ++i) {
        ok = read_exact(file, &g_s21_wins[i].h, sizeof(S21WinHdr)) &&
             (g_s21_wins[i].h.mode == fastmove::FM_APPROACH_B || g_s21_wins[i].h.mode == fastmove::FM_TAIL) &&
             g_s21_wins[i].h.tail_len >= 1u &&
             g_s21_wins[i].h.tail_len <= fastmove::kFastMoveMaxTail &&
             read_exact(file, g_s21_wins[i].cmds,
                        static_cast<DWORD>(g_s21_wins[i].h.tail_len * sizeof(fastmove::TailCmd)));
    }
    unsigned char extra = 0;
    DWORD extra_got = 0;
    if (ok && ReadFile(file, &extra, 1, &extra_got, nullptr) && extra_got != 0) ok = false;
    CloseHandle(file);
    if (!ok) {
        std::memset(g_s21_wins, 0, sizeof(g_s21_wins));
        return false;
    }
    g_s21_count = fh.count;
    return true;
}
#endif

// ---------------------------------------------- the test for a dedicated server
// 0: Plutonium's cut as this DLL knows it; 1: the file's own bytes; 2: neither, or unreadable.
int start_of(std::uintptr_t va, const unsigned char* cut, const unsigned char* file, std::string* shown) {
    unsigned char got[5] = {};
    if (!read_bytes(va, got, sizeof(got))) {
        *shown = "unreadable";
        return 2;
    }
    *shown = hex(got, sizeof(got));
    if (std::memcmp(got, cut, sizeof(got)) == 0) return 0;
    if (std::memcmp(got, file, sizeof(got)) == 0) return 1;
    return 2;
}

struct gate {
    bool pass;
    std::string line;       // every operand, printed before any verdict
    std::string failed;     // every leg that failed, not only the first
};

// Two signs of different makers, both needed, and each refusal names itself:
//   (E) the engine's: this process draws nothing. No Direct3D object, no device; and it
//       holds no window and no sound driver (those two only ever refuse: a machine with no
//       sound device gives a client with no driver, so their absence proves nothing).
//   (C) Plutonium's: its cut of the renderer's start and of the sound's start is in this
//       process's code. Exactly two shapes are known at each place; anything else refuses
//       and shows its bytes, since a later Plutonium may cut another way.
// (P), that Plutonium made its level-load callback at all, is where this is called from.
gate dedicated_test() {
    gate g = {false, "", ""};
    std::uint32_t d3d = 0, dev = 0, wa = 0, wb = 0, snd = 0;
    const bool readable = read_bytes(kD3dPtr, &d3d, 4) && read_bytes(kD3dDevPtr, &dev, 4) &&
                          read_bytes(kWindowA, &wa, 4) && read_bytes(kWindowB, &wb, 4) &&
                          read_bytes(kSoundDriver, &snd, 4);
    std::string rb, sb;
    const int render = start_of(kRenderStart, kCutRenderStart, kFileRenderStart, &rb);
    const int sound = start_of(kSoundStart, kCutSoundStart, kFileSoundStart, &sb);
    static const char* const kShape[3] = {"Plutonium's cut", "THE FILE'S OWN", "NOT RECOGNISED"};
    char buf[420];
    std::snprintf(buf, sizeof(buf), "gate: Direct3D object 0x%08x device 0x%08x | windows 0x%08x 0x%08x | sound driver "
                  "0x%08x | renderer's start 0x0048eea0 [%s] %s | sound's start 0x005c6f90 [%s] %s",
                  static_cast<unsigned>(d3d), static_cast<unsigned>(dev), static_cast<unsigned>(wa),
                  static_cast<unsigned>(wb), static_cast<unsigned>(snd), rb.c_str(), kShape[render], sb.c_str(),
                  kShape[sound]);
    g.line = buf;
    auto fail = [&g](const char* what) { g.failed += (g.failed.empty() ? "" : "; ") + std::string(what); };
    if (!readable) fail("a place of the test cannot be read");
    if (d3d != 0) fail("a Direct3D object is held");
    if (dev != 0) fail("a Direct3D device is held");
    if (wa != 0 || wb != 0) fail("a window is held");
    if (snd != 0) fail("a sound driver is held");
    if (render == 1) fail("the renderer's start is the file's own: this process starts a renderer");
    if (render == 2) fail("the renderer's start is neither the file's nor the cut this DLL knows");
    if (sound == 1) fail("the sound's start is the file's own: this process starts sound");
    if (sound == 2) fail("the sound's start is neither the file's nor the cut this DLL knows");
    g.pass = g.failed.empty();
    return g;
}

// Plutonium's first call back. It reads and refuses; it rewrites nothing.
void PLUTONIUM_CALLBACK start() {
    static bool once = false;
    if (once) return;
    once = true;

    const auto module = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
    if (module != kPreferredBase) {
        log_info("NOT READY: the image is not at its own base -- nothing read, nothing patched");
        return;
    }
    // The three places, held against the file BEFORE any of them is called or written.
    const int at_call = held_against("call", kCallSite, kExpectCall, sizeof(kExpectCall), false);
    const int at_think = held_against("think", kThink, kExpectThink, sizeof(kExpectThink), false);
    const int at_dvar = held_against("dvar", kDvarGetString, kExpectDvar, sizeof(kExpectDvar), true);
    if (at_call != 0 || at_think != 0 || at_dvar == 2) {
        log_info("NOT READY: a place this DLL uses is not as the file has it -- nothing read, nothing patched");
        return;
    }

    g_guards_ok = true;

    const auto dvar = reinterpret_cast<dvar_fn>(kDvarGetString);
    const char* port = dvar("net_port", "0");
    g_port = whole_number(port);
    char buf[240];
    std::snprintf(buf, sizeof(buf), "process: net_port reads [%.16s]", port ? port : "<null>");
    log_info(buf);
    const std::string ops = "operands at on_after_dvar_init: " + operands() + renderer();
    log_info(ops);
    if (g_port <= 0) {
        log_info("NOT ARMED: no net_port -- nothing patched");
        return;
    }

    const std::string dir = dll_dir();
    if (dir.empty()) {
        log_info("NOT ARMED: this DLL's own folder is not known -- nothing patched");
        return;
    }
    const std::string sw = dir + "bottickfix\\on." + std::to_string(g_port);
    const std::string ded_marker = dir + "bottickfix.dedicated";
    const std::string rows = dir + "bottickfix\\log." + std::to_string(g_port);
    const bool port_armed = switch_on(sw);
    const bool ded_armed = !port_armed && exists(ded_marker);
    const bool armed = port_armed || ded_armed;
    g_rows = switch_on(rows);
#ifdef BOTTICKFIX_FASTPROBE
    if (armed) g_fast_probe_start = read_fast_probe_start(dir + "bottickfix\\fastprobe." + std::to_string(g_port));
#endif
#ifdef BOTTICKFIX_S21_PROBE
    if (armed) load_s21_windows(dir + "bottickfix\\s21." + std::to_string(g_port));
#endif
    if (!armed && !g_rows) {
        log_info("NOT ARMED: no switch file [" + sw + "] -- nothing patched, no file written");
        return;
    }

    // Silent by default in release dedicated mode (bottickfix.dedicated without lab log opt-in).
    char env_log[8] = {};
    const bool env_log_on = (GetEnvironmentVariableA("BOTTICKFIX_LOG", env_log, sizeof(env_log)) == 1u &&
                             env_log[0] == '1');
    const bool want_log = port_armed || g_rows || exists(dir + "bottickfix.log") || env_log_on;
    if (want_log) {
        char name[MAX_PATH];
        std::snprintf(name, sizeof(name), "%sbottickfix_%u.log", dir.c_str(),
                      static_cast<unsigned>(GetCurrentProcessId()));
        g_out = CreateFileA(name, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (g_out == INVALID_HANDLE_VALUE) {
            log_info(std::string("NOT ARMED: cannot open [") + name + "] -- nothing patched");
            return;
        }
        // The port leads the file: a job of several servers ties a file to its server by it.
        out_fmt("# bottickfix pid %u port %d sdk %u call 0x%08x think 0x%08x dvar %s rows %d",
                static_cast<unsigned>(GetCurrentProcessId()), g_port, PLUTONIUM_SDK_VERSION,
                static_cast<unsigned>(kCallSite), static_cast<unsigned>(kThink),
                at_dvar == 1 ? "detoured" : "as-the-file", g_rows ? 1 : 0);
        out_fmt("%s", ops.c_str());
        for (int i = 0; i < g_switch_note_count; ++i) out_fmt("%s", g_switch_notes[i].c_str());
#ifdef BOTTICKFIX_S21_PROBE
        out_fmt("s21: loaded %u windows", g_s21_count);
#endif
        out_flush();
    }

    if (!armed) {
        say("state unarmed: the rows switch is there and the hook's is not [" + sw + "] -- nothing patched");
        g_rows = false;
        return;
    }
    if (exists(dir + "weapontime_probe.on")) {
        say("REFUSED: weapontime_probe.on is beside this DLL; its measurement writes a row a movement "
            "step and would write seventeen times its rows -- nothing patched");
        g_rows = false;
        return;
    }
    g_switch = port_armed ? sw : ded_marker;
    g_ready = true;
    say("READY -- switch file [" + g_switch + "]; nothing is rewritten here: the call at 0x004f97c9 is rewritten "
        "at the level load (on_game_init), the callback a game client was seen not to get, and only if this "
        "DLL's own test says dedicated server");
}

// Plutonium's level-load call back: on a server before the scripts compile, at every level
// load; in a game client it was seen not to come. The one place the game is rewritten, and
// only when the test for a dedicated server passes. At every later load the test is made
// again, and an armed DLL whose test no longer holds puts the call's own bytes back.
void PLUTONIUM_CALLBACK level_load(int a, int b) {
    if (!g_guards_ok) return;
    static int loads = 0;
    ++loads;
#ifdef BOTTICKFIX_FASTPROBE
    g_fast_probe_last_press = -kJumpCooldown;
#endif
#ifdef BOTTICKFIX_S21_PROBE
    g_s21_active = -1;
    g_s21_gen = 0u;
#endif
    if (loads <= 3) {
        char head[96];
        std::snprintf(head, sizeof(head), "operands at on_game_init %d (%d %d): ", loads, a, b);
        say(head + operands() + renderer());
    }
    // The test's operands are printed at the first three loads whatever this server's switches
    // say, so a load with no hook switch shows what the test reads here and rewrites nothing.
    const gate g = dedicated_test();
    // In plain words, once, for whoever reads a REFUSED later: what is being asked and of whom.
    if (loads == 1) {
        say("the test for a dedicated server, all of it needed before anything is rewritten: (P) Plutonium's "
            "callback: it made this level-load callback, which it was seen not to make in a game client; (E) what "
            "this process holds: no Direct3D object, no device, no window, no sound driver, since a process that "
            "draws is a game; (C) Plutonium's cut in this process's code: a ret at the renderer's start and at "
            "the sound's start, which a game client by the game file cannot have");
    }
    if (loads <= 3 || (g_patched && !g.pass)) say(g.line);
    if (!g_ready) return;
    if (g_patched) {
        std::memset(g_fm_slots, 0, sizeof(g_fm_slots));
        std::memset(g_body_slots, 0, sizeof(g_body_slots));
        if (g.pass) return;
        if (patch(false)) g_patched = false;
        g_fm_api.armed = 0u;
        g_body_api.armed = 0u;
        g_ready = false;
        say("DISARMED: this DLL's test for a dedicated server no longer holds (" + g.failed + ") -- " +
            (g_patched ? "THE CALL COULD NOT BE PUT BACK" : "the call's own bytes are back"));
        return;
    }
    if (loads > 3) say(g.line);
    if (!g.pass) {
        g_ready = false;
        say("REFUSED: not a dedicated server by this DLL's own test (" + g.failed + ") -- nothing rewritten");
        return;
    }
    if (!patch(true)) {
        g_ready = false;
        return;
    }
    g_patched = true;
    std::memset(g_fm_slots, 0, sizeof(g_fm_slots));
    std::memset(g_body_slots, 0, sizeof(g_body_slots));
    g_fm_api.armed = 1u;
    g_body_api.armed = 1u;
    say("ARMED -- switch file [" + g_switch + "]; the test for a dedicated server passed; the call at 0x004f97c9 "
        "lands in this DLL; bots_step_ms decides, and at 0 every command passes through");
}

class bottickfix final : public plutonium::sdk::plugin {
public:
    const char* plugin_name() override { return "bottickfix"; }

    bool is_game_supported(plutonium::sdk::game game) override {
        return game == plutonium::sdk::game::iw5;
    }

    void on_startup(plutonium::sdk::iinterface* iface, plutonium::sdk::game) override {
        g_iface = iface;
        // Nothing but this. No file, no command line, no read of the game.
        iface->callbacks()->on_after_dvar_init(start);
        iface->callbacks()->on_game_init(level_load);
        log_info("loaded; it reads nothing until Plutonium's first callback and rewrites nothing until its "
                 "level-load callback, which a game client was seen not to get");
    }

    void on_shutdown() override {
        g_fm_api.armed = 0u;
        g_body_api.armed = 0u;
        std::memset(g_fm_slots, 0, sizeof(g_fm_slots));
        std::memset(g_body_slots, 0, sizeof(g_body_slots));
        if (g_patched) {
            if (patch(false)) say("shutdown: the call's own bytes are back");
            g_patched = false;
        }
        out_fmt("shutdown frames %d botcmds %ld othercmds %ld stepped %ld pieces %ld foreign %ld faults %ld rows %ld",
                g_frames, g_bot_cmds, g_other_cmds, g_stepped, g_pieces, g_foreign, g_faults, g_rows_out);
        out_flush();
        if (g_out != INVALID_HANDLE_VALUE) {
            CloseHandle(g_out);
            g_out = INVALID_HANDLE_VALUE;
        }
        g_iface = nullptr;
    }
};

bottickfix g_plugin;

}  // namespace

PLUTONIUM_API plutonium::sdk::plugin* PLUTONIUM_CALLBACK on_initialize() {
    return &g_plugin;
}

extern "C" __declspec(dllexport) fastmove::FastMoveApiV1* __cdecl bottickfix_get_fastmove_api(std::uint32_t abi_ver) {
    if (abi_ver != fastmove::kFastMoveAbiVersion) return nullptr;
    return &g_fm_api;
}

extern "C" __declspec(dllexport) botbody::BotBodyApiV5* __cdecl bottickfix_get_body_api(std::uint32_t abi_ver) {
    if (abi_ver != botbody::kBotBodyAbiVersion) return nullptr;
    return &g_body_api;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
    }
    return TRUE;
}
