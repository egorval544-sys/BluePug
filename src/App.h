#pragma once
// BluePug: the screens, their state and the glue between the UI and the
// Bluetooth backend. The implementation is split over App.cpp (state, backend
// glue, sounds), AppWelcome.cpp (first run), AppMain.cpp (main screens) and
// AppDialogs.cpp (dialogs and toasts).

#include "Settings.h"
#include "bt/Bluetooth.h"
#include "ui/Pug.h"

#include "imgui.h"

#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

struct GLFWwindow;

struct AppOptions
{
    bool        demo = false;       // --demo: simulated Bluetooth
    bool        reset = false;      // --reset: show the first-run screens again
    bool        mute = false;       // --mute: no sounds and no speech
    std::string lang;               // --lang xx
    int         theme = -1;         // --theme 0..3
    std::string screen;             // --screen hello|language|devices|doctor|settings
    std::string configDir;          // --config DIR (settings file location)
};

enum class Screen : int { Hello, Language, Devices, Doctor, Settings };

class App
{
public:
    bool Init(GLFWwindow* window, const AppOptions& opts);
    void Shutdown();

    bool  Poll(double now);         // backend events; true if something changed (worth a frame)
    void  Frame();                  // builds the UI; between NewFrame() and Render()
    float WallpaperTime() const;    // frozen when motion is reduced
    bool  WantsFrames() const;      // something is moving: render at full rate
    bool  QuitRequested() const { return m_quit; }

    // Automation for screenshots and tests (--script in main.cpp).
    void  RunScriptStep(const std::string& action, const std::string& arg);

private:
    enum class Flow : uint8_t { None, Pairing, Connecting, Disconnecting, Removing };
    enum class Dialog : uint8_t { None, Prompt, Device, Forget, Error, Language, About };

    struct DeviceFlow
    {
        Flow        flow = Flow::None;
        double      since = 0.0;
        bool        connectAfter = false;
        std::string name;   // kept for messages after the device is gone
    };
    struct DeviceError
    {
        std::string name, errName, errMsg;
        double      time = 0.0;
        bt::Op      op = bt::Op::Pair;
    };
    struct Toast
    {
        enum class Kind : uint8_t { Info, Good, Bad } kind = Kind::Info;
        uint64_t    id = 0;
        std::string title, text;
        std::string deviceId;
        std::string errName, errMsg;    // "What happened?"
        bt::Op      op = bt::Op::Pair;  // what "Try again" repeats
        bool        retry = false;
        double      born = 0.0, life = 5.0;
        double      paused = 0.0;       // time spent hovered (does not count)
        bool        closing = false;
        double      closedAt = 0.0;
        float       height = 0.0f;      // measured last frame
    };
    struct LogLine
    {
        double       time;
        bt::LogLevel level;
        std::string  text;
    };
    struct Heart
    {
        ImVec2 pos;
        double born;
        float  seed;
    };

    // --- backend (App.cpp) ---
    void StartBackend();
    void StopBackend();
    void SwitchDemo(bool demo);
    void HandleEvent(const bt::Event& e);
    void HandleResult(const bt::Event& e);
    void ReportFailure(bt::Op op, const std::string& id, const std::string& name, const std::string& errName,
                       const std::string& errMsg);
    void ConnectDevice(const std::string& id);
    void PairDevice(const std::string& id, bool connectAfter);
    void CancelPairing(const std::string& id);
    void DisconnectDevice(const std::string& id);
    void ForgetDevice(const std::string& id);
    void StartScan(double seconds);
    void StopScan();
    void SetPowered(bool on);
    void RunDiagnose();
    void RunFix(const std::string& fixId);
    bool Scanning() const;
    bool Powered() const;
    Flow FlowOf(const std::string& id) const;
    const bt::Device* Dev(const std::string& id) const;
    const bt::Device* FindByName(const std::string& text) const;   // scripts

    // --- helpers (App.cpp) ---
    void        AddLog(bt::LogLevel level, const std::string& text);
    void        AddToast(Toast::Kind kind, const std::string& title, const std::string& text, const std::string& deviceId = "",
                         const std::string& errName = "", const std::string& errMsg = "", bool retry = false,
                         bt::Op op = bt::Op::Pair);
    void        SetLanguage(const std::string& code);
    void        SaveSettings();
    void        GoTo(Screen s);
    std::string DeviceName(const bt::Device& d) const;
    std::string DeviceStatus(const bt::Device& d) const;
    ui::PugMood DeviceMood(const bt::Device& d) const;
    void        DrawDeviceAvatar(ImDrawList* dl, ImVec2 center, float size, const bt::Device& d, ui::PugMood mood, float alpha = 1.0f);
    void        OpenDialog(Dialog d, const std::string& deviceId = "", bool quiet = false);
    void        CloseDialog(bool quiet = false);
    void        ShowError(const std::string& title, const std::string& errName, const std::string& errMsg,
                          const std::string& deviceId, bt::Op op);
    void        SayHello();
    void        DetectNewDevices();
    void        FinishFirstRun();
    void        PokePug(ui::PugMascot& pug, ImVec2 center, float size, bool sleeping = false);
    void        DrawHearts();
    ui::PugMood MascotMood() const;

    // --- first run (AppWelcome.cpp) ---
    void DrawHello();
    void DrawLanguage();
    // Language list with search, used by the first run and by the settings
    // dialog. Returns true when the user confirmed a choice (double click or
    // Enter); 'picked' follows the highlighted language.
    bool LanguagePicker(const char* id, float width, float height, std::string& picked);

    // --- main screens (AppMain.cpp) ---
    void DrawChrome();
    void DrawDevices(float top, float bottom);
    void DrawDoctor(float top, float bottom);
    void DrawSettings(float top, float bottom);
    bool DrawBluetoothState(ImVec2 min, ImVec2 max);   // big empty states; false = Bluetooth is usable
    void DrawPageHeader(ImVec2 pos, float width, const char* title, const char* subtitle, ui::PugAccessory acc);
    void DeviceList(const char* id, const std::vector<const bt::Device*>& list, bool nearby);
    void DeviceRow(const bt::Device& d, bool nearby, float width);

    // --- dialogs and toasts (AppDialogs.cpp) ---
    void DrawDialogs();
    void DrawPromptDialog(float width);
    void DrawDeviceDialog(float width);
    void DrawForgetDialog(float width);
    void DrawErrorDialog(float width);
    void DrawLanguageDialog(float width);
    void DrawAboutDialog(float width);
    void DrawToasts();

    // --- state ---
    GLFWwindow* m_window = nullptr;
    AppOptions  m_opts;
    Settings    m_settings;
    bool        m_quit = false;
    double      m_now = 0.0;
    double      m_t0 = 0.0;

    Screen      m_screen = Screen::Hello;
    double      m_screenSince = 0.0;

    std::unique_ptr<bt::Backend>       m_bt;
    uint64_t                           m_btRev = 0;
    std::map<std::string, DeviceFlow>  m_flows;
    std::map<std::string, DeviceError> m_errors;
    std::set<std::string>              m_seen;          // nearby devices already announced
    bool                               m_seenInit = false;
    double                             m_lastFoundSound = -10.0;
    double                             m_scanUntil = 0.0;
    bool                               m_autoScanDone = false;
    int                                m_nearbyFilter = 0;
    double                             m_happyUntil = 0.0;
    double                             m_sadUntil = 0.0;
    double                             m_wallClock = 0.0;   // advances only while frames are drawn

    bool        m_promptOpen = false;
    bt::Prompt  m_prompt;
    char        m_promptInput[24] = {};
    double      m_promptSince = 0.0;
    bool        m_promptFocus = false;

    Dialog      m_dialog = Dialog::None;
    Dialog      m_dialogBeforePrompt = Dialog::None;
    std::string m_deviceBeforePrompt;
    std::string m_dialogDevice;
    double      m_dialogSince = 0.0;
    bool        m_dialogClosing = false;
    float       m_dialogH = 0.0f;   // card height measured last frame
    std::string m_errorTitle, m_errorName, m_errorMsg, m_errorDevice;
    bt::Op      m_errorOp = bt::Op::Pair;
    char        m_renameBuf[128] = {};
    bool        m_renaming = false;
    bool        m_renameFocus = false;
    bool        m_showDetails = false;   // device dialog: details unfolded
    std::string m_langBefore;       // language to restore when the language dialog is cancelled

    std::vector<Toast> m_toasts;
    uint64_t           m_toastSeq = 0;
    std::deque<LogLine> m_log;

    std::vector<bt::DiagItem> m_diag;
    double      m_diagTime = -1.0;
    std::string m_fixRunning;
    bool        m_diagDirty = true;
    bool        m_showLog = false;
    int         m_openFaq = -1;

    // first run
    double      m_helloSince = 0.0;
    bool        m_spoke = false;
    double      m_lastSpeak = -100.0;
    double      m_speakAt = 0.0;     // pending "Привет Мопс!" after the woof
    char        m_langSearch[64] = {};
    std::string m_langPick;
    bool        m_langFocus = true;
    int         m_langScrollToPick = 3;      // frames left to keep the pick centred (layout settles over a few frames)
    bool        m_langSearchSet = false;   // search text set by a script step
    std::vector<Heart> m_hearts;

    ui::PugMascot m_heroPug;
    ui::PugMascot m_sidePug;
};
