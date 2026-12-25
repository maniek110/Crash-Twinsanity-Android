// The controllers: the machine's gamepad (SDL3) and keyboard, presented to the game as a DualShock 2 on port 0 the way the PS2's
// libpad does (analog mode, two actuators, pressure sensitive mode), reporting what the PS2's report has: the button word
// (pressed 0), the sticks (0x80 the middle, up 0) and the buttons' pressures (0-255). See native/NATIVE.md for the mapping
#include "native.h"
#include "fixes.h"
#include "platform/pads.h"
#include "ui/bindings.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#if defined(__ANDROID__)
#include <cmath>
#include <vector>
#endif

namespace
{
using namespace Platform::Pads;

// The report's button word, pressed 1 before it's inverted (the PS2's bits: high byte left, down, right, up, start, R3, L3,
// select; low byte square, cross, circle, triangle, R1, L1, R2, L2)
enum Button : u32
{
    ButtonL2 = 0x1,
    ButtonR2 = 0x2,
    ButtonL1 = 0x4,
    ButtonR1 = 0x8,
    ButtonTriangle = 0x10,
    ButtonCircle = 0x20,
    ButtonCross = 0x40,
    ButtonSquare = 0x80,
    ButtonSelect = 0x100,
    ButtonL3 = 0x200,
    ButtonR3 = 0x400,
    ButtonStart = 0x800,
    ButtonUp = 0x1000,
    ButtonRight = 0x2000,
    ButtonDown = 0x4000,
    ButtonLeft = 0x8000,
};

// A DualShock 2 in pressure sensitive mode: type 7 (analog), 9 halfwords of data after the header
constexpr u8 ModeAnalog = 0x73;
constexpr u8 ModePressure = 0x79;
constexpr s32 PressureReportBytes = 20;
constexpr s32 AnalogReportBytes = 8;
constexpr u8 StickMiddle = 0x80;
constexpr u8 Pressed = 0xFF;

bool g_Initialised = false;
bool g_Open = false;
bool g_PressureMode = false;
SDL_Gamepad* g_Gamepad = nullptr;

// What each button's pressure byte is (the PS2's ReportByte order)
struct PressureOf
{
    Button button;
    ReportByte byte;
};
constexpr PressureOf Pressures[] = {
    {ButtonRight, PressureRight}, {ButtonLeft, PressureLeft},     {ButtonUp, PressureUp},       {ButtonDown, PressureDown},
    {ButtonTriangle, PressureTriangle}, {ButtonCircle, PressureCircle}, {ButtonCross, PressureCross},
    {ButtonSquare, PressureSquare}, {ButtonL1, PressureL1},       {ButtonR1, PressureR1},       {ButtonL2, PressureL2},
    {ButtonR2, PressureR2},
};

void StartSdl()
{
    if (!g_Initialised)
    {
        g_Initialised = true;
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS))
        {
            Native::Log("pads: SDL's gamepads didn't start: %s", SDL_GetError());
        }
    }
}

// The first gamepad plugged in, kept until it's unplugged
void FindGamepad()
{
    if (g_Gamepad != nullptr && SDL_GamepadConnected(g_Gamepad))
    {
        return;
    }

    if (g_Gamepad != nullptr)
    {
        SDL_CloseGamepad(g_Gamepad);
        g_Gamepad = nullptr;
    }

    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids != nullptr && count > 0)
    {
        g_Gamepad = SDL_OpenGamepad(ids[0]);
        if (g_Gamepad != nullptr)
        {
            Native::Log("pads: %s", SDL_GetGamepadName(g_Gamepad));
        }
    }

    SDL_free(ids);
}
}

s32 Platform::Pads::Initialise()
{
    StartSdl();
    return 1;
}

s32 Platform::Pads::Open(s32 port, s32 slot, void*)
{
    StartSdl();
    if (port != 0 || slot != 0)
    {
        return 0;
    }

    g_Open = true;
    return 1;
}

s32 Platform::Pads::Close(s32 port, s32 slot)
{
    if (port == 0 && slot == 0)
    {
        g_Open = false;
        g_PressureMode = false;
    }

    return 1;
}

Platform::Pads::State Platform::Pads::GetState(s32 port, s32 slot)
{
    return port == 0 && slot == 0 && g_Open ? StateStable : StateDisconnected;
}

Platform::Pads::RequestState Platform::Pads::GetRequestState(s32, s32)
{
    return RequestComplete;
}

// A DualShock 2's modes: digital (4) and analog (7), in analog mode
s32 Platform::Pads::InfoMode(s32 port, s32 slot, ModeInfo info, s32 index)
{
    if (GetState(port, slot) != StateStable)
    {
        return 0;
    }

    switch (info)
    {
    case InfoCurrentId:
    case InfoCurrentExtendedId:
        return ModeIdAnalog;
    case InfoCurrentIndex:
        return 1;
    case InfoModeTable:
        return index == ModeTableLength ? 2 : index == 0 ? ModeIdDigital : index == 1 ? ModeIdAnalog : 0;
    }

    return 0;
}

s32 Platform::Pads::SetMainMode(s32, s32, MainMode, ModeLock)
{
    return 1;
}

// Two actuators, as a DualShock 2 has: the small motor (on or off) and the large one (0-255)
s32 Platform::Pads::InfoActuator(s32 port, s32 slot, s32 actuator, s32)
{
    if (GetState(port, slot) != StateStable)
    {
        return 0;
    }

    return actuator == CountActuators ? 2 : 1;
}

s32 Platform::Pads::SetActuatorAlign(s32, s32, const u8*)
{
    return 1;
}

s32 Platform::Pads::SetActuatorDirect(s32 port, s32 slot, const u8 values[6])
{
    if (port != 0 || slot != 0)
    {
        return 0;
    }

    if (g_Gamepad != nullptr)
    {
        // The small motor on or off, the large one by its strength; the game sets them again every frame it wants them
        u16 small = values[0] != 0 ? 0xFFFF : 0;
        u16 large = static_cast<u16>(values[1] * 0x101);
        SDL_RumbleGamepad(g_Gamepad, large, small, 100);
    }

    return 1;
}

s32 Platform::Pads::InfoPressureMode(s32 port, s32 slot)
{
    return GetState(port, slot) == StateStable ? 1 : 0;
}

s32 Platform::Pads::EnterPressureMode(s32 port, s32 slot)
{
    if (GetState(port, slot) != StateStable)
    {
        return 0;
    }

    g_PressureMode = true;
    return 1;
}

namespace
{
// Keys pressed since the last read: a press shorter than a frame (the native frames can be slow) still counts for one
bool g_Latched[SDL_SCANCODE_COUNT];
bool g_Watching = false;
bool g_QuitAsked = false;

bool WatchPadEvents(void*, SDL_Event* event)
{
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.scancode > SDL_SCANCODE_UNKNOWN &&
        event->key.scancode < SDL_SCANCODE_COUNT)
    {
        g_Latched[event->key.scancode] = true;
    }
    else if (event->type == SDL_EVENT_QUIT || event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    {
        // The window's close button, the Dock's or the menu's quit, Cmd+Q
        g_QuitAsked = true;
    }

    return true;
}
}

#if defined(__ANDROID__)
namespace
{
// Android's touch controls (native/ANDROID.md): fingers on the screen act as a DualShock 2's left stick, right stick (the camera),
// the four face buttons, the shoulders, the triggers and start. A control's place is given in the window's heights (x across is
// the window's aspect: its width over its height), so the same layout fits every screen. A controller or an emulator's input
// goes on top of it; $TWIN_TOUCH=0 turns the touch controls off
struct TouchPoint
{
    f32 x = 0.0f;
    f32 y = 0.0f;
};

enum class TouchRole : u8
{
    None,
    LeftStick,
    RightStick,
};

struct TouchFinger
{
    SDL_FingerID id = 0;
    TouchRole role = TouchRole::None;
    TouchPoint origin;
    u32 button = 0;
};

// The fingers on the screen the last read knew, by their ids
std::vector<TouchFinger> g_TouchFingers;

struct TouchButtonZone
{
    f32 x;
    f32 y;
    f32 radius;
    u32 button;
};

// The buttons' zones, in height units from the window's top left corner: the shoulders and triggers along the top, start in the
// top middle, the face buttons in a diamond above the right stick (so the layout fits a 4:3 tablet and a wide phone alike)
constexpr u32 TouchButtonCount = 9;
constexpr f32 TouchButtonRadius = 0.058f;

TouchButtonZone TouchButtonAt(f32 aspect, u32 index)
{
    switch (index)
    {
    case 0: return {0.34f, 0.18f, 0.060f, ButtonL1};
    case 1: return {0.58f, 0.18f, 0.060f, ButtonL2};
    case 2: return {aspect - 0.34f, 0.18f, 0.060f, ButtonR1};
    case 3: return {aspect - 0.58f, 0.18f, 0.060f, ButtonR2};
    case 4: return {aspect * 0.5f, 0.08f, 0.048f, ButtonStart};
    case 5: return {aspect - 0.95f, 0.61f, TouchButtonRadius, ButtonCross};
    case 6: return {aspect - 1.07f, 0.50f, TouchButtonRadius, ButtonSquare};
    case 7: return {aspect - 0.83f, 0.50f, TouchButtonRadius, ButtonCircle};
    default: return {aspect - 0.95f, 0.39f, TouchButtonRadius, ButtonTriangle};
    }
}

struct TouchStickZone
{
    f32 x;
    f32 y;
    f32 radius;
};

// The sticks' centres: the left at the bottom left, the right at the bottom right (their pickup areas are 1.4 radii out)
TouchStickZone TouchStickAt(f32 aspect, TouchRole role)
{
    return role == TouchRole::LeftStick ? TouchStickZone{0.50f, 0.72f, 0.15f} : TouchStickZone{aspect - 0.50f, 0.76f, 0.15f};
}

f32 TouchDistanceSquared(TouchPoint a, TouchPoint b)
{
    f32 dx = a.x - b.x;
    f32 dy = a.y - b.y;
    return dx * dx + dy * dy;
}

// A stick's axis value (0-255, 128 centred) from its deflection (-1 to 1, up and left negative), with a small dead zone
u8 TouchAxis(f32 deflection)
{
    constexpr f32 DeadZone = 0.16f;
    f32 magnitude = std::fabs(deflection);
    if (magnitude <= DeadZone)
    {
        return StickMiddle;
    }

    f32 scaled = (magnitude - DeadZone) / (1.0f - DeadZone);
    scaled = scaled > 1.0f ? 1.0f : scaled;
    f32 value = 128.0f + (deflection < 0.0f ? -scaled : scaled) * 127.0f;
    return static_cast<u8>(value < 0.0f ? 0.0f : value > 255.0f ? 255.0f : value + 0.5f);
}

bool TouchHeld(TouchRole role)
{
    for (const TouchFinger& finger : g_TouchFingers)
    {
        if (finger.role == role)
        {
            return true;
        }
    }

    return false;
}

// The touch screen's state this read: the buttons pressed (the report's bits) added to the bound ones, and the sticks' axes
// (0-255) where a touch is on them (-1 where none is: the gamepad's or the keys' stays)
void ReadTouch(f32 aspect, u32* buttons, s32* leftX, s32* leftY, s32* rightX, s32* rightY)
{
    struct ActiveFinger
    {
        SDL_FingerID id;
        TouchPoint point;
    };
    std::vector<ActiveFinger> active;
    int devices = 0;
    SDL_TouchID* touchDevices = SDL_GetTouchDevices(&devices);
    for (int device = 0; device < devices; device++)
    {
        int count = 0;
        SDL_Finger** fingers = SDL_GetTouchFingers(touchDevices[device], &count);
        for (int i = 0; i < count; i++)
        {
            // (the fingers SDL lists are the ones on the screen now)
            active.push_back({fingers[i]->id, {fingers[i]->x * aspect, fingers[i]->y}});
        }

        SDL_free(fingers);
    }

    SDL_free(touchDevices);
    // A finger that lifted lets go of its button or stick
    g_TouchFingers.erase(std::remove_if(g_TouchFingers.begin(), g_TouchFingers.end(),
                                        [&active](const TouchFinger& finger) {
                                            return std::none_of(active.begin(), active.end(),
                                                                [&finger](const ActiveFinger& now) { return now.id == finger.id; });
                                        }),
                         g_TouchFingers.end());
    // The sticks' values from the fingers that landed on them; a new finger is put on its control by where it landed (a stick
    // first, a button in its circle next; elsewhere nothing)
    *leftX = *leftY = *rightX = *rightY = -1;
    for (const ActiveFinger& now : active)
    {
        TouchFinger* finger = nullptr;
        for (TouchFinger& known : g_TouchFingers)
        {
            if (known.id == now.id)
            {
                finger = &known;
                break;
            }
        }

        if (finger == nullptr)
        {
            TouchFinger added;
            added.id = now.id;
            // A button's circle first, then a stick the finger landed near (the buttons' circles win where the pickup areas meet)
            for (u32 index = 0; index < TouchButtonCount; index++)
            {
                TouchButtonZone zone = TouchButtonAt(aspect, index);
                if (TouchDistanceSquared(now.point, {zone.x, zone.y}) <= zone.radius * zone.radius)
                {
                    added.button = zone.button;
                    break;
                }
            }

            if (added.button == 0)
            {
                for (const TouchRole role : {TouchRole::LeftStick, TouchRole::RightStick})
                {
                    TouchStickZone zone = TouchStickAt(aspect, role);
                    f32 reach = zone.radius * 1.4f;
                    if (TouchDistanceSquared(now.point, {zone.x, zone.y}) <= reach * reach && !TouchHeld(role))
                    {
                        added.role = role;
                        added.origin = now.point;
                        break;
                    }
                }
            }

            g_TouchFingers.push_back(added);
            finger = &g_TouchFingers.back();
        }

        *buttons |= finger->button;
        if (finger->role == TouchRole::None)
        {
            continue;
        }

        TouchStickZone zone = TouchStickAt(aspect, finger->role);
        f32 dx = (now.point.x - finger->origin.x) / zone.radius;
        f32 dy = (now.point.y - finger->origin.y) / zone.radius;
        dx = dx < -1.0f ? -1.0f : dx > 1.0f ? 1.0f : dx;
        dy = dy < -1.0f ? -1.0f : dy > 1.0f ? 1.0f : dy;
        if (finger->role == TouchRole::LeftStick)
        {
            *leftX = TouchAxis(dx);
            *leftY = TouchAxis(dy);
        }
        else
        {
            *rightX = TouchAxis(dx);
            *rightY = TouchAxis(dy);
        }
    }
}

// The window's shape (its width over its height), from the focused window or the first one: false before there's one
bool TouchAspect(f32* aspect)
{
    SDL_Window* window = SDL_GetKeyboardFocus();
    if (window == nullptr)
    {
        int count = 0;
        SDL_Window** windows = SDL_GetWindows(&count);
        if (windows != nullptr && count > 0)
        {
            window = windows[0];
        }

        SDL_free(windows);
    }

    int width = 0;
    int height = 0;
    if (window == nullptr || !SDL_GetWindowSize(window, &width, &height) || width <= 0 || height <= 0)
    {
        return false;
    }

    *aspect = static_cast<f32>(width) / static_cast<f32>(height);
    return true;
}
}
#endif

s32 Platform::Pads::Read(s32 port, s32 slot, u8* data)
{
    if (!g_Watching)
    {
        g_Watching = true;
        SDL_AddEventWatch(WatchPadEvents, nullptr);
    }

    if (port != 0 || slot != 0 || !g_Open)
    {
        return 0;
    }

    SDL_PumpEvents();
    if (g_QuitAsked)
    {
        // Quitting: the saves and settings are written as they're made, so nothing is left to keep
        // Straight out: SDL's shutdown under the sound thread still feeding its stream crashed on the way out
        Native::EndSession("quit: the window closed");
        std::_Exit(0);
    }

    Native::SnapshotFrame();
    Native::QuickStartFrame();
    NativeFixes::Frame();
    NativeFixes::GiveBackFrame();
    // The level sweep's frame here too: GameController::Update (its other caller) doesn't run while some cutscenes play, the pads'
    // reads do (their skip polls them)
    NativeUi::SweepFrame(true);
    FindGamepad();
    // The keyboard's keys and the gamepad's buttons by the controls' bindings (src/platform/native/ui/bindings.cpp: the defaults
    // are NATIVE.md's), the sticks the gamepad's (the keys bound to the left stick's directions over it)
    NativeUi::BoundPad bound;
    static bool keys[SDL_SCANCODE_COUNT];
    const bool* state = SDL_GetKeyboardState(nullptr);
    for (int key = 0; key < SDL_SCANCODE_COUNT; key++)
    {
        keys[key] = state[key] || g_Latched[key];
        g_Latched[key] = false;
    }

    NativeUi::ReadBindings(keys, g_Gamepad, &bound);
    u32 buttons = bound.buttons;
    u8 pressure[PressureReportBytes] = {};
    pressure[PressureL2] = bound.l2Pressure;
    pressure[PressureR2] = bound.r2Pressure;
    u8 rightX = bound.rightX, rightY = bound.rightY, leftX = bound.leftX, leftY = bound.leftY;

#if defined(__ANDROID__)
    // The touch screen's fingers on top of the bound keys and controller ($TWIN_TOUCH=0 turns them off; pads.cpp's ReadTouch)
    if (const char* touch = std::getenv("TWIN_TOUCH"); touch == nullptr || touch[0] != '0')
    {
        f32 aspect = 0.0f;
        if (TouchAspect(&aspect))
        {
            s32 touchLeftX = -1;
            s32 touchLeftY = -1;
            s32 touchRightX = -1;
            s32 touchRightY = -1;
            u32 touchButtons = 0;
            ReadTouch(aspect, &touchButtons, &touchLeftX, &touchLeftY, &touchRightX, &touchRightY);
            buttons |= touchButtons;
            if (touchLeftX >= 0)
            {
                leftX = static_cast<u8>(touchLeftX);
                leftY = static_cast<u8>(touchLeftY);
            }

            if (touchRightX >= 0)
            {
                rightX = static_cast<u8>(touchRightX);
                rightY = static_cast<u8>(touchRightY);
            }
        }
    }
#endif

    // The digital buttons' pressures: fully pressed (the triggers have their own when a gamepad gives them)
    for (const PressureOf& of : Pressures)
    {
        if ((buttons & of.button) != 0 && pressure[of.byte] == 0)
        {
            pressure[of.byte] = Pressed;
        }
    }

    std::memset(data, 0, PressureReportBytes);
    data[0] = 0;
    data[ReportMode] = g_PressureMode ? ModePressure : ModeAnalog;
    data[ReportButtonsHigh] = static_cast<u8>(~buttons >> 8);
    data[ReportButtonsLow] = static_cast<u8>(~buttons);
    data[StickRightX] = rightX;
    data[StickRightY] = rightY;
    data[StickLeftX] = leftX;
    data[StickLeftY] = leftY;
    if (g_PressureMode)
    {
        for (u32 byte = PressureRight; byte <= PressureR2; byte++)
        {
            data[byte] = pressure[byte];
        }
    }

    return g_PressureMode ? PressureReportBytes : AnalogReportBytes;
}
