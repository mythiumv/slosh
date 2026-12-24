// ==WindhawkMod==
// @id              liquid-taskbar-pills
// @name            Slosh
// @description     Flat app pill with springy, fluid motion for the Windows 11 taskbar
// @version         1.9.0
// @include         explorer.exe
// @include         StartMenuExperienceHost.exe
// @architecture    x86-64
// @compilerOptions -lole32 -loleaut32 -lruntimeobject -lshlwapi -lpdh -ldxgi
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Slosh

Draws flat pills behind Start, the apps and the tray, and one blob that rests on
the focused app (or Start), follows the cursor, and slingshots around the screen
edges to reach the tray. Meant to run with Windows 11 Taskbar Styler, which hides
the stock backgrounds.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- pillColor: "#202020"
  $name: Pill color
- hoverColor: "#3A3A3A"
  $name: Hover blob color
- accentColor: "#FFFFFF"
  $name: Accent color
  $description: Bars, graphs, pins and the active desktop dot. Keeps its color in black and white mode.
- bounce: 45
  $name: Bounce
  $description: 0 is no overshoot, 80 is very wobbly
- slingshotDelay: 200
  $name: Slingshot delay
  $description: How long the cursor must stay on the other side, in milliseconds
- roundIcons: "start"
  $name: Round icons
  $description: Parts of app IDs, separated by semicolons. "start" is the Windows icon.
- grayscale: false
  $name: Black and white
  $description: Removes the color from the taskbar, its hidden icons popup and Start
- stats: true
  $name: System stats
  $description: Shows CPU, GPU, RAM and VRAM next to the tray. Click them for more, then click a card to pin it or "bars" to move the bars. Scroll over them to change the volume.
- panelCards: "cpu;gpu;ram;vram;net;disk;top cpu;top ram"
  $name: Telemetry cards
  $description: Which cards the telemetry panel shows, in this order
- statsInterval: 1000
  $name: Telemetry refresh
  $description: Milliseconds between updates, 500 to 5000
- nowPlaying: true
  $name: Now playing
  $description: Shows the current song with controls in the middle of the taskbar, when there is room. Click the song to open its app, scroll to change the volume.
*/
// ==/WindhawkModSettings==

#include <appmodel.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <winioctl.h>
#include <windhawk_utils.h>

#undef GetCurrentTime

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace wf = winrt::Windows::Foundation;
namespace wfn = winrt::Windows::Foundation::Numerics;
namespace wge = winrt::Windows::Graphics::Effects;
namespace wuc = winrt::Windows::UI::Composition;
namespace wmc = winrt::Windows::Media::Control;
namespace wss = winrt::Windows::Storage::Streams;
using namespace winrt::Windows::UI::Xaml;
using Hosting::ElementCompositionPreview;
using Input::PointerEventHandler;
using Input::PointerRoutedEventArgs;

constexpr float kPillPadLeft = 8;
constexpr float kPillPadRight = 24;
constexpr float kPillInsetY = 2;
constexpr float kBlobInsetY = 6;
// Room around the bar so the goo effect is not cut at the screen edges.
constexpr float kGooPadX = 70;
constexpr float kGooPadY = 24;
constexpr int kFlightMs = 290;
constexpr float kPillGap = 26;
constexpr float kStartCorner = 24;

constexpr float kStatPad = 22;
constexpr float kStatBarGap = 7;
constexpr float kStatBarWidth = 4;
constexpr float kStatBarHeight = 28;
constexpr float kStatCellGap = 16;
constexpr float kStatBarThin = 3;  // Horizontal bars

enum { kBarRight, kBarBelow, kBarLeft, kBarAbove };
constexpr PCWSTR kBarSides[] = {L"right", L"below", L"left", L"above"};

constexpr float kDotRoom = 10;  // Extra width of the app pill for the dots
constexpr float kDotCenter = 17;  // From the right end of the app pill

constexpr float kArtSize = 32;
constexpr float kMediaText = 50;  // Where the title starts
constexpr float kMediaTextWidth = 140;
constexpr float kProgressTop = 43;
constexpr float kProgressHeight = 2;
constexpr float kMediaButtons = 196;  // Where the buttons start
constexpr float kMediaButtonWidth = 32;
constexpr float kMediaWidth = kMediaButtons + 3 * kMediaButtonWidth + 12;

struct CardSpec {
    PCWSTR label;
    std::array<PCWSTR, 5> rows;
    int rowCount;
    float pinWidth;  // Text width in the pill; 0 can't be pinned
    PCWSTR level;    // Pill bar, 0 to 1
};
constexpr CardSpec kCards[] = {
    {L"cpu", {L"clock", L"fastest core", L"processes", L"uptime",
             L"temperature"}, 5, 74, L"S0"},
    {L"gpu", {L"clock", L"temperature", L"power", L"fan"}, 4, 74, L"S1"},
    {L"ram", {L"used", L"committed"}, 2, 62, L"S2"},
    {L"vram", {L"used", L"clock"}, 2, 58, L"S3"},
    {L"net", {L"upload", L"received", L"peak down", L"peak up"}, 4, 78, L"S4"},
    {L"disk", {L"used", L"active", L"read", L"write", L"temperature"}, 5, 68, L"S5"},
    {L"top cpu", {L"", L"", L"", L""}, 4, 0, L""},
    {L"top ram", {L"", L"", L"", L""}, 4, 0, L""}};
enum { kCpu, kGpu, kRam, kVram, kNet, kDisk, kTopCpu, kTopRam };
constexpr size_t kCardCount = std::size(kCards);
constexpr size_t kGraphCount = 6;  // The cards before "top cpu" have a graph
constexpr int kHistory = 45;       // Samples shown in a graph
constexpr float kCardWidth = 214;
constexpr float kCardPad = 14;
constexpr float kCardGap = 8;
constexpr float kGraphHeight = 44;
constexpr float kPanelPad = 12;
constexpr float kPanelHeader = 34;
constexpr float kPanelWidth = 2 * kCardWidth + kCardGap + 2 * kPanelPad;
constexpr float kPanelRoom = 36;  // Lets the panel overshoot while it opens
constexpr float CardHeight(size_t card) {
    return 40 + (card < kGraphCount ? kGraphHeight + 8 : 0) +
           17 * kCards[card].rowCount + 12;
}

// Card names separated by semicolons; unknown names and repeats are skipped.
std::vector<size_t> ParseCards(PCWSTR text) {
    std::vector<size_t> result;
    std::wstringstream list(text);
    for (std::wstring name; std::getline(list, name, L';');) {
        StrTrim(name.data(), L" ");
        for (size_t i = 0; i < kCardCount; i++) {
            if (_wcsicmp(name.c_str(), kCards[i].label) == 0 &&
                std::ranges::find(result, i) == result.end()) {
                result.push_back(i);
            }
        }
    }
    return result;
}

struct {
    winrt::Windows::UI::Color pill;
    winrt::Windows::UI::Color hover;
    winrt::Windows::UI::Color accent;
    float damping;
    int slingshotDelay;
    bool grayscale;
    bool stats;
    int statsInterval;
    bool nowPlaying;
    std::vector<size_t> panelCards;
    std::vector<std::wstring> roundIcons;
} g_settings;

std::atomic<bool> g_viewDllHooked, g_trayDllHooked;
std::atomic<int> g_hookCalls;
bool g_unloading;

winrt::Windows::UI::Color ParseColor(PCWSTR name, unsigned fallback) {
    auto text = WindhawkUtils::StringSetting::make(name);
    PCWSTR p = text.get();
    unsigned rgb = fallback;
    if (*p == L'#') {
        p++;
    }
    if (wcslen(p) == 6) {
        wchar_t* end;
        unsigned value = wcstoul(p, &end, 16);
        if (!*end) {
            rgb = value;
        }
    }
    return {255, (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb};
}

void LoadSettings() {
    g_settings.pill = ParseColor(L"pillColor", 0x202020);
    g_settings.hover = ParseColor(L"hoverColor", 0x3A3A3A);
    g_settings.accent = ParseColor(L"accentColor", 0xFFFFFF);
    int bounce = std::clamp(Wh_GetIntSetting(L"bounce"), 0, 80);
    g_settings.damping = 1.0f - bounce / 100.0f;
    g_settings.slingshotDelay =
        std::clamp(Wh_GetIntSetting(L"slingshotDelay"), 1, 5000);

    g_settings.grayscale = Wh_GetIntSetting(L"grayscale");
    g_settings.stats = Wh_GetIntSetting(L"stats");
    g_settings.nowPlaying = Wh_GetIntSetting(L"nowPlaying");
    int interval = Wh_GetIntSetting(L"statsInterval");
    g_settings.statsInterval =
        interval ? std::clamp(interval, 500, 5000) : 1000;
    g_settings.panelCards =
        ParseCards(WindhawkUtils::StringSetting::make(L"panelCards").get());
    if (g_settings.panelCards.empty()) {
        for (size_t i = 0; i < kCardCount; i++) {
            g_settings.panelCards.push_back(i);
        }
    }

    g_settings.roundIcons.clear();
    std::wstringstream list(
        WindhawkUtils::StringSetting::make(L"roundIcons").get());
    for (std::wstring part; std::getline(list, part, L';');) {
        std::erase(part, L' ');
        if (!part.empty()) {
            g_settings.roundIcons.push_back(part);
        }
    }
}

bool IsRoundIcon(std::wstring_view id) {
    std::wstring haystack(id);
    return std::ranges::any_of(g_settings.roundIcons, [&](auto const& part) {
        return StrStrIW(haystack.c_str(), part.c_str()) != nullptr;
    });
}

bool AnimationsEnabled() {
    BOOL enabled = TRUE;
    SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    return enabled;
}

FrameworkElement FindChild(DependencyObject const& parent,
                           std::wstring_view name) {
    int count = Media::VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; i++) {
        auto child = Media::VisualTreeHelper::GetChild(parent, i)
                         .try_as<FrameworkElement>();
        if (child && child.Name() == name) {
            return child;
        }
    }
    return nullptr;
}

// Minimal IGraphicsEffectD2D1Interop, which Windows only ships in the SDK headers.
struct IEffectInterop : IUnknown {
    virtual HRESULT __stdcall GetEffectId(GUID* id) = 0;
    virtual HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR name,
                                                      UINT* index,
                                                      int* mapping) = 0;
    virtual HRESULT __stdcall GetPropertyCount(UINT* count) = 0;
    virtual HRESULT __stdcall GetProperty(UINT index, void** value) = 0;
    virtual HRESULT __stdcall GetSource(UINT index, void** source) = 0;
    virtual HRESULT __stdcall GetSourceCount(UINT* count) = 0;
};
template <>
inline constexpr winrt::guid winrt::impl::guid_v<IEffectInterop>{
    0x2FC57384,
    0xA068,
    0x44D7,
    {0xA3, 0x31, 0x30, 0x98, 0x2F, 0xCF, 0x71, 0x77}};

struct Effect
    : winrt::implements<Effect, wge::IGraphicsEffect,
                        wge::IGraphicsEffectSource, IEffectInterop> {
    Effect(GUID id,
           std::vector<wf::IInspectable> properties,
           wge::IGraphicsEffectSource source)
        : m_id(id), m_properties(std::move(properties)), m_source(source) {}

    winrt::hstring Name() { return m_name; }
    void Name(winrt::hstring const& name) { m_name = name; }

    HRESULT __stdcall GetEffectId(GUID* id) override {
        *id = m_id;
        return S_OK;
    }
    HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR, UINT*, int*) override {
        return E_INVALIDARG;
    }
    HRESULT __stdcall GetPropertyCount(UINT* count) override {
        *count = (UINT)m_properties.size();
        return S_OK;
    }
    HRESULT __stdcall GetProperty(UINT index, void** value) override {
        if (index >= m_properties.size()) {
            return E_BOUNDS;
        }
        return ((IUnknown*)winrt::get_abi(m_properties[index]))
            ->QueryInterface(winrt::guid_of<wf::IPropertyValue>(), value);
    }
    HRESULT __stdcall GetSource(UINT index, void** source) override {
        if (index) {
            return E_BOUNDS;
        }
        winrt::copy_to_abi(m_source, *source);
        return S_OK;
    }
    HRESULT __stdcall GetSourceCount(UINT* count) override {
        *count = 1;
        return S_OK;
    }

   private:
    GUID m_id;
    std::vector<wf::IInspectable> m_properties;
    wge::IGraphicsEffectSource m_source;
    winrt::hstring m_name;
};

// Redraws everything below it in the same element without color.
wuc::SpriteVisual CreateGrayLayer(wuc::Compositor const& compositor) {
    constexpr GUID kSaturation = {
        0x5cb2d9cf,
        0x327d,
        0x459f,
        {0xa0, 0xce, 0x40, 0xc0, 0xb2, 0x08, 0x6b, 0xf7}};
    auto effect = winrt::make<Effect>(
        kSaturation, std::vector<wf::IInspectable>{winrt::box_value(0.0f)},
        wuc::CompositionEffectSourceParameter(L"src"));
    auto brush =
        compositor.CreateEffectFactory(effect.as<wge::IGraphicsEffect>())
            .CreateBrush();
    brush.SetSourceParameter(L"src", compositor.CreateBackdropBrush());
    auto layer = compositor.CreateSpriteVisual();
    layer.RelativeSizeAdjustment({1, 1});
    layer.Brush(brush);
    return layer;
}

void SetGray(FrameworkElement const& element, bool gray) {
    ElementCompositionPreview::SetElementChildVisual(
        element,
        gray ? CreateGrayLayer(
                   ElementCompositionPreview::GetElementVisual(element)
                       .Compositor())
             : nullptr);
}

// Read on a worker thread, because the GPU driver can take a while to answer.
struct Stats {
    std::atomic<float> cpu, cpuGhz, cpuTemp{-1};
    std::atomic<float> gpu{-1}, gpuGhz{-1}, gpuTemp{-1};  // -1: unknown
    std::atomic<float> ram, ramTotal, vram, vramTotal;
    std::atomic<float> gpuWatts{-1}, gpuFan{-1}, vramGhz{-1}, commit, commitTotal;
    std::atomic<float> processes, fastestGhz, diskActive, received;
    std::atomic<bool> wantTop;  // Listing processes only pays off while shown
    std::atomic<float> netDown, netUp, diskRead, diskWrite;  // Bytes per second
    std::atomic<float> disk, diskTotal, diskTemp{-1};
} g_stats;
HANDLE g_statsThread, g_statsStop;
std::atomic<bool> g_attached;

struct TopApp {
    std::wstring name;
    float value;
};
std::mutex g_topMutex;
std::vector<TopApp> g_topCpu, g_topRam;

// SYSTEM_PROCESS_INFORMATION, whose public header hides most fields.
struct ProcessEntry {
    ULONG next, threads;
    LONGLONG privateWorkingSet;
    ULONG hardFaults, threadsPeak;
    ULONGLONG cycles;
    LONGLONG created, user, kernel;
    USHORT nameBytes, nameCapacity;
    PWSTR name;
    LONG priority;
    HANDLE pid;
};

class TopApps {
   public:
    void Read() {
        using Query_t = LONG(WINAPI*)(int, void*, ULONG, ULONG*);
        static auto query = (Query_t)GetProcAddress(
            GetModuleHandle(L"ntdll.dll"), "NtQuerySystemInformation");
        ULONG needed = 0;
        LONG status;
        while ((status = query(5, m_buffer.data(), (ULONG)m_buffer.size(),
                               &needed)) == (LONG)0xC0000004) {
            m_buffer.resize(needed + 65536);
        }
        if (status < 0) {
            return;
        }
        ULONGLONG now = GetTickCount64();
        // 100 ns units of processor time available since the last reading
        float available = (now - m_lastTick) * 10000.0f *
                          GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        std::map<HANDLE, LONGLONG> times;
        std::map<std::wstring, std::pair<float, float>> apps;
        for (auto p = m_buffer.data();;) {
            auto entry = (const ProcessEntry*)p;
            if (entry->pid) {
                std::wstring name(entry->name ? entry->name : L"",
                                  entry->nameBytes / sizeof(WCHAR));
                CharLowerBuff(name.data(), (DWORD)name.size());
                if (name.ends_with(L".exe")) {
                    name.resize(name.size() - 4);
                }
                auto& app = apps[name];
                LONGLONG time = entry->user + entry->kernel;
                times[entry->pid] = time;
                auto last = m_times.find(entry->pid);
                if (last != m_times.end() && time > last->second) {
                    app.first += (time - last->second) / available * 100;
                }
                app.second += entry->privateWorkingSet / 1073741824.0f;
            }
            if (!entry->next) {
                break;
            }
            p += entry->next;
        }
        std::vector<TopApp> cpu, ram;
        for (auto const& [name, use] : apps) {
            cpu.push_back({name, use.first});
            ram.push_back({name, use.second});
        }
        for (auto list : {&cpu, &ram}) {
            std::ranges::sort(*list, std::greater{}, &TopApp::value);
            list->resize(std::min<size_t>(list->size(), 4));
        }
        if (m_times.empty()) {
            cpu.clear();  // Needs two readings
        }
        m_times = std::move(times);
        m_lastTick = now;
        std::lock_guard lock(g_topMutex);
        g_topCpu = std::move(cpu);
        g_topRam = std::move(ram);
    }

    void Forget() { m_times.clear(); }

   private:
    std::vector<BYTE> m_buffer = std::vector<BYTE>(524288);
    std::map<HANDLE, LONGLONG> m_times;
    ULONGLONG m_lastTick = 0;
};

class Nvml {
   public:
    Nvml() {
        m_module = LoadLibraryEx(L"nvml.dll", nullptr,
                                 LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m_module) {
            return;
        }
        auto get = [&](auto& function, PCSTR name) {
            function = (std::decay_t<decltype(function)>)GetProcAddress(
                m_module, name);
            return function != nullptr;
        };
        int (*init)();
        int (*handle)(unsigned, void**);
        if (get(init, "nvmlInit_v2") && get(m_shutdown, "nvmlShutdown") &&
            get(handle, "nvmlDeviceGetHandleByIndex_v2") &&
            get(m_usage, "nvmlDeviceGetUtilizationRates") &&
            get(m_memory, "nvmlDeviceGetMemoryInfo") &&
            get(m_temperature, "nvmlDeviceGetTemperature") &&
            get(m_clock, "nvmlDeviceGetClockInfo") && init() == 0) {
            m_started = true;
            get(m_power, "nvmlDeviceGetPowerUsage");
            get(m_fan, "nvmlDeviceGetFanSpeed");
            if (handle(0, &m_device) != 0) {
                m_device = nullptr;
            }
        }
    }

    ~Nvml() {
        if (m_started) {
            m_shutdown();
        }
        if (m_module) {
            FreeLibrary(m_module);
        }
    }

    bool Read() {
        unsigned usage[2], temperature, clock;
        unsigned long long memory[3];  // total, free, used
        if (!m_device || m_usage(m_device, usage) != 0 ||
            m_memory(m_device, memory) != 0 ||
            m_temperature(m_device, 0, &temperature) != 0 ||
            m_clock(m_device, 0, &clock) != 0) {
            return false;
        }
        g_stats.gpu = (float)usage[0];
        g_stats.gpuTemp = (float)temperature;
        g_stats.gpuGhz = clock / 1000.0f;
        g_stats.vramTotal = memory[0] / 1073741824.0f;
        g_stats.vram = memory[2] / 1073741824.0f;
        unsigned extra;
        if (m_power && m_power(m_device, &extra) == 0) {
            g_stats.gpuWatts = extra / 1000.0f;
        }
        if (m_fan && m_fan(m_device, &extra) == 0) {
            g_stats.gpuFan = (float)extra;
        }
        if (m_clock(m_device, 2, &extra) == 0) {
            g_stats.vramGhz = extra / 1000.0f;
        }
        return true;
    }

   private:
    HMODULE m_module = nullptr;
    bool m_started = false;
    void* m_device = nullptr;
    int (*m_shutdown)() = nullptr;
    int (*m_usage)(void*, unsigned*) = nullptr;
    int (*m_memory)(void*, unsigned long long*) = nullptr;
    int (*m_temperature)(void*, int, unsigned*) = nullptr;
    int (*m_clock)(void*, int, unsigned*) = nullptr;
    int (*m_power)(void*, unsigned*) = nullptr;
    int (*m_fan)(void*, unsigned*) = nullptr;
};

// What Windows itself knows about a GPU of any brand: load and memory.
class GpuCounters {
   public:
    GpuCounters() {
        winrt::com_ptr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) {
            return;
        }
        winrt::com_ptr<IDXGIAdapter1> adapter;
        for (UINT i = 0; factory->EnumAdapters1(i, adapter.put()) == S_OK;
             i++) {
            DXGI_ADAPTER_DESC1 info;
            if (SUCCEEDED(adapter->GetDesc1(&info)) &&
                !(info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                (m_luid.empty() || info.DedicatedVideoMemory > m_dedicated)) {
                m_dedicated = info.DedicatedVideoMemory;
                m_total = info.DedicatedVideoMemory;
                // Built-in graphics have next to no memory of their own
                m_shares = m_total < 1073741824;
                if (m_shares) {
                    m_total = info.SharedSystemMemory;
                }
                wchar_t luid[40];
                swprintf_s(luid, L"luid_0x%08X_0x%08X",
                           (unsigned)info.AdapterLuid.HighPart,
                           (unsigned)info.AdapterLuid.LowPart);
                m_luid = luid;
            }
            adapter = nullptr;
        }
        if (m_luid.empty() ||
            PdhOpenQuery(nullptr, 0, &m_query) != ERROR_SUCCESS) {
            m_query = nullptr;
            return;
        }
        PdhAddEnglishCounter(m_query,
                             L"\\GPU Engine(*)\\Utilization Percentage", 0,
                             &m_engines);
        PdhAddEnglishCounter(m_query,
                             m_shares ? L"\\GPU Adapter Memory(*)\\Shared Usage"
                                      : L"\\GPU Adapter Memory(*)\\Dedicated Usage",
                             0, &m_memory);
        PdhCollectQueryData(m_query);
    }

    ~GpuCounters() {
        if (m_query) {
            PdhCloseQuery(m_query);
        }
    }

    bool Read() {
        if (!m_query || PdhCollectQueryData(m_query) != ERROR_SUCCESS) {
            return false;
        }
        bool found = false;
        double used = 0;
        ForEach(m_memory, [&](std::wstring_view, double value) {
            found = true;
            used += value;
        });
        if (!found) {
            return false;
        }
        // Every program has its own share of every engine. Like Task Manager,
        // add those up per engine and show the busiest engine.
        std::map<std::wstring, double, std::less<>> engines;
        ForEach(m_engines, [&](std::wstring_view name, double value) {
            engines[std::wstring(name.substr(name.find(L"luid_")))] += value;
        });
        double load = 0;
        for (auto const& [name, value] : engines) {
            load = std::max(load, value);
        }
        g_stats.gpu = (float)std::clamp(load, 0.0, 100.0);
        g_stats.vram = (float)(used / 1073741824);
        g_stats.vramTotal = (float)(m_total / 1073741824.0);
        for (auto unknown : {&g_stats.gpuGhz, &g_stats.gpuTemp,
                             &g_stats.gpuWatts, &g_stats.gpuFan,
                             &g_stats.vramGhz}) {
            *unknown = -1;
        }
        return true;
    }

   private:
    void ForEach(PDH_HCOUNTER counter, auto use) {
        DWORD size = 0, count = 0;
        if (!counter ||
            PdhGetFormattedCounterArray(counter,
                                        PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                        &size, &count, nullptr) !=
                (PDH_STATUS)PDH_MORE_DATA) {
            return;
        }
        std::vector<BYTE> buffer(size);
        auto items = (PDH_FMT_COUNTERVALUE_ITEM*)buffer.data();
        if (PdhGetFormattedCounterArray(counter,
                                        PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                        &size, &count, items) != ERROR_SUCCESS) {
            return;
        }
        for (DWORD i = 0; i < count; i++) {
            if (StrStrI(items[i].szName, m_luid.c_str()) &&
                (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA ||
                 items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)) {
                use(items[i].szName, items[i].FmtValue.doubleValue);
            }
        }
    }

    PDH_HQUERY m_query = nullptr;
    PDH_HCOUNTER m_engines = nullptr, m_memory = nullptr;
    std::wstring m_luid;
    SIZE_T m_dedicated = 0, m_total = 0;
    bool m_shares = false;
};

// NVIDIA's driver knows the most; other GPUs get Windows' own counters. Both
// stop answering when the driver restarts, so start over now and then.
class Gpu {
   public:
    void Read() {
        if (m_nvml->Read()) {
            m_counters.reset();
            return;
        }
        bool retry = ++m_misses % 30 == 0;
        if (retry) {
            m_nvml.emplace();
        }
        if (!m_counters) {
            m_counters.emplace();
        }
        if (!m_counters->Read()) {
            g_stats.gpu = -1;
            if (retry) {
                m_counters.reset();
            }
        }
    }

   private:
    std::optional<Nvml> m_nvml{std::in_place};
    std::optional<GpuCounters> m_counters;
    int m_misses = 0;
};

// In Celsius, or -1 if the drive does not tell. Asking needs no admin rights.
float ReadDiskTemperature() {
    HANDLE drive = CreateFile(L"\\\\.\\C:", 0,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if (drive == INVALID_HANDLE_VALUE) {
        return -1;
    }
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceTemperatureProperty;
    alignas(STORAGE_TEMPERATURE_DATA_DESCRIPTOR) BYTE buffer[512]{};
    auto& answer = *(STORAGE_TEMPERATURE_DATA_DESCRIPTOR*)buffer;
    DWORD size;
    bool ok = DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query,
                              sizeof(query), buffer, sizeof(buffer), &size,
                              nullptr);
    CloseHandle(drive);
    return ok && answer.InfoCount ? answer.TemperatureInfo[0].Temperature : -1;
}

bool IsRunning(PCWSTR exe) {
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 entry{sizeof(entry)};
    bool found = false;
    for (BOOL more = Process32First(list, &entry); more && !found;
         more = Process32Next(list, &entry)) {
        found = _wcsicmp(entry.szExeFile, exe) == 0;
    }
    CloseHandle(list);
    return found;
}

// Windows does not know the CPU temperature, but HWiNFO writes the readings
// picked under "HWiNFO Gadget" to this key. In Celsius, or -1 without them.
float ReadCpuTemperature(PCWSTR path = L"Software\\HWiNFO64\\VSB") {
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) !=
        ERROR_SUCCESS) {
        return -1;
    }
    FILETIME written{}, now;
    RegQueryInfoKey(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                    nullptr, nullptr, nullptr, nullptr, &written);
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](FILETIME const& time) {
        return ((int64_t)time.dwHighDateTime << 32) | time.dwLowDateTime;
    };
    float result = -1;
    // The values can stay behind when HWiNFO closes. Writing the same value again
    // does not count as a change, so an old key alone proves nothing.
    bool fresh = ticks(now) - ticks(written) < 30 * 10000000LL ||
                 IsRunning(L"HWiNFO64.EXE");
    for (int i = 0; fresh && result < 0; i++) {
        auto read = [&](PCWSTR name, WCHAR(&text)[128]) {
            DWORD size = sizeof(text);
            return RegGetValue(key, nullptr,
                               (name + std::to_wstring(i)).c_str(),
                               RRF_RT_REG_SZ, nullptr, text,
                               &size) == ERROR_SUCCESS;
        };
        WCHAR label[128], value[128];
        if (!read(L"Label", label) || !read(L"Value", value)) {
            break;
        }
        if (StrCmpNI(label, L"CPU", 3) == 0 && wcschr(value, L'\u00B0')) {
            result = (float)_wtof(value);
            if (wcschr(value, L'F')) {
                result = (result - 32) / 1.8f;
            }
        }
    }
    RegCloseKey(key);
    return result;
}

// A taskbar that is already on screen shows the pills only once it lays itself
// out again, so make it: first ask nicely, then add a button for a moment.
void WakeTaskbar() {
    auto waiting = [](DWORD ms) {
        return WaitForSingleObject(g_statsStop, ms) == WAIT_TIMEOUT &&
               !g_attached;
    };
    HWND taskbar;
    if (!waiting(1500) ||
        !(taskbar = FindWindow(L"Shell_TrayWnd", nullptr))) {
        return;
    }
    SendMessageTimeout(taskbar, WM_SETTINGCHANGE, 0,
                       (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 1000,
                       nullptr);
    if (!waiting(700)) {
        return;
    }
    Wh_Log(L"Adding a button");
    HWND button = CreateWindowEx(WS_EX_APPWINDOW | WS_EX_NOACTIVATE, L"Static",
                                 L"Slosh", WS_POPUP, -32000, -32000, 1, 1,
                                 nullptr, nullptr, nullptr, nullptr);
    ShowWindow(button, SW_SHOWNOACTIVATE);
    for (int i = 0; i < 20 && waiting(50); i++) {
        MSG message;
        while (PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessage(&message);
        }
    }
    DestroyWindow(button);
}

DWORD WINAPI StatsThread(void*) {
    WakeTaskbar();
    Gpu gpu;
    TopApps topApps;
    ULONGLONG lastTick = GetTickCount64();
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER usage = nullptr, performance = nullptr, frequency = nullptr;
    PDH_HCOUNTER netDown = nullptr, netUp = nullptr;
    PDH_HCOUNTER diskRead = nullptr, diskWrite = nullptr, diskIdle = nullptr;
    PDH_HCOUNTER cores = nullptr;
    if (PdhOpenQuery(nullptr, 0, &query) == ERROR_SUCCESS) {
        auto add = [&](PCWSTR counter, PDH_HCOUNTER* result) {
            PdhAddEnglishCounter(query, counter, 0, result);
        };
        add(L"\\Processor Information(_Total)\\% Processor Utility", &usage);
        add(L"\\Processor Information(_Total)\\% Processor Performance",
            &performance);
        add(L"\\Processor Information(_Total)\\Processor Frequency",
            &frequency);
        add(L"\\Network Interface(*)\\Bytes Received/sec", &netDown);
        add(L"\\Network Interface(*)\\Bytes Sent/sec", &netUp);
        add(L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec", &diskRead);
        add(L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec", &diskWrite);
        add(L"\\PhysicalDisk(_Total)\\% Idle Time", &diskIdle);
        add(L"\\Processor Information(*)\\% Processor Performance", &cores);
        PdhCollectQueryData(query);
    }
    auto value = [](PDH_HCOUNTER counter) {
        PDH_FMT_COUNTERVALUE result{};
        return counter && PdhGetFormattedCounterValue(
                              counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                              nullptr, &result) == ERROR_SUCCESS
                   ? (float)result.doubleValue
                   : 0.0f;
    };
    // Virtual adapters repeat the real one's traffic, so take the busiest
    // instead of adding them up.
    auto busiest = [](PDH_HCOUNTER counter) {
        DWORD size = 0, count = 0;
        double best = 0;
        if (counter && PdhGetFormattedCounterArray(
                           counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size,
                           &count, nullptr) ==
                           (PDH_STATUS)PDH_MORE_DATA) {
            std::vector<BYTE> buffer(size);
            auto items = (PDH_FMT_COUNTERVALUE_ITEM*)buffer.data();
            if (PdhGetFormattedCounterArray(
                    counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count,
                    items) == ERROR_SUCCESS) {
                for (DWORD i = 0; i < count; i++) {
                    best = std::max(best, items[i].FmtValue.doubleValue);
                }
            }
        }
        return (float)best;
    };
    while (WaitForSingleObject(g_statsStop, g_settings.statsInterval) == WAIT_TIMEOUT) {
        if (!g_settings.stats) {
            continue;
        }
        if (query && PdhCollectQueryData(query) == ERROR_SUCCESS) {
            g_stats.cpu = std::clamp(value(usage), 0.0f, 100.0f);
            g_stats.cpuGhz = value(performance) * value(frequency) / 100000;
            g_stats.netDown = busiest(netDown);
            g_stats.netUp = busiest(netUp);
            g_stats.fastestGhz = busiest(cores) * value(frequency) / 100000;
            g_stats.diskActive = std::clamp(100 - value(diskIdle), 0.0f, 100.0f);
            ULONGLONG now = GetTickCount64();
            g_stats.received =
                g_stats.received + g_stats.netDown * (now - lastTick) / 1000;
            lastTick = now;
            g_stats.diskRead = value(diskRead);
            g_stats.diskWrite = value(diskWrite);
        }
        MEMORYSTATUSEX memory{sizeof(memory)};
        if (GlobalMemoryStatusEx(&memory)) {
            g_stats.ramTotal = memory.ullTotalPhys / 1073741824.0f;
            g_stats.ram =
                (memory.ullTotalPhys - memory.ullAvailPhys) / 1073741824.0f;
        }
        PERFORMANCE_INFORMATION info{sizeof(info)};
        if (GetPerformanceInfo(&info, sizeof(info))) {
            float pagesPerGb = 1073741824.0f / info.PageSize;
            g_stats.commit = info.CommitTotal / pagesPerGb;
            g_stats.commitTotal = info.CommitLimit / pagesPerGb;
            g_stats.processes = (float)info.ProcessCount;
        }
        ULARGE_INTEGER diskTotal, diskFree;
        if (GetDiskFreeSpaceEx(L"C:\\", nullptr, &diskTotal, &diskFree)) {
            g_stats.diskTotal = diskTotal.QuadPart / 1073741824.0f;
            g_stats.disk =
                (diskTotal.QuadPart - diskFree.QuadPart) / 1073741824.0f;
        }
        g_stats.cpuTemp = ReadCpuTemperature();
        gpu.Read();
        if (g_stats.wantTop) {
            g_stats.diskTemp = ReadDiskTemperature();
            topApps.Read();
        } else {
            topApps.Forget();
        }
    }
    if (query) {
        PdhCloseQuery(query);
    }
    return 0;
}

// The song Windows considers current, read on a worker thread because every
// answer comes from the playing app.
struct Song {
    bool on = false, playing = false;
    winrt::hstring title, artist;
    wss::IRandomAccessStream art{nullptr};
    int artVersion = 0;
};
std::mutex g_mediaMutex;
Song g_media;
std::atomic<int> g_mediaVersion;
enum { kNothing, kPrevious, kToggle, kNext, kOpen };
std::atomic<float> g_songAt{-1};  // How far the song is, 0 to 1; -1: unknown
std::atomic<int> g_mediaCommand;
HANDLE g_mediaThread, g_mediaWake;

// A stuck app must not hold up this thread, which Explorer waits for.
auto WaitFor(auto const& operation) {
    if (operation.wait_for(std::chrono::seconds(2)) !=
        wf::AsyncStatus::Completed) {
        operation.Cancel();
        throw winrt::hresult_error(E_ABORT);
    }
    return operation.GetResults();
}

std::wstring GetText(IPropertyStore* store, PROPERTYKEY const& key) {
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring text;
    if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR) {
        text = value.pwszVal;
    }
    PropVariantClear(&value);
    return text;
}

// Brings the playing app to the front. Apps name themselves with an app ID or
// with their file name, so compare whatever a window reveals.
void OpenPlayer(std::wstring const& id, std::wstring const& title) {
    constexpr PROPERTYKEY kTarget = {
        {0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}},
        2};
    struct Search {
        std::wstring const &id, &title;
        std::wstring path;
        HWND best = nullptr;
    } search{id, title};
    winrt::com_ptr<IShellItem2> item;
    std::wstring shellPath = L"shell:AppsFolder\\" + id;
    if (SUCCEEDED(SHCreateItemFromParsingName(shellPath.c_str(), nullptr,
                                              IID_PPV_ARGS(item.put())))) {
        winrt::com_ptr<IPropertyStore> store;
        if (SUCCEEDED(item->GetPropertyStore(GPS_DEFAULT,
                                             IID_PPV_ARGS(store.put())))) {
            search.path = GetText(store.get(), kTarget);
        }
    }
    EnumWindows(
        [](HWND hWnd, LPARAM param) -> BOOL {
            constexpr PROPERTYKEY kAppId = {
                {0x9f4c2855, 0x9f79, 0x4b39, {0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}},
                5};
            auto& s = *(Search*)param;
            WCHAR text[512];
            if (!IsWindowVisible(hWnd) || GetWindow(hWnd, GW_OWNER) ||
                !GetWindowText(hWnd, text, ARRAYSIZE(text))) {
                return TRUE;
            }
            bool match = false;
            winrt::com_ptr<IPropertyStore> store;
            if (SUCCEEDED(SHGetPropertyStoreForWindow(
                    hWnd, IID_PPV_ARGS(store.put())))) {
                match = _wcsicmp(GetText(store.get(), kAppId).c_str(),
                                 s.id.c_str()) == 0;
            }
            DWORD pid = 0;
            GetWindowThreadProcessId(hWnd, &pid);
            HANDLE process =
                match ? nullptr
                      : OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                    pid);
            if (process) {
                WCHAR name[MAX_PATH];
                UINT32 length = ARRAYSIZE(name);
                match = GetApplicationUserModelId(process, &length, name) ==
                            ERROR_SUCCESS &&
                        _wcsicmp(name, s.id.c_str()) == 0;
                DWORD size = ARRAYSIZE(name);
                if (!match &&
                    QueryFullProcessImageName(process, 0, name, &size)) {
                    match = _wcsicmp(name, s.path.c_str()) == 0 ||
                            _wcsicmp(PathFindFileName(name), s.id.c_str()) == 0;
                }
                CloseHandle(process);
            }
            if (!match) {
                return TRUE;
            }
            if (!s.best) {
                s.best = hWnd;
            }
            // Browsers can have many windows; take the one showing the song.
            if (StrStrI(text, s.title.c_str())) {
                s.best = hWnd;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&search);
    if (search.best) {
        if (IsIconic(search.best)) {
            ShowWindowAsync(search.best, SW_RESTORE);
        }
        SetForegroundWindow(search.best);
    } else if (item) {  // Hidden in the tray, for example
        ShellExecute(nullptr, L"open", shellPath.c_str(), nullptr, nullptr,
                     SW_SHOWNORMAL);
    }
}

class MediaReader {
   public:
    // Nothing to show if the app keeps failing to answer
    void Failed() {
        if (++m_failures % 3 == 0) {
            m_manager = nullptr;  // Its service may have restarted
            g_songAt = -1;
            Publish({});
        }
    }

    void Run() {
        int command = g_mediaCommand.exchange(kNothing);
        Song now;
        float at = -1;
        if (g_settings.nowPlaying) {
            if (!m_manager) {
                m_manager = WaitFor(
                    wmc::GlobalSystemMediaTransportControlsSessionManager::
                        RequestAsync());
            }
            if (auto session = m_manager.GetCurrentSession()) {
                if (command == kOpen) {
                    std::wstring title;
                    {
                        std::lock_guard lock(g_mediaMutex);
                        title = g_media.title;
                    }
                    OpenPlayer(std::wstring(session.SourceAppUserModelId()),
                               title);
                } else if (command) {
                    WaitFor(command == kToggle ? session.TryTogglePlayPauseAsync()
                            : command == kNext ? session.TrySkipNextAsync()
                                               : session.TrySkipPreviousAsync());
                    Sleep(150);
                }
                Read(session, now);
                if (now.on) {
                    at = Progress(session, now.playing);
                }
            }
        }
        m_failures = 0;
        g_songAt = at;
        Publish(now);
    }

   private:
    static void Publish(Song const& now) {
        std::lock_guard lock(g_mediaMutex);
        if (now.on != g_media.on || now.playing != g_media.playing ||
            now.title != g_media.title || now.artist != g_media.artist ||
            now.artVersion != g_media.artVersion) {
            g_media = now;
            g_mediaVersion++;
        }
    }

    // Apps report the position now and then, so add the time since.
    static float Progress(
        wmc::GlobalSystemMediaTransportControlsSession const& session,
        bool playing) {
        auto timeline = session.GetTimelineProperties();
        auto length = timeline.EndTime() - timeline.StartTime();
        if (length.count() <= 0) {
            return -1;
        }
        auto at = timeline.Position() - timeline.StartTime();
        auto since = winrt::clock::now() - timeline.LastUpdatedTime();
        if (playing && since.count() > 0 && since < length) {
            auto rate = session.GetPlaybackInfo().PlaybackRate();
            at += wf::TimeSpan(
                (int64_t)(since.count() * (rate ? rate.Value() : 1.0)));
        }
        return std::clamp((float)at.count() / length.count(), 0.0f, 1.0f);
    }

    void Read(wmc::GlobalSystemMediaTransportControlsSession const& session,
              Song& now) {
        using Status =
            wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus;
        auto status = session.GetPlaybackInfo().PlaybackStatus();
        auto song = WaitFor(session.TryGetMediaPropertiesAsync());
        if (!song || song.Title().empty() ||
            (status != Status::Playing && status != Status::Paused)) {
            return;
        }
        now.on = true;
        now.playing = status == Status::Playing;
        now.title = song.Title();
        now.artist = song.Artist();
        auto key = now.title + L"\n" + now.artist;
        if (key != m_key) {
            m_key = key;
            m_art = nullptr;
            m_artVersion++;
            m_artTries = 4;  // Apps often send the picture after the title
        }
        if (m_artTries > 0) {
            m_artTries--;
            LoadArt(song.Thumbnail());
        }
        now.art = m_art;
        now.artVersion = m_artVersion;
    }

    void LoadArt(wss::IRandomAccessStreamReference const& source) {
        if (!source) {
            return;
        }
        auto from = WaitFor(source.OpenReadAsync());
        if (!from.Size() || (m_art && m_art.Size() == from.Size())) {
            return;
        }
        wss::InMemoryRandomAccessStream copy;
        WaitFor(wss::RandomAccessStream::CopyAsync(from, copy));
        m_art = copy;
        m_artVersion++;
    }

    wmc::GlobalSystemMediaTransportControlsSessionManager m_manager{nullptr};
    winrt::hstring m_key;
    wss::IRandomAccessStream m_art{nullptr};
    int m_artVersion = 0, m_artTries = 0, m_failures = 0;
};

DWORD WINAPI MediaThread(void*) {
    winrt::init_apartment();
    {
        MediaReader reader;
        HANDLE events[] = {g_statsStop, g_mediaWake};
        do {
            try {
                reader.Run();
            } catch (winrt::hresult_error const& e) {
                Wh_Log(L"Media error %08X", (unsigned)e.code());
                reader.Failed();
            }
        } while (WaitForMultipleObjects(2, events, FALSE, 700) !=
                 WAIT_OBJECT_0);
    }
    winrt::uninit_apartment();
    return 0;
}

struct Item {
    FrameworkElement element{nullptr};
    float left;
    float right;
    bool blob;  // The hover blob may rest here.
    bool tray;
};

struct Target {
    float left;
    float right;
    bool tray;
    bool operator==(Target const&) const = default;
};

class Pills {
   public:
    winrt::weak_ref<FrameworkElement> frame;

    bool Attach(FrameworkElement const& frameElement) {
        auto root = FindChild(frameElement, L"RootGrid");
        if (!root) {
            return false;
        }
        m_repeater = FindChild(root, L"TaskbarFrameRepeater");
        m_host = FindChild(root, L"BackgroundControl");
        if (!m_repeater || !m_host) {
            return false;
        }

        frame = frameElement;
        FrameworkElement top = frameElement;
        while (auto parent = Media::VisualTreeHelper::GetParent(top)
                                 .try_as<FrameworkElement>()) {
            top = parent;
        }
        m_top = top;

        m_compositor =
            ElementCompositionPreview::GetElementVisual(m_host).Compositor();
        m_props = m_compositor.CreatePropertySet();
        for (auto name : {L"F", L"SL", L"SR", L"L", L"R", L"Trail", L"TL",
                          L"TR", L"TTrail", L"BL", L"BR", L"BW", L"Press", L"GL",
                          L"GR", L"S0", L"S1", L"S2", L"S3", L"S4", L"S5", L"SW",
                          L"O", L"DA", L"DB", L"ML", L"MR", L"MP"}) {
            m_props.InsertScalar(name, 0);
        }

        auto container = m_compositor.CreateContainerVisual();
        container.RelativeSizeAdjustment({1, 1});
        BuildBackground(container);

        m_blobBrush = m_compositor.CreateColorBrush(g_settings.hover);
        auto blob = m_compositor.CreateShapeVisual();
        blob.RelativeSizeAdjustment({1, 1});
        blob.Shapes().Append(CreatePill(
            BlobLeft() + L" + p.Press", L"(" + BlobWidth() + L" - 2 * p.Press)",
            BlobHeight(), 0, m_blobBrush));
        container.Children().InsertAtTop(blob);

        ElementCompositionPreview::SetElementChildVisual(m_host, container);
        m_overlay = m_compositor.CreateContainerVisual();
        m_overlay.RelativeSizeAdjustment({1, 1});
        m_accents = m_compositor.CreateContainerVisual();
        m_overlay.Children().InsertAtTop(m_accents);
        ElementCompositionPreview::SetElementChildVisual(top, m_overlay);
        Guard([&] { ApplyGrayscale(); });
        Guard([&] { BuildStats(root.as<Controls::Panel>()); });
        Guard([&] { BuildDots(root.as<Controls::Panel>()); });
        Guard([&] { BuildMedia(root.as<Controls::Panel>()); });

        m_moved = winrt::box_value(PointerEventHandler(
            [this](auto&&, PointerRoutedEventArgs const& e) {
                Guard([&] { OnMoved(e); });
            }));
        m_exited = winrt::box_value(PointerEventHandler(
            [this](auto&&, PointerRoutedEventArgs const&) {
                Guard([&] { OnExited(); });
            }));
        m_pressed = winrt::box_value(PointerEventHandler(
            [this](auto&&, PointerRoutedEventArgs const& e) {
                Guard([&] {
                    OnMoved(e);
                    SetPressed(true);
                    auto point = e.GetCurrentPoint(m_host);
                    if (!point.Properties().IsLeftButtonPressed()) {
                        return;
                    }
                    if (OverStats()) {
                        m_panelOpen ? ClosePanel() : OpenPanel();
                    } else if (OverDots()) {
                        GoToDesktop(point.Position().Y);
                    } else if (int button = MediaButtonAt(m_pointerX)) {
                        g_mediaCommand = button;
                        SetEvent(g_mediaWake);
                    }
                });
            }));
        m_released = winrt::box_value(PointerEventHandler(
            [this](auto&&, PointerRoutedEventArgs const&) {
                Guard([&] { SetPressed(false); });
            }));
        m_wheel = winrt::box_value(PointerEventHandler(
            [this](auto&&, PointerRoutedEventArgs const& e) {
                Guard([&] { OnWheel(e); });
            }));
        // Buttons mark pointer events handled, so ask for handled ones too.
        top.AddHandler(UIElement::PointerMovedEvent(), m_moved, true);
        top.AddHandler(UIElement::PointerExitedEvent(), m_exited, true);
        top.AddHandler(UIElement::PointerPressedEvent(), m_pressed, true);
        top.AddHandler(UIElement::PointerReleasedEvent(), m_released, true);
        top.AddHandler(UIElement::PointerCaptureLostEvent(), m_released, true);
        top.AddHandler(UIElement::PointerWheelChangedEvent(), m_wheel, true);

        // XAML can skip move and exit events when a popup covered the cursor.
        InitTimer(m_leaveTimer, 50, [this] {
            if (auto x = CursorOnTaskbar()) {
                PointTo(*x * m_width);
            } else {
                OnExited();
            }
        });
        // Focus is briefly nowhere while switching apps; don't dart to Start.
        InitTimer(m_homeTimer, 180, [this] {
            m_homeTimer.Stop();
            m_homeIsStart = true;
            UpdateBlob();
        });
        InitTimer(m_flightTimer, kFlightMs, [this] { Arrive(); });
        InitTimer(m_launchTimer, g_settings.slingshotDelay, [this] {
            m_launchTimer.Stop();
            m_mayLaunch = true;
            UpdateBlob();
            m_mayLaunch = false;
        });

        InitTimer(m_statsTimer, g_settings.statsInterval, [this] { Tick(); });
        m_statsTimer.Start();
        // The empty bar behind the stats reports no pointer movement.
        InitTimer(m_enterTimer, 80, [this] {
            ReadDesktops();
            if (m_mediaVersion != g_mediaVersion) {
                ShowMedia();
            }
            ShowProgress();
            if (m_hovering || (!m_statsVisible && !m_mediaVisible)) {
                return;
            }
            auto x = CursorOnTaskbar();
            auto within = [&](bool visible, float left, float width) {
                return x && visible && *x * m_width >= left &&
                       *x * m_width <= left + width;
            };
            if (within(m_statsVisible, m_statsLeft, m_statsWidth) ||
                within(m_mediaVisible, m_mediaLeft, kMediaWidth)) {
                m_hovering = true;
                m_leaveTimer.Start();
                PointTo(*x * m_width);
            }
        });
        m_enterTimer.Start();
        InitTimer(m_dismissTimer, 30, [this] { DismissPanel(); });
        InitTimer(m_closeTimer, 230, [this] {
            m_closeTimer.Stop();
            m_popup.IsOpen(false);
        });

        m_layoutToken = frameElement.LayoutUpdated(
            [this](auto&&, auto&&) { Guard([&] { Update(); }); });

        Guard([&] { Update(); });
        return true;
    }

    void Detach() {
        SetSearchOpen(false);
        RemovePanel();  // Needs its timer, which is released below
        for (auto timer : {&m_leaveTimer, &m_homeTimer, &m_flightTimer,
                           &m_launchTimer, &m_statsTimer,
                           &m_dismissTimer, &m_closeTimer, &m_enterTimer}) {
            timer->Stop();
            *timer = nullptr;
        }
        if (auto f = frame.get()) {
            f.LayoutUpdated(m_layoutToken);
        }
        if (auto top = m_top.get()) {
            top.RemoveHandler(UIElement::PointerMovedEvent(), m_moved);
            top.RemoveHandler(UIElement::PointerExitedEvent(), m_exited);
            top.RemoveHandler(UIElement::PointerPressedEvent(), m_pressed);
            top.RemoveHandler(UIElement::PointerReleasedEvent(), m_released);
            top.RemoveHandler(UIElement::PointerCaptureLostEvent(), m_released);
            top.RemoveHandler(UIElement::PointerWheelChangedEvent(), m_wheel);
        }
        ElementCompositionPreview::SetElementChildVisual(m_host, nullptr);
        if (m_statsPanel) {
            uint32_t index;
            if (m_statsParent.Children().IndexOf(m_statsPanel, index)) {
                m_statsParent.Children().RemoveAt(index);
            }
            if (m_dots && m_statsParent.Children().IndexOf(m_dots, index)) {
                m_statsParent.Children().RemoveAt(index);
            }
            if (m_media && m_statsParent.Children().IndexOf(m_media, index)) {
                m_statsParent.Children().RemoveAt(index);
            }
        }
        if (auto top = m_top.get()) {
            ElementCompositionPreview::SetElementChildVisual(top, nullptr);
        }
        while (!m_rounded.empty()) {
            if (auto icon = m_rounded.back().element.get()) {
                SetRound(icon, 0, 1);
            } else {
                m_rounded.pop_back();
            }
        }
        for (auto const& weak : m_scaled) {
            if (auto element = weak.get()) {
                auto visual = ElementCompositionPreview::GetElementVisual(element);
                visual.StopAnimation(L"Scale");
                visual.Scale({1, 1, 1});
            }
        }
    }

    void ApplySettings() {
        m_launchTimer.Interval(
            std::chrono::milliseconds(g_settings.slingshotDelay));
        Guard([&] { RoundIcons(); });
        Guard([&] { ApplyGrayscale(); });
        m_blobBrush.Color(g_settings.hover);
        m_pillBrush.Color(g_settings.pill);
        if (m_progressBrush) {
            m_progressBrush.Color(g_settings.accent);
        }
        m_statsTimer.Interval(
            std::chrono::milliseconds(g_settings.statsInterval));
        Guard([&] {
            ClosePanel();
            RemovePanel();
            m_shown.clear();  // Redraws the bars and dots in the new color
            DrawDots();
            Update();
        });
    }

    // Windows draws its own search box over ours while search is open, slightly
    // lower, so hide our outline to avoid seeing two.
    void SetSearchOpen(bool open) {
        Guard([&] {
            for (auto const& item : m_items) {
                if (item.blob) {
                    continue;
                }
                if (auto box = FindNamed(item.element, L"BackgroundElement")) {
                    ElementCompositionPreview::GetElementVisual(box).Opacity(
                        open ? 0.0f : 1.0f);
                }
            }
        });
    }

    void OnFocusMaybeChanged() {
        Guard([&] { UpdateBlob(); });
    }

   private:
    template <typename F>
    static void Guard(F&& f) {
        try {
            f();
        } catch (winrt::hresult_error const& e) {
            Wh_Log(L"Error %08X: %s", (unsigned)e.code(), e.message().c_str());
        }
    }

    template <typename F>
    static void InitTimer(DispatcherTimer const& timer, int ms, F f) {
        timer.Interval(std::chrono::milliseconds(ms));
        timer.Tick([f](auto&&, auto&&) { Guard(f); });
    }

    // The two edges can cross while bouncing, so never get thinner than this.
    static std::wstring BlobWidth() {
        return L"Max(Abs(p.BR - p.BL), p.BW * 0.6)";
    }

    static std::wstring BlobLeft() {
        return L"(p.BL + p.BR - " + BlobWidth() + L") / 2";
    }

    static std::wstring BlobHeight() {
        return L"Max(p.F - " + std::to_wstring(2 * kBlobInsetY) +
               L" - Clamp((Abs(p.BR - p.BL) - p.BW) * 0.16, 0, 22) - 2 * p.Press, "
               L"0)";
    }

    // A layer above the whole bar that redraws what is below it without color,
    // so new icons and badges are covered too.
    void ApplyGrayscale() {
        auto top = m_top.get();
        if (!top || g_settings.grayscale == m_grayscale) {
            return;
        }
        if (g_settings.grayscale) {
            m_grayLayer = CreateGrayLayer(m_compositor);
            m_overlay.Children().InsertAtBottom(m_grayLayer);
        } else {
            m_overlay.Children().Remove(m_grayLayer);
        }
        m_grayscale = g_settings.grayscale;
    }

    // Everything pill-colored, blurred together and re-sharpened: shapes that
    // come close grow a liquid neck, while the fill stays perfectly flat.
    void BuildBackground(wuc::ContainerVisual const& container) {
        std::wstring full = L"(p.F - " + std::to_wstring(2 * kPillInsetY);
        // Trail chases the moving edge; their gap is how stretched a pill is.
        auto thinned = [&](PCWSTR edge, PCWSTR trail) {
            return full + L" - Min(Abs(p." + edge + L" - p." + trail +
                   L") * 0.14, 7))";
        };

        m_pillBrush = m_compositor.CreateColorBrush(g_settings.pill);
        m_shapes = m_compositor.CreateShapeVisual();
        auto shapes = m_shapes.Shapes();
        shapes.Append(CreatePill(L"p.SL", L"Max(p.SR - p.SL, 0)", full + L")",
                                 1, m_pillBrush));
        shapes.Append(CreatePill(L"p.L", L"Max(p.R - p.L, 0)",
                                 thinned(L"R", L"Trail"), 1, m_pillBrush));
        shapes.Append(CreatePill(L"p.TL", L"Max(p.TR - p.TL, 0)",
                                 thinned(L"TL", L"TTrail"), 1, m_pillBrush));
        shapes.Append(CreatePill(L"p.GL", L"Max(p.GR - p.GL, 0)", full + L")",
                                 1, m_pillBrush));
        shapes.Append(CreatePill(L"p.ML", L"Max(p.MR - p.ML, 0)", full + L")",
                                 1, m_pillBrush));
        // Travels around the blob so there is always background under it.
        shapes.Append(CreatePill(BlobLeft() + L" - 4",
                                 L"(" + BlobWidth() + L" + 8)",
                                 L"(" + BlobHeight() + L" + 8)", 1,
                                 m_pillBrush));

        try {
            m_surface = m_compositor.CreateVisualSurface();
            m_surface.SourceVisual(m_shapes);
            m_gooVisual = m_compositor.CreateSpriteVisual();
            m_gooVisual.Brush(CreateGooBrush());

            // The effect's output overflows its color range, so only use its
            // alpha, as a mask over the flat color.
            m_maskSurface = m_compositor.CreateVisualSurface();
            m_maskSurface.SourceVisual(m_gooVisual);
            auto fill = m_compositor.CreateMaskBrush();
            fill.Source(m_pillBrush);
            fill.Mask(CreateSurfaceBrush(m_maskSurface));
            m_fillVisual = m_compositor.CreateSpriteVisual();
            m_fillVisual.Brush(fill);
            container.Children().InsertAtBottom(m_fillVisual);
        } catch (winrt::hresult_error const& e) {
            Wh_Log(L"No goo effect %08X, using plain shapes",
                   (unsigned)e.code());
            m_fillVisual = nullptr;
            m_shapes.Offset({-kGooPadX, -kGooPadY, 0});
            container.Children().InsertAtBottom(m_shapes);
        }
    }

    static winrt::Windows::UI::Color Gray(uint8_t shade, uint8_t alpha = 255) {
        return {alpha, shade, shade, shade};
    }

    // Drawn above the gray layer, so it keeps its color
    wuc::ShapeVisual AddAccent(wfn::float2 size, std::wstring const& left) {
        auto visual = m_compositor.CreateShapeVisual();
        visual.Size(size);
        auto follow = m_compositor.CreateExpressionAnimation(L"Vector3(" + left +
                                                             L", 0, 0)");
        follow.SetReferenceParameter(L"p", m_props);
        visual.StartAnimation(L"Offset", follow);
        m_accents.Children().InsertAtTop(visual);
        return visual;
    }

    static Controls::TextBlock AddText(Controls::Canvas const& parent,
                                       float x,
                                       float y,
                                       float size,
                                       float width,
                                       uint8_t shade,
                                       TextAlignment alignment) {
        Controls::TextBlock text;
        text.FontSize(size);
        text.Width(width);
        text.TextAlignment(alignment);
        text.Foreground(Media::SolidColorBrush(Gray(shade)));
        Controls::Canvas::SetLeft(text, x);
        Controls::Canvas::SetTop(text, y);
        parent.Children().Append(text);
        return text;
    }

    // The text and bars ride on the left edge of the stats pill.
    void BuildStats(Controls::Panel const& parent) {
        WCHAR pinned[128];
        Wh_GetStringValue(L"pinned", pinned, ARRAYSIZE(pinned));
        m_pinned = ParseCards(pinned);
        std::erase_if(m_pinned, [](size_t i) { return !kCards[i].pinWidth; });
        if (m_pinned.empty()) {
            m_pinned = {kCpu, kGpu, kRam, kVram};
        }
        WCHAR side[16];
        Wh_GetStringValue(L"bars", side, ARRAYSIZE(side));
        for (int i = 0; i < (int)ARRAYSIZE(kBarSides); i++) {
            if (wcscmp(side, kBarSides[i]) == 0) {
                m_barSide = i;
            }
        }

        Controls::Canvas panel;
        panel.IsHitTestVisible(false);
        panel.HorizontalAlignment(HorizontalAlignment::Left);
        panel.VerticalAlignment(VerticalAlignment::Top);
        panel.Height(48);

        m_statsBars = m_compositor.CreateShapeVisual();
        m_statsBars.Size({1000, 200});
        ElementCompositionPreview::SetElementChildVisual(panel, m_statsBars);
        ElementCompositionPreview::SetIsTranslationEnabled(panel, true);
        auto visual = ElementCompositionPreview::GetElementVisual(panel);
        auto follow =
            m_compositor.CreateExpressionAnimation(L"Vector3(p.GL, 0, 0)");
        follow.SetReferenceParameter(L"p", m_props);
        visual.StartAnimation(L"Translation", follow);
        visual.Opacity(0);

        m_levels = AddAccent({1000, 200}, L"p.GL");
        m_levels.Opacity(0);

        parent.Children().Append(panel);
        m_statsParent = parent;
        m_statsPanel = panel;
    }

    void AddBar(wuc::ShapeVisual const& target,
                float x,
                float width,
                std::wstring const& level,
                winrt::Windows::UI::Color color) {
        auto geometry = m_compositor.CreateRoundedRectangleGeometry();
        auto bind = [&](PCWSTR property, std::wstring const& expression) {
            auto animation = m_compositor.CreateExpressionAnimation(expression);
            animation.SetReferenceParameter(L"p", m_props);
            geometry.StartAnimation(property, animation);
        };
        float thickness = kStatBarWidth;
        if (BarsUpright()) {
            std::wstring height = L"Clamp(" + level + L", 0, 1) * " +
                                  std::to_wstring(kStatBarHeight);
            bind(L"Offset", L"Vector2(" + std::to_wstring(x) + L", (p.F + " +
                                std::to_wstring(kStatBarHeight) + L") / 2 - " +
                                height + L")");
            bind(L"Size", L"Vector2(" + std::to_wstring(kStatBarWidth) +
                              L", " + height + L")");
        } else {
            thickness = kStatBarThin;
            geometry.Offset({x, m_barSide == kBarBelow ? 41.0f : 8.0f});
            bind(L"Size", L"Vector2(Clamp(" + level + L", 0, 1) * " +
                              std::to_wstring(width) + L", " +
                              std::to_wstring(kStatBarThin) + L")");
        }
        geometry.CornerRadius({thickness / 2, thickness / 2});
        auto shape = m_compositor.CreateSpriteShape(geometry);
        shape.FillBrush(m_compositor.CreateColorBrush(color));
        target.Shapes().Append(shape);
    }

    bool BarsUpright() const {
        return m_barSide == kBarLeft || m_barSide == kBarRight;
    }

    float CellWidth(size_t card) const {
        return kCards[card].pinWidth +
               (BarsUpright() ? kStatBarGap + kStatBarWidth : 0);
    }

    void BuildCells() {
        m_statsPanel.Children().Clear();
        m_statsBars.Shapes().Clear();
        m_levels.Shapes().Clear();
        m_statsPanel.Width(m_statsWidth);
        Set(L"SW", m_statsWidth);
        float line1 = 9, line2 = 26;
        if (!BarsUpright()) {
            line1 = m_barSide == kBarBelow ? 6 : 13;
            line2 = line1 + 16;
        }
        float x = kStatPad;
        for (size_t i : m_shown) {
            auto const& card = kCards[i];
            float textX =
                m_barSide == kBarLeft ? x + kStatBarWidth + kStatBarGap : x;
            float barX =
                m_barSide == kBarRight ? x + card.pinWidth + kStatBarGap : x;
            auto add = [&](float y, float size, uint8_t shade,
                           TextAlignment alignment) {
                return AddText(m_statsPanel, textX, y, size, card.pinWidth,
                               shade, alignment);
            };
            add(line1, 12, 0x9A, TextAlignment::Left).Text(card.label);
            m_statValues[i] = add(line1, 12, 0xFF, TextAlignment::Right);
            m_statValues[i].FontWeight(
                winrt::Windows::UI::Text::FontWeights::SemiBold());
            m_statDetails[i] = add(line2, 11, 0x9A, TextAlignment::Left);
            AddBar(m_statsBars, barX, card.pinWidth, L"1", Gray(0x55));
            AddBar(m_levels, barX, card.pinWidth,
                   std::wstring(L"p.") + card.level, g_settings.accent);
            x += CellWidth(i) + kStatCellGap;
        }
    }

    void ShowBarSide() {
        m_barsLabel.Text(std::wstring(L"bars: ") + kBarSides[m_barSide]);
    }

    void NextBarSide() {
        m_barSide = (m_barSide + 1) % ARRAYSIZE(kBarSides);
        Wh_SetStringValue(L"bars", kBarSides[m_barSide]);
        ShowBarSide();
        m_shown.clear();  // Forces a rebuild
        Update();
    }

    // Now playing

    void BuildMedia(Controls::Panel const& parent) {
        Controls::Canvas panel;
        panel.IsHitTestVisible(false);
        panel.HorizontalAlignment(HorizontalAlignment::Left);
        panel.VerticalAlignment(VerticalAlignment::Top);
        panel.Width(kMediaWidth);
        panel.Height(48);
        ElementCompositionPreview::SetIsTranslationEnabled(panel, true);
        auto visual = ElementCompositionPreview::GetElementVisual(panel);
        auto follow = m_compositor.CreateExpressionAnimation(
            L"Vector3((p.ML + p.MR) / 2 - " + std::to_wstring(kMediaWidth / 2) +
            L", 0, 0)");
        follow.SetReferenceParameter(L"p", m_props);
        visual.StartAnimation(L"Translation", follow);
        visual.Opacity(0);

        auto icon = [&](float x, float y, float width, float size,
                        PCWSTR glyph) {
            auto text =
                AddText(panel, x, y, size, width, 0xE6, TextAlignment::Center);
            text.FontFamily(Media::FontFamily(L"Segoe Fluent Icons"));
            text.Text(glyph);
            return text;
        };
        for (bool picture : {false, true}) {
            Shapes::Ellipse circle;
            circle.Width(kArtSize);
            circle.Height(kArtSize);
            Controls::Canvas::SetLeft(circle, 10);
            Controls::Canvas::SetTop(circle, 10);
            panel.Children().Append(circle);
            if (picture) {
                m_art = circle;
            } else {
                circle.Fill(Media::SolidColorBrush(Gray(0x3A)));
                icon(10, 19, kArtSize, 14, L"\uE8D6");
            }
        }
        m_mediaTitle = AddText(panel, kMediaText, 9, 12, kMediaTextWidth, 0xFF,
                               TextAlignment::Left);
        m_mediaTitle.FontWeight(
            winrt::Windows::UI::Text::FontWeights::SemiBold());
        m_mediaArtist = AddText(panel, kMediaText, 26, 11, kMediaTextWidth,
                                0x9A, TextAlignment::Left);
        for (auto const& text : {m_mediaTitle, m_mediaArtist}) {
            text.TextTrimming(TextTrimming::CharacterEllipsis);
        }
        for (int i = 0; i < 3; i++) {
            m_mediaButtons[i] =
                icon(kMediaButtons + i * kMediaButtonWidth, 18,
                     kMediaButtonWidth, 16,
                     i == 0 ? L"\uF8AC" : i == 1 ? L"\uF5B0" : L"\uF8AD");
        }
        m_progressTrack = Shapes::Rectangle();
        m_progressTrack.Width(kMediaTextWidth);
        m_progressTrack.Height(kProgressHeight);
        m_progressTrack.RadiusX(kProgressHeight / 2);
        m_progressTrack.RadiusY(kProgressHeight / 2);
        m_progressTrack.Fill(Media::SolidColorBrush(Gray(0x55)));
        m_progressTrack.Opacity(0);
        Controls::Canvas::SetLeft(m_progressTrack, kMediaText);
        Controls::Canvas::SetTop(m_progressTrack, kProgressTop);
        panel.Children().Append(m_progressTrack);

        m_progress = AddAccent({kMediaTextWidth, 200},
                               L"(p.ML + p.MR) / 2 - " +
                                   std::to_wstring(kMediaWidth / 2 - kMediaText));
        m_progress.Opacity(0);
        auto bar = m_compositor.CreateRoundedRectangleGeometry();
        bar.Offset({0, kProgressTop});
        bar.CornerRadius({kProgressHeight / 2, kProgressHeight / 2});
        auto grow = m_compositor.CreateExpressionAnimation(
            L"Vector2(Clamp(p.MP, 0, 1) * " + std::to_wstring(kMediaTextWidth) +
            L", " + std::to_wstring(kProgressHeight) + L")");
        grow.SetReferenceParameter(L"p", m_props);
        bar.StartAnimation(L"Size", grow);
        auto shape = m_compositor.CreateSpriteShape(bar);
        m_progressBrush = m_compositor.CreateColorBrush(g_settings.accent);
        shape.FillBrush(m_progressBrush);
        m_progress.Shapes().Append(shape);

        parent.Children().Append(panel);
        m_media = panel;
    }

    void ShowProgress() {
        float at = g_songAt;
        if (!m_progress || !m_mediaVisible || at == m_songAt) {
            return;
        }
        m_songAt = at;
        m_progressTrack.Opacity(at < 0 ? 0 : 1);
        Spring(L"MP", std::max(at, 0.0f), {.periodMs = 80, .damping = 1});
    }

    void ShowMedia() {
        if (!m_media) {
            return;
        }
        Song media;
        {
            std::lock_guard lock(g_mediaMutex);
            media = g_media;
            m_mediaVersion = g_mediaVersion;
        }
        m_mediaOn = media.on;
        if (media.on) {  // Otherwise keep the old text while it fades out
            m_mediaTitle.Text(media.title);
            m_mediaArtist.Text(media.artist);
            m_mediaButtons[1].Text(media.playing ? L"\uF8AE" : L"\uF5B0");
            if (media.artVersion != m_artVersion) {
                m_artVersion = media.artVersion;
                m_art.Fill(nullptr);
                if (media.art) {
                    Media::Imaging::BitmapImage image;
                    image.DecodePixelWidth(96);
                    image.SetSourceAsync(media.art.CloneStream());
                    Media::ImageBrush brush;
                    brush.ImageSource(image);
                    brush.Stretch(Media::Stretch::UniformToFill);
                    m_art.Fill(brush);
                }
            }
        }
        Update();
    }

    int MediaButtonAt(float x) const {
        float at = (x - m_mediaLeft - kMediaButtons) / kMediaButtonWidth;
        if (!m_mediaVisible || x < m_mediaLeft || at >= 3) {
            return kNothing;
        }
        return at < 0 ? kOpen : kPrevious + (int)at;
    }

    // In the middle of the screen, or as close as the other pills allow
    void PlaceMedia() {
        if (!m_media || m_trayRight == 0) {
            return;
        }
        float from = m_right + kPillGap;
        float to = (m_statsVisible ? m_statsLeft : m_trayLeft) - kPillGap;
        bool visible =
            g_settings.nowPlaying && m_mediaOn && to - from >= kMediaWidth;
        if (visible) {
            float left = std::clamp((m_width - kMediaWidth) / 2, from,
                                    to - kMediaWidth);
            if (!m_mediaVisible) {  // Grows from its middle
                Set(L"ML", left + kMediaWidth / 2);
                Set(L"MR", left + kMediaWidth / 2);
            }
            if (!m_mediaVisible || left != m_mediaLeft) {
                Spring(L"ML", left, {.periodMs = 65});
                Spring(L"MR", left + kMediaWidth, {.periodMs = 65});
                m_mediaLeft = left;
            }
        } else if (m_mediaVisible) {
            Spring(L"ML", m_mediaLeft + kMediaWidth / 2, {.damping = 1});
            Spring(L"MR", m_mediaLeft + kMediaWidth / 2, {.damping = 1});
        }
        if (visible != m_mediaVisible) {
            m_mediaVisible = visible;
            for (auto const& visual :
                 {ElementCompositionPreview::GetElementVisual(m_media),
                  m_progress.as<wuc::Visual>()}) {
                Fade(visual, visible ? 1 : 0, visible ? 250 : 80,
                     visible ? 120 : 0);
            }
        }
        if (visible) {  // The song itself opens its app
            m_items.push_back({m_art, m_mediaLeft + 4,
                               m_mediaLeft + kMediaButtons - 4, true, false});
        }
        for (int i = 0; visible && i < 3; i++) {
            float left = m_mediaLeft + kMediaButtons + i * kMediaButtonWidth;
            m_items.push_back({m_mediaButtons[i], left,
                               left + kMediaButtonWidth, true, false});
        }
    }

    // Virtual desktops, as dots at the end of the app pill

    void BuildDots(Controls::Panel const& parent) {
        Controls::Canvas panel;
        panel.IsHitTestVisible(false);
        panel.HorizontalAlignment(HorizontalAlignment::Left);
        panel.VerticalAlignment(VerticalAlignment::Top);
        m_dotShapes = m_compositor.CreateShapeVisual();
        m_dotShapes.Size({20, 200});
        ElementCompositionPreview::SetElementChildVisual(panel, m_dotShapes);
        ElementCompositionPreview::SetIsTranslationEnabled(panel, true);
        auto follow = m_compositor.CreateExpressionAnimation(
            L"Vector3(p.R - " + std::to_wstring(kDotCenter + 10) + L", 0, 0)");
        follow.SetReferenceParameter(L"p", m_props);
        ElementCompositionPreview::GetElementVisual(panel).StartAnimation(
            L"Translation", follow);
        m_activeDot = AddAccent(
            {20, 200}, L"p.R - " + std::to_wstring(kDotCenter + 10));
        parent.Children().Append(panel);
        m_dots = panel;
    }

    float DotStep() const { return std::min(10.0f, 36.0f / (m_desktops - 1)); }

    // From the middle of the bar
    float DotY(int index) const {
        return (index - (m_desktops - 1) / 2.0f) * DotStep();
    }

    void DrawDots() {
        m_dotShapes.Shapes().Clear();
        m_activeDot.Shapes().Clear();
        if (m_desktops < 2) {
            return;
        }
        float size = std::max(std::min(6.0f, DotStep() - 2), 1.0f);
        auto add = [&](wuc::ShapeVisual const& target, std::wstring const& top,
                       std::wstring const& length,
                       winrt::Windows::UI::Color color) {
            auto geometry = m_compositor.CreateRoundedRectangleGeometry();
            auto bind = [&](PCWSTR property, std::wstring const& expression) {
                auto animation =
                    m_compositor.CreateExpressionAnimation(expression);
                animation.SetReferenceParameter(L"p", m_props);
                geometry.StartAnimation(property, animation);
            };
            std::wstring half = std::to_wstring(size / 2);
            bind(L"Offset", L"Vector2(10 - " + half + L", p.F / 2 + " + top +
                                L" - " + half + L")");
            bind(L"Size", L"Vector2(" + std::to_wstring(size) + L", " + length +
                              L" + " + std::to_wstring(size) + L")");
            geometry.CornerRadius({size / 2, size / 2});
            auto shape = m_compositor.CreateSpriteShape(geometry);
            shape.FillBrush(m_compositor.CreateColorBrush(color));
            target.Shapes().Append(shape);
        };
        for (int i = 0; i < m_desktops; i++) {
            add(m_dotShapes, L"(" + std::to_wstring(DotY(i)) + L")", L"0",
                Gray(0x6E));
        }
        // Stretches between the dots while it moves
        add(m_activeDot, L"Min(p.DA, p.DB)", L"Abs(p.DA - p.DB)",
            g_settings.accent);
    }

    // Windows has no public event for this, but keeps the registry current.
    void ReadDesktops() {
        constexpr PCWSTR kKey =
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\"
            L"VirtualDesktops";
        GUID ids[64], current;
        DWORD size = sizeof(ids), currentSize = sizeof(current);
        if (!m_dots ||
            RegGetValue(HKEY_CURRENT_USER, kKey, L"VirtualDesktopIDs",
                        RRF_RT_REG_BINARY, nullptr, ids, &size) ||
            RegGetValue(HKEY_CURRENT_USER, kKey, L"CurrentVirtualDesktop",
                        RRF_RT_REG_BINARY, nullptr, &current, &currentSize)) {
            return;
        }
        int count = size / sizeof(GUID), active = 0;
        while (active < count && ids[active] != current) {
            active++;
        }
        if (active == count ||
            (count == m_desktops && active == m_desktop)) {
            return;
        }
        bool rebuild = count != m_desktops;
        m_desktops = count;
        m_desktop = active;
        if (rebuild) {
            DrawDots();
            Update();
        }
        if (count > 1) {
            Spring(L"DA", DotY(active), {.periodMs = 40});
            Spring(L"DB", DotY(active), {.periodMs = 75});
        }
    }

    bool OverDots() const {
        return m_desktops > 1 && m_pointerX <= m_right &&
               m_pointerX >= m_right - kDotCenter - 10;
    }

    void GoToDesktop(float y) {
        SwitchDesktop((int)std::lround((y - m_height / 2) / DotStep() +
                                       (m_desktops - 1) / 2.0f));
    }

    // Presses Ctrl+Win+arrow, the only supported way to switch.
    void SwitchDesktop(int wanted) {
        wanted = std::clamp(wanted, 0, m_desktops - 1);
        WORD arrow = wanted > m_desktop ? VK_RIGHT : VK_LEFT;
        std::vector<INPUT> keys;
        auto key = [&](WORD code, DWORD flags) {
            INPUT input{.type = INPUT_KEYBOARD};
            input.ki.wVk = code;
            input.ki.dwFlags = flags;
            keys.push_back(input);
        };
        for (int i = std::abs(wanted - m_desktop); i > 0; i--) {
            key(VK_CONTROL, 0);
            key(VK_LWIN, KEYEVENTF_EXTENDEDKEY);
            key(arrow, KEYEVENTF_EXTENDEDKEY);
            key(arrow, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP);
            key(VK_LWIN, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP);
            key(VK_CONTROL, KEYEVENTF_KEYUP);
        }
        if (!keys.empty()) {
            SendInput((UINT)keys.size(), keys.data(), sizeof(INPUT));
        }
    }

    void TogglePin(size_t card) {
        auto it = std::ranges::find(m_pinned, card);
        if (it == m_pinned.end()) {
            m_pinned.push_back(card);
        } else if (m_pinned.size() > 1) {  // An empty pill can't be clicked
            m_pinned.erase(it);
        }
        std::wstring list;
        for (size_t i : m_pinned) {
            list += std::wstring(kCards[i].label) + L";";
        }
        Wh_SetStringValue(L"pinned", list.c_str());
        ScaleTo(m_cards[card].root, 1, 0.94f);
        ShowPins();
        Update();
        ShowStats();
    }

    void ShowPins() {
        for (size_t i : g_settings.panelCards) {
            if (kCards[i].pinWidth) {
                bool on = std::ranges::find(m_pinned, i) != m_pinned.end();
                m_cards[i].pin.Opacity(on ? 1 : 0);
            }
        }
    }

    struct Card {
        Controls::Border root{nullptr};
        Controls::TextBlock value{nullptr};
        std::array<Controls::TextBlock, 5> names{nullptr, nullptr, nullptr,
                                                 nullptr, nullptr};
        std::array<Controls::TextBlock, 5> rows{nullptr, nullptr, nullptr,
                                                nullptr, nullptr};
        Shapes::Ellipse pin{nullptr};
        winrt::event_token tapped;
        Shapes::Path line{nullptr}, area{nullptr};
        Controls::Canvas graph{nullptr};
    };

    void RemovePanel() {
        if (!m_popup) {
            return;
        }
        m_closeTimer.Stop();
        m_taskManager.Tapped(m_taskManagerToken);
        m_barsLabel.Tapped(m_barsToken);
        for (auto& card : m_cards) {
            if (card.root) {
                card.root.Tapped(card.tapped);
            }
            card = {};
        }
        m_popup.IsOpen(false);
        m_popup.Child(nullptr);
        m_popup = nullptr;
    }

    void BuildPanel() {
        // Two cards per row, as tall as the taller one.
        auto const& order = g_settings.panelCards;
        auto rowHeight = [&](size_t position) {
            size_t first = position - position % 2;
            float height = CardHeight(order[first]);
            if (first + 1 < order.size()) {
                height = std::max(height, CardHeight(order[first + 1]));
            }
            return height;
        };
        m_panelHeight = 2 * kPanelPad + kPanelHeader - kCardGap;
        for (size_t i = 0; i < order.size(); i += 2) {
            m_panelHeight += rowHeight(i) + kCardGap;
        }

        // Room on the left and top, so the bouncing background is not cut.
        Controls::Canvas surface;
        surface.Width(kPanelRoom + kPanelWidth);
        surface.Height(kPanelRoom + m_panelHeight);

        Controls::Canvas backdrop;
        auto geometry = m_compositor.CreateRoundedRectangleGeometry();
        auto bind = [&](PCWSTR property, std::wstring const& expression) {
            auto animation = m_compositor.CreateExpressionAnimation(expression);
            animation.SetReferenceParameter(L"p", m_props);
            geometry.StartAnimation(property, animation);
        };
        // Starts as wide as the stats pill and grows up and to the left.
        std::wstring width = L"Lerp(p.SW, " + std::to_wstring(kPanelWidth) +
                             L", Clamp(p.O, 0, 1.2))";
        std::wstring height = L"(" + std::to_wstring(m_panelHeight) +
                              L" * Clamp(p.O, 0, 1.06))";
        bind(L"Offset",
             L"Vector2(" + std::to_wstring(kPanelRoom + kPanelWidth) + L" - " +
                 width + L", " + std::to_wstring(kPanelRoom + m_panelHeight) +
                 L" - " + height + L")");
        bind(L"Size", L"Vector2(" + width + L", " + height + L")");
        std::wstring radius = L"Min(24, " + height + L" / 2)";
        bind(L"CornerRadius", L"Vector2(" + radius + L", " + radius + L")");
        auto shape = m_compositor.CreateSpriteShape(geometry);
        shape.FillBrush(m_pillBrush);
        auto background = m_compositor.CreateShapeVisual();
        background.Size(
            {kPanelRoom + kPanelWidth, kPanelRoom + m_panelHeight});
        background.Shapes().Append(shape);
        ElementCompositionPreview::SetElementChildVisual(backdrop, background);
        surface.Children().Append(backdrop);

        m_content = Controls::Canvas();
        Controls::Canvas::SetLeft(m_content, kPanelRoom);
        Controls::Canvas::SetTop(m_content, kPanelRoom);
        surface.Children().Append(m_content);

        auto semibold = winrt::Windows::UI::Text::FontWeights::SemiBold();
        AddText(m_content, kPanelPad + 6, 14, 14, 200, 0xFF,
                TextAlignment::Left)
            .Text(L"telemetry");
        AddText(m_content, kPanelPad + 80, 15, 12, 180, 0x8A,
                TextAlignment::Left)
            .Text(L"click a card to pin it");
        m_taskManager = AddText(m_content, kPanelWidth - kPanelPad - 126, 15,
                                12, 120, 0x9A, TextAlignment::Right);
        m_taskManager.Text(L"task manager");
        m_taskManagerToken = m_taskManager.Tapped([this](auto&&, auto&&) {
            ShellExecute(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr,
                         SW_SHOWNORMAL);
            Guard([&] { ClosePanel(); });
        });

        m_barsLabel = AddText(m_content, kPanelPad + 222, 15, 12, 90, 0x9A,
                              TextAlignment::Left);
        ShowBarSide();
        m_barsToken = m_barsLabel.Tapped(
            [this](auto&&, auto&&) { Guard([&] { NextBarSide(); }); });

        float inner = kCardWidth - 2 * kCardPad;
        float y = kPanelPad + kPanelHeader;
        for (size_t position = 0; position < order.size(); position++) {
            size_t i = order[position];
            auto const& spec = kCards[i];
            auto& card = m_cards[i];
            Controls::Canvas body;
            card.root = Controls::Border();
            card.root.Width(kCardWidth);
            card.root.Height(rowHeight(position));
            card.root.CornerRadius({16, 16, 16, 16});
            card.root.Background(Media::SolidColorBrush(Gray(0x2C)));
            card.root.Child(body);
            Controls::Canvas::SetLeft(
                card.root,
                kPanelPad + (position % 2) * (kCardWidth + kCardGap));
            Controls::Canvas::SetTop(card.root, y);
            m_content.Children().Append(card.root);
            ElementCompositionPreview::SetIsTranslationEnabled(card.root, true);
            card.tapped = card.root.Tapped([this, i](auto&&, auto&&) {
                if (kCards[i].pinWidth) {
                    Guard([&] { TogglePin(i); });
                }
            });
            if (position % 2) {
                y += rowHeight(position) + kCardGap;
            }

            card.pin = Shapes::Ellipse();
            card.pin.Width(6);
            card.pin.Height(6);
            card.pin.Fill(Media::SolidColorBrush(g_settings.accent));
            card.pin.Opacity(0);
            Controls::Canvas::SetLeft(card.pin, kCardPad + 32);
            Controls::Canvas::SetTop(card.pin, 19);
            body.Children().Append(card.pin);

            AddText(body, kCardPad, 12, 13, 80, 0x9A, TextAlignment::Left)
                .Text(spec.label);
            card.value = AddText(body, kCardPad, 9, 16, inner, 0xFF,
                                 TextAlignment::Right);
            card.value.FontWeight(semibold);

            bool graph = i < kGraphCount;
            float top = graph ? 40 + kGraphHeight + 8 : 40;
            for (int row = 0; row < spec.rowCount; row++, top += 17) {
                card.names[row] = AddText(body, kCardPad, top, 12, 120, 0x9A,
                                          TextAlignment::Left);
                card.names[row].TextTrimming(TextTrimming::CharacterEllipsis);
                card.names[row].Text(spec.rows[row]);
                card.rows[row] = AddText(body, kCardPad, top, 12, inner, 0xE0,
                                         TextAlignment::Right);
            }
            if (!graph) {
                continue;
            }

            Controls::Canvas window;
            window.Width(inner);
            window.Height(kGraphHeight);
            Media::RectangleGeometry clip;
            clip.Rect({0, 0, inner, kGraphHeight});
            window.Clip(clip);
            Controls::Canvas::SetLeft(window, kCardPad);
            Controls::Canvas::SetTop(window, 40);
            body.Children().Append(window);
            card.graph = Controls::Canvas();
            window.Children().Append(card.graph);
            ElementCompositionPreview::SetIsTranslationEnabled(card.graph,
                                                               true);
            card.area = Shapes::Path();
            auto shade = g_settings.accent;
            shade.A = 0x26;
            card.area.Fill(Media::SolidColorBrush(shade));
            card.graph.Children().Append(card.area);
            card.line = Shapes::Path();
            card.line.Stroke(Media::SolidColorBrush(g_settings.accent));
            card.line.StrokeThickness(1.5);
            card.graph.Children().Append(card.line);

        }
        ShowPins();

        m_popup = Controls::Primitives::Popup();
        m_popup.XamlRoot(m_host.XamlRoot());
        m_popup.ShouldConstrainToRootBounds(false);
        m_popup.Child(surface);
    }

    bool OverStats() const {
        return m_statsVisible && m_pointerX >= m_statsLeft &&
               m_pointerX <= m_statsLeft + m_statsWidth;
    }

    void Fade(UIElement const& element, float to, int ms, int delayMs = 0) {
        Fade(ElementCompositionPreview::GetElementVisual(element), to, ms,
             delayMs);
    }

    void Fade(wuc::Visual const& visual, float to, int ms, int delayMs = 0) {
        auto fade = m_compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(1, to);
        fade.Duration(std::chrono::milliseconds(ms));
        fade.DelayTime(std::chrono::milliseconds(delayMs));
        visual.StartAnimation(L"Opacity", fade);
    }

    void OpenPanel() {
        if (!m_popup) {
            BuildPanel();
        }
        m_closeTimer.Stop();
        // The pill inset keeps the same gap above the bar as beside the pills.
        m_popup.HorizontalOffset(m_statsLeft + m_statsWidth - kPanelWidth -
                                 kPanelRoom);
        m_popup.VerticalOffset(-m_panelHeight - kPanelRoom - 6);
        m_popup.IsOpen(true);
        m_panelOpen = true;
        g_stats.wantTop = true;
        m_dismissTimer.Start();

        Spring(L"O", 1, {.periodMs = 55, .damping = 0.72f});
        ElementCompositionPreview::GetElementVisual(m_content).Opacity(0);
        Fade(m_content, 1, 160, 60);
        auto const& order = g_settings.panelCards;
        for (size_t at = 0; at < order.size() && AnimationsEnabled(); at++) {
            // Cards rise in from the bottom row up, out of the pill.
            size_t i = order[at];
            int delay = 40 + 35 * (int)((order.size() - 1 - at) / 2);
            auto visual =
                ElementCompositionPreview::GetElementVisual(m_cards[i].root);
            auto rise = m_compositor.CreateSpringVector3Animation();
            rise.InitialValue(wfn::float3{0, 46, 0});
            rise.FinalValue(wfn::float3{0, 0, 0});
            rise.DampingRatio(0.7f);
            rise.Period(std::chrono::milliseconds(55));
            rise.DelayTime(std::chrono::milliseconds(delay));
            rise.DelayBehavior(
                wuc::AnimationDelayBehavior::SetInitialValueBeforeDelay);
            visual.StartAnimation(L"Translation", rise);
        }
        ShowPanel(false);
        UpdateBlob();
    }

    void ClosePanel() {
        if (!m_panelOpen) {
            return;
        }
        m_panelOpen = false;
        g_stats.wantTop = false;
        m_dismissTimer.Stop();
        Fade(m_content, 0, 80);
        Spring(L"O", 0, {.periodMs = 34, .damping = 1});
        m_closeTimer.Start();
        UpdateBlob();
    }

    // Closes on Esc or a click anywhere else. The popup never takes focus, so
    // it gets no event for either.
    void DismissPanel() {
        auto down = [](int key) { return GetAsyncKeyState(key) & 0x8000; };
        if (!m_statsVisible || down(VK_ESCAPE)) {
            ClosePanel();
            return;
        }
        if (!down(VK_LBUTTON) && !down(VK_RBUTTON) && !down(VK_MBUTTON)) {
            return;
        }
        POINT point;
        RECT bar;
        HWND hWnd = FindWindow(L"Shell_TrayWnd", nullptr);
        if (!GetCursorPos(&point) || !GetWindowRect(hWnd, &bar)) {
            return;
        }
        float scale = GetDpiForWindow(hWnd) / 96.0f;
        float x = (point.x - bar.left) / scale;
        float y = (point.y - bar.top) / scale;
        float right = m_statsLeft + m_statsWidth;
        bool onPill = y >= 0 && x >= m_statsLeft && x <= right;
        bool onPanel = y < 0 && y >= -m_panelHeight - 6 &&
                       x >= right - kPanelWidth && x <= right;
        if (!onPill && !onPanel) {
            ClosePanel();
        }
    }

    // A smooth curve through the samples that keeps flowing left: it is drawn
    // one step ahead and slides into place until the next sample arrives.
    void DrawGraph(size_t index, float top, bool slide) {
        auto const& history = m_history[index];
        auto& card = m_cards[index];
        float width = kCardWidth - 2 * kCardPad;
        float step = width / (kHistory - 2);
        std::vector<wf::Point> points;
        for (size_t i = 0; i < history.size(); i++) {
            float level = top > 0 ? std::clamp(history[i] / top, 0.0f, 1.0f) : 0;
            points.push_back({width - (history.size() - 1 - i) * step,
                              kGraphHeight - 1.5f - level * (kGraphHeight - 4)});
        }
        if (points.size() < 2) {
            return;
        }
        auto build = [&](bool filled) {
            Media::PolyBezierSegment curve;
            for (size_t i = 1; i < points.size(); i++) {
                float middle = (points[i - 1].X + points[i].X) / 2;
                curve.Points().Append({middle, points[i - 1].Y});
                curve.Points().Append({middle, points[i].Y});
                curve.Points().Append(points[i]);
            }
            Media::PathFigure figure;
            figure.StartPoint(points[0]);
            figure.Segments().Append(curve);
            if (filled) {
                for (float x : {points.back().X, points[0].X}) {
                    Media::LineSegment edge;
                    edge.Point({x, kGraphHeight});
                    figure.Segments().Append(edge);
                }
                figure.IsClosed(true);
            }
            Media::PathGeometry geometry;
            geometry.Figures().Append(figure);
            return geometry;
        };
        card.line.Data(build(false));
        card.area.Data(build(true));

        if (slide && AnimationsEnabled()) {
            auto flow = m_compositor.CreateVector3KeyFrameAnimation();
            auto linear = m_compositor.CreateLinearEasingFunction();
            flow.InsertKeyFrame(0, {step, 0, 0});
            flow.InsertKeyFrame(1, {0, 0, 0}, linear);
            flow.Duration(std::chrono::milliseconds(g_settings.statsInterval));
            ElementCompositionPreview::GetElementVisual(card.graph)
                .StartAnimation(L"Translation", flow);
        }
    }

    static std::wstring Format(PCWSTR format, auto... values) {
        wchar_t text[48];
        swprintf_s(text, format, values...);
        return text;
    }

    static std::wstring Rate(float bytes) {
        return bytes >= 1048576 ? Format(L"%.1f mb/s", bytes / 1048576)
                                : Format(L"%.0f kb/s", bytes / 1024);
    }

    static float Share(float used, float total) {
        return total > 0 ? used / total * 100 : 0;
    }

    // Speeds have no maximum, so those graphs scale to their recent peak.
    float GraphTop(size_t i) const {
        if (i != kNet && i != kDisk) {
            return 100;
        }
        float top = 102400;
        for (float sample : m_history[i]) {
            top = std::max(top, sample);
        }
        return top;
    }

    void Remember() {
        float samples[kGraphCount] = {
            g_stats.cpu,
            std::max(g_stats.gpu.load(), 0.0f),
            Share(g_stats.ram, g_stats.ramTotal),
            Share(g_stats.vram, g_stats.vramTotal),
            g_stats.netDown,
            g_stats.diskRead + g_stats.diskWrite};
        for (size_t i = 0; i < kGraphCount; i++) {
            m_history[i].push_back(samples[i]);
            if (m_history[i].size() > kHistory) {
                m_history[i].erase(m_history[i].begin());
            }
        }
        m_peakDown = std::max(m_peakDown, g_stats.netDown.load());
        m_peakUp = std::max(m_peakUp, g_stats.netUp.load());
    }

    static std::wstring Percent(float value) {
        return Format(L"%.0f%%", value);
    }

    static std::wstring Known(PCWSTR format, float value) {
        return value < 0 ? L"\u2013" : Format(format, value);
    }

    static std::wstring Size(float gb) {
        return gb >= 1 ? Format(L"%.1f gb", gb)
                       : Format(L"%.0f mb", gb * 1024);
    }

    static std::wstring Of(float used, float total, PCWSTR format) {
        return Format(format, used, total);
    }

    void ShowPanel(bool slide) {
        auto const& s = g_stats;
        bool gpu = s.gpu >= 0;
        auto fill = [&](size_t i, std::wstring const& value,
                        std::initializer_list<std::wstring> rows) {
            if (!m_cards[i].root) {
                return;
            }
            m_cards[i].value.Text(value);
            size_t row = 0;
            for (auto const& text : rows) {
                m_cards[i].rows[row++].Text(text);
            }
        };
        unsigned minutes = (unsigned)(GetTickCount64() / 60000);
        fill(kCpu, Percent(s.cpu),
             {Format(L"%.2f ghz", s.cpuGhz.load()),
              Format(L"%.2f ghz", s.fastestGhz.load()),
              Format(L"%.0f", s.processes.load()),
              Format(L"%ud %uh %um", minutes / 1440, minutes / 60 % 24,
                     minutes % 60),
              Known(L"%.0f\u00B0", s.cpuTemp)});
        fill(kGpu, gpu ? Percent(s.gpu) : L"no data",
             {Known(L"%.2f ghz", s.gpuGhz), Known(L"%.0f\u00B0", s.gpuTemp),
              Known(L"%.0f w", s.gpuWatts), Known(L"%.0f%%", s.gpuFan)});
        fill(kRam, Percent(Share(s.ram, s.ramTotal)),
             {Of(s.ram, s.ramTotal, L"%.1f/%.0f gb"),
              Of(s.commit, s.commitTotal, L"%.1f/%.0f gb")});
        fill(kVram, gpu ? Percent(Share(s.vram, s.vramTotal)) : L"no data",
             {Of(s.vram, s.vramTotal, L"%.1f/%.0f gb"),
              Known(L"%.2f ghz", s.vramGhz)});
        fill(kNet, Rate(s.netDown),
             {Rate(s.netUp), Size(s.received / 1073741824.0f),
              Rate(m_peakDown), Rate(m_peakUp)});
        fill(kDisk, Percent(Share(s.disk, s.diskTotal)),
             {Of(s.disk, s.diskTotal, L"%.0f/%.0f gb"), Percent(s.diskActive),
              Rate(s.diskRead), Rate(s.diskWrite),
              Known(L"%.0f\u00B0", s.diskTemp)});
        {
            std::lock_guard lock(g_topMutex);
            for (size_t i : {(size_t)kTopCpu, (size_t)kTopRam}) {
                auto const& apps = i == kTopCpu ? g_topCpu : g_topRam;
                for (size_t row = 0; m_cards[i].root && row < 4; row++) {
                    bool known = row < apps.size();
                    m_cards[i].names[row].Text(
                        known ? apps[row].name : std::wstring(row ? L"" : L"measuring"));
                    m_cards[i].rows[row].Text(
                        !known          ? std::wstring()
                        : i == kTopCpu ? Format(L"%.1f%%", apps[row].value)
                                        : Size(apps[row].value));
                }
            }
        }
        for (size_t i = 0; i < kGraphCount; i++) {
            if (m_cards[i].root) {
                DrawGraph(i, GraphTop(i), slide);
            }
        }
    }

    void Tick() {
        if (!g_settings.stats) {
            return;
        }
        Remember();
        ShowStats();
        if (m_panelOpen) {
            ShowPanel(true);
        }
    }

    void ShowStats() {
        if (!m_statsPanel || !m_statsVisible) {
            return;
        }
        auto const& s = g_stats;
        bool gpu = s.gpu >= 0;
        for (size_t i : m_shown) {
            float level = 0;
            std::wstring value, detail = L"no data";
            switch (i) {
                case kCpu:
                    level = s.cpu;
                    detail = s.cpuTemp < 0
                                 ? Format(L"%.2f ghz", s.cpuGhz.load())
                                 : Format(L"%.2f ghz %.0f\u00B0",
                                          s.cpuGhz.load(), s.cpuTemp.load());
                    break;
                case kGpu:
                    if (gpu) {
                        level = s.gpu;
                        detail = s.gpuGhz < 0
                                     ? Size(s.vram)
                                     : Format(L"%.2f ghz %.0f\u00B0",
                                              s.gpuGhz.load(),
                                              s.gpuTemp.load());
                    }
                    break;
                case kRam:
                    level = Share(s.ram, s.ramTotal);
                    detail = Of(s.ram, s.ramTotal, L"%.1f/%.0f gb");
                    break;
                case kVram:
                    if (gpu) {
                        level = Share(s.vram, s.vramTotal);
                        detail = Of(s.vram, s.vramTotal, L"%.1f/%.0f gb");
                    }
                    break;
                case kNet:
                    level = s.netDown / GraphTop(kNet) * 100;
                    value = Rate(s.netDown);
                    detail = L"up " + Rate(s.netUp);
                    break;
                case kDisk:
                    level = Share(s.disk, s.diskTotal);
                    detail = Of(s.disk, s.diskTotal, L"%.0f/%.0f gb");
                    break;
            }
            m_statValues[i].Text(value.empty() ? Percent(level) : value);
            m_statDetails[i].Text(detail);
            Spring(kCards[i].level, level / 100, {.periodMs = 90});
        }
    }

    // Grows out of the tray pill, and flows back into it when the apps need
    // the room.
    void PlaceStats() {
        if (!m_statsPanel || m_trayRight == 0) {
            return;
        }
        // The same gap as between Start and the apps
        float right = m_trayLeft - (m_left - m_startRight);
        float left = m_trayLeft + 30;
        auto shown = m_pinned;
        float width = 0;
        for (; !shown.empty(); shown.pop_back()) {  // Drop what doesn't fit
            width = 2 * kStatPad - kStatCellGap;
            for (size_t i : shown) {
                width += CellWidth(i) + kStatCellGap;
            }
            if (right - width - kPillGap >= m_right) {
                break;
            }
        }
        bool visible = g_settings.stats && !shown.empty();
        if (visible) {
            left = right - width;
            if (shown != m_shown) {
                m_shown = shown;
                m_statsWidth = width;
                BuildCells();
                ShowStats();
            }
        } else {
            right = left + 40;
        }
        if (m_statsLeft == 0) {
            Set(L"GL", m_trayLeft + 30);
            Set(L"GR", m_trayLeft + 70);
        }
        if (left != m_statsLeft || right != m_statsRight) {
            Spring(L"GL", left, {.periodMs = 80});
            Spring(L"GR", right, {.periodMs = 60});
            m_statsLeft = left;
            m_statsRight = right;
        }
        if (visible != m_statsVisible) {
            m_statsVisible = visible;
            auto fade = m_compositor.CreateScalarKeyFrameAnimation();
            fade.InsertKeyFrame(1, visible ? 1.0f : 0.0f);
            fade.Duration(std::chrono::milliseconds(visible ? 350 : 80));
            fade.DelayTime(std::chrono::milliseconds(visible ? 200 : 0));
            ElementCompositionPreview::GetElementVisual(m_statsPanel)
                .StartAnimation(L"Opacity", fade);
            m_levels.StartAnimation(L"Opacity", fade);
            ShowStats();
        }
        if (visible) {
            m_items.push_back({m_statsPanel, left + 5, right - 5, true, true});
        }
    }

    wuc::CompositionBrush CreateGooBrush() {
        constexpr GUID kGaussianBlur = {
            0x1feb6d69,
            0x2fe6,
            0x4ac9,
            {0x8c, 0x58, 0x1d, 0x7f, 0x93, 0xe7, 0xa6, 0xa5}};
        constexpr GUID kColorMatrix = {
            0x921f03d6,
            0x641c,
            0x47df,
            {0x85, 0x2d, 0xb4, 0xbb, 0x61, 0x53, 0xae, 0x11}};
        constexpr float kSigma = 6;
        // The steepest slope of the blurred edge becomes a one pixel ramp.
        constexpr float kGain = kSigma * 2.5066f;

        auto blur = winrt::make<Effect>(
            kGaussianBlur,
            std::vector<wf::IInspectable>{winrt::box_value(kSigma),
                                          winrt::box_value(1u),
                                          winrt::box_value(0u)},
            wuc::CompositionEffectSourceParameter(L"src"));

        float matrix[20] = {};
        matrix[15] = kGain;
        matrix[19] = 0.5f - 0.5f * kGain;
        auto sharpen = winrt::make<Effect>(
            kColorMatrix,
            std::vector<wf::IInspectable>{
                wf::PropertyValue::CreateSingleArray(matrix),
                winrt::box_value(1u), winrt::box_value(true)},
            blur.as<wge::IGraphicsEffectSource>());

        auto brush =
            m_compositor
                .CreateEffectFactory(sharpen.as<wge::IGraphicsEffect>())
                .CreateBrush();
        brush.SetSourceParameter(L"src", CreateSurfaceBrush(m_surface));
        return brush;
    }

    wuc::CompositionSurfaceBrush CreateSurfaceBrush(
        wuc::CompositionVisualSurface const& surface) {
        auto brush = m_compositor.CreateSurfaceBrush(surface);
        brush.Stretch(wuc::CompositionStretch::None);
        brush.HorizontalAlignmentRatio(0);
        brush.VerticalAlignmentRatio(0);
        return brush;
    }

    wuc::CompositionShape CreatePill(std::wstring const& left,
                                     std::wstring const& width,
                                     std::wstring const& height,
                                     int padded,
                                     wuc::CompositionBrush const& brush) {
        auto geometry = m_compositor.CreateRoundedRectangleGeometry();
        auto bind = [&](PCWSTR property, std::wstring const& expression) {
            auto animation = m_compositor.CreateExpressionAnimation(expression);
            animation.SetReferenceParameter(L"p", m_props);
            geometry.StartAnimation(property, animation);
        };
        bind(L"Offset", L"Vector2(" + left + L" + " +
                            std::to_wstring(padded * kGooPadX) +
                            L", (p.F - " + height + L") / 2 + " +
                            std::to_wstring(padded * kGooPadY) + L")");
        bind(L"Size", L"Vector2(" + width + L", " + height + L")");
        std::wstring radius = L"Min(" + width + L", " + height + L") / 2";
        bind(L"CornerRadius", L"Vector2(" + radius + L", " + radius + L")");

        auto shape = m_compositor.CreateSpriteShape(geometry);
        shape.FillBrush(brush);
        return shape;
    }

    struct SpringOptions {
        int periodMs = 55;
        float damping = g_settings.damping;
        float velocity = 0;
        int delayMs = 0;
    };

    void Spring(PCWSTR name, float to, SpringOptions o) {
        if (!AnimationsEnabled()) {
            Set(name, to);
            return;
        }
        auto spring = m_compositor.CreateSpringScalarAnimation();
        spring.FinalValue(to);
        spring.DampingRatio(o.damping);
        spring.Period(std::chrono::milliseconds(o.periodMs));
        if (o.velocity) {
            spring.InitialVelocity(o.velocity);
        }
        spring.DelayTime(std::chrono::milliseconds(o.delayMs));
        m_props.StartAnimation(name, spring);
    }

    void Set(PCWSTR name, float value) {
        m_props.StopAnimation(name);
        m_props.InsertScalar(name, value);
    }

    void ScaleTo(FrameworkElement const& element, float to, float from = 0) {
        if (!AnimationsEnabled()) {
            return;
        }
        auto visual = ElementCompositionPreview::GetElementVisual(element);
        visual.CenterPoint({(float)element.ActualWidth() / 2,
                            (float)element.ActualHeight() / 2, 0});
        auto spring = m_compositor.CreateSpringVector3Animation();
        if (from > 0) {
            spring.InitialValue(wfn::float3{from, from, 1});
        }
        spring.FinalValue(wfn::float3{to, to, 1});
        spring.DampingRatio(g_settings.damping);
        spring.Period(std::chrono::milliseconds(45));
        visual.StartAnimation(L"Scale", spring);

        std::erase_if(m_scaled, [&](auto const& weak) {
            auto e = weak.get();
            return !e || e == element;
        });
        m_scaled.push_back(winrt::make_weak(element));
    }

    struct RoundedIcon {
        winrt::weak_ref<FrameworkElement> element;
        float size;
    };

    static FrameworkElement FindNamed(DependencyObject const& node,
                                      std::wstring_view name) {
        if (auto found = FindChild(node, name)) {
            return found;
        }
        int count = Media::VisualTreeHelper::GetChildrenCount(node);
        for (int i = 0; i < count; i++) {
            if (auto found = FindNamed(
                    Media::VisualTreeHelper::GetChild(node, i), name)) {
                return found;
            }
        }
        return nullptr;
    }

    // Clips an icon to rounded corners; 0.5 of its size is a full circle. Zoom fills the circle for icons whose picture
    // is shorter than it is wide. Zero size removes the clip.
    void SetRound(FrameworkElement const& icon,
                  float size,
                  float zoom,
                  float corner = 0.5f) {
        auto it = std::ranges::find_if(m_rounded, [&](auto const& r) {
            return r.element.get() == icon;
        });
        if (it == m_rounded.end() ? size == 0 : it->size == size) {
            return;
        }
        if (it != m_rounded.end()) {
            m_rounded.erase(it);
        }
        auto visual = ElementCompositionPreview::GetElementVisual(icon);
        if (size == 0) {
            visual.Clip(nullptr);
            visual.Scale({1, 1, 1});
            return;
        }
        wfn::float2 center{(float)icon.ActualWidth() / 2,
                           (float)icon.ActualHeight() / 2};
        float side = size / zoom;
        auto shape = m_compositor.CreateRoundedRectangleGeometry();
        shape.Offset({center.x - side / 2, center.y - side / 2});
        shape.Size({side, side});
        shape.CornerRadius({side * corner, side * corner});
        visual.Clip(m_compositor.CreateGeometricClip(shape));
        visual.CenterPoint({center.x, center.y, 0});
        visual.Scale({zoom, zoom, 1});
        m_rounded.push_back({winrt::make_weak(icon), size});
    }

    void RoundIcons() {
        std::erase_if(m_rounded,
                      [](auto const& r) { return !r.element.get(); });
        auto apply = [&](FrameworkElement const& button, bool round,
                         float zoom, float corner) {
            auto icon = FindNamed(button, L"Icon");
            if (!icon || icon.ActualWidth() <= 0) {
                return;
            }
            float size =
                (float)std::min(icon.ActualWidth(), icon.ActualHeight());
            SetRound(icon, round ? size : 0, zoom, corner);
        };
        if (m_start) {
            // A full circle makes the four panes unrecognizable.
            apply(m_start, IsRoundIcon(L"start"), 1, 0.22f);
        }
        for (auto const& item : m_items) {
            if (item.tray || winrt::get_class_name(item.element) !=
                                 L"Taskbar.TaskListButton") {
                continue;
            }
            auto id =
                Automation::AutomationProperties::GetAutomationId(item.element);
            bool folder = id == L"Appid: Microsoft.Windows.Explorer";
            apply(item.element, IsRoundIcon(id), folder ? 1.3f : 1, 0.5f);
        }
    }

    // Layout

    void ReadApps() {
        m_items.clear();
        m_start = nullptr;
        float base = m_repeater.ActualOffset().x;
        int count = Media::VisualTreeHelper::GetChildrenCount(m_repeater);
        for (int i = 0; i < count; i++) {
            auto child = Media::VisualTreeHelper::GetChild(m_repeater, i)
                             .try_as<FrameworkElement>();
            if (!child || child.ActualWidth() <= 0 ||
                child.Visibility() != Visibility::Visible) {
                continue;
            }
            float x = child.ActualOffset().x;
            if (x < 0) {
                continue;  // Recycled buttons are parked far off-screen.
            }
            auto className = winrt::get_class_name(child);
            bool toggle = className == L"Taskbar.ExperienceToggleButton";
            if (toggle &&
                Automation::AutomationProperties::GetAutomationId(child) ==
                    L"StartButton") {
                m_start = FindChild(child, L"ExperienceToggleButtonRootPanel");
                if (m_start) {
                    m_startLeft = base + x + m_start.ActualOffset().x;
                    m_startRight = m_startLeft + (float)m_start.ActualWidth();
                }
                continue;
            }
            if (className == L"Taskbar.AugmentedEntryPointButton" ||
                (className == L"Taskbar.TaskbarExtensionElement" &&
                 FindTray(child, 3))) {
                continue;
            }
            bool blob = toggle || className == L"Taskbar.TaskListButton" ||
                        className == L"Taskbar.OverflowToggleButton";
            m_items.push_back({child, base + x,
                               base + x + (float)child.ActualWidth(), blob,
                               false});
        }
    }

    static FrameworkElement FindTray(DependencyObject const& node, int depth) {
        int count = Media::VisualTreeHelper::GetChildrenCount(node);
        for (int i = 0; i < count; i++) {
            auto child = Media::VisualTreeHelper::GetChild(node, i)
                             .try_as<FrameworkElement>();
            if (!child) {
                continue;
            }
            if (child.Name() == L"SystemTrayFrameGrid") {
                return child;
            }
            if (depth > 0) {
                if (auto found = FindTray(child, depth - 1)) {
                    return found;
                }
            }
        }
        return nullptr;
    }

    wf::Rect BoundsInBar(FrameworkElement const& element) {
        return element.TransformToVisual(m_host).TransformBounds(
            {0, 0, (float)element.ActualWidth(),
             (float)element.ActualHeight()});
    }

    void ReadTrayItems(DependencyObject const& node) {
        int count = Media::VisualTreeHelper::GetChildrenCount(node);
        for (int i = 0; i < count; i++) {
            auto child = Media::VisualTreeHelper::GetChild(node, i)
                             .try_as<FrameworkElement>();
            if (!child || child.Visibility() != Visibility::Visible) {
                continue;
            }
            auto className = winrt::get_class_name(child);
            if (className == L"SystemTray.OmniButton" ||
                className == L"SystemTray.NotifyIconView" ||
                className == L"SystemTray.ChevronIconView" ||
                className == L"SystemTray.IconView") {
                if (child.ActualWidth() >= 16) {  // Skips "show desktop".
                    auto bounds = BoundsInBar(child);
                    m_items.push_back({child, bounds.X,
                                       bounds.X + bounds.Width, true, true});
                }
            } else {
                ReadTrayItems(child);
            }
        }
    }

    void SpringPill(PCWSTR edge, PCWSTR trail, float to) {
        Spring(edge, to, {});
        Spring(trail, to, {.periodMs = 95, .damping = 1});
    }

    void Update() {
        ReadApps();
        if (m_items.empty() || !m_start) {
            return;
        }

        float left = m_items[0].left;
        float right = m_items[0].right;
        for (auto const& item : m_items) {
            left = std::min(left, item.left);
            right = std::max(right, item.right);
        }
        left -= kPillPadLeft;
        right += kPillPadRight + (m_desktops > 1 ? kDotRoom : 0);

        auto tray = m_tray.get();
        if (!tray && m_trayAttempts < 100) {
            m_trayAttempts++;
            if (auto top = m_top.get()) {
                tray = FindTray(top, 10);
                m_tray = tray;
                Wh_Log(L"Tray %s", tray ? L"found" : L"not found");
            }
        }
        float trayLeft = 0, trayRight = 0;
        if (tray && tray.ActualWidth() > 0) {
            auto bounds = BoundsInBar(tray);
            trayLeft = bounds.X;
            trayRight = bounds.X + bounds.Width;
            ReadTrayItems(tray);
        }

        float height = (float)m_host.ActualHeight();
        float width = (float)m_host.ActualWidth();
        if (height != m_height || width != m_width) {
            m_height = height;
            m_width = width;
            Set(L"F", height);
            wfn::float2 size{width + 2 * kGooPadX, height + 2 * kGooPadY};
            m_shapes.Size(size);
            if (auto top = m_top.get()) {
                auto origin = m_host.TransformToVisual(top).TransformPoint({});
                m_accents.Offset({origin.X, origin.Y, 0});
            }
            if (m_fillVisual) {
                m_surface.SourceSize(size);
                m_gooVisual.Size(size);
                m_maskSurface.SourceSize(size);
                m_fillVisual.Size(size);
                m_fillVisual.Offset({-kGooPadX, -kGooPadY, 0});
            }
        }

        bool first = !m_ready;
        if (first) {
            Set(L"SL", m_startLeft);
            Set(L"SR", m_startRight);
            Set(L"L", left);
            Set(L"R", right);
            Set(L"Trail", right);
        } else {
            if (m_startLeft != m_lastStartLeft) {
                Spring(L"SL", m_startLeft, {});
            }
            if (m_startRight != m_lastStartRight) {
                Spring(L"SR", m_startRight, {});
            }
            if (left != m_left) {
                Spring(L"L", left, {});
            }
            if (right != m_right) {
                SpringPill(L"R", L"Trail", right);
            }
        }
        if (m_trayRight == 0 && trayRight != 0) {
            Set(L"TL", trayLeft);
            Set(L"TTrail", trayLeft);
            Set(L"TR", trayRight);
        } else {
            if (trayLeft != m_trayLeft) {
                SpringPill(L"TL", L"TTrail", trayLeft);
            }
            if (trayRight != m_trayRight) {
                Spring(L"TR", trayRight, {});
            }
        }
        m_lastStartLeft = m_startLeft;
        m_lastStartRight = m_startRight;
        m_left = left;
        m_right = right;
        m_trayLeft = trayLeft;
        m_trayRight = trayRight;
        PlaceStats();
        PlaceMedia();

        RoundIcons();

        std::vector<void*> present;
        for (auto const& item : m_items) {
            void* id = winrt::get_abi(item.element);
            present.push_back(id);
            if (!first && item.blob && !item.tray &&
                std::find(m_present.begin(), m_present.end(), id) ==
                    m_present.end()) {
                ScaleTo(item.element, 1, 0.4f);
            }
        }
        m_present = std::move(present);

        if (first) {
            m_target = StartTarget();
            Set(L"BL", m_target.left);
            Set(L"BR", m_target.right);
            Set(L"BW", m_target.right - m_target.left);
            m_ready = true;
        }
        UpdateBlob();
    }

    // Blob

    Target StartTarget() const {
        return {m_startLeft + 4, m_startRight - 4, false};
    }

    static Target ItemTarget(Item const& item) {
        return item.tray ? Target{item.left - 1, item.right + 1, true}
                         : Target{item.left + 1, item.right - 1, false};
    }

    static bool IsFocused(Item const& item) {
        auto panel = FindChild(item.element, L"IconPanel");
        if (!panel) {
            return false;
        }
        for (auto const& group :
             VisualStateManager::GetVisualStateGroups(panel)) {
            if (group.Name() == L"RunningIndicatorStates") {
                auto state = group.CurrentState();
                return state && state.Name() == L"ActiveRunningIndicator";
            }
        }
        return false;
    }

    Target HomeTarget() {
        if (m_panelOpen) {
            return {m_statsLeft + 4, m_statsLeft + m_statsWidth - 4, true};
        }
        for (auto const& item : m_items) {
            if (item.blob && !item.tray && IsFocused(item)) {
                m_homeTimer.Stop();
                m_homeIsStart = false;
                m_lastHome = ItemTarget(item);
                return m_lastHome;
            }
        }
        if (m_homeIsStart) {
            return StartTarget();
        }
        if (!m_homeTimer.IsEnabled()) {
            m_homeTimer.Start();
        }
        return m_lastHome;
    }

    const Item* HoveredItem() const {
        if (!m_hovering) {
            return nullptr;
        }
        bool inTray = m_trayRight > 0 &&
                      m_pointerX >= (m_statsVisible ? m_statsLeft : m_trayLeft);
        const Item* best = nullptr;
        float bestDistance = 0;
        for (auto const& item : m_items) {
            if (!item.blob || item.tray != inTray) {
                continue;
            }
            float distance = std::max(
                {item.left - m_pointerX, m_pointerX - item.right, 0.0f});
            // Tray icons have gaps between them, so take the nearest there.
            if ((inTray || distance == 0) &&
                (!best || distance < bestDistance)) {
                best = &item;
                bestDistance = distance;
            }
        }
        return best;
    }

    void UpdateBlob() {
        if (!m_ready) {
            return;
        }
        Target home = HomeTarget();
        Target wanted = home;
        if (m_hovering && m_pointerX < m_left) {
            wanted = StartTarget();
        } else if (auto item = HoveredItem()) {
            wanted = ItemTarget(*item);
        }
        // Only slingshot once the cursor has settled on the other side.
        if (!m_flying && !m_mayLaunch && wanted.tray != m_target.tray) {
            if (!m_launchTimer.IsEnabled()) {
                m_launchTimer.Start();
            }
            if (home.tray != m_target.tray) {
                return;
            }
            wanted = home;
        } else {
            m_launchTimer.Stop();
        }
        if (wanted == m_target) {
            return;
        }
        Target from = m_target;
        m_target = wanted;
        if (m_flying) {
            return;  // Arrive() picks up the latest target.
        }
        if (wanted.tray != from.tray && AnimationsEnabled()) {
            Launch(from);
        } else {
            Hop(from);
        }
    }

    void Hop(Target const& from) {
        // The edge facing the direction of travel leads, the other catches up.
        bool goingRight = m_target.left > from.left;
        Spring(L"BL", m_target.left, {.periodMs = goingRight ? 70 : 38});
        Spring(L"BR", m_target.right, {.periodMs = goingRight ? 38 : 70});
        Set(L"BW", m_target.right - m_target.left);
    }

    // The bar is treated as a loop: the blob is pulled back, shot off the near
    // screen edge, and comes in from the opposite one.
    void Launch(Target const& from) {
        m_flying = true;
        m_flightTimer.Start();
        bool leftward = !from.tray;
        float exit = leftward ? -kGooPadX : m_width + kGooPadX;
        auto ease = m_compositor.CreateCubicBezierEasingFunction(
            {0.6f, -0.35f}, {0.85f, 0.5f});
        auto shoot = [&](PCWSTR name, int ms, int delayMs) {
            auto animation = m_compositor.CreateScalarKeyFrameAnimation();
            animation.InsertKeyFrame(1, exit, ease);
            animation.Duration(std::chrono::milliseconds(ms));
            animation.DelayTime(std::chrono::milliseconds(delayMs));
            m_props.StartAnimation(name, animation);
        };
        shoot(leftward ? L"BL" : L"BR", kFlightMs - 90, 0);
        shoot(leftward ? L"BR" : L"BL", kFlightMs - 90, 80);
        Recoil(leftward, 120);
    }

    void Arrive() {
        m_flightTimer.Stop();
        m_flying = false;
        bool fromRight = m_target.tray;
        float entry = fromRight ? m_width + kGooPadX : -kGooPadX;
        PCWSTR lead = fromRight ? L"BL" : L"BR";
        PCWSTR tail = fromRight ? L"BR" : L"BL";
        Set(L"BL", entry);
        Set(L"BR", entry);
        Set(L"BW", m_target.right - m_target.left);
        // The tail hangs on to the edge, stretches, then snaps in.
        float bouncy = g_settings.damping * 0.75f;
        Spring(lead, fromRight ? m_target.left : m_target.right,
               {.periodMs = 50, .damping = bouncy});
        Spring(tail, fromRight ? m_target.right : m_target.left,
               {.periodMs = 60, .damping = bouncy, .delayMs = 130});
        Recoil(!fromRight, 0);
    }

    // Kicks the outermost pill toward the screen edge so the two connect.
    void Recoil(bool leftSide, int delayMs) {
        if (leftSide) {
            Spring(L"SL", m_startLeft,
                   {.periodMs = 90, .velocity = -1300, .delayMs = delayMs});
        } else {
            Spring(L"TR", m_trayRight,
                   {.periodMs = 90, .velocity = 1300, .delayMs = delayMs});
        }
    }

    // Input

    void SetPressed(bool pressed) {
        if (pressed == m_isPressed) {
            return;
        }
        m_isPressed = pressed;
        Spring(L"Press", pressed ? 4.0f : 0.0f, {.periodMs = 40});
        if (pressed) {
            FrameworkElement target{nullptr};
            if (m_overStart) {
                target = m_start;
            } else if (auto item = HoveredItem()) {
                target = item->element;
            }
            if (target) {
                m_pressTarget = target;
                ScaleTo(target, 0.86f);
            }
        } else if (auto target = m_pressTarget.get()) {
            ScaleTo(target, m_overStart && target == m_start ? 1.08f : 1.0f);
            m_pressTarget = nullptr;
        }
    }

    void SetOverStart(bool over) {
        if (over != m_overStart) {
            m_overStart = over;
            if (m_start) {
                ScaleTo(m_start, over ? 1.08f : 1.0f);
            }
        }
    }

    void OnMoved(PointerRoutedEventArgs const& e) {
        if (!m_hovering) {
            m_hovering = true;
            m_leaveTimer.Start();
        }
        PointTo(e.GetCurrentPoint(m_host).Position().X);
        LearnWindow();
    }

    void PointTo(float x) {
        m_pointerX = x;
        SetOverStart(x < m_left);
        UpdateBlob();
    }

    static HWND TaskbarAt(POINT point) {
        for (auto className : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
            HWND hWnd = nullptr;
            while ((hWnd = FindWindowEx(nullptr, hWnd, className, nullptr))) {
                RECT rect;
                if (GetWindowRect(hWnd, &rect) && PtInRect(&rect, point)) {
                    return hWnd;
                }
            }
        }
        return nullptr;
    }

    static float AlongBar(HWND hWnd, POINT point) {
        RECT rect{};
        GetWindowRect(hWnd, &rect);
        return (float)(point.x - rect.left) /
               std::max(rect.right - rect.left, 1L);
    }

    // XAML does not say which taskbar window it is in, but a pointer event is
    // under the cursor. A fast cursor can already be on another monitor's bar,
    // so check that the positions agree.
    void LearnWindow() {
        POINT point;
        if (IsWindow(m_window) || m_width <= 0 || !GetCursorPos(&point)) {
            return;
        }
        HWND hWnd = TaskbarAt(point);
        if (hWnd &&
            std::abs(AlongBar(hWnd, point) - m_pointerX / m_width) < 0.02f) {
            m_window = hWnd;
        }
    }

    // Tooltips can cover the bar, so compare rectangles instead of asking which
    // window is under the cursor. Returns how far along this bar it is, 0 to 1.
    std::optional<float> CursorOnTaskbar() {
        POINT point;
        HWND hWnd = GetCursorPos(&point) ? TaskbarAt(point) : nullptr;
        if (!hWnd) {
            return std::nullopt;
        }
        if (!IsWindow(m_window) &&
            !FindWindow(L"Shell_SecondaryTrayWnd", nullptr)) {
            m_window = hWnd;  // The only taskbar
        }
        return hWnd == m_window ? std::optional(AlongBar(hWnd, point))
                                : std::nullopt;
    }

    // Desktops over the dots, volume over the song and the stats
    void OnWheel(PointerRoutedEventArgs const& e) {
        OnMoved(e);
        bool dots = OverDots();
        if (!dots && !OverStats() && !MediaButtonAt(m_pointerX)) {
            m_wheelDelta = 0;
            return;
        }
        // Touchpads send many small steps
        m_wheelDelta +=
            e.GetCurrentPoint(m_host).Properties().MouseWheelDelta();
        int steps = m_wheelDelta / WHEEL_DELTA;
        m_wheelDelta %= WHEEL_DELTA;
        if (!steps) {
            return;
        }
        if (dots) {
            SwitchDesktop(m_desktop - steps);
            return;
        }
        std::vector<INPUT> keys;
        for (int i = std::abs(steps); i > 0; i--) {
            for (DWORD flags : {0, KEYEVENTF_KEYUP}) {
                INPUT input{.type = INPUT_KEYBOARD};
                input.ki.wVk = steps > 0 ? VK_VOLUME_UP : VK_VOLUME_DOWN;
                input.ki.dwFlags = flags | KEYEVENTF_EXTENDEDKEY;
                keys.push_back(input);
            }
        }
        SendInput((UINT)keys.size(), keys.data(), sizeof(INPUT));
    }

    void OnExited() {
        // Children bubble their own exits, and the event's position is the last
        // one inside the bar, so ask where the cursor really is.
        if (CursorOnTaskbar()) {
            return;
        }
        m_hovering = false;
        m_leaveTimer.Stop();
        SetPressed(false);
        SetOverStart(false);
        UpdateBlob();
    }

    FrameworkElement m_repeater{nullptr};
    FrameworkElement m_host{nullptr};
    FrameworkElement m_start{nullptr};
    winrt::weak_ref<FrameworkElement> m_top;
    winrt::weak_ref<FrameworkElement> m_tray;
    int m_trayAttempts = 0;
    wuc::Compositor m_compositor{nullptr};
    wuc::CompositionPropertySet m_props{nullptr};
    wuc::ShapeVisual m_shapes{nullptr};
    wuc::CompositionVisualSurface m_surface{nullptr}, m_maskSurface{nullptr};
    wuc::SpriteVisual m_gooVisual{nullptr}, m_fillVisual{nullptr};
    wuc::CompositionColorBrush m_pillBrush{nullptr};
    wuc::CompositionColorBrush m_blobBrush{nullptr};
    wf::IInspectable m_moved, m_exited, m_pressed, m_released, m_wheel;
    HWND m_window = nullptr;
    int m_wheelDelta = 0;
    winrt::event_token m_layoutToken;
    DispatcherTimer m_leaveTimer, m_homeTimer, m_flightTimer, m_launchTimer;
    DispatcherTimer m_statsTimer;
    Controls::Panel m_statsParent{nullptr};
    Controls::Canvas m_statsPanel{nullptr}, m_dots{nullptr};
    wuc::ShapeVisual m_dotShapes{nullptr}, m_activeDot{nullptr};
    wuc::ShapeVisual m_levels{nullptr};
    wuc::ContainerVisual m_overlay{nullptr}, m_accents{nullptr};
    wuc::SpriteVisual m_grayLayer{nullptr};
    Controls::Canvas m_media{nullptr};
    Shapes::Ellipse m_art{nullptr};
    Shapes::Rectangle m_progressTrack{nullptr};
    wuc::ShapeVisual m_progress{nullptr};
    wuc::CompositionColorBrush m_progressBrush{nullptr};
    float m_songAt = -1;
    Controls::TextBlock m_mediaTitle{nullptr}, m_mediaArtist{nullptr};
    std::array<Controls::TextBlock, 3> m_mediaButtons{nullptr, nullptr,
                                                      nullptr};
    int m_mediaVersion = 0, m_artVersion = 0;
    bool m_mediaOn = false, m_mediaVisible = false;
    float m_mediaLeft = 0;
    int m_barSide = kBarRight, m_desktops = 0, m_desktop = 0;
    std::array<Controls::TextBlock, kGraphCount> m_statValues{
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    std::array<Controls::TextBlock, kGraphCount> m_statDetails{
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    wuc::ShapeVisual m_statsBars{nullptr};
    std::vector<size_t> m_pinned, m_shown;  // Card indexes, left to right
    float m_statsWidth = 0, m_statsRight = 0, m_panelHeight = 0;
    float m_statsLeft = 0;
    bool m_statsVisible = false, m_panelOpen = false;
    DispatcherTimer m_dismissTimer, m_closeTimer, m_enterTimer;
    Controls::Primitives::Popup m_popup{nullptr};
    Controls::Canvas m_content{nullptr};
    Controls::TextBlock m_taskManager{nullptr};
    Controls::TextBlock m_barsLabel{nullptr};
    winrt::event_token m_taskManagerToken, m_barsToken;
    std::array<Card, kCardCount> m_cards;
    std::array<std::vector<float>, kGraphCount> m_history;
    float m_peakDown = 0, m_peakUp = 0;
    winrt::weak_ref<FrameworkElement> m_pressTarget;
    std::vector<winrt::weak_ref<FrameworkElement>> m_scaled;
    std::vector<RoundedIcon> m_rounded;
    std::vector<Item> m_items;
    std::vector<void*> m_present;
    float m_height = 0, m_width = 0, m_left = 0, m_right = 0;
    float m_startLeft = 0, m_startRight = 0;
    float m_lastStartLeft = 0, m_lastStartRight = 0;
    float m_trayLeft = 0, m_trayRight = 0, m_pointerX = 0;
    Target m_target{}, m_lastHome{};
    bool m_ready = false, m_flying = false, m_homeIsStart = true;
    bool m_mayLaunch = false, m_grayscale = false;
    bool m_hovering = false, m_overStart = false, m_isPressed = false;
};

// Only touched on the taskbar UI thread.
std::vector<std::unique_ptr<Pills>> g_pills;

HWINEVENTHOOK g_foregroundHook;

bool IsSearchWindow(HWND hWnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    HANDLE process =
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return false;
    }
    WCHAR path[MAX_PATH];
    DWORD size = ARRAYSIZE(path);
    bool ok = QueryFullProcessImageName(process, 0, path, &size);
    CloseHandle(process);
    return ok && _wcsicmp(PathFindFileName(path), L"SearchHost.exe") == 0;
}

void CALLBACK OnForegroundChanged(HWINEVENTHOOK, DWORD, HWND hWnd, LONG, LONG,
                                  DWORD, DWORD) {
    bool open = IsSearchWindow(hWnd);
    for (auto const& p : g_pills) {
        p->SetSearchOpen(open);
    }
}

bool IsAttached(FrameworkElement const& element) {
    return std::ranges::any_of(
        g_pills, [&](auto const& p) { return p->frame.get() == element; });
}

// Timers and handlers point back at their Pills, so never drop one without this.
void DetachSafely(Pills& pills) {
    try {
        pills.Detach();
    } catch (winrt::hresult_error const& e) {
        Wh_Log(L"Detach error %08X", (unsigned)e.code());
    }
}

void AttachToFrame(FrameworkElement const& element) {
    std::erase_if(g_pills, [](auto const& p) {
        if (p->frame.get()) {
            return false;
        }
        DetachSafely(*p);
        return true;
    });
    if (IsAttached(element)) {
        return;
    }
    auto pills = std::make_unique<Pills>();
    bool attached;
    try {
        attached = pills->Attach(element);
    } catch (...) {
        DetachSafely(*pills);
        throw;
    }
    if (attached) {
        g_pills.push_back(std::move(pills));
        if (!g_foregroundHook) {
            // Out of context, so it is delivered on this UI thread.
            g_foregroundHook = SetWinEventHook(
                EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                OnForegroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        }
        g_attached = true;
        Wh_Log(L"Attached");
    }
}

// XAML refuses new children during layout, which both hooks can run in, so
// attach right after it.
void QueueAttach(void* pThis) {
    FrameworkElement element{nullptr};
    ((IUnknown*)pThis)
        ->QueryInterface(winrt::guid_of<FrameworkElement>(),
                         winrt::put_abi(element));
    if (!element || IsAttached(element)) {
        return;
    }
    g_hookCalls++;  // Keeps the mod loaded until the queued call has run
    try {
        element.Dispatcher().RunAsync(
            winrt::Windows::UI::Core::CoreDispatcherPriority::High,
            [weak = winrt::make_weak(element)] {
                try {
                    auto frame = weak.get();
                    if (frame && !g_unloading) {
                        AttachToFrame(frame);
                    }
                } catch (winrt::hresult_error const& e) {
                    Wh_Log(L"Attach error %08X", (unsigned)e.code());
                }
                g_hookCalls--;
            });
    } catch (...) {
        g_hookCalls--;
        throw;
    }
}

using MeasureOverride_t = int(WINAPI*)(void*, wf::Size, wf::Size*);
MeasureOverride_t MeasureOverride_Original;
int WINAPI MeasureOverride_Hook(void* pThis, wf::Size size, wf::Size* result) {
    g_hookCalls++;
    int ret = MeasureOverride_Original(pThis, size, result);
    if (!g_unloading) {
        try {
            QueueAttach(pThis);
        } catch (winrt::hresult_error const& e) {
            Wh_Log(L"Attach error %08X", (unsigned)e.code());
        }
    }
    g_hookCalls--;
    return ret;
}

using UpdateVisualStates_t = void(WINAPI*)(void*);
UpdateVisualStates_t UpdateVisualStates_Original;
void WINAPI UpdateVisualStates_Hook(void* pThis) {
    g_hookCalls++;
    UpdateVisualStates_Original(pThis);
    if (!g_unloading && g_pills.empty()) {
        // Loaded into a taskbar that is already laid out, so no measuring
        // happens; start from the button instead.
        try {
            FrameworkElement node{nullptr};
            ((IUnknown*)((void**)pThis + 3))
                ->QueryInterface(winrt::guid_of<FrameworkElement>(),
                                 winrt::put_abi(node));
            while (node &&
                   winrt::get_class_name(node) != L"Taskbar.TaskbarFrame") {
                node = Media::VisualTreeHelper::GetParent(node)
                           .try_as<FrameworkElement>();
            }
            if (node) {
                QueueAttach(winrt::get_abi(node));
            }
        } catch (winrt::hresult_error const& e) {
            Wh_Log(L"Attach error %08X", (unsigned)e.code());
        }
    }
    if (!g_unloading) {
        for (auto const& p : g_pills) {
            p->OnFocusMaybeChanged();
        }
    }
    g_hookCalls--;
}

// Only touched on the taskbar UI thread.
winrt::weak_ref<FrameworkElement> g_overflow;
bool g_overflowGray;

void ApplyOverflow() {
    auto overflow = g_overflow.get();
    bool gray = g_settings.grayscale && !g_unloading;
    if (overflow && gray != g_overflowGray) {
        SetGray(overflow, gray);
        g_overflowGray = gray;
    }
}

using InitializeOverflow_t = void(WINAPI*)(void*);
InitializeOverflow_t InitializeOverflow_Original;
void WINAPI InitializeOverflow_Hook(void* pThis) {
    g_hookCalls++;
    InitializeOverflow_Original(pThis);
    try {
        FrameworkElement grid{nullptr};
        // Same place as in the "Taskbar tray icon spacing" mod
        if (auto inner = ((IUnknown**)pThis)[5]) {
            inner->QueryInterface(winrt::guid_of<Controls::Grid>(),
                                  winrt::put_abi(grid));
        }
        if (grid && g_overflow.get() != grid) {
            g_overflow = grid;
            g_overflowGray = false;
        }
        ApplyOverflow();
    } catch (winrt::hresult_error const& e) {
        Wh_Log(L"Tray popup error %08X", (unsigned)e.code());
    }
    g_hookCalls--;
}

bool HookTrayDll(HMODULE module) {
    // SystemTray.dll
    WindhawkUtils::SYMBOL_HOOK hooks[] = {
        {{LR"(private: void __cdecl winrt::SystemTray::OverflowXamlIslandManager::InitializeIfNeeded(void))"},
         &InitializeOverflow_Original,
         InitializeOverflow_Hook},
    };
    return HookSymbols(module, hooks, ARRAYSIZE(hooks));
}

void HookTrayDllOnce() {
    HMODULE module = GetModuleHandle(L"SystemTray.dll");
    if (module && !g_trayDllHooked.exchange(true) && HookTrayDll(module)) {
        Wh_ApplyHookOperations();
    }
}

bool HookViewDll(HMODULE module) {
    // Taskbar.View.dll
    WindhawkUtils::SYMBOL_HOOK hooks[] = {
        {{LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::Taskbar::implementation::TaskbarFrame,struct winrt::Windows::UI::Xaml::IFrameworkElementOverrides>::MeasureOverride(struct winrt::Windows::Foundation::Size,struct winrt::Windows::Foundation::Size *))"},
         &MeasureOverride_Original,
         MeasureOverride_Hook},
        {{LR"(private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateVisualStates(void))"},
         &UpdateVisualStates_Original,
         UpdateVisualStates_Hook},
    };
    return HookSymbols(module, hooks, ARRAYSIZE(hooks));
}

using LoadLibraryExW_t = decltype(&LoadLibraryExW);
LoadLibraryExW_t LoadLibraryExW_Original;
HMODULE WINAPI LoadLibraryExW_Hook(LPCWSTR name, HANDLE file, DWORD flags) {
    HMODULE module = LoadLibraryExW_Original(name, file, flags);
    if (module && !g_viewDllHooked &&
        module == GetModuleHandle(L"Taskbar.View.dll") &&
        !g_viewDllHooked.exchange(true)) {
        if (HookViewDll(module)) {
            Wh_ApplyHookOperations();
        }
    }
    if (module && module == GetModuleHandle(L"SystemTray.dll")) {
        HookTrayDllOnce();
    }
    return module;
}

HWND FindTaskbar() {
    HWND result = nullptr;
    EnumWindows(
        [](HWND hWnd, LPARAM lParam) -> BOOL {
            DWORD pid;
            WCHAR className[32];
            if (GetWindowThreadProcessId(hWnd, &pid) &&
                pid == GetCurrentProcessId() &&
                GetClassName(hWnd, className, ARRAYSIZE(className)) &&
                _wcsicmp(className, L"Shell_TrayWnd") == 0) {
                *(HWND*)lParam = hWnd;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&result);
    return result;
}

using ThreadProc_t = void (*)();
void RunOnThreadOf(HWND hWnd, ThreadProc_t proc) {
    static const UINT message =
        RegisterWindowMessage(L"Windhawk_RunFromWindowThread_" WH_MOD_ID);
    if (!hWnd) {
        return;
    }
    HHOOK hook = SetWindowsHookEx(
        WH_CALLWNDPROC,
        [](int code, WPARAM wParam, LPARAM lParam) -> LRESULT {
            auto cwp = (const CWPSTRUCT*)lParam;
            if (code == HC_ACTION && cwp->message == message) {
                ((ThreadProc_t)cwp->lParam)();
            }
            return CallNextHookEx(nullptr, code, wParam, lParam);
        },
        nullptr, GetWindowThreadProcessId(hWnd, nullptr));
    if (hook) {
        SendMessage(hWnd, message, 0, (LPARAM)proc);
        UnhookWindowsHookEx(hook);
    }
}

void RunOnTaskbarThread(ThreadProc_t proc) {
    RunOnThreadOf(FindTaskbar(), proc);
}

// Start runs in its own process, where only this part of the mod is active.
bool g_isStart;
std::atomic<bool> g_startReady;

struct {
    winrt::weak_ref<FrameworkElement> panel;  // Holds the background and content
    winrt::weak_ref<Controls::Border> back, overlay;
    Media::Brush backBrush{nullptr}, overlayBrush{nullptr};
    CornerRadius corners{};
    Thickness border{};
    bool gray = false;
} g_startMenu;

Controls::Border FindBorder(DependencyObject const& node,
                            std::wstring_view name) {
    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; i++) {
        auto child = Media::VisualTreeHelper::GetChild(node, i);
        auto border = child.try_as<Controls::Border>();
        if (border && border.Name() == name) {
            return border;
        }
        if (auto found = FindBorder(child, name)) {
            return found;
        }
    }
    return nullptr;
}

HWND FindStart() {
    HWND hWnd = nullptr;
    while ((hWnd = FindWindowEx(nullptr, hWnd, L"Windows.UI.Core.CoreWindow",
                                nullptr))) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hWnd, &pid);
        if (pid == GetCurrentProcessId()) {
            return hWnd;
        }
    }
    return nullptr;
}

// Start's window is wider than its menu, and the gray layer also grays what is
// behind the window, so it has to match the menu's size and corners.
void SetStartGray(FrameworkElement const& panel, Controls::Border const& back,
                  bool gray) {
    if (!gray) {
        ElementCompositionPreview::SetElementChildVisual(panel, nullptr);
        return;
    }
    auto menu = ElementCompositionPreview::GetElementVisual(back);
    auto compositor = menu.Compositor();
    auto follow = [&](wuc::CompositionObject const& object, PCWSTR property) {
        auto animation = compositor.CreateExpressionAnimation(
            std::wstring(L"menu.") + property);
        animation.SetReferenceParameter(L"menu", menu);
        object.StartAnimation(property, animation);
    };
    auto shape = compositor.CreateRoundedRectangleGeometry();
    shape.CornerRadius({kStartCorner, kStartCorner});
    follow(shape, L"Size");
    auto layer = CreateGrayLayer(compositor);
    layer.RelativeSizeAdjustment({0, 0});
    layer.Clip(compositor.CreateGeometricClip(shape));
    follow(layer, L"Size");
    follow(layer, L"Offset");
    ElementCompositionPreview::SetElementChildVisual(panel, layer);
}

// Runs on Start's UI thread.
void ApplyStart() {
    try {
        auto& s = g_startMenu;
        auto window = Window::Current();
        auto root = window ? window.Content().try_as<FrameworkElement>()
                           : nullptr;
        if (!root) {
            return;
        }
        if (!s.back.get()) {
            auto back = FindBorder(root, L"AcrylicBorder");
            if (!back) {
                return;  // Not built yet
            }
            auto panel = Media::VisualTreeHelper::GetParent(back)
                             .try_as<FrameworkElement>();
            if (!panel) {
                return;
            }
            s.panel = panel;
            s.back = back;
            s.backBrush = back.Background();
            s.corners = back.CornerRadius();
            s.border = back.BorderThickness();
            if (auto overlay = FindBorder(root, L"AcrylicOverlay")) {
                s.overlay = overlay;
                s.overlayBrush = overlay.Background();
            }
        }
        bool on = g_settings.grayscale && !g_unloading;
        auto back = s.back.get();
        auto panel = s.panel.get();
        if (panel && on != s.gray) {
            SetStartGray(panel, back, on);
            s.gray = on;
        }
        back.Background(on ? Media::SolidColorBrush(g_settings.pill)
                           : s.backBrush);
        back.CornerRadius(on ? CornerRadius{kStartCorner, kStartCorner,
                                            kStartCorner, kStartCorner}
                             : s.corners);
        back.BorderThickness(on ? Thickness{} : s.border);
        if (auto overlay = s.overlay.get()) {
            overlay.Background(on ? nullptr : s.overlayBrush);
        }
        if (g_unloading) {
            s = {};  // XAML objects must be released on this thread
        }
        g_startReady = true;
    } catch (winrt::hresult_error const& e) {
        Wh_Log(L"Start error %08X", (unsigned)e.code());
    }
}

DWORD WINAPI StartThread(void*) {
    // Start builds its menu a moment after its process starts.
    while (!g_startReady &&
           WaitForSingleObject(g_statsStop, 500) == WAIT_TIMEOUT) {
        RunOnThreadOf(FindStart(), ApplyStart);
    }
    return 0;
}

BOOL Wh_ModInit() {
    LoadSettings();

    WCHAR path[MAX_PATH];
    GetModuleFileName(nullptr, path, ARRAYSIZE(path));
    g_isStart = _wcsicmp(PathFindFileName(path),
                         L"StartMenuExperienceHost.exe") == 0;
    if (g_isStart) {
        return TRUE;
    }

    if (HMODULE module = GetModuleHandle(L"Taskbar.View.dll")) {
        g_viewDllHooked = true;
        return HookViewDll(module);
    }

    auto loadLibrary = (LoadLibraryExW_t)GetProcAddress(
        GetModuleHandle(L"kernelbase.dll"), "LoadLibraryExW");
    WindhawkUtils::SetFunctionHook(loadLibrary, LoadLibraryExW_Hook,
                                   &LoadLibraryExW_Original);
    return TRUE;
}

void Wh_ModAfterInit() {
    g_statsStop = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    g_statsThread =
        CreateThread(nullptr, 0, g_isStart ? StartThread : StatsThread, nullptr,
                     0, nullptr);
    if (g_isStart) {
        return;
    }
    g_mediaWake = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    g_mediaThread = CreateThread(nullptr, 0, MediaThread, nullptr, 0, nullptr);

    if (!g_viewDllHooked) {
        HMODULE module = GetModuleHandle(L"Taskbar.View.dll");
        if (module && !g_viewDllHooked.exchange(true) && HookViewDll(module)) {
            Wh_ApplyHookOperations();
        }
    }
    HookTrayDllOnce();
}

void Wh_ModBeforeUninit() {
    if (g_isStart) {
        SetEvent(g_statsStop);
        WaitForSingleObject(g_statsThread, INFINITE);
        g_unloading = true;
        if (g_startReady) {
            RunOnThreadOf(FindStart(), ApplyStart);
        }
        return;
    }
    RunOnTaskbarThread([] {
        g_unloading = true;
        if (g_foregroundHook) {
            UnhookWinEvent(g_foregroundHook);
        }
        for (auto const& p : g_pills) {
            DetachSafely(*p);
        }
        g_pills.clear();
        try {
            ApplyOverflow();
        } catch (winrt::hresult_error const&) {
        }
        g_overflow = nullptr;
    });
}

void Wh_ModUninit() {
    if (g_statsThread) {
        SetEvent(g_statsStop);
        WaitForSingleObject(g_statsThread, INFINITE);
        CloseHandle(g_statsThread);
    }
    if (g_mediaThread) {
        WaitForSingleObject(g_mediaThread, INFINITE);
        CloseHandle(g_mediaThread);
        CloseHandle(g_mediaWake);
    }
    CloseHandle(g_statsStop);
    while (g_hookCalls > 0) {
        Sleep(50);
    }
}

void Wh_ModSettingsChanged() {
    if (g_isStart) {
        RunOnThreadOf(FindStart(), [] {
            LoadSettings();
            ApplyStart();
        });
        return;
    }
    RunOnTaskbarThread([] {
        LoadSettings();
        for (auto const& p : g_pills) {
            p->ApplySettings();
        }
        try {
            ApplyOverflow();
        } catch (winrt::hresult_error const&) {
        }
    });
}
