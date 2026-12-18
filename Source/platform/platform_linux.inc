#include "C:/catherine/recomp/Source/platform/screenshot.h"
#include "C:/catherine/recomp/Source/platform/performance_control.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <condition_variable>
#include <cmath>
#include <vector>
#include <SDL2/SDL.h>
#include <SDL2/SDL_vulkan.h>
#if defined(__ANDROID__)
#include <SDL2/SDL_syswm.h>
#include <android/native_window.h>
#include <jni.h>
#include <dlfcn.h>
#endif
#include <cairo/cairo.h>
#include <vulkan/vulkan.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <sys/resource.h>
#include <unistd.h>

#include <nx/game.h>
#include "platform.h"
#include "gui.h"
#include "window_linux.h"
#include "window_icon_linux.h"
#include "guest_host.h"
#include "keyboard_mouse_policy.h"
#include "player_input_policy.h"
#include "menu_navigation_policy.h"
#include "catherine_settings_win.h"
#include "catherine_resolution_live.h"
#include "catherine_window_size.h"
#include "catherine_refresh.h"
#include "window_area_title.h"
#include "render_status.h"
#ifdef CATHERINE_CPU_DISPATCH
#include "C:/catherine/recomp/Source/native-renderer/cpu_dispatch.h"
#endif
#include "config_pc_host.h"
#include "graphics_menu_settings.h"
#include "controller_tutorial_audio.h"
#include "pc_live_language_assets.h"
#include "controller_prompt_policy.h"
extern "C" int catherine_dev_overlay_visible();
extern "C" void catherine_freeze_saves();
extern "C" int catherine_menu_cursor_visible(void);


namespace {
#if defined(__ANDROID__)
std::atomic<unsigned> audio_underruns{0},audio_refills{0};
#endif
using namespace nx::plat;
SDL_Window* window;
const char* surface_extension;
std::atomic<uint64_t> drawable_size{0};
std::atomic<bool> minimized{false};
#if defined(__ANDROID__)
std::atomic<bool> android_backgrounded{false};  // set from SDL's Java thread as the app pauses (event watch)
std::atomic<bool> android_menu{false};          // the in-game menu (CatherineActivity) is open: hold the game
// On-screen touch controls (CatherineActivity/TouchControls.java): whether they are up, and the pad they hold.
std::atomic<bool> touch_controls_shown{false};
std::atomic<uint64_t> touch_buttons{0};
std::atomic<uint64_t> touch_sticks{0};  // lx, ly, rx, ry as int16 each
// The game reads input (its settings are loaded): before this, Java must not touch the settings (their first use
// loads them, queries the display through SDL and can write the settings file).
std::atomic<bool> input_started{false};
float android_refresh=120;
// The refresh request belongs to one ANativeWindow, so a new window after a resume asks again.
void request_android_refresh(ANativeWindow* native) {
    using SetFrameRate=int32_t(*)(ANativeWindow*,float,int8_t);
    static auto set_rate=reinterpret_cast<SetFrameRate>(dlsym(RTLD_DEFAULT,"ANativeWindow_setFrameRate"));   // API 30+
    const int r=set_rate?set_rate(native,android_refresh,0):-1;
    std::fprintf(stderr,"Requested %.0f Hz display refresh (%d)\n",android_refresh,r);
}
#endif
std::atomic<uint64_t> presented_frames{0};
struct WindowMode {
    bool fullscreen;
    int height;
    bool exclusive=false;
    bool operator==(const WindowMode&) const=default;
};
struct WindowPreview {
    WindowMode original,requested;
    catherine::HostSettings original_graphics;
    uint64_t deadline,generation=0;
    int state=1;
};
std::mutex window_lock;
WindowMode active_mode{};
std::optional<WindowMode> draft_mode, queued_mode;
std::optional<WindowPreview> preview;
constexpr int window_heights[]{0,720,1080,1440,2160};

struct OutputRefresh {
    SDL_Rect bounds;
    int hz;
};
std::vector<OutputRefresh> wayland_refresh_rates;

void probe_wayland_refresh_rates() {
    if (std::getenv("SDL_VIDEODRIVER") || !std::getenv("WAYLAND_DISPLAY") ||
        !std::getenv("DISPLAY")) return;
    const bool initialized=SDL_VideoInit("wayland")==0;
    // SDL2 compatibility layers can retain the explicit driver as an override hint.
    SDL_ResetHint(SDL_HINT_VIDEODRIVER);
    if (!initialized) return;
    for (int i=0;i<SDL_GetNumVideoDisplays();++i) {
        SDL_Rect bounds{};
        SDL_DisplayMode mode{};
        if (SDL_GetDisplayBounds(i,&bounds)==0 && SDL_GetCurrentDisplayMode(i,&mode)==0 &&
            mode.refresh_rate>0)
            wayland_refresh_rates.push_back({bounds,mode.refresh_rate});
    }
    SDL_VideoQuit();
}

catherine::HostDisplay display_mode(int index) {
    SDL_DisplayMode mode{};
    if (SDL_GetCurrentDisplayMode(index,&mode)!=0) return {};
    int hz=mode.refresh_rate>0?mode.refresh_rate:60;
    SDL_Rect bounds{};
    if (SDL_GetDisplayBounds(index,&bounds)==0) {
        // XWayland can report a synthetic 60 Hz even on high-refresh outputs.
        // Only substitute metadata when the output geometry matches uniquely.
        const OutputRefresh* matched=nullptr;
        for (const auto& output:wayland_refresh_rates) {
            if (!SDL_RectEquals(&bounds,&output.bounds)) continue;
            if (matched) {matched=nullptr;break;}
            matched=&output;
        }
        if (matched) hz=matched->hz;
    }
    return {mode.w,mode.h,hz};
}

catherine::WindowClientSize window_client_size(int display,int requested_height=0) {
    SDL_Rect bounds{};
    if (SDL_GetDisplayBounds(display,&bounds)!=0) return {1280,720};
    const unsigned aspect_mode=catherine::host_settings().aspect_ratio;
    const auto client=catherine::window_client_size(bounds.w,bounds.h,aspect_mode?0:requested_height,aspect_mode);
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(display,&usable)!=0 || usable.w<=0 || usable.h<=0)
        return client;
    // Fit both dimensions as on Windows, preserving the requested picture shape.
    const auto width_limited_height=uint64_t(usable.w)*client.height/client.width;
    const unsigned maximum_height=std::min(uint64_t(usable.h),width_limited_height);
    if (maximum_height && client.height>maximum_height)
        return catherine::window_client_size(bounds.w,bounds.h,maximum_height,aspect_mode);
    return client;
}

void center_window(int display) {
    SDL_Rect bounds{};
    if (SDL_GetDisplayBounds(display,&bounds)!=0) return;
    int width,height,top=0,left=0,bottom=0,right=0;
    SDL_GetWindowSize(window,&width,&height);
    SDL_GetWindowBordersSize(window,&top,&left,&bottom,&right);
    SDL_SetWindowPosition(window,bounds.x+(bounds.w-width-left-right)/2,
                                bounds.y+(bounds.h-height-top-bottom)/2);
}


void update_window_title(uint64_t now) {
    static uint64_t last=now, last_frames=presented_frames.load(std::memory_order_relaxed);
    if (now-last<1000) return;
    const uint64_t frames=presented_frames.load(std::memory_order_relaxed);
    const double fps=double(frames-last_frames)*1000/double(now-last);
    catherine::render_status::fps.store(unsigned(fps+.5),std::memory_order_relaxed);
    last=now;
    last_frames=frames;

    const auto reader=[](uint64_t address,void* out,size_t size) {
        return address>=0x10000 && address<=0x7fffffffffffull-size &&
               catherine_host_read(reinterpret_cast<const void*>(address),out,size);
    };
    const auto wide_area=catherine::window_area::label(catherine::window_area::current(reader));
    const std::string area(wide_area.begin(),wide_area.end());
    const int limit=catherine_requested_refresh_rate();
    const std::string cap=limit?std::to_string(limit):"Unlimited";
    static const char* cpu_mode=[] {
#ifdef CATHERINE_CPU_DISPATCH
        catherine_cpu_kernels();
        return catherine_cpu_selected==2?"[AVX2]":"[AVX]";
#else
        return "[AVX2]";
#endif
    }();
    const char* version=catherine::app_version::label();
    const auto wide_voice=catherine::window_area::voice_label(reader,catherine_regional_text_language());
    const std::string voice(wide_voice.begin(),wide_voice.end());
    char title[320];
    std::snprintf(title,sizeof title,"%s%s%s  -  %.1f FPS  -  Cap %s  -  %s %s%s",nx::game::kInfo.title,
                  area.empty()?"":"  -  ",area.c_str(),fps,cap.c_str(),cpu_mode,version,voice.c_str());
    if(const auto* message=catherine::profile::status();*message)
        SDL_strlcat(title,(std::string(" - ")+message).c_str(),sizeof title);
    SDL_SetWindowTitle(window,title);
#if defined(__ANDROID__)
    const unsigned underruns=audio_underruns.exchange(0,std::memory_order_relaxed);
    const unsigned refills=audio_refills.exchange(0,std::memory_order_relaxed);
    if (fps < limit - 3 || !limit || underruns || refills) std::fprintf(stderr,"perf: %.1f FPS (%s) audio underruns %u refills %u\n",fps,area.c_str(),underruns,refills);
    static unsigned memory_report=0;
    ++memory_report;
    if (memory_report<=60 || memory_report%10==1) {  // every second for the first minute, then every ~10 s: what the
                                                      // game uses and what the phone has left (low-memory kills)
        long pages=0,resident=0,available=-1,total=-1,swap=-1;
        if (FILE* f=std::fopen("/proc/self/statm","r")) {if(std::fscanf(f,"%ld %ld",&pages,&resident)!=2)resident=0;std::fclose(f);}
        if (FILE* f=std::fopen("/proc/meminfo","r")) {
            char line[128];
            while (std::fgets(line,sizeof line,f)) {
                std::sscanf(line,"MemTotal: %ld",&total);
                std::sscanf(line,"MemAvailable: %ld",&available);
                std::sscanf(line,"SwapFree: %ld",&swap);
            }
            std::fclose(f);
        }
        std::fprintf(stderr,"Memory: game %ld MB, phone has %ld MB available of %ld MB (swap free %ld MB)\n",
                     resident*(sysconf(_SC_PAGESIZE)/1024)/1024,available/1024,total/1024,swap/1024);
    }
#endif
}

uint64_t request_window_resolution(catherine::HostDisplay display,WindowMode mode) {
    const unsigned target=catherine::display_render_height(display,mode.fullscreen,mode.height);
    int width=0,height=0;
    SDL_Vulkan_GetDrawableSize(window,&width,&height);
    if (width<=0 || height<=0) return 0;
#if defined(__ANDROID__)
    {   // Auto aspect from the panel itself, held sideways: the window can still report the startup size or the
        // portrait surface. catherine_resolution_window_width keeps it between 16:9 and 21:9 (wider panels get bars).
        SDL_DisplayMode panel{};
        if (!SDL_GetDesktopDisplayMode(SDL_GetWindowDisplayIndex(window),&panel) && panel.w>0 && panel.h>0)
            width=panel.w,height=panel.h;
        if (width<height) std::swap(width,height);
        static int logged_w=0,logged_h=0;
        if (width!=logged_w || height!=logged_h)
            std::fprintf(stderr,"Display aspect: panel %dx%d (%.2f:9)\n",width,height,9.0*width/height),logged_w=width,logged_h=height;
    }
#endif
    const unsigned render_width=catherine_resolution_window_width(target,width,height);
    if (target==catherine_resolution_applied_height() && render_width==catherine_resolution_applied_width())
        return 0;
    return catherine_resolution_request_size(render_width,target);
}

bool set_window_mode(WindowMode mode,uint64_t& generation) {
#if defined(__ANDROID__)
    mode.fullscreen=true;mode.exclusive=false;mode.height=0;
#endif
    if ((mode.fullscreen!=active_mode.fullscreen || mode.exclusive!=active_mode.exclusive) &&
        SDL_SetWindowFullscreen(window,mode.fullscreen?(mode.exclusive?SDL_WINDOW_FULLSCREEN:SDL_WINDOW_FULLSCREEN_DESKTOP):0)!=0) return false;
    if (!mode.fullscreen) {
        const auto client=window_client_size(SDL_GetWindowDisplayIndex(window),mode.height);
        SDL_SetWindowSize(window,client.width,client.height);
        if (!mode.height) center_window(SDL_GetWindowDisplayIndex(window));
    }
    active_mode=mode;
    const auto display=display_mode(SDL_GetWindowDisplayIndex(window));
    catherine::update_display_mode(display);
    generation=request_window_resolution(display,mode);
    return true;
}

void service_window_mode() {
    std::lock_guard lock(window_lock);
    if (queued_mode) {
        uint64_t ignored=0;
        set_window_mode(*queued_mode,ignored);
        queued_mode.reset();
    }
    if (!preview || preview->state!=1) return;
    if (!set_window_mode(preview->requested,preview->generation)) preview->state=-1;
    else preview->state=preview->generation?3:2;
}

int window_setting(unsigned field,int change,catherine::HostSettings config) {
    std::lock_guard lock(window_lock);
    const WindowMode selected=draft_mode.value_or(active_mode);
    switch (field) {
    case PC_DISCARD_DRAFT: draft_mode.reset();return 1;
    case PC_MODE: {
        const unsigned current=selected.fullscreen?(selected.exclusive?2u:1u):0u;
        if(!change)return int(current);
        const unsigned next=change>=100?unsigned(std::clamp(change-100,0,2)):(current+3+(change<0?-1:1))%3;
        draft_mode=WindowMode{next!=0,selected.height,next==2};
        return 1;
    }
    case PC_RESOLUTION: {
        if (selected.fullscreen) return change?0:5;
        int index=(std::find(std::begin(window_heights),std::end(window_heights),selected.height)-std::begin(window_heights))%5;
        if (!change) return index;
        index=change>=100?std::clamp(change-100,0,4):(index+(change<0?4:1))%5;
        draft_mode=WindowMode{false,window_heights[index]};
        return 1;
    }
    case PC_APPLY:
        if (!change) return selected!=active_mode || catherine::graphics_settings_pending();
        if (preview) return 0;
        if (selected==active_mode && !catherine::graphics_settings_pending()) return 1;
        preview=WindowPreview{active_mode,selected,catherine::active_graphics_settings(),SDL_GetTicks64()+15000};
        catherine::apply_graphics_settings();
        draft_mode.reset();
        return 1;
    default: break;
    }
    if (!preview) return 0;
    if (preview->state==3 && catherine_resolution_completed_generation()>=preview->generation)
        preview->state=catherine_resolution_status()==CATHERINE_RESOLUTION_APPLIED?2:-1;
    const bool ready=preview->state==2 && SDL_GetTicks64()<preview->deadline;
    const bool expired=SDL_GetTicks64()>=preview->deadline || preview->state<0;
    if (field==PC_PREVIEW && !expired) return ready?2:1;
    bool saved=false;
    if (field==PC_KEEP && ready) {
        config.fullscreen=preview->requested.fullscreen;
        config.exclusive_fullscreen=preview->requested.exclusive;
        config.window_height=preview->requested.height;
        saved=catherine::store_host_settings(config);
    }
    if (!saved) {catherine::restore_graphics_settings(preview->original_graphics);queued_mode=preview->original;}
    preview.reset();
    return saved || field==PC_REVERT;
}
std::atomic<bool> hide_cursor{false};
std::atomic<unsigned> binding_player{0}, input_layout{0}, raw_key{0}, keyboard_glyph_player{0};
std::atomic<uint64_t> raw_buttons[2]{};
std::atomic<bool> input_menu{false};
std::atomic<bool> menu_navigation{false};
struct ControllerIdentity {
    std::string id;
    std::string name;
    InputLayout layout=InputLayout::Xbox;
    bool labels=false;  // reports buttons by their printed letter, not by position
};
std::array<ControllerIdentity,2> controller_identity;

ControllerIdentity identify_controller(SDL_GameController* controller, unsigned slot) {
    char guid[33];
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(controller)),guid,sizeof guid);
    const char* serial=SDL_GameControllerGetSerial(controller);
    const char* name=SDL_GameControllerName(controller);
    ControllerIdentity identity;
    identity.id=std::string("sdl:")+guid+":"+(serial?serial:std::to_string(slot));
    identity.name=name?name:"Game controller";
    switch (SDL_GameControllerGetType(controller)) {
    case SDL_CONTROLLER_TYPE_PS4: identity.layout=InputLayout::PS4; break;
    case SDL_CONTROLLER_TYPE_PS5: identity.layout=InputLayout::PlayStation; break;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO: identity.layout=InputLayout::Switch; break;
    default: break;
    }
#if defined(__ANDROID__)
    // Android handhelds with Switch-style faces (AYN Thor, Odin, Retroid) send BUTTON_A for the button printed A
    // (on the right), so SDL's "A" is that label rather than the bottom button. Every controller without
    // PlayStation shapes is read by label here and shows Switch prompts under Auto.
    const auto type=SDL_GameControllerGetType(controller);
    if (type!=SDL_CONTROLLER_TYPE_PS3 && type!=SDL_CONTROLLER_TYPE_PS4 && type!=SDL_CONTROLLER_TYPE_PS5) {
        identity.labels=true;
        identity.layout=InputLayout::Switch;
    }
#endif
    return identity;
}
std::vector<std::string> controller_ids() {
    std::vector<std::string> ids;
    for (const auto& device:controller_identity)
        if (!device.id.empty()) ids.push_back(device.id);
    return ids;
}
std::mutex input_lock;
PadState pad_state[2]{};
bool pad_connected[2]{true,false};
SDL_GameController* controllers[2]{};
rumble::Motors last_rumble[2]{};
unsigned auto_controller = 2;

void update_rumble(const std::array<std::string,2>& owners) {
    rumble::Motors motors[2];
    rumble::sample(window && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS), motors);
    static rumble::Clock::time_point refresh[2]{};
    const auto now = rumble::Clock::now();
    for (unsigned slot=0; slot<2; ++slot) {
        if (!controllers[slot]) continue;
        rumble::Motors value{};
        for (unsigned player=0; player<2; ++player) {
            if (owners[player]==controller_identity[slot].id ||
                (owners[player]=="auto" && slot==auto_controller &&
                 input_layout.load()!=unsigned(InputLayout::KeyboardMouse))) value=motors[player];
        }
        if (value==last_rumble[slot] && (!value || now<refresh[slot])) continue;
        SDL_GameControllerRumble(controllers[slot],value.low,value.high,value ? 500 : 0);
        last_rumble[slot]=value;
        refresh[slot]=now+std::chrono::milliseconds(250);
    }
}
std::array<bool, SDL_NUM_SCANCODES> keys{};
unsigned mouse_buttons=0, wheel_key=0;
uint64_t wheel_until=0;
int mouse_dx=0,mouse_dy=0;
MouseLookFilter mouse_look;

bool key_held(unsigned key) {
    if (key==catherine::kWheelUp || key==catherine::kWheelDown)
        return wheel_key==key && SDL_GetTicks64()<wheel_until;
    if (key==1) return mouse_buttons&SDL_BUTTON_LMASK;
    if (key==2) return mouse_buttons&SDL_BUTTON_RMASK;
    if (key==4) return mouse_buttons&SDL_BUTTON_MMASK;
    if (key==5) return mouse_buttons&SDL_BUTTON_X1MASK;
    if (key==6) return mouse_buttons&SDL_BUTTON_X2MASK;
    if (key>='A' && key<='Z') return keys[SDL_SCANCODE_A+key-'A'];
    if (key>='1' && key<='9') return keys[SDL_SCANCODE_1+key-'1'];
    if (key>=112 && key<=123) return keys[SDL_SCANCODE_F1+key-112];
    switch(key) {
    case '0': return keys[SDL_SCANCODE_0];
    case 8: return keys[SDL_SCANCODE_BACKSPACE];
    case 9: return keys[SDL_SCANCODE_TAB];
    case 13: return keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER];
    case 16: return keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
    case 17: return keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL];
    case 18: return keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT];
    case 27: return keys[SDL_SCANCODE_ESCAPE];
    case 32: return keys[SDL_SCANCODE_SPACE];
    case 33: return keys[SDL_SCANCODE_PAGEUP];
    case 34: return keys[SDL_SCANCODE_PAGEDOWN];
    case 35: return keys[SDL_SCANCODE_END];
    case 36: return keys[SDL_SCANCODE_HOME];
    case 100:return keys[SDL_SCANCODE_KP_4];
    case 104:return keys[SDL_SCANCODE_KP_8];
    case 102:return keys[SDL_SCANCODE_KP_6];
    case 98:return keys[SDL_SCANCODE_KP_2];
    case 37: return keys[SDL_SCANCODE_LEFT];
    case 38: return keys[SDL_SCANCODE_UP];
    case 39: return keys[SDL_SCANCODE_RIGHT];
    case 40: return keys[SDL_SCANCODE_DOWN];
    case 45: return keys[SDL_SCANCODE_INSERT];
    case 46: return keys[SDL_SCANCODE_DELETE];
    default: return false;
    }
}

constexpr std::pair<SDL_GameControllerButton,uint64_t> controller_buttons[] = {
    {SDL_CONTROLLER_BUTTON_A,kB}, {SDL_CONTROLLER_BUTTON_B,kA},
    {SDL_CONTROLLER_BUTTON_Y,kX}, {SDL_CONTROLLER_BUTTON_X,kY},
    {SDL_CONTROLLER_BUTTON_LEFTSTICK,kStickL}, {SDL_CONTROLLER_BUTTON_RIGHTSTICK,kStickR},
    {SDL_CONTROLLER_BUTTON_LEFTSHOULDER,kL}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,kR},
    {SDL_CONTROLLER_BUTTON_START,kPlus}, {SDL_CONTROLLER_BUTTON_BACK,kMinus},
    {SDL_CONTROLLER_BUTTON_DPAD_LEFT,kLeft}, {SDL_CONTROLLER_BUTTON_DPAD_UP,kUp},
    {SDL_CONTROLLER_BUTTON_DPAD_RIGHT,kRight}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN,kDown}
};
// Controllers that report the printed letter: A is the Switch's A (east), Y its Y (west), and so on.
constexpr std::pair<SDL_GameControllerButton,uint64_t> controller_labels[] = {
    {SDL_CONTROLLER_BUTTON_A,kA}, {SDL_CONTROLLER_BUTTON_B,kB},
    {SDL_CONTROLLER_BUTTON_X,kX}, {SDL_CONTROLLER_BUTTON_Y,kY},
};

void update_input() {
    const auto config=catherine::host_settings();
#if defined(__ANDROID__)
    input_started.store(true,std::memory_order_release);
#endif
    unsigned pressed_key=0;
    for (unsigned key=1;key<=catherine::kWheelDown;++key)
        if (key_held(key)) pressed_key=key;
    raw_key.store(pressed_key);
    std::lock_guard lock(input_lock);
    PadState raw[2]{};
    for (unsigned i=0;i<2;++i) {
        auto& pad=raw[i];
        auto* controller=controllers[i];
        if (!controller) continue;
        for (auto [button,mask]:controller_buttons) {
            if (controller_identity[i].labels)
                for (auto [label,switch_mask]:controller_labels) if (label==button) mask=switch_mask;
            if (SDL_GameControllerGetButton(controller,button)) pad.buttons|=mask;
        }
        const auto axis=[&](SDL_GameControllerAxis index) {
            return std::clamp<int32_t>(SDL_GameControllerGetAxis(controller,index),-32767,32767);
        };
        pad.lx=axis(SDL_CONTROLLER_AXIS_LEFTX);
        pad.ly=-axis(SDL_CONTROLLER_AXIS_LEFTY);
        pad.rx=axis(SDL_CONTROLLER_AXIS_RIGHTX);
        pad.ry=-axis(SDL_CONTROLLER_AXIS_RIGHTY);
        if (axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT)>4096) pad.buttons|=kZL;
        if (axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>4096) pad.buttons|=kZR;
    }
    static auto previous=std::chrono::steady_clock::now();
    const auto now=std::chrono::steady_clock::now();
    mouse_look.sample(mouse_dx,-mouse_dy,std::chrono::duration<double>(now-previous).count());
    previous=now;
    mouse_dx=mouse_dy=0;
    const auto owners=catherine::effective_input_devices(config.input_devices,controller_ids());
    const bool menus=input_menu.load();
    const unsigned key_owner=catherine::keyboard_glyph_owner(menus,owners);
    keyboard_glyph_player.store(0,std::memory_order_release);
    PadState keyboard;
    keyboard_mouse_pad(keyboard,catherine::input_profile(config,key_owner).keyboard,key_held,
                       MouseLookFilter::axis(mouse_look.x),MouseLookFilter::axis(mouse_look.y),catherine::input_profile(config,key_owner).camera_preset);
    std::vector<PadState> live;
    static std::array<uint64_t,2> previous_buttons{};
    for (unsigned i=0;i<2;++i) {
        if (controllers[i]) live.push_back(raw[i]);
        if (controllers[i] && (raw[i].buttons&~previous_buttons[i])) {
            auto_controller=i;
            input_layout.store(unsigned(controller_identity[i].layout));
        }
        previous_buttons[i]=raw[i].buttons;
    }
    if (keyboard.buttons || keyboard.rx || keyboard.ry) input_layout.store(unsigned(InputLayout::KeyboardMouse));
    update_rumble(owners);
    std::vector<catherine::MenuControllerInput> menu_controllers;
    for(unsigned i=0;i<2;++i)if(controllers[i])menu_controllers.push_back({controller_identity[i].id,raw[i]});
    const bool navigation=menu_navigation.load();
    static catherine::MenuNavigationFilter menu_filter;
    const bool gameplay_keyboard_look=(owners[0]=="keyboard" || (owners[0]=="auto" && input_layout.load()==unsigned(InputLayout::KeyboardMouse))) &&
        !catherine_menu_cursor_visible() && !catherine_dev_gui_input_blocked();
    const auto menu_sample=menu_filter.sample(menus||navigation||catherine_dev_overlay_visible(),keyboard,menu_controllers,config.bindings,config.swap_sticks,gameplay_keyboard_look);
    const PadState menu_pad=menu_sample.controllers;
    const auto all_buttons=catherine::raw_capture_buttons(live);
    for (unsigned player=0;player<2;++player) {
        PadState& pad=pad_state[player];
        const auto& owner=owners[player];
        const auto& profile=catherine::input_profile(config,catherine::input_binding_profile(menus,player));
        pad={};
        pad_connected[player]=player==0;
        raw_buttons[player].store(all_buttons);
        if (owner=="auto") pad=catherine::menu_input_pad(keyboard,live,profile.bindings,profile.swap_sticks);
        else if (owner=="keyboard") {pad=keyboard;pad_connected[player]=true;}
        else if (owner!="none") {
            for (unsigned i=0;i<2;++i) if (controller_identity[i].id==owner) {
                pad=raw[i];
                pad.buttons=catherine::remap_input_buttons(pad.buttons,profile.bindings);
                swap_controller_sticks(pad,profile.swap_sticks);
                pad_connected[player]=true;
                break;
            }
        }
    }
    if (menus) pad_state[0]=menu_sample.combined;
    static catherine::MenuNavigationFilter assigned_filters[2];
    for(unsigned player=0;player<2;++player){
        std::vector<catherine::MenuControllerInput> assigned;
        for(const auto&device:menu_controllers)if(owners[player]=="auto"||owners[player]==device.identity)assigned.push_back(device);
        const auto&profile=catherine::input_profile(config,player);
        const bool use_keyboard=owners[player]=="auto"||owners[player]=="keyboard";
        const auto filtered=assigned_filters[player].sample(navigation&&!menus,use_keyboard?keyboard:PadState{},assigned,profile.bindings,profile.swap_sticks,player==0&&gameplay_keyboard_look);
        if(navigation&&!menus)pad_state[player]=filtered.combined;
    }
    if (owners[0] == "keyboard") input_layout.store(unsigned(InputLayout::KeyboardMouse));
    else if (owners[0] != "auto") {
        for (unsigned i=0;i<2;++i) if (controller_identity[i].id==owners[0])
            input_layout.store(unsigned(controller_identity[i].layout));
    }
#if defined(__ANDROID__)
    // On-screen controls play as player 1 on top of whatever player 1 has, unremapped (the buttons show their action).
    if (touch_controls_shown.load(std::memory_order_acquire)) {
        const uint64_t touch=touch_buttons.load(std::memory_order_acquire),sticks=touch_sticks.load(std::memory_order_acquire);
        PadState& pad=pad_state[0];
        pad.buttons|=touch;
        const auto merge=[](int32_t& axis,uint64_t sticks,unsigned shift) {
            const int32_t value=int16_t(uint16_t(sticks>>shift));
            if (std::abs(value)>std::abs(axis)) axis=value;
        };
        merge(pad.lx,sticks,0);merge(pad.ly,sticks,16);merge(pad.rx,sticks,32);merge(pad.ry,sticks,48);
        pad_connected[0]=true;
        if (touch || sticks) input_layout.store(unsigned(InputLayout::Switch));
    }
#endif
    unsigned overlay=0;
    const uint64_t buttons=menu_pad.buttons;
    if(menu_pad.ly>kStickMax/2)overlay|=1;
    if(menu_pad.ly < -kStickMax/2)overlay|=2;
    if(menu_pad.lx < -kStickMax/2)overlay|=4;
    if(menu_pad.lx>kStickMax/2)overlay|=8;
    for (auto [mask,action]:std::array<std::pair<uint64_t,unsigned>,6>{
            {{kUp,1},{kDown,2},{kLeft,4},{kRight,8},{kA,16},{kB,32}}})
        if (buttons&mask) overlay|=action;
    catherine_dev_overlay_pad(overlay);
    if (catherine_dev_gui_input_blocked()) pad_state[0]=pad_state[1]={};
}

#ifdef CATHERINE_LINUX_PGO_TRAIN
extern "C" int __llvm_profile_write_file();
#endif

[[noreturn]] void close_game(int result) {
    if (window) SDL_HideWindow(window);
    if (!result) catherine_freeze_saves();
    // The guest owns process-lifetime render and audio threads. Running C++
    // static destructors while they still use those objects races shutdown.
#ifdef CATHERINE_LINUX_PGO_TRAIN
    if (__llvm_profile_write_file())
        std::fputs("Could not save the Linux PGO training profile.\n", stderr);
#endif
    std::_Exit(result);
}

void update_window() {
    int width=0,height=0;
    SDL_Vulkan_GetDrawableSize(window,&width,&height);
    drawable_size.store((uint64_t(uint32_t(width))<<32)|uint32_t(height));
    minimized.store((SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED)!=0);
}
}

extern "C" int catherine_linux_run(int (*guest)()) {
    // Read output metadata before using XWayland for explicit window placement.
    probe_wayland_refresh_rates();
    catherine_linux_video_driver();
    SDL_SetHint("SDL_VIDEO_WAYLAND_SCALE_TO_DISPLAY","0");
    SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE,"0");
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr,"SDL initialization failed: %s\n",SDL_GetError());
        return 2;
    }
#if defined(__ANDROID__)
    // Prime SDL's one-time JNI lookups on this ordinary thread; guest fibers must not trigger them later.
    (void)SDL_GetHint(SDL_HINT_AUDIODRIVER);
    // Event watches run on the thread that sends the event: these come from the Java thread in onPause/onResume,
    // before the surface goes away, while this thread's event loop is blocked for the pause.
    SDL_AddEventWatch([](void*,SDL_Event* event) {
        if (event->type==SDL_APP_WILLENTERBACKGROUND || event->type==SDL_APP_DIDENTERBACKGROUND)
            android_backgrounded.store(true);
        else if (event->type==SDL_APP_DIDENTERFOREGROUND)
            android_backgrounded.store(false);
        return 1;
    },nullptr);
#endif
    const bool hidden = headless();
    const auto config=catherine::host_settings();
    const char* fullscreen_override=std::getenv("NX_FULLSCREEN");
#if defined(__ANDROID__)
    const bool fullscreen=(void(fullscreen_override),true);   // Android: always the whole panel
#else
    const bool fullscreen=fullscreen_override?fullscreen_override[0]=='1':config.fullscreen;
#endif
    // SDL lists the primary display first. Startup should not follow the mouse.
    constexpr int display=0;
    const auto client=window_client_size(display,config.window_height);
    const int position=SDL_WINDOWPOS_CENTERED_DISPLAY(display);
#if defined(__ANDROID__)
    // A resizable window without this hint makes SDL request FULL_USER, which overrides the manifest's landscape
    // lock and follows a portrait rotation lock. Landscape only, either way up.
    SDL_SetHint(SDL_HINT_ORIENTATIONS,"LandscapeLeft LandscapeRight");
#endif
    window=SDL_CreateWindow(nx::game::kInfo.title,position,position,
        client.width,client.height,SDL_WINDOW_VULKAN|SDL_WINDOW_ALLOW_HIGHDPI|SDL_WINDOW_RESIZABLE|
        (hidden?SDL_WINDOW_HIDDEN:fullscreen?(config.exclusive_fullscreen?SDL_WINDOW_FULLSCREEN:SDL_WINDOW_FULLSCREEN_DESKTOP):SDL_WINDOW_SHOWN));
    if (!window) {
        std::fprintf(stderr,"SDL Vulkan window creation failed: %s\n",SDL_GetError());
        SDL_Quit();
        return 2;
    }
#if defined(__ANDROID__)
    {
        // Ask for the panel's fastest refresh (the Thor runs 120 Hz): a frame that misses one vblank then
        // waits 8 ms rather than 16 ms, which is what pulled 60 FPS gameplay down into the high 40s.
        SDL_SysWMinfo wm; SDL_VERSION(&wm.version);
        if (SDL_GetWindowWMInfo(window,&wm) && wm.info.android.window) {
            float best=0;
            for (int i=0,n=SDL_GetNumDisplayModes(0);i<n;++i) {SDL_DisplayMode m{};if(!SDL_GetDisplayMode(0,i,&m)&&m.refresh_rate>best)best=float(m.refresh_rate);}
            android_refresh=best<60?120:best;
            request_android_refresh(wm.info.android.window);
        }
    }
#endif
    unsigned count=0;
    if (SDL_Vulkan_GetInstanceExtensions(window,&count,nullptr)) {
        std::vector<const char*> extensions(count);
        if (SDL_Vulkan_GetInstanceExtensions(window,&count,extensions.data()))
            for (const char* extension:extensions)
                if (std::strcmp(extension,VK_KHR_SURFACE_EXTENSION_NAME)) surface_extension=extension;
    }
    if (!surface_extension) {
        std::fprintf(stderr,"SDL Vulkan surface extension unavailable: %s\n",SDL_GetError());
        SDL_Quit();
        return 2;
    }
    active_mode={fullscreen,config.window_height,fullscreen&&config.exclusive_fullscreen};
    if (!hidden && !fullscreen) center_window(display);
    bool centered_after_show=hidden || fullscreen;
    const int initial_display=SDL_GetWindowDisplayIndex(window);
    const auto initial_mode=display_mode(initial_display);
    catherine::initialize_display_mode(initial_mode,fullscreen,config.window_height);
    request_window_resolution(initial_mode,active_mode);
    cairo_surface_t* icon=catherine_game_icon_png();
    catherine_set_window_icon(window,icon);
    cairo_surface_destroy(icon);
    std::fprintf(stderr,"Catherine startup window %dx%d on %s (%s) at %d Hz, internal render height %u\n",
                 client.width,client.height,SDL_GetDisplayName(initial_display),
                 SDL_GetCurrentVideoDriver(),initial_mode.hz,catherine_internal_render_height());
    update_window();
    bool text_active=false,mouse_captured=false;
    const auto gameplay_hides_pointer=[] {
        return hide_cursor.load() && !catherine_fullscreen_movie_active();
    };
    const auto release_mouse=[&] {
        if (!mouse_captured) return;
        SDL_SetRelativeMouseMode(SDL_FALSE);
        mouse_captured=false;
        mouse_buttons=0;
        mouse_dx=mouse_dy=0;
        mouse_look={};
    };
    catherine_linux_overlay_startup();
    std::atomic<bool> finished{false};
    int result=0;
    std::thread game([&] {result=guest();finished.store(true,std::memory_order_release);});
    while (!finished.load(std::memory_order_acquire)) {
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event,8)) do {
            if (event.type==SDL_QUIT ||
                (event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_CLOSE &&
                 event.window.windowID==SDL_GetWindowID(window))) close_game(0);
            if (event.type==SDL_CONTROLLERDEVICEADDED && !hidden && SDL_IsGameController(event.cdevice.which)) {
                for (auto& controller:controllers)
                    if (!controller) {
                        controller=SDL_GameControllerOpen(event.cdevice.which);
                        if (controller) {
                            std::lock_guard lock(input_lock);
                            const unsigned slot=&controller-controllers;
                            controller_identity[slot]=identify_controller(controller,slot);
                        }
                        break;
                    }
            }
            if (event.type==SDL_CONTROLLERDEVICEREMOVED)
                for (auto& controller:controllers)
                    if (controller && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller))==event.cdevice.which) {
                        {
                            std::lock_guard lock(input_lock);
                            controller_identity[&controller-controllers]={};
                        }
                        if (auto_controller==unsigned(&controller-controllers)) auto_controller=2;
                        last_rumble[&controller-controllers]={};
                        SDL_GameControllerClose(controller);controller=nullptr;
                    }
            if (event.type==SDL_WINDOWEVENT) {
                if (event.window.event==SDL_WINDOWEVENT_SHOWN && !centered_after_show) {
                    center_window(display);
                    centered_after_show=true;
                }
                if (event.window.windowID==SDL_GetWindowID(window) &&
                    (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST ||
                     event.window.event==SDL_WINDOWEVENT_MINIMIZED ||
                     event.window.event==SDL_WINDOWEVENT_HIDDEN)) {
                    release_mouse();
                    keys.fill(false);
                    mouse_buttons=0;
                    wheel_until=0;
                }
                if (event.window.event==SDL_WINDOWEVENT_DISPLAY_CHANGED ||
                    event.window.event==SDL_WINDOWEVENT_SIZE_CHANGED) {
                    std::lock_guard lock(window_lock);
                    const auto display=display_mode(SDL_GetWindowDisplayIndex(window));
                    catherine::update_display_mode(display);
                    if (!preview) request_window_resolution(display,active_mode);
                }
                update_window();
            }
            if (event.type==SDL_MOUSEMOTION || event.type==SDL_MOUSEBUTTONDOWN) {
                int width,height;
                SDL_GetWindowSize(window,&width,&height);
                const int x=event.type==SDL_MOUSEMOTION?event.motion.x:event.button.x;
                const int y=event.type==SDL_MOUSEMOTION?event.motion.y:event.button.y;
                catherine_linux_overlay_point(x,y,width,height);
            }
            const bool consumed=catherine_linux_overlay_event(event);
            if (!gameplay_hides_pointer() || catherine_dev_overlay_visible() ||
                (event.type==SDL_KEYDOWN && event.key.keysym.sym==SDLK_ESCAPE && !event.key.repeat))
                release_mouse();
            if (event.type==SDL_MOUSEBUTTONUP) mouse_buttons&=~SDL_BUTTON(event.button.button);
            if (!consumed && !catherine_dev_gui_input_blocked()) {
                if (event.type==SDL_MOUSEMOTION) {mouse_dx+=event.motion.xrel;mouse_dy+=event.motion.yrel;}
                if (event.type==SDL_MOUSEBUTTONDOWN) {
                    if (!hidden && !mouse_captured && gameplay_hides_pointer() && event.button.button==SDL_BUTTON_LEFT &&
                        event.button.windowID==SDL_GetWindowID(window) &&
                        (SDL_GetWindowFlags(window)&SDL_WINDOW_INPUT_FOCUS)) {
                        // SDL relative mode hides and confines the pointer together.
                        mouse_captured=SDL_SetRelativeMouseMode(SDL_TRUE)==0;
                        if (mouse_captured) {
                            mouse_dx=mouse_dy=0;
                            mouse_look={};
                        }
                    }
                    mouse_buttons|=SDL_BUTTON(event.button.button);
                }
                if (event.type==SDL_MOUSEWHEEL && event.wheel.y) {
                    const int delta=event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-event.wheel.y:event.wheel.y;
                    wheel_key=delta>0?catherine::kWheelUp:catherine::kWheelDown;
                    wheel_until=SDL_GetTicks64()+150;
                }
            }
            if (event.type==SDL_KEYUP) keys[event.key.keysym.scancode]=false;
            if (event.type==SDL_KEYDOWN && !consumed) {
                const auto sym=event.key.keysym.sym;
                if(sym==SDLK_F7){if(!event.key.repeat)catherine::profile::toggle();continue;}
                if(sym==SDLK_F12){if(!event.key.repeat)catherine::screenshot::request();}
                else if (sym==SDLK_F9 || sym==SDLK_F10) {
                    if (event.key.repeat) continue;
                    std::lock_guard lock(window_lock);
                    if (preview) continue;
                    auto settings=catherine::host_settings();
                    const int effective=catherine_requested_refresh_rate();
                    settings.fps=catherine::step_fps_limit(effective,sym==SDLK_F10?1:-1);
                    if (settings.fps!=effective) catherine::store_host_settings(settings,true);
                } else if (sym==SDLK_F11 || (sym==SDLK_RETURN && (event.key.keysym.mod&KMOD_ALT))) {
                    if (event.key.repeat || hidden) continue;
                    std::lock_guard lock(window_lock);
                    if (preview) continue;
                    auto settings=catherine::host_settings();
                    uint64_t generation=0;
                    const WindowMode requested{!active_mode.fullscreen,active_mode.height,!active_mode.fullscreen&&settings.exclusive_fullscreen};
                    if (set_window_mode(requested,generation)) {
                        settings.fullscreen=requested.fullscreen;
                        catherine::store_host_settings(settings);
                    }
                } else keys[event.key.keysym.scancode]=true;
            }
        } while (SDL_PollEvent(&event));
        service_window_mode();
        update_window();
        const bool want_text=catherine_dev_overlay_visible();
        if (want_text!=text_active) {
            if (want_text) { keys.fill(false);mouse_buttons=0;wheel_until=0;SDL_StartTextInput(); }
            else SDL_StopTextInput();
            text_active=want_text;
        }
        if (mouse_captured && (!gameplay_hides_pointer() || want_text)) release_mouse();
        update_input();
        update_window_title(SDL_GetTicks64());
    }
    game.join();
    close_game(result);
}

namespace nx::plat {
bool reserve(uint64_t addr,uint64_t size) {return VirtualAlloc(reinterpret_cast<void*>(addr),size,MEM_RESERVE,PAGE_NOACCESS)!=nullptr;}
bool commit(uint64_t addr,uint64_t size) {
    const uint64_t first=addr&~4095ull,end=(addr+size+4095)&~4095ull;
    return VirtualAlloc(reinterpret_cast<void*>(first),end-first,MEM_COMMIT,PAGE_READWRITE)!=nullptr;
}
void decommit(uint64_t addr,uint64_t size) {VirtualFree(reinterpret_cast<void*>(addr),size,MEM_DECOMMIT);}
void start_thread(ThreadFn function,void* argument,size_t stack_size) {
    struct Start {ThreadFn function;void* argument;};
    auto* start=new Start{function,argument};
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    int error=stack_size?pthread_attr_setstacksize(&attr,std::max(size_t(PTHREAD_STACK_MIN),stack_size)):0;
    pthread_t thread;
    if (!error) error=pthread_create(&thread,&attr,[](void* data)->void* {
        Start value=*static_cast<Start*>(data);
        delete static_cast<Start*>(data);
        value.function(value.argument);
        return nullptr;
    },start);
    pthread_attr_destroy(&attr);
    if (error) {delete start;std::fprintf(stderr,"Could not start host thread: %s\n",std::strerror(error));std::abort();}
}
void exit_thread() {pthread_exit(nullptr);}
void exit_process(int code) {close_game(code);}
void sleep_ns(int64_t ns) {if(ns>0)std::this_thread::sleep_for(std::chrono::nanoseconds(ns));}
void yield() {std::this_thread::yield();}
void set_thread_name(const char* name) {
    char short_name[16];
    std::snprintf(short_name,sizeof short_name,"%.15s",name);
    pthread_setname_np(pthread_self(),short_name);
}
int64_t current_thread_id() {return syscall(SYS_gettid);}
bool profile(const int64_t*,const uint64_t* const*,size_t,int,const std::string&) {return false;}
uint64_t monotonic_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
FILE* fopen_utf8(const std::string& path,const char* mode) {return std::fopen(path.c_str(),mode);}
int64_t ftell64(FILE* file) {return ftello(file);}
int fseek64(FILE* file,int64_t offset,int origin) {return fseeko(file,offset,origin);}
uint64_t read_at(FILE* file,int64_t offset,void* buffer,uint64_t size) {
    uint64_t total=0;
    while(total<size) {
        ssize_t count=pread(fileno(file),static_cast<char*>(buffer)+total,size-total,offset+total);
        if(count<0 && errno==EINTR)continue;
        if(count<=0)break;
        total+=count;
    }
    return total;
}
bool make_dirs(const std::string& path) {
    std::error_code error;
    std::filesystem::create_directories(path,error);
    return !error;
}
void log_line(const char* line) {std::fprintf(stderr,"%s\n",line);}
std::string data_root() {const char* path=std::getenv("NX_DATA_ROOT");return path?path:nx::game::kInfo.pc_data_root;}
std::string setting(const std::string& key) {
    if(const char* value=std::getenv(("NX_"+key).c_str()))return value;
    return {};
}
float default_render_scale() {return 1.f;}
#ifdef CATHERINE_HIGH_REFRESH_BUILD
int anti_aliasing() {return catherine::requested_anti_aliasing();}
InputLayout active_input_layout() noexcept {return InputLayout(input_layout.load(std::memory_order_relaxed));}
InputLayout prompt_input_layout() noexcept {
#if defined(__ANDROID__)
    // On-screen controls are drawn with Switch letters, so their prompts are Switch art whatever the setting.
    if (touch_controls_shown.load(std::memory_order_acquire)) return InputLayout::Switch;
#endif
    return InputLayout(catherine::resolve_button_prompt_layout(unsigned(active_input_layout()),catherine::button_prompt_style()));
}
unsigned keyboard_binding(unsigned i) noexcept {
    return catherine::keyboard_binding(i,keyboard_glyph_player.load(std::memory_order_acquire));
}
uint64_t keyboard_binding_version() noexcept {
    const unsigned player=keyboard_glyph_player.load(std::memory_order_acquire);
    return (catherine::keyboard_binding_version(player)<<1)|player;
}
uint64_t controller_binding_map() {return catherine::pad_binding_map();}
#endif
void* create_window() {return window;}
void release_window(void*) {}
#if defined(__ANDROID__)
// Sleep, home or the lock screen destroy the app's surface; a new ANativeWindow comes back on resume. SDL's
// event loop is blocked while the app is paused, so the renderer reads the window here directly: no window or a
// minimized one means wait (nvn_vk_async_skin holds the game there), and a different window means a new surface.
ANativeWindow* native_window() {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    return window && SDL_GetWindowWMInfo(window,&info) ? info.info.android.window : nullptr;
}
std::atomic<uint64_t> android_generation{1};
std::atomic<ANativeWindow*> android_window{nullptr};
uint64_t window_generation() {
    ANativeWindow* current=native_window();
    ANativeWindow* seen=android_window.load();
    if (current && current!=seen && android_window.compare_exchange_strong(seen,current)) {
        if (seen) {
            std::fprintf(stderr,"Android window replaced (back from the background)\n");
            request_android_refresh(current);
        }
        android_generation.fetch_add(1);
    }
    return android_generation.load();
}
bool window_minimized() {
    return android_backgrounded.load() || android_menu.load() || !native_window() ||
           (window && (SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED));
}
#else
uint64_t window_generation() {return 1;}
bool window_minimized() {return minimized.load();}
#endif
void window_size(uint32_t& width,uint32_t& height) {
    const uint64_t size=drawable_size.load();
    width=size>>32;height=uint32_t(size);
}
void screen_size(uint32_t& width,uint32_t& height) {window_size(width,height);}
bool headless() {const char* value=std::getenv("NX_HEADLESS");return value && !std::strcmp(value,"1");}
void read_player_pads(PadState (&pads)[2],bool (&connected)[2]) {
    std::lock_guard lock(input_lock);
    std::copy_n(pad_state,2,pads);
    std::copy_n(pad_connected,2,connected);
}
unsigned connected_player_count() noexcept {
    std::lock_guard lock(input_lock);
    return unsigned(pad_connected[0])+unsigned(pad_connected[1]);
}
void read_pad(PadState& pad) {
    PadState players[2];
    bool connected[2];
    read_player_pads(players,connected);
    pad=players[0];
}
void frame_presented() {presented_frames.fetch_add(1,std::memory_order_relaxed);}
void* vulkan_get_instance_proc_addr() {return SDL_Vulkan_GetVkGetInstanceProcAddr();}
const char* vulkan_surface_extension() {return surface_extension;}
int vulkan_create_surface(void* instance,void* native_window,uint64_t* surface,void*) {
    VkSurfaceKHR value{};
    if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(native_window),
                                  static_cast<VkInstance>(instance),&value)) {
        std::fprintf(stderr,"SDL Vulkan surface creation failed: %s\n",SDL_GetError());
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    *surface=reinterpret_cast<uint64_t>(value);
    return VK_SUCCESS;
}
}

namespace {
struct AudioBuffer {
    std::vector<int16_t> pcm;
    size_t offset=0;
    void* tag;
};
std::mutex audio_mutex;
std::deque<AudioBuffer> audio_queue;
SDL_AudioDeviceID audio_device=0;
AudioDone audio_done=nullptr;
unsigned audio_channels=0;
unsigned audio_out_channels=0;   // device channels; Android downmixes 5.1 to stereo
uint64_t samples_played=0;
float audio_gain=1.f;

#if defined(__ANDROID__)
// Volume leveler ("Even out volume" in the Back menu, CatherineActivity.java), like a TV's night mode. Dialogue (the
// 5.1 mix's centre channel) is lifted 3 dB in the downmix, then a compressor brings loud passages down and quiet ones
// up: about 30 dB of range (quiet dialogue to loud music) comes out within about 8 dB. Near-silence isn't lifted, so
// hiss stays down, and a soft limiter keeps the boosted mix from clipping. Runs under audio_mutex (audio_take).
std::atomic<bool> audio_leveler{false};
struct Leveler {
    float envelope=0.f;   // the mix's recent peak level (0..1), fast to rise, slow to fall
    bool active=false;
    void reset() {envelope=0.f;}
    float gain(float peak) {
        constexpr float attack=0.0083f,release=0.0000694f;   // 2.5 ms, 300 ms at 48 kHz
        envelope+=(peak>envelope?attack:release)*(peak-envelope);
        const float level=20.f*std::log10(std::max(envelope,1e-6f));
        constexpr float threshold=-30.f,ratio=4.f,makeup=10.f;
        float db=level>threshold ? threshold+(level-threshold)/ratio-level+makeup : makeup;
        if (level<-55.f) db=makeup*std::max(0.f,(level+65.f)/10.f);   // fade the boost out below -55 dBFS
        return std::pow(10.f,db/20.f);
    }
    static float limit(float x) {   // unity up to 80% of full scale, then a smooth tanh knee to full scale
        constexpr float knee=0.8f*32767.f,room=32767.f-knee;
        const float a=std::fabs(x);
        if (a<=knee) return x;
        return std::copysign(knee+room*std::tanh((a-knee)/room),x);
    }
} leveler;

// Takes up to `frames` frames of the game's queued audio into out (device channels: 5.1 is downmixed to stereo,
// as SDL/AAudio's own conversion loses the centre channel, the dialogue). Buffers played through are listed in
// completed for audio_done. Caller holds audio_mutex. Returns the frames taken.
template<size_t N> size_t audio_take(int16_t* out,size_t frames,std::array<void*,N>& completed,size_t& done) {
    const unsigned in=audio_channels,outs=audio_out_channels;
    const bool level=audio_leveler.load(std::memory_order_relaxed);
    if (level!=leveler.active) {leveler.active=level;leveler.reset();}
    const float centre=level?1.f:0.7071f;   // the leveler lifts dialogue 3 dB
    size_t taken=0;
    while (frames && !audio_queue.empty() && done<N) {
        auto& front=audio_queue.front();
        const size_t available=(front.pcm.size()-front.offset)/in;
        const size_t count=std::min(frames,available);
        const int16_t* src=front.pcm.data()+front.offset;
        if (in!=outs) {
            for (size_t f=0;f<count;++f,src+=in,out+=2) {
                float l=src[0],r=src[1];
                if (in>=6) {   // FL FR C LFE SL SR, ITU-style weights
                    const float c=src[2]*centre,lfe=src[3]*0.35f;
                    l=(l+c+src[4]*0.7071f+lfe)*0.58f;
                    r=(r+c+src[5]*0.7071f+lfe)*0.58f;
                }
                l*=audio_gain;
                r*=audio_gain;
                if (level) {
                    const float g=leveler.gain(std::max(std::fabs(l),std::fabs(r))*(1.f/32768.f));
                    l=Leveler::limit(l*g);
                    r=Leveler::limit(r*g);
                }
                out[0]=int16_t(std::clamp(l,-32768.f,32767.f));
                out[1]=int16_t(std::clamp(r,-32768.f,32767.f));
            }
        } else if (level) {
            for (size_t f=0;f<count;++f,src+=in,out+=in) {
                float peak=0.f;
                for (unsigned k=0;k<in;++k) peak=std::max(peak,std::fabs(src[k]*audio_gain));
                const float g=leveler.gain(peak*(1.f/32768.f));
                for (unsigned k=0;k<in;++k)
                    out[k]=int16_t(std::clamp(Leveler::limit(src[k]*audio_gain*g),-32768.f,32767.f));
            }
        } else {
            for (size_t i=0;i<count*in;++i) out[i]=int16_t(std::clamp(src[i]*audio_gain,-32768.f,32767.f));
            out+=count*in;
        }
        frames-=count;
        taken+=count;
        samples_played+=count;
        front.offset+=count*in;
        if (front.offset>=front.pcm.size()) {
            completed[done++]=front.tag;
            audio_queue.pop_front();
        }
    }
    return taken;
}

// Phones whose audio path pulls large bursts (60-80 ms at a time, e.g. when Android refuses the low-latency path)
// took the game's audio in gulps: the game, like the Switch, keeps only about one 21 ms buffer ahead of playback,
// so every burst emptied its queue (underruns heard as crackle). On those phones a pacer thread plays the game's
// buffers at a steady 48 kHz into a cushion, the way a small-burst device (AYN Thor, Galaxy Z Fold) pulls them,
// and the device's bursts are served from the cushion. The game sees steady playback; only latency grows by about
// one burst. audio_cushion 0 (small-burst devices): the device callback reads the game's queue directly, as before.
// The setup follows the device: the SDL AAudio patch publishes the stream's burst whenever the stream is (re)built,
// e.g. after Bluetooth headphones connect mid-game, and the device callback re-chooses on every change.
std::atomic<size_t> audio_cushion{0};   // frames kept between the pacer and the device (0: direct)
std::mutex ring_mutex;
std::vector<int16_t> ring;           // device-format frames, a ring of ring_capacity
size_t ring_capacity=0,ring_read=0,ring_count=0;
bool ring_primed=false;              // the device plays from the cushion once it holds audio_cushion + a period
std::atomic<bool> audio_running{false};
bool pacer_started=false;            // the pacer thread starts the first time a cushion is needed
long audio_burst_seen=-1;            // the burst the current setup was chosen for (SDL audio thread)
long audio_cushion_override=-1;      // CATHERINE_AUDIO_CUSHION, for testing
unsigned audio_period=512;           // SDL's period, frames

void ring_push(const int16_t* data,size_t frames) {   // caller holds ring_mutex
    const unsigned ch=audio_out_channels;
    if (frames>ring_capacity) {data+=(frames-ring_capacity)*ch;frames=ring_capacity;}
    if (ring_count+frames>ring_capacity) {   // the device stopped pulling: keep the newest audio
        const size_t drop=ring_count+frames-ring_capacity;
        ring_read=(ring_read+drop)%ring_capacity;
        ring_count-=drop;
    }
    size_t write=(ring_read+ring_count)%ring_capacity;
    for (size_t f=0;f<frames;++f) {
        std::memcpy(&ring[write*ch],data+f*ch,ch*sizeof(int16_t));
        write=write+1==ring_capacity?0:write+1;
    }
    ring_count+=frames;
}

extern "C" __attribute__((weak)) volatile int catherine_aaudio_burst;   // SDL AAudio patch
long audio_device_burst() {return &catherine_aaudio_burst?long(__atomic_load_n(&catherine_aaudio_burst,__ATOMIC_RELAXED)):0;}
extern "C" __attribute__((weak)) volatile int catherine_aaudio_latency_ms;   // SDL AAudio patch: delay inside Android
// Every ~5 s of output: the measured delay from the game handing audio over to hearing it (Android's share, from
// its playback position, plus the cushion's average). SDL audio thread.
uint64_t audio_delay_frames=0,audio_cushion_sum=0,audio_cushion_samples=0;
void audio_delay_report(size_t frames) {
    audio_delay_frames+=frames;
    if (audio_delay_frames<48000*5) return;
    audio_delay_frames=0;
    const int device=&catherine_aaudio_latency_ms?__atomic_load_n(&catherine_aaudio_latency_ms,__ATOMIC_RELAXED):-1;
    const int cushion=audio_cushion_samples?int(audio_cushion_sum/audio_cushion_samples*1000/48000):0;
    audio_cushion_sum=audio_cushion_samples=0;
    if (device>=0) std::fprintf(stderr,"Audio delay: about %d ms (Android %d ms + cushion %d ms)\n",device+cushion,device,cushion);
}

void audio_pacer();
// Chooses direct or paced for a device burst. Runs at open and on the SDL audio thread when the burst changes.
void audio_retune(long burst) {
    const size_t want=audio_cushion_override>=0?size_t(audio_cushion_override):
                      burst>2*long(audio_period)?size_t(burst)+512:0;
    std::fprintf(stderr,"Host audio: device burst %ld frames, %s\n",burst,
                 want?("paced, cushion "+std::to_string(want)+" frames").c_str():"direct");
    {
        std::lock_guard lock(ring_mutex);
        if (want!=audio_cushion.load(std::memory_order_relaxed)) ring_primed=false;   // fill the new cushion first
        audio_cushion.store(want,std::memory_order_release);
    }
    if (want && !pacer_started) {pacer_started=true;std::thread(audio_pacer).detach();}
    audio_burst_seen=burst;
}

void audio_pacer() {
    setpriority(PRIO_PROCESS,0,-16);   // Android's audio thread priority; ignored if refused
    const unsigned ch=audio_out_channels;
    std::vector<int16_t> block(4096*ch);
    std::chrono::steady_clock::time_point start;
    uint64_t moved=0;
    bool was_running=false;
    for (;;) {
        if (!audio_running.load(std::memory_order_acquire) || !audio_cushion.load(std::memory_order_acquire)) {
            was_running=false;   // paused, or the device went back to direct: idle
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto now=std::chrono::steady_clock::now();
        if (!was_running) {start=now;moved=0;was_running=true;continue;}
        const uint64_t due=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now-start).count())*48/1000000;
        if (due<=moved) continue;
        if (due-moved>4096) moved=due-4096;   // after a long stall, don't rush more than one block
        const size_t want=size_t(due-moved);
        std::array<void*,64> completed;
        size_t done=0,taken;
        {
            std::lock_guard lock(audio_mutex);
            taken=audio_take(block.data(),want,completed,done);
        }
        for (size_t i=0;i<done;++i) audio_done(completed[i]);
        if (taken<want) {   // the game had nothing ready: play silence in its place, as the Switch would
            std::memset(block.data()+taken*ch,0,(want-taken)*ch*sizeof(int16_t));
            if (taken) audio_underruns.fetch_add(1,std::memory_order_relaxed);
        }
        {
            std::lock_guard lock(ring_mutex);
            ring_push(block.data(),want);
        }
        moved+=want;
    }
}

void audio_callback_cushion(Uint8* output,int bytes) {
    std::memset(output,0,bytes);
    const unsigned ch=audio_out_channels;
    const size_t frames=size_t(bytes)/(sizeof(int16_t)*ch);
    auto* out=reinterpret_cast<int16_t*>(output);
    std::lock_guard lock(ring_mutex);
    const size_t cushion=audio_cushion.load(std::memory_order_relaxed);
    audio_cushion_sum+=ring_count;
    ++audio_cushion_samples;
    if (!ring_primed) {
        if (ring_count<cushion+frames) {audio_refills.fetch_add(1,std::memory_order_relaxed);return;}
        ring_primed=true;
        // The device calls in bursts, so the cushion may have grown up to a burst past the mark since the last
        // check; start from the mark itself, or that extra stays as delay for the whole session (seen: 38 vs 96 ms).
        if (ring_count>cushion+frames) {
            const size_t drop=ring_count-(cushion+frames);
            ring_read=(ring_read+drop)%ring_capacity;
            ring_count-=drop;
        }
    }
    {   // the device stalled or the cushion shrank: don't keep the extra delay
        const size_t limit=cushion*2+2*size_t(std::max(audio_burst_seen,0L))+4096;
        if (ring_count>limit) {
            const size_t drop=ring_count-(cushion+frames);
            ring_read=(ring_read+drop)%ring_capacity;
            ring_count-=drop;
        }
    }
    const size_t n=std::min(frames,ring_count);
    for (size_t f=0;f<n;++f) {
        std::memcpy(out+f*ch,&ring[ring_read*ch],ch*sizeof(int16_t));
        ring_read=ring_read+1==ring_capacity?0:ring_read+1;
    }
    ring_count-=n;
    if (n<frames) {   // the cushion ran dry: wait for it to fill again
        ring_primed=false;
        audio_refills.fetch_add(1,std::memory_order_relaxed);
    }
}

void audio_callback_downmix(Uint8* output,int bytes) {
    {   // the output changed (stream rebuilt, e.g. headphones connected): choose again for its burst
        const long burst=audio_device_burst();
        if (burst!=audio_burst_seen) audio_retune(burst);
        audio_delay_report(size_t(bytes)/(sizeof(int16_t)*audio_out_channels));
    }
    if (audio_cushion.load(std::memory_order_acquire)) {audio_callback_cushion(output,bytes);return;}
    std::memset(output,0,bytes);
    const unsigned ch=audio_out_channels;
    size_t frames=bytes/(sizeof(int16_t)*ch);
    auto* out=reinterpret_cast<int16_t*>(output);
    if (pacer_started) {   // back to direct after a cushion: play what the cushion still holds first
        std::lock_guard lock(ring_mutex);
        const size_t n=std::min(frames,ring_count);
        for (size_t f=0;f<n;++f) {
            std::memcpy(out+f*ch,&ring[ring_read*ch],ch*sizeof(int16_t));
            ring_read=ring_read+1==ring_capacity?0:ring_read+1;
        }
        ring_count-=n;
        out+=n*ch;
        frames-=n;
        if (!frames) return;
    }
    std::array<void*,64> completed;
    size_t done=0,taken;
    {
        std::lock_guard lock(audio_mutex);
        taken=audio_take(out,frames,completed,done);
    }
    for (size_t i=0;i<done;++i) audio_done(completed[i]);
    if (taken<frames) audio_underruns.fetch_add(1,std::memory_order_relaxed);
}
#endif
#if defined(__ANDROID__)
// Diagnostic: catherine-audio.wav in the data folder holds 40 s of exactly what reaches the device, from 20 s after
// audio starts. Pops present in that file come from the game's mix, not from Android's output path.
// CATHERINE_NO_AUDIO_CAPTURE=1 disables it.
constexpr size_t kCaptureSkip=48000*10, kCaptureFrames=48000*30;
std::vector<int16_t> capture_pcm;
size_t capture_seen=0;
bool capture_done=false;
void write_capture() {
    const char* dir=std::getenv("CATHERINE_DATA_DIR");
    if (!dir) return;
    std::string path=std::string(dir)+"/catherine-audio.wav";
    FILE* f=std::fopen(path.c_str(),"wb");
    if (!f) return;
    const uint32_t channels=audio_out_channels,data=uint32_t(capture_pcm.size()*2),rate=48000;
    auto u32=[&](uint32_t v){std::fwrite(&v,4,1,f);};
    auto u16=[&](uint16_t v){std::fwrite(&v,2,1,f);};
    std::fwrite("RIFF",1,4,f);u32(36+data);std::fwrite("WAVEfmt ",1,8,f);u32(16);u16(1);u16(uint16_t(channels));
    u32(rate);u32(rate*channels*2);u16(uint16_t(channels*2));u16(16);std::fwrite("data",1,4,f);u32(data);
    std::fwrite(capture_pcm.data(),2,capture_pcm.size(),f);
    std::fclose(f);
    std::fprintf(stderr,"Audio capture written: %s (%zu frames)\n",path.c_str(),capture_pcm.size()/channels);
    std::vector<int16_t>().swap(capture_pcm);
}
void capture_audio(const Uint8* output,int bytes) {
    static const bool off=std::getenv("CATHERINE_AUDIO_CAPTURE")==nullptr;  // opt-in diagnostic now
    if (off || capture_done || !audio_out_channels) return;
    const size_t frames=size_t(bytes)/(2*audio_out_channels);
    const auto* pcm=reinterpret_cast<const int16_t*>(output);
    if (capture_seen==0 && false) {
        if (const char* dir=std::getenv("CATHERINE_DATA_DIR")) std::remove((std::string(dir)+"/catherine-audio.wav").c_str());
    }
    if (capture_seen<kCaptureSkip) {capture_seen+=frames;return;}
    if (capture_pcm.capacity()==0) capture_pcm.reserve(kCaptureFrames*audio_out_channels);
    capture_pcm.insert(capture_pcm.end(),pcm,pcm+frames*audio_out_channels);
    if (capture_pcm.size()>=kCaptureFrames*audio_out_channels) {capture_done=true;std::thread(write_capture).detach();}
}
#endif
void audio_callback_main(void*,Uint8* output,int bytes);
void audio_callback(void* user,Uint8* output,int bytes) {
    audio_callback_main(user,output,bytes);
#if defined(__ANDROID__)
    capture_audio(output,bytes);
#endif
}
void audio_callback_main(void*,Uint8* output,int bytes) {
#if defined(__ANDROID__)
    audio_callback_downmix(output,bytes); return;
#endif
    std::memset(output,0,bytes);
    auto* samples=reinterpret_cast<int16_t*>(output);
    size_t remaining=bytes/sizeof(int16_t);
    std::array<void*,64> completed;
    size_t done=0;
    {
        std::lock_guard lock(audio_mutex);
        while (remaining && !audio_queue.empty()) {
            auto& front=audio_queue.front();
            const size_t count=std::min(remaining,front.pcm.size()-front.offset);
            for (size_t i=0;i<count;++i)
                samples[i]=int16_t(std::clamp(front.pcm[front.offset+i]*audio_gain,-32768.f,32767.f));
            samples+=count;
            remaining-=count;
            samples_played+=count/audio_channels;
            front.offset+=count;
            if (front.offset==front.pcm.size()) {
                completed[done++]=front.tag;
                audio_queue.pop_front();
            }
        }
    }
    for (size_t i=0;i<done;++i) audio_done(completed[i]);
#if defined(__ANDROID__)
    if (remaining) audio_underruns.fetch_add(1,std::memory_order_relaxed);
#endif
}
}
namespace nx::plat {
#if defined(__ANDROID__)
// SDL's Android audio setup calls into Java. ART refuses to attach a thread whose stack is a guest fiber stack
// (Thread::InitStackHwm aborts), so the open runs on a short-lived ordinary thread instead.
static bool audio_open_host(AudioDone done,uint32_t channels);
bool audio_open(AudioDone done,uint32_t channels) {
    bool result=false;
    std::thread([&]{result=audio_open_host(done,channels);}).join();
    return result;
}
static bool audio_open_host(AudioDone done,uint32_t channels) {
#else
bool audio_open(AudioDone done,uint32_t channels) {
#endif
    if (audio_device) return done==audio_done && channels==audio_channels;
    if (headless() || std::getenv("NX_MUTE")) SDL_setenv("SDL_AUDIODRIVER","dummy",1);
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)!=0) return false;
    SDL_AudioSpec desired{};
    desired.freq=48000;
    desired.format=AUDIO_S16SYS;
#if defined(__ANDROID__)
    desired.channels=channels>2?2:channels;
#else
    desired.channels=channels;
#endif
#if defined(__ANDROID__)
    // 512-frame periods, as on PC. 2048 made the host take two of the game's 1024-frame buffers at once every
    // 43 ms; the game's mixer could not refill that fast and sent whole 1024-frame buffers of silence (the pops,
    // found in catherine-audio.wav 2026-11-28).
    desired.samples=512;
#else
    desired.samples=512;
#endif
    desired.callback=audio_callback;
    SDL_AudioSpec obtained{};
    audio_device=SDL_OpenAudioDevice(nullptr,0,&desired,&obtained,0);
    if (!audio_device) return false;
    std::fprintf(stderr,"Host audio: driver %s, %d Hz, %u channels, %u-frame buffer (game sends %u channels)\n",
                 SDL_GetCurrentAudioDriver(),obtained.freq,obtained.channels,obtained.samples,channels);
    audio_channels=channels;
    audio_out_channels=desired.channels;
    audio_done=done;
#if defined(__ANDROID__)
    {   // direct or paced, from the device's burst (our SDL AAudio patch); re-chosen when the output changes
        if (const char* cushion=std::getenv("CATHERINE_AUDIO_CUSHION")) audio_cushion_override=std::max(0L,std::atol(cushion));
        audio_period=obtained.samples?obtained.samples:512;
        ring_capacity=48000;   // one second: room for any phone's burst
        ring.assign(ring_capacity*audio_out_channels,0);
        audio_retune(audio_device_burst());
    }
#endif
    SDL_PauseAudioDevice(audio_device,0);
    return true;
}
bool audio_submit(const void* data,size_t bytes,void* ctx) {
    if (!audio_device || !bytes || bytes%(sizeof(int16_t)*audio_channels)) return false;
    AudioBuffer buffer{std::vector<int16_t>(bytes/sizeof(int16_t)),0,ctx};
    std::memcpy(buffer.pcm.data(),data,bytes);
    std::lock_guard lock(audio_mutex);
    if (audio_queue.size()>=32) return false;
    audio_queue.push_back(std::move(buffer));
    return true;
}
uint32_t audio_queued() {std::lock_guard lock(audio_mutex);return audio_queue.size();}
void audio_pause(bool paused) {
    if (!audio_device) return;
#if defined(__ANDROID__)
    audio_running.store(!paused,std::memory_order_release);
#endif
    SDL_PauseAudioDevice(audio_device,paused);
}
}
extern "C" int host_audio_open(void (*done)(void*),uint32_t channels) {return audio_open(done,channels);}
extern "C" int host_audio_submit(const void* data,size_t bytes,void* tag) {return audio_submit(data,bytes,tag);}
extern "C" void host_audio_set_running(int running) {audio_pause(!running);}
extern "C" uint64_t host_audio_played_samples() {std::lock_guard lock(audio_mutex);return samples_played;}
extern "C" int host_audio_flush() {
    std::deque<AudioBuffer> removed;
    {
        std::lock_guard lock(audio_mutex);
        removed.swap(audio_queue);
    }
#if defined(__ANDROID__)
    if (!ring.empty()) {std::lock_guard lock(ring_mutex);ring_count=0;ring_primed=false;}
#endif
    for(const auto& buffer:removed)audio_done(buffer.tag);
    return !removed.empty();
}
extern "C" void host_audio_set_volume(float volume) {
    std::lock_guard lock(audio_mutex);
    audio_gain=volume;
}
extern "C" int catherine_guest_precise_sleep(int64_t ns) {
    if(ns<=0)return 0;
#if defined(__ANDROID__)
    // Android wakes a sleeping thread 0.1-0.5 ms late; guest loops that pace themselves with sleeps (the audio
    // engine) then run slow. Sleep short and finish the last 300 us by yielding.
    const uint64_t end=monotonic_ns()+uint64_t(ns);
    if(ns>300000)sleep_ns(ns-300000);
    while(monotonic_ns()<end)sched_yield();
#else
    sleep_ns(ns);
#endif
    return 1;
}
extern "C" int catherine_multiplayer_available() {return connected_player_count()>=2;}
#if defined(__ANDROID__)
// CatherineActivity's menu (apk/src/com/catherine/port/CatherineActivity.java).
extern "C" JNIEXPORT void JNICALL Java_com_catherine_port_CatherineActivity_nativeMenuOpen(JNIEnv*,jclass,jboolean open) {
    android_menu.store(open!=JNI_FALSE);
}
extern "C" JNIEXPORT void JNICALL Java_com_catherine_port_CatherineActivity_nativeFreezeSaves(JNIEnv*,jclass) {
    catherine_freeze_saves();
}
// On-screen controls (TouchControls.java): shown or not, and the buttons (NpadButton bits) and sticks they hold.
extern "C" JNIEXPORT void JNICALL Java_com_catherine_port_CatherineActivity_nativeTouchShown(JNIEnv*,jclass,jboolean shown) {
    touch_controls_shown.store(shown!=JNI_FALSE,std::memory_order_release);
    if (!shown) {touch_buttons.store(0,std::memory_order_release);touch_sticks.store(0,std::memory_order_release);}
}
extern "C" JNIEXPORT void JNICALL Java_com_catherine_port_CatherineActivity_nativeTouchPad(JNIEnv*,jclass,jlong buttons,
        jint lx,jint ly,jint rx,jint ry) {
    const auto pack=[](jint v){return uint64_t(uint16_t(int16_t(std::clamp<jint>(v,-32767,32767))));};
    touch_sticks.store(pack(lx)|pack(ly)<<16|pack(rx)<<32|pack(ry)<<48,std::memory_order_release);
    touch_buttons.store(uint64_t(buttons),std::memory_order_release);
}
// The Button Prompts setting: 5 is Touch.
extern "C" JNIEXPORT jint JNICALL Java_com_catherine_port_CatherineActivity_nativePromptStyle(JNIEnv*,jclass) {
    return input_started.load(std::memory_order_acquire)?catherine::button_prompt_style():-1;  // -1: not known yet
}
// The Back menu's "Even out volume" (the volume leveler in audio_take).
extern "C" JNIEXPORT void JNICALL Java_com_catherine_port_CatherineActivity_nativeAudioLeveler(JNIEnv*,jclass,jboolean on) {
    const bool value=on!=JNI_FALSE;
    if (audio_leveler.exchange(value)!=value) std::fprintf(stderr,"Audio leveler: %s\n",value?"on":"off");
}
// Source/polls/client.h: the confessional poll service, through CatherineActivity.httpsPost (Android has no system
// libcurl). Called on the poll's own worker thread, which SDL attaches to Java. Returns the reply's length, or -1.
extern "C" int catherine_android_https_post(const char* url,const char* body,char* reply,int capacity,int timeout_ms) {
    auto* env=static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    auto activity=static_cast<jobject>(SDL_AndroidGetActivity());
    int length=-1;
    if (!env || !activity) return -1;
    jclass type=env->GetObjectClass(activity);
    jmethodID method=type ? env->GetStaticMethodID(type,"httpsPost","(Ljava/lang/String;Ljava/lang/String;I)Ljava/lang/String;") : nullptr;
    jstring jurl=method ? env->NewStringUTF(url) : nullptr, jbody=jurl ? env->NewStringUTF(body) : nullptr;
    jstring answer=jbody ? static_cast<jstring>(env->CallStaticObjectMethod(type,method,jurl,jbody,jint(timeout_ms))) : nullptr;
    if (env->ExceptionCheck()) {env->ExceptionClear();answer=nullptr;}
    if (answer) {
        const jsize n=env->GetStringUTFLength(answer);
        if (n>=0 && n<capacity) {
            env->GetStringUTFRegion(answer,0,env->GetStringLength(answer),reply);
            length=int(n);
        }
        env->DeleteLocalRef(answer);
    }
    if (jbody) env->DeleteLocalRef(jbody);
    if (jurl) env->DeleteLocalRef(jurl);
    if (type) env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
    return length;
}
#endif

// Switch rumble from the game (ipc-dev.c, SendVibrationValue/s): low/high-band amplitudes per player and side,
// played on a worker so the guest never waits. Controllers that rumble get it through SDL; on Android player 1's
// strength also drives the device's own motor (CatherineActivity.vibrate), which built-in handheld pads use.
namespace {
struct Rumble {
    std::mutex lock;
    std::condition_variable wake;
    float low[2][2]{}, high[2][2]{};
    bool dirty=false;
    std::once_flag started;
};
Rumble host_rumble;
uint16_t rumble_strength(float amplitude) {
    return uint16_t(std::clamp(amplitude,0.f,1.f)*65535.f+0.5f);
}
#if defined(__ANDROID__)
// 0 stops; 1-255 is VibrationEffect's amplitude. Weak Switch amplitudes are lifted so they can be felt on a phone
// motor, and nearby levels are merged so a per-frame stream of values does not restart the effect constantly.
int android_strength(float amplitude) {
    if (amplitude<0.02f) return 0;
    return std::clamp(int(48.f+std::min(amplitude,1.f)*207.f),1,255)/8*8+7;
}
void android_vibrate(int strength) {
    auto* env=static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    auto activity=static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) return;
    jclass type=env->GetObjectClass(activity);
    jmethodID method=type ? env->GetMethodID(type,"vibrate","(I)V") : nullptr;
    if (method) env->CallVoidMethod(activity,method,jint(strength));
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (type) env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
}
#endif
void rumble_worker() {
    std::array<uint32_t,2> sent{UINT32_MAX,UINT32_MAX};
#if defined(__ANDROID__)
    int device=-1;
#endif
    std::unique_lock guard(host_rumble.lock);
    for (;;) {
        host_rumble.wake.wait(guard,[]{return host_rumble.dirty;});
        host_rumble.dirty=false;
        float low[2],high[2];
        for (unsigned p=0;p<2;++p) {
            low[p]=std::max(host_rumble.low[p][0],host_rumble.low[p][1]);
            high[p]=std::max(host_rumble.high[p][0],host_rumble.high[p][1]);
        }
        guard.unlock();
        for (unsigned p=0;p<2;++p) {
            const uint32_t value=(uint32_t(rumble_strength(low[p]))<<16)|rumble_strength(high[p]);
            if (value==sent[p]) continue;
            sent[p]=value;
            std::lock_guard input(input_lock);
            // A held value lasts until the game sends another, as on the Switch.
            if (controllers[p]) SDL_GameControllerRumble(controllers[p],value>>16,value&0xffff,value?60000:0);
        }
#if defined(__ANDROID__)
        const int strength=android_strength(std::max(low[0],high[0]));
        if (strength!=device) {
            device=strength;
            android_vibrate(strength);
        }
#endif
        guard.lock();
    }
}
}  // namespace

extern "C" void catherine_host_vibration(unsigned player,unsigned side,float low,float high) {
    if (player>1 || !std::isfinite(low) || !std::isfinite(high)) return;
    std::call_once(host_rumble.started,[]{std::thread(rumble_worker).detach();});
    std::lock_guard guard(host_rumble.lock);
    if (host_rumble.low[player][side&1]==low && host_rumble.high[player][side&1]==high) return;
    host_rumble.low[player][side&1]=low;
    host_rumble.high[player][side&1]=high;
    host_rumble.dirty=true;
    host_rumble.wake.notify_one();
}
extern "C" void catherine_pc_exit_game() {
    SDL_Event event{};
    event.type=SDL_QUIT;
    SDL_PushEvent(&event);
}

extern "C" int catherine_dev_overlay_mouse(unsigned field);
extern "C" int catherine_pc_mouse(unsigned field) {
    if (catherine_dev_gui_input_blocked()) return 0;
    if (field==7) return key_held(1);
    const int value=catherine_dev_overlay_mouse(field);
    return field==5?int(unsigned(value)*120):value;
}
extern "C" const char* catherine_keyboard_label(unsigned index) {
    const auto config=catherine::bindings_settings();
    const auto& profile=catherine::input_profile(config,binding_player.load());
    return catherine::keyboard_key_name(index<profile.keyboard.size()?profile.keyboard[index]:0);
}
extern "C" const char* catherine_input_device_label(unsigned player,unsigned index) {
    if (!index) return player?"None":"Auto";
    if (index==1) return "Keyboard & Mouse";
    std::lock_guard lock(input_lock);
    static thread_local std::array<std::string,2> labels;
    unsigned current=2;
    for (const auto& device:controller_identity) {
        if (device.id.empty()) continue;
        if (current++==index) {
            labels[index-2]=device.name;
            return labels[index-2].c_str();
        }
    }
    return "Disconnected";
}

extern "C" int catherine_menu_cursor_visible(void);
extern "C" int catherine_config_setting(unsigned field,int change) {
    if(const int result=catherine::graphics_menu_setting(field,change);result>=0)return result;
    using namespace catherine;
    auto config=host_settings();
    if (field==PC_BINDING_PLAYER) {
        if (change==1 || change==2) binding_player.store(change-1);
        return binding_player.load();
    }
    if (field==PC_MENU_NAVIGATION_MODE) {
        if(change)menu_navigation.store(change==2);
        return menu_navigation.load();
    }
    if (field==PC_INPUT_MENU_MODE) {
        if (change) input_menu.store(change==2);
        return input_menu.load();
    }
    if (field==PC_CURSOR_HIDDEN) {change = change && !catherine_menu_cursor_visible();hide_cursor.store(change!=0);return change!=0;}
    if (field==PC_MENU_KEYBOARD_ALLOWED) return 1;
    if (field==PC_CONNECTED_PLAYERS) return connected_player_count();
    if (field==PC_INPUT_LAYOUT) return input_layout.load();
    if (field==PC_CAMERA_INPUT_LAYOUT) return input_layout.load()==0&&host_settings().camera_preset!=0?1:input_layout.load();
    if (field==PC_DUALSENSE) return prompt_input_layout()==InputLayout::PlayStation || prompt_input_layout()==InputLayout::PS4;
    if (field==PC_RAW_KEY) return catherine_dev_gui_input_blocked()?0:raw_key.load();
    if (field==PC_APPLY_BUTTON || field==PC_RAW_PAD) {
        std::lock_guard lock(input_lock);
        if (catherine_dev_gui_input_blocked()) return 0;
        const unsigned player=binding_player.load();
        return field==PC_APPLY_BUTTON?int((pad_state[player].buttons&kX)!=0):int(raw_buttons[player].load()&0xffff);
    }
    if (field==PC_INPUT_DEVICE_COUNT || field==PC_PLAYER1_DEVICE || field==PC_PLAYER2_DEVICE) {
        std::vector<std::string> ids;
        {std::lock_guard lock(input_lock);ids=controller_ids();}
        if (field==PC_INPUT_DEVICE_COUNT) return ids.size();
        const unsigned player=field-PC_PLAYER1_DEVICE;
        if (!change) {
            const auto& owner=config.input_devices[player];
            if (owner=="keyboard") return 1;
            const auto found=std::find(ids.begin(),ids.end(),owner);
            return found==ids.end()?0:2+int(found-ids.begin());
        }
        const unsigned index=unsigned(change-1);
        if (index>=ids.size()+2) return 0;
        const std::string target=index==0?(player?"none":"auto"):index==1?"keyboard":ids[index-2];
        assign_input_device(config.input_devices,player,target,ids);
        return store_host_settings(config);
    }
    if (field==PC_BINDINGS_BEGIN) {begin_bindings_settings(binding_player.load());return 1;}
    if (field==PC_BINDINGS_DIRTY) return bindings_settings_dirty();
    if (field==PC_BINDINGS_ACTIVE) return bindings_settings_active();
    if (field==PC_BINDINGS_SAVE) return save_bindings_settings();
    if (field==PC_BINDINGS_DISCARD) {discard_bindings_settings();return 1;}
    if (field==PC_CONFIG_BEGIN) {begin_config_settings();return 1;}
    if (field==PC_CONFIG_SAVE) return save_config_settings();
    if (field==PC_CONFIG_END) {
        const auto previous_graphics=graphics_settings_version();
        if (end_config_settings()) {
            config=host_settings();
            std::lock_guard lock(window_lock);
            const WindowMode saved{config.fullscreen,config.window_height,config.fullscreen&&config.exclusive_fullscreen};
            if (active_mode!=saved || preview || graphics_settings_version()!=previous_graphics) queued_mode=saved;
            draft_mode.reset();
            preview.reset();
        }
        return 1;
    }

    if (field==PC_FPS) {
        constexpr int values[]{-1,30,40,60,120,240,0};
        if (!change) return std::find(std::begin(values),std::end(values),config.fps)-std::begin(values);
        config.fps=change>=100?values[std::clamp(change-100,0,6)]:step_fps_limit(config.fps,change);
        return store_host_settings(config,true);
    }
    if(field==PC_TEXT_LANGUAGE){
        int count=catherine_text_language_count(),selected=0;
        for(int i=0;i<count;++i)if(catherine_text_language_at(i)==config.text_language)selected=i;
        if(!change)return selected;
        selected=change>=100?std::clamp(change-100,0,count-1):(selected+(change<0?count-1:1))%count;
        config.text_language=catherine_text_language_at(selected);return store_host_settings(config);
    }
    if (field==PC_AA || field==PC_MOVIES || field==PC_BUTTON_PROMPTS || field==PC_TEXT_LANGUAGE) {
        constexpr int aa[]{0,1,3,2,4,8,16},movies[]{0,60,120,240,-1},prompts[]{0,1,2,3,4,5};
        const int* values=field==PC_AA?aa:field==PC_MOVIES?movies:prompts;
        auto& setting=field==PC_AA?config.anti_aliasing:field==PC_MOVIES?config.movie_interpolation:field==PC_BUTTON_PROMPTS?config.button_prompts:config.text_language;
        const int count=field==PC_AA?7:field==PC_BUTTON_PROMPTS?catherine::kButtonPromptMax+1:5;  // Android: Touch is the sixth prompt style
        int index=std::find(values,values+count,setting)-values;
        if (!change) return index%count;
        index=change>=100?std::clamp(change-100,0,count-1):(index+(change<0?count-1:1))%count;
        setting=values[index];
        return store_host_settings(config);
    }
    if (field==PC_MODE || field==PC_RESOLUTION || field==PC_APPLY ||
        field==PC_DISCARD_DRAFT || field==PC_PREVIEW || field==PC_KEEP || field==PC_REVERT)
        return window_setting(field,change,config);
    auto draft=bindings_settings();
    auto& profile=input_profile(draft,binding_player.load());
    if (field>=PC_BINDING && field<PC_RESET_BINDINGS) {
        const unsigned shift=(field-PC_BINDING)*4;
        if (!change) return (profile.bindings>>shift)&15;
        if (field-PC_BINDING>=12 || change<1 || change>12) return 0;
        const unsigned old=(profile.bindings>>shift)&15, next=unsigned(change-1);
        for (unsigned bit=0;bit<12;++bit)
            if (((profile.bindings>>(bit*4))&15)==next) {
                profile.bindings=(profile.bindings&~(15ull<<(bit*4)))|(uint64_t(old)<<(bit*4));
                break;
            }
        profile.bindings=(profile.bindings&~(15ull<<shift))|(uint64_t(next)<<shift);
        return store_bindings_draft(draft);
    }
    if (field>=PC_KEY_BINDING && field<PC_RESET_KEYBOARD) {
        const unsigned index=field-PC_KEY_BINDING;
        if (!change) return profile.keyboard[index];
        return rebind_keyboard(profile.keyboard,index,change,profile.movement_preset,profile.camera_preset) && store_bindings_draft(draft);
    }
    if (field==PC_SWAP_STICKS) {
        if (!change) return profile.swap_sticks;
        profile.swap_sticks=change>=100?change!=100:!profile.swap_sticks;
        return store_bindings_draft(draft);
    }
    if (field==PC_MOVEMENT_PRESET) {
        if (!change) return profile.movement_preset;
        const int next=change>=100?std::clamp(change-100,0,2):(profile.movement_preset+(change<0?2:1))%3;
        if (!change_movement_preset(profile.keyboard,profile.movement_preset,next)) return 0;
        profile.movement_preset=next;
        if(!valid_camera_preset(profile.camera_preset,next))profile.camera_preset=0;
        if(!change_camera_preset(profile.keyboard,next,profile.camera_preset))return 0;
        return store_bindings_draft(draft);
    }
    if(field==PC_CAMERA_PRESET){
        if(!change)return profile.camera_preset;
        int next=change>=100?std::clamp(change-100,0,2):(profile.camera_preset+(change<0?2:1))%3;
        if(change<100&&!valid_camera_preset(next,profile.movement_preset))next=(next+(change<0?2:1))%3;
        if(!change_camera_preset(profile.keyboard,profile.movement_preset,next))return 0;
        profile.camera_preset=next;return store_bindings_draft(draft);
    }
    if (field==PC_RESET_BINDINGS || field==PC_RESET_KEYBOARD) {
        if (!change) return 0;
        if(field==PC_RESET_BINDINGS){profile.bindings=kDefaultBindings;profile.swap_sticks=false;}
        else reset_keyboard_controls(profile);
        return store_bindings_draft(draft);
    }
    return 0;
}

namespace { catherine::tutorial::TutorialAudio tutorial_audio; }
extern "C" void catherine_tutorial_audio_header(uint64_t decoder,uint64_t a,unsigned na,uint64_t b,unsigned nb) {
    tutorial_audio.header(decoder,CATHERINE_GPTR(a),na,CATHERINE_GPTR(b),nb);
}
extern "C" unsigned catherine_tutorial_audio_pcm(uint64_t decoder,uint64_t planes,unsigned frames) {
    return tutorial_audio.pcm(decoder,CATHERINE_GPTR(planes),frames);
}
extern "C" uint64_t catherine_tutorial_message(uint64_t raw) {
    const auto* source=static_cast<const uint16_t*>(CATHERINE_GPTR(raw));
    if (!source || source[0]!=0xd841 || source[1]!=0xda61 ||
        catherine::tutorial::topic(source[2])==catherine::tutorial::Topic::None) return raw;
    catherine::tutorial::Input input;
    input.layout=unsigned(prompt_input_layout());
    input.mapping=controller_binding_map();
    for (unsigned i=0;i<input.keys.size();++i) input.keys[i]=uint16_t(keyboard_binding(i));
    auto text=catherine::tutorial::replace(source,input);
    if (text.empty()) return raw;
    tutorial_audio.snapshot(catherine::tutorial::topic(source[2]),input);
    static thread_local std::array<std::u16string,8> buffers;
    static thread_local unsigned next=0;
    auto& buffer=buffers[next++%buffers.size()];
    buffer=std::move(text);
    return reinterpret_cast<uint64_t>(buffer.data());
}
