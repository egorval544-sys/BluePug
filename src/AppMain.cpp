// The main screens: devices, Pug Doctor and settings, plus the top bar.

#include "App.h"

#include "AppCommon.h"
#include "I18n.h"
#include "Platform.h"
#include "Sound.h"
#include "bt/DeviceInfo.h"
#include "ui/Anim.h"
#include "ui/Fonts.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace ui;
using sound::Sfx;

namespace {

constexpr float kMargin = 16.0f;
constexpr float kBarH = 64.0f;
constexpr float kHeaderH = 82.0f;

// A glass card that grows with its content: a child window that sizes itself
// to fit, with the card drawn behind it in the parent.
bool BeginSection(const char* id, float width)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(18)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(10), S(10)));
    bool open = ImGui::BeginChild(id, ImVec2(width, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                                  appui::kListFlags | ImGuiWindowFlags_NoScrollbar);
    return open;
}

void EndSection()
{
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    glass::Panel(dl, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), S(26), CardMaterial());
    ImGui::Dummy(ImVec2(0, S(2)));
}

void CardTitle(const char* icon, const char* title, const char* right = nullptr)
{
    SectionHeader(icon, title, right);
}

const char* BatteryIcon(int pct)
{
    if (pct < 15) return ICON_BATTERY_WARNING;
    if (pct < 40) return ICON_BATTERY_LOW;
    if (pct < 75) return ICON_BATTERY_MEDIUM;
    return ICON_BATTERY_FULL;
}

ImVec4 BatteryColor(int pct)
{
    const Palette& p = P();
    if (pct < 15) return p.bad;
    if (pct < 30) return p.warn;
    return p.textDim;
}

} // namespace

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void App::Frame()
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    // The wallpaper drifts only while frames are drawn (and not at all with
    // reduced motion), so it never jumps after an idle pause.
    if (!ReducedMotion())
        m_wallClock += std::min(ImGui::GetIO().DeltaTime, 1.0f / 20.0f) * 0.6;
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr, appui::kHostFlags | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();

    switch (m_screen)
    {
    case Screen::Hello:
        DrawHello();
        break;
    case Screen::Language:
        DrawLanguage();
        break;
    default:
    {
        DrawChrome();
        float top = vp->WorkPos.y + S(kMargin + kBarH + 14.0f);
        float bottom = vp->WorkPos.y + vp->WorkSize.y - S(kMargin);
        appui::Fade fade(EaseOutCubic(Saturate((float)(m_now - m_screenSince) / 0.3f)));
        if (m_screen == Screen::Devices)
            DrawDevices(top, bottom);
        else if (m_screen == Screen::Doctor)
            DrawDoctor(top, bottom);
        else
            DrawSettings(top, bottom);
        break;
    }
    }
    ImGui::End();

    DrawToasts();
    DrawDialogs();
    DrawHearts();
}

// ---------------------------------------------------------------------------
// Top bar
// ---------------------------------------------------------------------------

void App::DrawChrome()
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Palette& p = P();
    const float M = S(kMargin);
    ImVec2 bmin(vp->WorkPos.x + M, vp->WorkPos.y + M);
    ImVec2 bmax(vp->WorkPos.x + vp->WorkSize.x - M, bmin.y + S(kBarH));
    glass::Panel(dl, bmin, bmax, S(kBarH) * 0.5f, BarMaterial());
    const float cy = (bmin.y + bmax.y) * 0.5f;
    const float barW = bmax.x - bmin.x;

    // Logo: a little pug and the name.
    float ls = S(42);
    ImVec2 lc(bmin.x + S(38), cy + S(1));
    m_heroPug.Update(lc, ls);
    PugParams pp;
    pp.colors = p.pug;
    pp.mood = PugMood::Happy;
    pp.tongue = 0.7f;
    pp.shadow = false;
    m_heroPug.Fill(pp);
    DrawPug(dl, lc, ls, pp);
    ImGui::SetCursorScreenPos(ImVec2(lc.x - ls * 0.5f, lc.y - ls * 0.5f));
    if (ImGui::InvisibleButton("##logo", ImVec2(ls, ls)))
        PokePug(m_heroPug, lc, ls);
    bool showName = barW > S(760);
    float logoRight = lc.x + ls * 0.5f;
    if (showName)
    {
        DrawText(dl, fonts::Black, 22.0f, ImVec2(lc.x + S(30), cy - S(15)), Col(p.text), "BluePug");
        logoRight = lc.x + S(30) + TextSize(fonts::Black, 22.0f, "BluePug").x;
    }

    // Right: the Bluetooth switch.
    float rightW = 0.0f;
    if (m_bt && m_bt->Ready() && m_bt->Current())
    {
        bool on = Powered();
        bool blocked = m_bt->RadioHardBlocked();
        const char* state = !on ? T("bar.off") : (Scanning() ? T("bar.scanning") : T("bar.on"));
        float tw = std::max(TextSize(fonts::Bold, fonts::kSmall, "Bluetooth").x, TextSize(fonts::Regular, 13.0f, state).x);
        float tgX = bmax.x - S(18) - S(54);
        ImGui::SetCursorScreenPos(ImVec2(tgX, cy - S(16)));
        if (Toggle("##power", &on, blocked || !m_bt->Capabilities().power))
            SetPowered(on);
        Tooltip(T("bar.power.tip"));
        float tx = tgX - S(12) - tw;
        DrawText(dl, fonts::Bold, fonts::kSmall, ImVec2(tx, cy - S(17)), Col(p.text), "Bluetooth");
        DrawText(dl, fonts::Regular, 13.0f, ImVec2(tx, cy + S(1)), Col(on ? (Scanning() ? p.accent : p.good) : p.textFaint), state);
        rightW = bmax.x - tx + S(8);
    }
    else
    {
        const char* state = T("bar.unavailable");
        std::string s = std::string(ICON_BLUETOOTH_OFF "  ") + state;
        float tw = TextSize(fonts::Bold, fonts::kSmall, s.c_str()).x;
        DrawText(dl, fonts::Bold, fonts::kSmall, ImVec2(bmax.x - S(22) - tw, cy - S(9)), Col(p.textDim), s.c_str());
        rightW = tw + S(30);
    }
    if (m_bt && m_bt->IsDemo())
    {
        const char* demo = T("bar.demo");
        ImVec2 bs = BadgeSize(demo);
        ImVec2 bp(bmax.x - rightW - bs.x - S(6), cy - bs.y * 0.5f);
        DrawBadge(dl, bp, demo, p.warn, true);
        ImGui::SetCursorScreenPos(bp);
        ImGui::InvisibleButton("##demobadge", bs);
        Tooltip(T("bar.demo.tip"));
        rightW += bs.x + S(10);
    }

    // Middle: the tabs.
    const char* labels[3] = { T("tab.devices"), T("tab.doctor"), T("tab.settings") };
    const char* icons[3] = { ICON_BLUETOOTH, ICON_STETHOSCOPE, ICON_SETTINGS };
    const char* empty[3] = { "", "", "" };
    float space = barW - (logoRight - bmin.x) - rightW - S(36);
    float tabsW = std::min(S(480), space);
    bool iconsOnly = tabsW < S(300);
    if (iconsOnly)
        tabsW = std::max(tabsW, S(150));
    float tabsX = bmin.x + (barW - tabsW) * 0.5f;
    tabsX = std::max(tabsX, logoRight + S(16));
    tabsX = std::min(tabsX, bmax.x - rightW - S(16) - tabsW);
    int cur = m_screen == Screen::Doctor ? 1 : (m_screen == Screen::Settings ? 2 : 0);
    ImGui::SetCursorScreenPos(ImVec2(tabsX, cy - S(20)));
    if (Segmented("##tabs", iconsOnly ? empty : labels, icons, 3, &cur, tabsW))
        GoTo(cur == 0 ? Screen::Devices : (cur == 1 ? Screen::Doctor : Screen::Settings));
}

void App::DrawPageHeader(ImVec2 pos, float width, const char* title, const char* subtitle, PugAccessory acc)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Palette& p = P();
    float size = S(62);
    ImVec2 pc(pos.x + size * 0.5f + S(4), pos.y + S(kHeaderH) * 0.5f);
    bool sleeping = MascotMood() == PugMood::Sleep;
    if (Scanning())
        RadarRings(dl, pc, size * 0.95f, p.accent, 0.8f);
    m_sidePug.Update(pc, size);
    PugParams pp;
    pp.colors = p.pug;
    pp.mood = MascotMood();
    pp.accessory = acc;
    pp.tongue = (pp.mood == PugMood::Happy || pp.mood == PugMood::Love) ? 0.8f : 0.0f;
    if (pp.mood == PugMood::Sniff && !ReducedMotion())
        pp.tilt = std::sin((float)m_now * 2.0f) * 0.07f;
    m_sidePug.Fill(pp);
    DrawPug(dl, pc, size, pp);
    ImGui::SetCursorScreenPos(ImVec2(pc.x - size * 0.5f, pc.y - size * 0.5f));
    if (ImGui::InvisibleButton("##sidepug", ImVec2(size, size)))
        PokePug(m_sidePug, pc, size, sleeping);
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    float tx = pc.x + size * 0.5f + S(16);
    float tw = width - (tx - pos.x);
    DrawText(dl, fonts::Black, fonts::kTitle, ImVec2(tx, pos.y + S(12)), Col(p.text), Ellipsize(fonts::Black, fonts::kTitle, title, tw));
    if (subtitle && *subtitle)
        DrawText(dl, fonts::Regular, fonts::kSmall + 0.5f, ImVec2(tx, pos.y + S(48)), Col(p.textDim),
                 Ellipsize(fonts::Regular, fonts::kSmall + 0.5f, subtitle, tw));
}

// ---------------------------------------------------------------------------
// Bluetooth is off / missing / blocked
// ---------------------------------------------------------------------------

bool App::DrawBluetoothState(ImVec2 min, ImVec2 max)
{
    enum class St { Usable, NoBackend, NotReady, NoAdapter, HardBlocked, SoftBlocked, Off } st = St::Usable;
    if (!m_bt)
        st = St::NoBackend;
    else if (!m_bt->Ready())
        st = St::NotReady;
    else if (m_bt->RadioHardBlocked())
        st = St::HardBlocked;
    else if (!m_bt->Current())
        st = St::NoAdapter;
    else if (!Powered())
        st = m_bt->RadioBlocked() ? St::SoftBlocked : St::Off;
    if (st == St::Usable)
        return false;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Palette& p = P();
    const char* title = "";
    const char* text = "";
    PugMood mood = PugMood::Sad;
    PugAccessory acc = PugAccessory::None;
    switch (st)
    {
    case St::NoBackend: title = T("bt.nobackend.title"); text = T("bt.nobackend.text"); mood = PugMood::Surprised; break;
    case St::NotReady: title = T("bt.notready.title"); text = T("bt.notready.text"); acc = PugAccessory::Doctor; break;
    case St::NoAdapter: title = T("bt.noadapter.title"); text = T("bt.noadapter.text"); break;
    case St::HardBlocked: title = T("bt.hard.title"); text = T("bt.hard.text"); mood = PugMood::Sleep; break;
    case St::SoftBlocked: title = T("bt.soft.title"); text = T("bt.soft.text"); mood = PugMood::Sleep; acc = PugAccessory::Nightcap; break;
    case St::Off: title = T("bt.off.title"); text = T("bt.off.text"); mood = PugMood::Sleep; acc = PugAccessory::Nightcap; break;
    default: break;
    }

    float W = max.x - min.x, H = max.y - min.y;
    float cw = std::min(W, S(600));
    float pugSize = std::clamp(H * 0.26f, S(90), S(170));
    float wrap = cw - S(80);
    float textH = TextSize(fonts::Regular, fonts::kBody, text, wrap).y;
    std::string detail = (st == St::NotReady && m_bt) ? m_bt->StatusError() : std::string();
    float detailH = detail.empty() ? 0.0f : TextSize(fonts::Regular, fonts::kSmall, detail.c_str(), wrap).y + S(10);
    float ch = std::min(H, S(40) + pugSize * 1.1f + S(46) + textH + detailH + S(28) + S(48) + S(40));
    ImVec2 cmin(min.x + (W - cw) * 0.5f, min.y + (H - ch) * 0.5f);
    ImVec2 cmax(cmin.x + cw, cmin.y + ch);
    Card(cmin, cmax, 1.0f, S(34));
    float cx = (cmin.x + cmax.x) * 0.5f;
    float y = cmin.y + S(40);

    ImVec2 pc(cx, y + pugSize * 0.5f);
    m_sidePug.Update(pc, pugSize, mood != PugMood::Sleep);
    PugParams pp;
    pp.colors = p.pug;
    pp.mood = mood;
    pp.accessory = acc;
    pp.blink = mood == PugMood::Sleep ? 1.0f : 0.0f;
    m_sidePug.Fill(pp);
    DrawPug(dl, pc, pugSize, pp);
    ImGui::SetCursorScreenPos(ImVec2(pc.x - pugSize * 0.5f, pc.y - pugSize * 0.5f));
    if (ImGui::InvisibleButton("##statepug", ImVec2(pugSize, pugSize)))
        PokePug(m_sidePug, pc, pugSize, mood == PugMood::Sleep);
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    y += pugSize * 1.1f;

    DrawTextCentered(dl, fonts::Black, 24.0f, ImVec2(cx, y + S(16)), Col(p.text), title, wrap);
    y += S(46);
    DrawTextCentered(dl, fonts::Regular, fonts::kBody, ImVec2(cx, y + textH * 0.5f), Col(p.textDim), text, wrap);
    y += textH + S(10);
    if (!detail.empty())
    {
        DrawTextCentered(dl, fonts::Regular, fonts::kSmall, ImVec2(cx, y + detailH * 0.5f - S(5)), Col(p.textFaint), detail.c_str(), wrap);
        y += detailH;
    }
    y += S(18);

    // Buttons: what can be done about it.
    struct Action { const char* label; const char* icon; ButtonStyle style; int id; };
    std::vector<Action> actions;
    switch (st)
    {
    case St::Off: actions.push_back({ T("bt.turn_on"), ICON_POWER, ButtonStyle::Accent, 1 }); break;
    case St::SoftBlocked: actions.push_back({ T("bt.unblock"), ICON_LOCK_OPEN, ButtonStyle::Accent, 1 }); break;
    case St::HardBlocked:
        actions.push_back({ T("bt.doctor"), ICON_STETHOSCOPE, ButtonStyle::Accent, 2 });
        actions.push_back({ T("bt.os_settings"), ICON_EXTERNAL_LINK, ButtonStyle::Glass, 3 });
        break;
    case St::NoAdapter:
        actions.push_back({ T("bt.doctor"), ICON_STETHOSCOPE, ButtonStyle::Accent, 2 });
        actions.push_back({ T("bt.demo"), ICON_SPARKLES, ButtonStyle::Glass, 5 });
        break;
    case St::NotReady:
        actions.push_back({ T("bt.retry"), ICON_REFRESH_CW, ButtonStyle::Accent, 4 });
        actions.push_back({ T("bt.doctor"), ICON_STETHOSCOPE, ButtonStyle::Glass, 2 });
        actions.push_back({ T("bt.demo"), ICON_SPARKLES, ButtonStyle::Glass, 5 });
        break;
    case St::NoBackend: actions.push_back({ T("bt.demo"), ICON_SPARKLES, ButtonStyle::Accent, 5 }); break;
    default: break;
    }
    float total = 0.0f;
    for (const Action& a : actions)
    {
        ButtonOpts o;
        o.icon = a.icon;
        total += ButtonSize(a.label, o).x + S(10);
    }
    total -= S(10);
    float bx = cx - total * 0.5f;
    for (const Action& a : actions)
    {
        ButtonOpts o;
        o.icon = a.icon;
        o.style = a.style;
        float w = ButtonSize(a.label, o).x;
        ImGui::SetCursorScreenPos(ImVec2(bx, y));
        if (Button(a.label, o))
        {
            switch (a.id)
            {
            case 1: SetPowered(true); break;
            case 2: GoTo(Screen::Doctor); break;
            case 3: platform::OpenBluetoothSettings(); break;
            case 4: StopBackend(); StartBackend(); break;
            case 5: SwitchDemo(true); break;
            default: break;
            }
        }
        bx += w + S(10);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Devices
// ---------------------------------------------------------------------------

void App::DrawDevices(float top, float bottom)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const Palette& p = P();
    const float M = S(kMargin);
    const float left = vp->WorkPos.x + M, right = vp->WorkPos.x + vp->WorkSize.x - M;
    const float W = right - left;
    if (DrawBluetoothState(ImVec2(left, top), ImVec2(right, bottom)))
        return;

    // Header with the scan button.
    bool scanning = Scanning();
    ButtonOpts so;
    so.style = scanning ? ButtonStyle::Glass : ButtonStyle::Accent;
    so.icon = scanning ? ICON_SQUARE : ICON_RADAR;
    so.silent = true;
    const char* scanLabel = scanning ? T("dev.stop_scan") : T("dev.scan");
    ImVec2 sbs = ButtonSize(scanLabel, so);
    DrawPageHeader(ImVec2(left + S(4), top - S(4)), W - sbs.x - S(20), T("dev.title"),
                   scanning ? T("dev.subtitle.scanning") : T("dev.subtitle"), PugAccessory::None);
    ImGui::SetCursorScreenPos(ImVec2(right - sbs.x - S(6), top - S(4) + (S(kHeaderH) - sbs.y) * 0.5f));
    if (Button(scanLabel, so))
    {
        if (scanning)
        {
            sound::Play(Sfx::Tap);
            StopScan();
        }
        else
            StartScan(45.0);
    }

    // Who is where.
    std::vector<const bt::Device*> paired, nearby;
    int hidden = 0;
    for (const bt::Device& d : m_bt->Devices())
    {
        if (d.paired)
        {
            paired.push_back(&d);
            continue;
        }
        // Remembered by the stack but not heard for a while. Recently seen ones stay listed
        // after the scan ends (the stack can still reach them), so the list doesn't empty
        // itself the moment pairing stops the scan.
        if (d.rssi == bt::kNoRssi && FlowOf(d.id) == Flow::None && !scanning && m_now - d.lastSeen > 120.0)
            continue;
        if (!m_settings.showNameless && bt::IsNameless(d))
        {
            hidden++;
            continue;
        }
        bool match = true;
        switch (m_nearbyFilter)
        {
        case 1: match = bt::IsInput(d.kind); break;
        case 2: match = bt::IsAudio(d.kind); break;
        case 3: match = !bt::IsInput(d.kind) && !bt::IsAudio(d.kind); break;
        default: break;
        }
        if (match)
            nearby.push_back(&d);
    }
    std::stable_sort(paired.begin(), paired.end(), [&](const bt::Device* a, const bt::Device* b) {
        if (a->connected != b->connected)
            return a->connected;
        return DeviceName(*a) < DeviceName(*b);
    });
    // In the order they were found: rows that jump around are impossible to click.
    std::stable_sort(nearby.begin(), nearby.end(), [](const bt::Device* a, const bt::Device* b) {
        if (a->firstSeen != b->firstSeen)
            return a->firstSeen < b->firstSeen;
        return a->id < b->id;
    });

    float y = top + S(kHeaderH) + S(4);
    bool wide = W > S(880);
    const float gap = S(16);
    const float pad = S(18);

    auto nearbyHeader = [&](float width) {
        char count[32];
        std::snprintf(count, sizeof(count), "%d", (int)nearby.size());
        ImVec2 hp = ImGui::GetCursorScreenPos();
        CardTitle(ICON_RADAR, T("dev.nearby"), nullptr);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float tw = TextSize(fonts::Bold, fonts::kSmall, (std::string(ICON_RADAR "  ") + T("dev.nearby")).c_str()).x;
        DrawBadge(dl, ImVec2(hp.x + tw + S(10), hp.y + S(1)), count, scanning ? p.accent : p.textDim, false);
        // Filter.
        const char* fl[4] = { T("dev.filter.all"), T("dev.filter.input"), T("dev.filter.audio"), T("dev.filter.other") };
        float fw = std::min(S(380), width - tw - S(70));
        if (fw > S(220))
        {
            ImGui::SetCursorScreenPos(ImVec2(hp.x + width - fw, hp.y - S(8)));
            ImGui::PushID("filter");
            Segmented("##f", fl, nullptr, 4, &m_nearbyFilter, fw);
            ImGui::PopID();
            ImGui::SetCursorScreenPos(ImVec2(hp.x, hp.y + S(40)));
            ImGui::Dummy(ImVec2(0, 0));
        }
    };

    auto nearbyBody = [&](float width) {
        if (nearby.empty())
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 c(ImGui::GetCursorScreenPos().x + width * 0.5f, ImGui::GetCursorScreenPos().y + S(56));
            PugParams pp;
            pp.colors = AvatarColors(4242u);
            pp.mood = scanning ? PugMood::Sniff : PugMood::Idle;
            pp.time = Time();
            pp.tilt = scanning && !ReducedMotion() ? std::sin(Time() * 2.2f) * 0.1f : 0.0f;
            if (scanning)
                RadarRings(dl, c, S(60), p.accent, 0.6f);
            DrawPug(dl, c, S(70), pp);
            const char* t1 = scanning ? T("dev.nearby.searching") : T("dev.nearby.empty");
            DrawTextCentered(dl, fonts::Bold, fonts::kBody, ImVec2(c.x, c.y + S(62)), Col(p.text), t1, width - S(40));
            float hh = TextSize(fonts::Regular, fonts::kSmall, T("dev.nearby.howto"), width - S(60)).y;
            DrawTextCentered(dl, fonts::Regular, fonts::kSmall, ImVec2(c.x, c.y + S(88) + hh * 0.5f), Col(p.textDim), T("dev.nearby.howto"), width - S(60));
            ImGui::Dummy(ImVec2(width, S(150) + hh));
        }
        else
            DeviceList("nearby", nearby, true);
        if (hidden > 0)
        {
            std::string label = Fmt(T("dev.hidden_nameless"), { std::to_string(hidden) });
            ButtonOpts o;
            o.style = ButtonStyle::Ghost;
            o.small = true;
            o.icon = ICON_EYE;
            if (Button(label.c_str(), o))
            {
                m_settings.showNameless = true;
                SaveSettings();
                m_seenInit = false;
            }
        }
        else if (!nearby.empty())
            TextColored(fonts::Regular, 13.0f, p.textFaint, T("dev.nearby.footer"), width - S(10));
    };

    auto pairedHeader = [&]() {
        char count[32];
        std::snprintf(count, sizeof(count), "%d", (int)paired.size());
        ImVec2 hp = ImGui::GetCursorScreenPos();
        CardTitle(ICON_HEART, T("dev.mine"), nullptr);
        float tw = TextSize(fonts::Bold, fonts::kSmall, (std::string(ICON_HEART "  ") + T("dev.mine")).c_str()).x;
        DrawBadge(ImGui::GetWindowDrawList(), ImVec2(hp.x + tw + S(10), hp.y + S(1)), count, p.textDim, false);
    };

    auto pairedBody = [&](float width) {
        if (paired.empty())
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 c(ImGui::GetCursorScreenPos().x + width * 0.5f, ImGui::GetCursorScreenPos().y + S(52));
            PugParams pp;
            pp.colors = AvatarColors(777u);
            pp.mood = PugMood::Idle;
            pp.time = Time();
            DrawPug(dl, c, S(64), pp);
            DrawPugPaws(dl, ImVec2(c.x, c.y + S(30)), S(64), pp.colors);
            DrawTextCentered(dl, fonts::Bold, fonts::kBody, ImVec2(c.x, c.y + S(64)), Col(p.text), T("dev.mine.empty"), width - S(40));
            DrawTextCentered(dl, fonts::Regular, fonts::kSmall, ImVec2(c.x, c.y + S(90)), Col(p.textDim), T("dev.mine.empty.hint"), width - S(60));
            ImGui::Dummy(ImVec2(width, S(140)));
        }
        else
            DeviceList("paired", paired, false);
    };

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(10), S(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), S(6)));
    if (wide)
    {
        float lw = std::floor((W - gap) * 0.45f);
        ImVec2 a0(left, y), a1(left + lw, bottom);
        ImVec2 b0(left + lw + gap, y), b1(right, bottom);
        Card(a0, a1);
        Card(b0, b1);

        ImGui::SetCursorScreenPos(ImVec2(a0.x + pad, a0.y + pad));
        ImGui::BeginGroup();
        pairedHeader();
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(ImVec2(a0.x + pad - S(10), a0.y + pad + S(34)));
        ImGui::BeginChild("##pairedlist", ImVec2(lw - pad * 2.0f + S(20), a1.y - a0.y - pad * 2.0f - S(30)), ImGuiChildFlags_None, appui::kListFlags);
        pairedBody(ImGui::GetContentRegionAvail().x);
        ImGui::EndChild();

        float rw = b1.x - b0.x;
        ImGui::SetCursorScreenPos(ImVec2(b0.x + pad, b0.y + pad));
        ImGui::BeginGroup();
        nearbyHeader(rw - pad * 2.0f);
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(ImVec2(b0.x + pad - S(10), b0.y + pad + S(34)));
        ImGui::BeginChild("##nearbylist", ImVec2(rw - pad * 2.0f + S(20), b1.y - b0.y - pad * 2.0f - S(30)), ImGuiChildFlags_None, appui::kListFlags);
        nearbyBody(ImGui::GetContentRegionAvail().x);
        ImGui::EndChild();
    }
    else
    {
        ImVec2 a0(left, y), a1(right, bottom);
        Card(a0, a1);
        ImGui::SetCursorScreenPos(ImVec2(a0.x + pad - S(10), a0.y + pad - S(4)));
        ImGui::BeginChild("##alllist", ImVec2(W - pad * 2.0f + S(20), a1.y - a0.y - pad * 2.0f + S(8)), ImGuiChildFlags_None, appui::kListFlags);
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::Indent(S(10));
        pairedHeader();
        ImGui::Unindent(S(10));
        pairedBody(w);
        ImGui::Dummy(ImVec2(0, S(10)));
        ImGui::Indent(S(10));
        nearbyHeader(w - S(20));
        ImGui::Unindent(S(10));
        nearbyBody(w);
        ImGui::EndChild();
    }
    ImGui::PopStyleVar(2);
}

void App::DeviceList(const char* id, const std::vector<const bt::Device*>& list, bool nearby)
{
    ImGui::PushID(id);
    float w = ImGui::GetContentRegionAvail().x;
    for (const bt::Device* d : list)
        DeviceRow(*d, nearby, w);
    ImGui::PopID();
}

void App::DeviceRow(const bt::Device& d, bool nearby, float width)
{
    const Palette& p = P();
    ImGui::PushID(d.id.c_str());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = S(70);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 mx(pos.x + width, pos.y + h);
    float appear = Approach(ImGui::GetID("##appear"), 1.0f, 7.0f, 0.0f);
    appui::Fade fade(appear);
    pos.x += (1.0f - appear) * S(18);
    mx.x += (1.0f - appear) * S(18);

    ImGui::BeginGroup();
    ImGui::SetNextItemAllowOverlap();
    bool clicked = ImGui::InvisibleButton("##row", ImVec2(width, h));
    bool hovered = ImGui::IsItemHovered();
    float hov = Approach(ImGui::GetID("##hov"), hovered ? 1.0f : 0.0f, 16.0f);
    if (hov > 0.01f)
        dl->AddRectFilled(pos, mx, Col(p.hover, hov), S(22));
    if (hovered)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float cy = pos.y + h * 0.5f;

    float av = S(50);
    ImVec2 ac(pos.x + S(10) + av * 0.5f, cy);
    DrawDeviceAvatar(dl, ac, av, d, DeviceMood(d));

    // Right to left: action, battery, signal.
    float rx = mx.x - S(8);
    Flow flow = FlowOf(d.id);
    if (flow != Flow::None)
    {
        if (flow == Flow::Pairing)
        {
            ImGui::SetCursorScreenPos(ImVec2(rx - S(34), cy - S(17)));
            if (IconButton("##cancel", ICON_X, 34.0f, ButtonStyle::Glass, T("act.cancel")))
                CancelPairing(d.id);
            rx -= S(44);
        }
        PawLoader(dl, ImVec2(rx - S(30), cy), S(14), p.accent);
        rx -= S(66);
    }
    else
    {
        bool connect = !d.connected;
        ButtonOpts bo;
        bo.small = true;
        bo.style = (nearby || !d.paired) ? ButtonStyle::Accent : ButtonStyle::Glass;
        bo.icon = connect ? ICON_LINK : ICON_UNLINK;
        const char* label = connect ? T("act.connect") : T("act.disconnect");
        ImVec2 bs = ButtonSize(label, bo);
        if (width < S(430))
        {
            // Narrow: just the icon.
            ImGui::SetCursorScreenPos(ImVec2(rx - S(36), cy - S(18)));
            if (IconButton("##act", bo.icon, 36.0f, bo.style, label))
                connect ? ConnectDevice(d.id) : DisconnectDevice(d.id);
            rx -= S(46);
        }
        else
        {
            ImGui::SetCursorScreenPos(ImVec2(rx - bs.x, cy - bs.y * 0.5f));
            if (Button(label, bo))
                connect ? ConnectDevice(d.id) : DisconnectDevice(d.id);
            rx -= bs.x + S(12);
        }
    }
    if (d.battery >= 0 && width > S(360))
    {
        char b[16];
        std::snprintf(b, sizeof(b), "%d%%", d.battery);
        std::string s = std::string(BatteryIcon(d.battery)) + " " + b;
        float bw = TextSize(fonts::Bold, 13.0f, s.c_str()).x;
        DrawText(dl, fonts::Bold, 13.0f, ImVec2(rx - bw, cy - S(9)), Col(BatteryColor(d.battery)), s.c_str());
        rx -= bw + S(12);
    }
    if (d.rssi != bt::kNoRssi && width > S(330))
    {
        float sw = S(44);
        ImVec2 smin(rx - sw, cy - S(9));
        DrawPawSignal(dl, smin, S(18), bt::SignalLevel(d.rssi), Col(p.text, 0.75f), Col(p.textFaint, 0.30f));
        if (ImGui::IsMouseHoveringRect(smin, ImVec2(smin.x + sw, smin.y + S(18))))
        {
            char tip[64];
            std::snprintf(tip, sizeof(tip), "%s: %d dBm", T("dlg.signal"), d.rssi);
            ImGui::SetTooltip("%s", tip);
        }
        rx -= sw + S(12);
    }

    // Name and status.
    float tx = ac.x + av * 0.5f + S(14);
    float tw = std::max(S(40), rx - tx);
    std::string name = DeviceName(d);
    bool nameless = bt::IsNameless(d);
    ImU32 nameCol = Col(nameless ? p.textDim : p.text);
    DrawText(dl, fonts::Bold, fonts::kBody, ImVec2(tx, cy - S(21)), nameCol, Ellipsize(fonts::Bold, fonts::kBody, name.c_str(), tw));
    if (nameless)
    {
        float nw = TextSize(fonts::Bold, fonts::kBody, Ellipsize(fonts::Bold, fonts::kBody, name.c_str(), tw)).x;
        const char* hb = T("dev.badge.hidden");
        if (nw + BadgeSize(hb).x + S(8) < tw)
        {
            ImVec2 bp(tx + nw + S(8), cy - S(20));
            DrawBadge(dl, bp, hb, p.accent, false);
            if (ImGui::IsMouseHoveringRect(bp, ImVec2(bp.x + BadgeSize(hb).x, bp.y + BadgeSize(hb).y)))
                ImGui::SetTooltip("%s", T("dev.badge.hidden.tip"));
        }
    }
    auto err = m_errors.find(d.id);
    std::string status;
    ImVec4 statusCol = p.textDim;
    if (flow == Flow::None && err != m_errors.end() && m_now - err->second.time < 60.0)
    {
        status = std::string(ICON_CIRCLE_ALERT " ") + T(bt::ExplainError(err->second.errName, err->second.errMsg).titleKey);
        statusCol = p.bad;
    }
    else
    {
        status = DeviceStatus(d);
        if (d.connected)
            statusCol = p.good;
        else if (flow != Flow::None)
            statusCol = p.accent;
    }
    DrawText(dl, fonts::Regular, fonts::kSmall, ImVec2(tx, cy + S(3)), Col(statusCol), Ellipsize(fonts::Regular, fonts::kSmall, status.c_str(), tw));
    ImGui::EndGroup();

    if (clicked)
        OpenDialog(Dialog::Device, d.id);
    ImGui::PopID();
}

// ---------------------------------------------------------------------------
// Pug Doctor
// ---------------------------------------------------------------------------

void App::DrawDoctor(float top, float bottom)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const Palette& p = P();
    const float M = S(kMargin);
    const float left = vp->WorkPos.x + M, right = vp->WorkPos.x + vp->WorkSize.x - M;
    const float W = right - left;

    // Re-check now and then while the screen is open (it only reads state).
    if (m_fixRunning.empty() && (m_diag.empty() || (m_diagDirty && m_now - m_diagTime > 1.0)))
        RunDiagnose();

    ButtonOpts ro;
    ro.icon = ICON_REFRESH_CW;
    ro.style = ButtonStyle::Glass;
    ImVec2 rbs = ButtonSize(T("doc.recheck"), ro);
    DrawPageHeader(ImVec2(left + S(4), top - S(4)), W - rbs.x - S(20), T("doc.title"), T("doc.subtitle"), PugAccessory::Doctor);
    ImGui::SetCursorScreenPos(ImVec2(right - rbs.x - S(6), top - S(4) + (S(kHeaderH) - rbs.y) * 0.5f));
    if (Button(T("doc.recheck"), ro))
    {
        RunDiagnose();
        AddToast(Toast::Kind::Info, T("doc.rechecked"), "");
    }

    float y = top + S(kHeaderH) + S(4);
    ImGui::SetCursorScreenPos(ImVec2(left - S(6), y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6), S(6)));
    ImGui::BeginChild("##doctor", ImVec2(W + S(12), bottom - y + S(6)), ImGuiChildFlags_AlwaysUseWindowPadding, appui::kListFlags);
    ImGui::PopStyleVar();
    float cw = ImGui::GetContentRegionAvail().x - S(4);

    int problems = 0, warnings = 0;
    for (const bt::DiagItem& d : m_diag)
    {
        if (d.state == bt::DiagState::Problem) problems++;
        if (d.state == bt::DiagState::Warning) warnings++;
    }

    // Summary.
    if (BeginSection("##summary", cw))
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 sp = ImGui::GetCursorScreenPos();
        const char* icon = problems ? ICON_OCTAGON_ALERT : (warnings ? ICON_TRIANGLE_ALERT : ICON_BADGE_CHECK);
        ImVec4 col = problems ? p.bad : (warnings ? p.warn : p.good);
        DrawTextCentered(dl, fonts::Regular, 30.0f, ImVec2(sp.x + S(20), sp.y + S(22)), Col(col), icon);
        std::string title = problems ? Fmt(T("doc.summary.problems"), { std::to_string(problems) })
                                     : (warnings ? Fmt(T("doc.summary.warnings"), { std::to_string(warnings) }) : std::string(T("doc.summary.ok")));
        float tw = ImGui::GetContentRegionAvail().x - S(56);
        ImGui::SetCursorScreenPos(ImVec2(sp.x + S(52), sp.y));
        ImGui::BeginGroup();
        TextColored(fonts::Bold, 19.0f, p.text, title.c_str(), tw);
        TextColored(fonts::Regular, fonts::kSmall, p.textDim, problems || warnings ? T("doc.summary.hint") : T("doc.summary.ok.hint"), tw);
        ImGui::EndGroup();
    }
    EndSection();

    // Problems first, then the tools (things worth trying, with a button), then one compact
    // card for everything that checked out fine, so what needs fixing is never below the fold.
    std::vector<const bt::DiagItem*> issues, tools, healthy;
    for (const bt::DiagItem& d : m_diag)
    {
        if (d.state == bt::DiagState::Problem || d.state == bt::DiagState::Warning)
            issues.push_back(&d);
        else if (d.state == bt::DiagState::Ok)
            healthy.push_back(&d);
        else
            tools.push_back(&d);
    }
    std::stable_sort(issues.begin(), issues.end(), [](const bt::DiagItem* a, const bt::DiagItem* b) {
        return a->state == bt::DiagState::Problem && b->state != bt::DiagState::Problem;
    });

    auto itemCard = [&](const bt::DiagItem& item) {
            ImGui::PushID(item.id.c_str());
            if (BeginSection("##item", cw))
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2 sp = ImGui::GetCursorScreenPos();
                float avail = ImGui::GetContentRegionAvail().x;
                const char* icon = ICON_INFO;
                ImVec4 col = p.textDim;
                switch (item.state)
                {
                case bt::DiagState::Ok: icon = ICON_CIRCLE_CHECK; col = p.good; break;
                case bt::DiagState::Problem: icon = ICON_CIRCLE_X; col = p.bad; break;
                case bt::DiagState::Warning: icon = ICON_TRIANGLE_ALERT; col = p.warn; break;
                default: break;
                }
                dl->AddCircleFilled(ImVec2(sp.x + S(18), sp.y + S(18)), S(18), Col(col, p.dark ? 0.22f : 0.16f));
                DrawTextCentered(dl, fonts::Regular, 19.0f, ImVec2(sp.x + S(18), sp.y + S(19)), Col(col), icon);

                float fixW = 0.0f;
                const char* fixLabel = item.fixLabelKey.empty() ? nullptr : T(item.fixLabelKey.c_str());
                ButtonOpts fo;
                fo.small = true;
                fo.icon = ICON_WAND_SPARKLES;
                fo.style = item.state == bt::DiagState::Problem || item.state == bt::DiagState::Warning ? ButtonStyle::Accent : ButtonStyle::Glass;
                if (!item.fixId.empty() && fixLabel)
                    fixW = ButtonSize(fixLabel, fo).x + S(12);
                float tw = avail - S(50) - fixW;

                ImGui::SetCursorScreenPos(ImVec2(sp.x + S(50), sp.y));
                ImGui::BeginGroup();
                TextColored(fonts::Bold, fonts::kBody, p.text, T(item.titleKey.c_str()), tw);
                if (!item.detailKey.empty())
                    TextColored(fonts::Regular, fonts::kSmall, p.textDim, T(item.detailKey.c_str()), tw);
                if (!item.detail.empty())
                {
                    TextColored(fonts::Regular, 13.0f, p.textFaint, item.detail.c_str(), tw);
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        ImGui::SetTooltip("%s", T("doc.copy.tip"));
                    }
                    if (ImGui::IsItemClicked())
                    {
                        ImGui::SetClipboardText(item.detail.c_str());
                        sound::Play(Sfx::Tap);
                    }
                }
                if (!item.command.empty())
                {
                    ImVec2 cp = ImGui::GetCursorScreenPos();
                    std::string cmd = "$ " + item.command;
                    ImVec2 ts = TextSize(fonts::Bold, 13.0f, cmd.c_str(), tw - S(60));
                    ImVec2 boxMax(cp.x + std::min(tw, ts.x + S(56)), cp.y + ts.y + S(14));
                    dl->AddRectFilled(cp, boxMax, Col(p.dark ? ImVec4(0, 0, 0, 0.30f) : ImVec4(0.25f, 0.15f, 0.10f, 0.07f)), S(10));
                    DrawText(dl, fonts::Bold, 13.0f, ImVec2(cp.x + S(10), cp.y + S(7)), Col(p.textDim), cmd.c_str(), tw - S(60));
                    ImGui::SetCursorScreenPos(ImVec2(boxMax.x - S(34), cp.y + (boxMax.y - cp.y - S(30)) * 0.5f));
                    if (IconButton("##copy", ICON_COPY, 30.0f, ButtonStyle::Ghost, T("doc.copy")))
                    {
                        ImGui::SetClipboardText(item.command.c_str());
                        AddToast(Toast::Kind::Info, T("doc.copied"), item.command);
                    }
                    ImGui::SetCursorScreenPos(ImVec2(cp.x, boxMax.y));
                    ImGui::Dummy(ImVec2(0, 0));
                }
                ImGui::EndGroup();

                if (fixW > 0.0f)
                {
                    ImGui::SetCursorScreenPos(ImVec2(sp.x + avail - fixW + S(12), sp.y));
                    if (m_fixRunning == item.fixId)
                        PawLoader(dl, ImVec2(sp.x + avail - fixW * 0.5f + S(6), sp.y + S(17)), S(13), p.accent);
                    else
                    {
                        fo.disabled = !m_fixRunning.empty();
                        if (Button(fixLabel, fo))
                            RunFix(item.fixId);
                    }
                }
            }
            EndSection();
            ImGui::PopID();
    };
    for (const bt::DiagItem* item : issues)
        itemCard(*item);

    if (!healthy.empty() && BeginSection("##healthy", cw))
    {
        CardTitle(ICON_BADGE_CHECK, T("doc.healthy"));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float avail = ImGui::GetContentRegionAvail().x;
        float titleW = 0.0f;
        for (const bt::DiagItem* item : healthy)
            titleW = std::max(titleW, TextSize(fonts::Bold, fonts::kSmall + 0.5f, T(item->titleKey.c_str())).x);
        titleW = std::min(titleW + S(24), avail * 0.45f);
        for (const bt::DiagItem* item : healthy)
        {
            ImGui::PushID(item->id.c_str());
            ImVec2 rp = ImGui::GetCursorScreenPos();
            const float rh = S(28);
            DrawTextCentered(dl, fonts::Regular, 16.0f, ImVec2(rp.x + S(12), rp.y + rh * 0.5f + 1.0f), Col(p.good), ICON_CIRCLE_CHECK);
            DrawText(dl, fonts::Bold, fonts::kSmall + 0.5f, ImVec2(rp.x + S(32), rp.y + S(5)), Col(p.text),
                     Ellipsize(fonts::Bold, fonts::kSmall + 0.5f, T(item->titleKey.c_str()), titleW - S(8)));
            if (!item->detail.empty())
            {
                float dx = rp.x + S(32) + titleW;
                const char* shown = Ellipsize(fonts::Regular, 13.0f, item->detail.c_str(), avail - (dx - rp.x));
                ImGui::SetCursorScreenPos(ImVec2(dx, rp.y));
                ImVec2 ds = TextSize(fonts::Regular, 13.0f, shown);
                bool clicked = ImGui::InvisibleButton("##detail", ImVec2(std::max(ds.x, 1.0f), rh));
                bool hov = ImGui::IsItemHovered();
                if (hov)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip("%s", T("doc.copy.tip"));
                }
                if (clicked)
                {
                    ImGui::SetClipboardText(item->detail.c_str());
                    sound::Play(Sfx::Tap);
                }
                DrawText(dl, fonts::Regular, 13.0f, ImVec2(dx, rp.y + S(6)), Col(hov ? p.textDim : p.textFaint), shown);
            }
            ImGui::SetCursorScreenPos(rp);
            ImGui::Dummy(ImVec2(avail, rh));
            ImGui::PopID();
        }
    }
    if (!healthy.empty())
        EndSection();

    for (const bt::DiagItem* item : tools)
        itemCard(*item);

    // Common problems and what to do about them.
    if (BeginSection("##faq", cw))
    {
        CardTitle(ICON_CIRCLE_HELP, T("faq.title"));
        float avail = ImGui::GetContentRegionAvail().x;
        for (int i = 1; i <= 6; i++)
        {
            char qk[16], ak[16];
            std::snprintf(qk, sizeof(qk), "faq.%d.q", i);
            std::snprintf(ak, sizeof(ak), "faq.%d.a", i);
            ImGui::PushID(i);
            bool open = m_openFaq == i;
            ImVec2 qp = ImGui::GetCursorScreenPos();
            ImVec2 qs = TextSize(fonts::Bold, fonts::kBody, T(qk), avail - S(40));
            float qh = qs.y + S(16);
            if (ImGui::InvisibleButton("##q", ImVec2(avail, qh)))
            {
                m_openFaq = open ? -1 : i;
                sound::Play(open ? Sfx::Close : Sfx::Open, 0.6f);
            }
            bool hov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (hov)
            {
                dl->AddRectFilled(qp, ImVec2(qp.x + avail, qp.y + qh), Col(p.hover), S(12));
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            DrawText(dl, fonts::Regular, fonts::kBody, ImVec2(qp.x + S(6), qp.y + S(8)), Col(p.textDim), open ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT);
            DrawText(dl, fonts::Bold, fonts::kBody, ImVec2(qp.x + S(32), qp.y + S(8)), Col(p.text), T(qk), avail - S(40));
            if (open)
            {
                ImGui::Indent(S(32));
                TextColored(fonts::Regular, fonts::kSmall + 0.5f, p.textDim, T(ak), avail - S(44));
                ImGui::Unindent(S(32));
                ImGui::Dummy(ImVec2(0, S(4)));
            }
            ImGui::PopID();
        }
    }
    EndSection();

    // What the Bluetooth stack said.
    if (BeginSection("##log", cw))
    {
        ImVec2 lp = ImGui::GetCursorScreenPos();
        float avail = ImGui::GetContentRegionAvail().x;
        CardTitle(ICON_TERMINAL, T("doc.log"));
        ImGui::SetCursorScreenPos(ImVec2(lp.x + avail - S(54), lp.y - S(2)));
        bool show = m_showLog;
        if (Toggle("##showlog", &show))
            m_showLog = show;
        ImGui::SetCursorScreenPos(ImVec2(lp.x, lp.y + S(34)));
        if (m_showLog)
        {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(10), S(8)));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, p.dark ? ImVec4(0, 0, 0, 0.30f) : ImVec4(0.25f, 0.15f, 0.10f, 0.06f));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, S(12));
            ImGui::BeginChild("##loglines", ImVec2(avail, S(240)), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoSavedSettings);
            ImGui::PushFont(fonts::Regular, 13.0f);
            for (const LogLine& l : m_log)
            {
                ImVec4 c = l.level == bt::LogLevel::Error ? p.bad : (l.level == bt::LogLevel::Warn ? p.warn : p.textDim);
                char ts[32];
                std::snprintf(ts, sizeof(ts), "%7.1f  ", l.time);
                ImGui::PushStyleColor(ImGuiCol_Text, p.textFaint);
                ImGui::TextUnformatted(ts);
                ImGui::PopStyleColor();
                ImGui::SameLine(0, 0);
                ImGui::PushStyleColor(ImGuiCol_Text, c);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(l.text.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - S(20))
                ImGui::SetScrollHereY(1.0f);
            ImGui::PopFont();
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            ButtonOpts co;
            co.small = true;
            co.icon = ICON_CLIPBOARD_COPY;
            if (Button(T("doc.copy_log"), co))
            {
                std::string all;
                for (const LogLine& l : m_log)
                {
                    char ts[32];
                    std::snprintf(ts, sizeof(ts), "[%7.1f] ", l.time);
                    all += ts + l.text + "\n";
                }
                ImGui::SetClipboardText(all.c_str());
                AddToast(Toast::Kind::Info, T("doc.copied"), "");
            }
        }
        else
            TextColored(fonts::Regular, fonts::kSmall, p.textDim, T("doc.log.hint"), avail);
    }
    EndSection();
    ImGui::EndChild();
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

void App::DrawSettings(float top, float bottom)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const Palette& p = P();
    const float M = S(kMargin);
    const float left = vp->WorkPos.x + M, right = vp->WorkPos.x + vp->WorkSize.x - M;
    const float W = right - left;
    DrawPageHeader(ImVec2(left + S(4), top - S(4)), W, T("set.title"), T("set.subtitle"), PugAccessory::None);

    float y = top + S(kHeaderH) + S(4);
    float cw = std::min(W, S(820));
    float x0 = left + (W - cw) * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(x0 - S(6), y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6), S(6)));
    ImGui::BeginChild("##settings", ImVec2(cw + S(12), bottom - y + S(6)), ImGuiChildFlags_AlwaysUseWindowPadding, appui::kListFlags);
    ImGui::PopStyleVar();
    float sw = ImGui::GetContentRegionAvail().x - S(4);
    bool save = false;

    // Language.
    if (BeginSection("##lang", sw))
    {
        CardTitle(ICON_LANGUAGES, T("set.language"));
        const Language* l = I18n::Get().Current();
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float avail = ImGui::GetContentRegionAvail().x;
        ButtonOpts o;
        o.icon = ICON_GLOBE;
        ImVec2 bs = ButtonSize(T("set.language.change"), o);
        ImGui::BeginGroup();
        TextColored(fonts::Bold, 19.0f, p.text, l ? l->name.c_str() : "English", avail - bs.x - S(20));
        TextColored(fonts::Regular, fonts::kSmall, p.textDim, T("set.language.hint"), avail - bs.x - S(20));
        ImGui::EndGroup();
        float gh = ImGui::GetItemRectSize().y;
        ImGui::SetCursorScreenPos(ImVec2(rp.x + avail - bs.x, rp.y + (gh - bs.y) * 0.5f));
        if (Button(T("set.language.change"), o))
            OpenDialog(Dialog::Language, "", true);
    }
    EndSection();

    // Look: pug coats.
    if (BeginSection("##look", sw))
    {
        CardTitle(ICON_PALETTE, T("set.look"));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float avail = ImGui::GetContentRegionAvail().x;
        int n = (int)PugTheme::Count;
        float cell = std::min(S(150), avail / (float)n);
        ImVec2 start = ImGui::GetCursorScreenPos();
        for (int i = 0; i < n; i++)
        {
            ImGui::PushID(i);
            ImVec2 cp(start.x + cell * i, start.y);
            ImGui::SetCursorScreenPos(cp);
            bool sel = (int)CurrentTheme() == i;
            if (ImGui::InvisibleButton("##coat", ImVec2(cell - S(8), S(118))) && !sel)
            {
                m_settings.theme = i;
                SetTheme((PugTheme)i);
                sound::Play(Sfx::Tab);
                save = true;
            }
            bool hov = ImGui::IsItemHovered();
            if (hov)
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImVec2 mn = cp, mxp(cp.x + cell - S(8), cp.y + S(118));
            float on = Approach(ImGui::GetID("##on"), sel ? 1.0f : 0.0f, 12.0f);
            if (on > 0.01f)
            {
                glass::Material m = ControlMaterial(on);
                m.glow = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.18f * on);
                glass::Panel(dl, mn, mxp, S(22), m);
            }
            else if (hov)
                dl->AddRectFilled(mn, mxp, Col(p.hover), S(22));
            PugParams pp;
            pp.colors = PugColorsFor((PugTheme)i);
            pp.mood = sel ? PugMood::Happy : PugMood::Idle;
            pp.tongue = sel ? 0.8f : 0.0f;
            pp.time = Time() + i;
            pp.shadow = false;
            DrawPug(dl, ImVec2((mn.x + mxp.x) * 0.5f, mn.y + S(48)), S(62), pp);
            DrawTextCentered(dl, sel ? fonts::Bold : fonts::Regular, fonts::kSmall, ImVec2((mn.x + mxp.x) * 0.5f, mn.y + S(98)),
                             Col(sel ? p.text : p.textDim), Ellipsize(fonts::Regular, fonts::kSmall, T(ThemeKey((PugTheme)i)), cell - S(16)));
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + S(126)));
        bool rm = m_settings.reduceMotion;
        if (ToggleRow("##motion", T("set.motion"), T("set.motion.desc"), &rm))
        {
            m_settings.reduceMotion = rm;
            SetReducedMotion(rm);
            save = true;
        }
    }
    EndSection();

    // Bluetooth.
    if (BeginSection("##bt", sw))
    {
        CardTitle(ICON_BLUETOOTH, T("set.bluetooth"));
        bool v = m_settings.showNameless;
        if (ToggleRow("##nameless", T("set.nameless"), T("set.nameless.desc"), &v))
        {
            m_settings.showNameless = v;
            m_seenInit = false;
            save = true;
        }
        v = m_settings.autoTrust;
        if (ToggleRow("##trust", T("set.autotrust"), T("set.autotrust.desc"), &v))
        {
            m_settings.autoTrust = v;
            save = true;
        }
        v = m_bt ? m_bt->IsDemo() : m_settings.demoMode;
        if (ToggleRow("##demo", T("set.demo"), T("set.demo.desc"), &v))
            SwitchDemo(v);
    }
    EndSection();

    // Sounds.
    if (BeginSection("##sound", sw))
    {
        CardTitle(ICON_MUSIC, T("set.sound"));
        bool v = m_settings.sounds;
        bool noDevice = !m_opts.mute && !sound::Available();
        if (ToggleRow("##sounds", T("set.sounds"), noDevice ? T("set.sounds.nodevice") : T("set.sounds.desc"), &v))
        {
            m_settings.sounds = v;
            sound::SetEnabled(v && !m_opts.mute);
            if (v)
                sound::Play(Sfx::ToggleOn);   // it was muted when the switch clicked
            save = true;
        }
        ImGui::BeginDisabled(!m_settings.sounds);
        ImVec2 vp0 = ImGui::GetCursorScreenPos();
        float avail = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float a = m_settings.sounds ? 1.0f : 0.45f;
        DrawText(dl, fonts::Bold, fonts::kBody, ImVec2(vp0.x, vp0.y + S(6)), Col(p.text, a), T("set.volume"));
        float lw = std::max(S(120), TextSize(fonts::Bold, fonts::kBody, T("set.volume")).x + S(20));
        DrawText(dl, fonts::Regular, fonts::kBody, ImVec2(vp0.x + lw, vp0.y + S(6)), Col(p.textDim, a), ICON_VOLUME_X);
        DrawText(dl, fonts::Regular, fonts::kBody, ImVec2(vp0.x + avail - S(22), vp0.y + S(6)), Col(p.textDim, a), ICON_VOLUME_2);
        ImGui::SetCursorScreenPos(ImVec2(vp0.x + lw + S(30), vp0.y));
        float vol = m_settings.soundVolume;
        if (Slider("##volume", &vol, avail - lw - S(64), !m_settings.sounds))
        {
            m_settings.soundVolume = vol;
            sound::SetVolume(vol);
        }
        if (ImGui::IsItemDeactivated())
            save = true;
        ImGui::EndDisabled();
        ImGui::Dummy(ImVec2(0, S(4)));
        v = m_settings.voiceGreeting;
        if (ToggleRow("##voice", T("set.voice"), T("set.voice.desc"), &v))
        {
            m_settings.voiceGreeting = v;
            save = true;
        }
        ButtonOpts o;
        o.small = true;
        o.icon = ICON_DOG;
        o.silent = true;
        if (Button(T("set.voice.test"), o))
        {
            m_lastSpeak = -100.0;
            SayHello();
            PokePug(m_sidePug, ImGui::GetItemRectMin(), S(40));
        }
        TextColored(fonts::Regular, 13.0f, p.textFaint, T("set.sound.credits"), ImGui::GetContentRegionAvail().x);
    }
    EndSection();

    // About.
    if (BeginSection("##about", sw))
    {
        CardTitle(ICON_PAW_PRINT, T("set.about"));
        std::string line = std::string("BluePug ") + BLUEPUG_VERSION + "  ·  " + platform::OsName() + "  ·  " +
                           (m_bt ? m_bt->Name() : T("bar.unavailable"));
        TextColored(fonts::Regular, fonts::kSmall, p.textDim, line.c_str());
        ButtonOpts o;
        o.small = true;
        o.icon = ICON_INFO;
        if (Button(T("set.about.open"), o))
            OpenDialog(Dialog::About, "", true);
        ImGui::SameLine();
        o.icon = ICON_ROTATE_CCW;
        if (Button(T("set.welcome_again"), o))
        {
            m_settings.firstRunDone = false;
            save = true;
            m_langSearch[0] = 0;
            GoTo(Screen::Hello);
        }
    }
    EndSection();
    ImGui::EndChild();

    if (save)
        SaveSettings();
}
