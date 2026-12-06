// Dialogs (pairing questions, device details, errors, language, about) and
// the toasts in the corner.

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

// Wrapped text centred in 'width', taking its place in the layout.
void CenteredText(ImFont* font, float size, const ImVec4& col, const char* text, float width)
{
    if (!text || !*text)
        return;
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 ts = TextSize(font, size, text, width);
    DrawTextCentered(ImGui::GetWindowDrawList(), font, size, ImVec2(pos.x + width * 0.5f, pos.y + ts.y * 0.5f), Col(col), text, width);
    ImGui::Dummy(ImVec2(width, ts.y));
}

// A row of buttons, centred. Returns the index of the clicked one or -1.
struct Btn
{
    const char* label;
    const char* icon;
    ButtonStyle style;
    bool        disabled;
};
int ButtonRow(const std::vector<Btn>& buttons, float width, bool fill = false)
{
    float total = 0.0f;
    std::vector<float> widths;
    for (const Btn& b : buttons)
    {
        ButtonOpts o;
        o.icon = b.icon;
        widths.push_back(ButtonSize(b.label, o).x);
        total += widths.back();
    }
    float gap = S(10);
    total += gap * (float)(buttons.size() - 1);
    float extra = fill && total < width ? (width - total) / (float)buttons.size() : 0.0f;
    if (fill)
        total = std::min(width, total + extra * (float)buttons.size());
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float x = pos.x + std::max(0.0f, (width - total) * 0.5f);
    int clicked = -1;
    for (size_t i = 0; i < buttons.size(); i++)
    {
        ButtonOpts o;
        o.icon = buttons[i].icon;
        o.style = buttons[i].style;
        o.disabled = buttons[i].disabled;
        o.size = ImVec2(widths[i] + extra, 0.0f);
        ImGui::SetCursorScreenPos(ImVec2(x, pos.y));
        if (Button(buttons[i].label, o))
            clicked = (int)i;
        x += widths[i] + extra + gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + S(44)));
    ImGui::Dummy(ImVec2(width, 0.0f));
    return clicked;
}

// Big glass keycaps showing a code. 'typed' lights up the keys already
// pressed on the keyboard being paired (-1 = unknown); 'enterKey' adds the
// Enter key at the end.
void Keycaps(const std::string& digits, int typed, bool enterKey, float width)
{
    const Palette& p = P();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    int n = (int)digits.size();
    float gap = S(8);
    float enterW = enterKey ? S(92) : 0.0f;
    float capW = std::min(S(54), (width - enterW - gap * (float)(n + (enterKey ? 1 : 0) - 1)) / (float)std::max(1, n));
    float capH = capW * 1.18f;
    float total = capW * n + gap * (n - 1) + (enterKey ? gap + enterW : 0.0f);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float x = pos.x + (width - total) * 0.5f;
    for (int i = 0; i <= n; i++)
    {
        bool isEnter = i == n;
        if (isEnter && !enterKey)
            break;
        bool done = typed >= 0 && (isEnter ? typed >= n : i < typed);
        bool next = typed >= 0 && !isEnter && i == typed;
        float w = isEnter ? enterW : capW;
        // A typed key sinks in (with a little spring).
        float sink = Spring(ImGui::GetID((void*)(intptr_t)(i + 1)), done ? 1.0f : 0.0f, 420.0f, 16.0f);
        float dy = S(4) * sink;
        ImVec2 mn(x, pos.y + dy), mx(x + w, pos.y + capH + dy * 0.25f);
        glass::Material m = done ? AccentMaterial(p.accent) : ControlMaterial();
        m.rim = S(12);
        m.shadow = done ? 0.08f : (p.dark ? 0.35f : 0.18f);
        m.shadowSize = S(done ? 4.0f : 10.0f);
        glass::Panel(dl, mn, mx, S(12), m);
        if (!done)   // key skirt
            dl->AddRectFilled(ImVec2(mn.x + S(4), mx.y - S(5)), ImVec2(mx.x - S(4), mx.y - S(2)), Col(p.text, 0.06f), S(3));
        ImVec4 tc = done ? p.accentText : p.text;
        if (isEnter)
            DrawTextCentered(dl, fonts::Bold, fonts::kSmall, ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f), Col(tc), "Enter");
        else
        {
            char s[2] = { digits[(size_t)i], 0 };
            DrawTextCentered(dl, fonts::Black, capW * 0.58f / UiScale(), ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f), Col(tc), s);
        }
        if (next && std::fmod(Time(), 1.0f) < 0.6f)   // where the next key goes
            dl->AddRectFilled(ImVec2(mn.x + w * 0.3f, mx.y - S(10)), ImVec2(mx.x - w * 0.3f, mx.y - S(7)), Col(p.accent), S(2));
        if (next)
            MarkAnimating();
        x += w + gap;
    }
    ImGui::Dummy(ImVec2(width, capH + S(6)));
}

float DialogWidth(int kind)
{
    switch (kind)
    {
    case 1: return 540.0f;   // prompt
    case 2: return 580.0f;   // device
    case 3: return 470.0f;   // forget
    case 4: return 540.0f;   // error
    case 5: return 600.0f;   // language
    case 6: return 600.0f;   // about
    default: return 520.0f;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Dialog host
// ---------------------------------------------------------------------------

void App::DrawDialogs()
{
    if (m_dialog == Dialog::None)
        return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const Palette& p = P();
    float dt = (float)(m_now - m_dialogSince);
    float appear = m_dialogClosing ? 1.0f - Saturate(dt / 0.16f) : Saturate(dt / 0.22f);
    if (m_dialogClosing && appear <= 0.0f)
    {
        m_dialog = Dialog::None;
        m_dialogClosing = false;
        return;
    }
    if (ReducedMotion() && !m_dialogClosing)
        appear = 1.0f;
    MarkAnimating();

    bool first = m_dialogH <= 0.0f;
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    if (first)
        ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##dialog", nullptr, (appui::kHostFlags & ~ImGuiWindowFlags_NoFocusOnAppearing) | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());   // over the toasts
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Frost and dim what's behind (a full-screen sheet of glass), so the card floats over a
    // soft blur of the app and refracts it.
    ImVec2 vmax(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
    glass::CaptureBackdrop(dl);
    glass::Material veil;
    veil.frost = 0.7f * appear;
    veil.refraction = 0.0f;
    veil.rim = 0.0f;
    veil.highlight = 0.0f;
    veil.shadow = 0.0f;
    veil.chroma = 0.0f;
    veil.tint = p.dark ? ImVec4(0.0f, 0.0f, 0.02f, 0.40f * appear) : ImVec4(0.30f, 0.20f, 0.16f, 0.16f * appear);
    glass::Panel(dl, vp->Pos, vmax, 0.0f, veil);
    glass::CaptureBackdrop(dl);

    // Clicking outside the card closes it (but a pairing question must be answered).
    bool modal = m_dialog == Dialog::Prompt;
    ImGui::SetCursorScreenPos(vp->Pos);
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("##backdrop", vp->Size) && !modal && !m_dialogClosing)
        CloseDialog();

    float w = std::min(S(DialogWidth((int)m_dialog)), vp->Size.x - S(32));
    float maxH = vp->Size.y - S(32);
    float target = std::min(first ? S(260) : m_dialogH, maxH);
    float h = Approach(ImGui::GetID("##cardh"), target, 16.0f, target);
    if (first)
        AnimReset(ImGui::GetID("##cardh"));
    float slide = (1.0f - EaseOutCubic(appear)) * S(26);
    ImVec2 c = vp->GetCenter();
    ImVec2 cmin(std::floor(c.x - w * 0.5f), std::floor(c.y - h * 0.5f + slide));
    ImVec2 cmax(cmin.x + w, cmin.y + h);

    appui::Fade fade(first ? 0.0f : EaseOutCubic(appear));
    glass::Panel(dl, cmin, cmax, S(32), DialogMaterial());

    ImGui::SetCursorScreenPos(cmin);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(28), S(26)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(10), S(10)));
    bool animating = std::fabs(h - target) > 1.0f;
    ImGui::BeginChild("##card", ImVec2(w, h), ImGuiChildFlags_AlwaysUseWindowPadding,
                      appui::kListFlags | (animating ? ImGuiWindowFlags_NoScrollbar : 0));
    float cw = ImGui::GetContentRegionAvail().x;
    switch (m_dialog)
    {
    case Dialog::Prompt: DrawPromptDialog(cw); break;
    case Dialog::Device: DrawDeviceDialog(cw); break;
    case Dialog::Forget: DrawForgetDialog(cw); break;
    case Dialog::Error: DrawErrorDialog(cw); break;
    case Dialog::Language: DrawLanguageDialog(cw); break;
    case Dialog::About: DrawAboutDialog(cw); break;
    default: break;
    }
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    float need = win->DC.CursorMaxPos.y - (win->Pos.y - win->Scroll.y) + ImGui::GetStyle().WindowPadding.y;
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    if (m_dialog != Dialog::None)
        m_dialogH = std::max(S(80), need);

    // Esc: close, or cancel the pairing question.
    if (!m_dialogClosing && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        if (m_dialog == Dialog::Prompt && m_promptOpen && m_bt)
        {
            if (m_prompt.needsAnswer)
                m_bt->AnswerPrompt(m_prompt.token, false, std::string());
            else
                CancelPairing(m_prompt.deviceId);
            m_promptOpen = false;
            CloseDialog();
        }
        else if (m_dialog != Dialog::Prompt)
            CloseDialog();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Pairing questions
// ---------------------------------------------------------------------------

void App::DrawPromptDialog(float width)
{
    const Palette& p = P();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bt::Device* d = Dev(m_prompt.deviceId);
    auto fit = m_flows.find(m_prompt.deviceId);
    std::string name = d ? DeviceName(*d) : (fit != m_flows.end() ? fit->second.name : std::string(T("dev.nameless")));

    ImVec2 pos = ImGui::GetCursorScreenPos();
    float av = S(72);
    ImVec2 ac(pos.x + width * 0.5f, pos.y + av * 0.5f);
    if (d)
        DrawDeviceAvatar(dl, ac, av, *d, PugMood::Surprised);
    else
    {
        PugParams pp;
        pp.colors = p.pug;
        pp.mood = PugMood::Surprised;
        pp.time = Time();
        DrawPug(dl, ac, av, pp);
    }
    ImGui::Dummy(ImVec2(width, av + S(4)));

    const char* titleKey = "prompt.auth.title";
    const char* textKey = "prompt.auth.text";
    switch (m_prompt.kind)
    {
    case bt::PromptKind::DisplayPasskey: titleKey = "prompt.type.title"; textKey = "prompt.type.text"; break;
    case bt::PromptKind::DisplayPin: titleKey = "prompt.pin_show.title"; textKey = "prompt.pin_show.text"; break;
    case bt::PromptKind::ConfirmPasskey: titleKey = "prompt.confirm.title"; textKey = "prompt.confirm.text"; break;
    case bt::PromptKind::EnterPin: titleKey = "prompt.enter_pin.title"; textKey = "prompt.enter_pin.text"; break;
    case bt::PromptKind::EnterPasskey: titleKey = "prompt.enter_key.title"; textKey = "prompt.enter_key.text"; break;
    case bt::PromptKind::Authorize: break;
    case bt::PromptKind::AuthorizeService: titleKey = "prompt.service.title"; textKey = "prompt.service.text"; break;
    }
    std::string service = m_prompt.service.empty() ? std::string() : bt::ServiceName(m_prompt.service);
    CenteredText(fonts::Black, 23.0f, p.text, Fmt(T(titleKey), { name, service }).c_str(), width);
    CenteredText(fonts::Regular, fonts::kBody, p.textDim, T(textKey), width);
    ImGui::Dummy(ImVec2(0, S(4)));

    char code[16];
    std::snprintf(code, sizeof(code), "%06u", m_prompt.passkey % 1000000u);
    bool answered = false;
    switch (m_prompt.kind)
    {
    case bt::PromptKind::DisplayPasskey:
    case bt::PromptKind::DisplayPin:
    {
        bool pin = m_prompt.kind == bt::PromptKind::DisplayPin;
        Keycaps(pin ? m_prompt.pin : std::string(code), pin ? -1 : m_prompt.entered, true, width);
        if (!pin && m_prompt.entered >= 0)
        {
            std::string progress = Fmt(T("prompt.type.progress"), { std::to_string(std::min(m_prompt.entered, 6)) });
            CenteredText(fonts::Bold, fonts::kSmall, m_prompt.entered >= 6 ? p.good : p.accent, progress.c_str(), width);
        }
        ImGui::Dummy(ImVec2(0, S(4)));
        if (ButtonRow({ { T("act.cancel"), ICON_X, ButtonStyle::Glass, false } }, width) == 0)
        {
            CancelPairing(m_prompt.deviceId);
            m_promptOpen = false;
            CloseDialog();
        }
        break;
    }
    case bt::PromptKind::ConfirmPasskey:
    {
        Keycaps(code, -1, false, width);
        ImGui::Dummy(ImVec2(0, S(4)));
        int b = ButtonRow({ { T("prompt.confirm.yes"), ICON_CHECK, ButtonStyle::Good, false }, { T("prompt.confirm.no"), ICON_X, ButtonStyle::Danger, false } }, width, true);
        if (b >= 0)
        {
            m_bt->AnswerPrompt(m_prompt.token, b == 0, std::string());
            answered = true;
        }
        break;
    }
    case bt::PromptKind::EnterPin:
    case bt::PromptKind::EnterPasskey:
    {
        bool passkey = m_prompt.kind == bt::PromptKind::EnterPasskey;
        float fw = std::min(width, S(300));
        ImVec2 fp = ImGui::GetCursorScreenPos();
        glass::Material m = ControlMaterial();
        float fh = S(58);
        glass::Panel(dl, ImVec2(fp.x + (width - fw) * 0.5f, fp.y), ImVec2(fp.x + (width + fw) * 0.5f, fp.y + fh), S(18), m);
        ImGui::PushFont(fonts::Black, 28.0f);
        ImGui::SetCursorScreenPos(ImVec2(fp.x + (width - fw) * 0.5f + S(20), fp.y + (fh - ImGui::GetFontSize() - S(8)) * 0.5f));
        ImGui::SetNextItemWidth(fw - S(40));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, p.textFaint);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, S(4)));
        if (m_promptFocus)
        {
            ImGui::SetKeyboardFocusHere();
            m_promptFocus = false;
        }
        int before = (int)std::strlen(m_promptInput);
        bool enter = ImGui::InputTextWithHint("##code", passkey ? "000000" : "0000", m_promptInput, passkey ? 7 : 17,
                                              (passkey ? ImGuiInputTextFlags_CharsDecimal : ImGuiInputTextFlags_None) |
                                                  ImGuiInputTextFlags_EnterReturnsTrue);
        if ((int)std::strlen(m_promptInput) != before)
            sound::Play(Sfx::Key, 0.7f);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(ImVec2(fp.x, fp.y + fh + S(10)));
        if (!passkey)
        {
            // The usual suspects for old devices.
            const char* common[] = { "0000", "1234", "1111" };
            CenteredText(fonts::Regular, fonts::kSmall, p.textDim, T("prompt.enter_pin.try"), width);
            ImVec2 cp = ImGui::GetCursorScreenPos();
            float tw = 0.0f;
            ButtonOpts o;
            o.small = true;
            for (const char* c : common)
                tw += ButtonSize(c, o).x + S(8);
            float x = cp.x + (width - tw + S(8)) * 0.5f;
            for (const char* c : common)
            {
                ImGui::SetCursorScreenPos(ImVec2(x, cp.y));
                if (Button(c, o))
                    std::snprintf(m_promptInput, sizeof(m_promptInput), "%s", c);
                x += ButtonSize(c, o).x + S(8);
            }
            ImGui::SetCursorScreenPos(ImVec2(cp.x, cp.y + S(44)));
            ImGui::Dummy(ImVec2(0, 0));
        }
        bool valid = passkey ? std::strlen(m_promptInput) == 6 : std::strlen(m_promptInput) > 0;
        int b = ButtonRow({ { T("prompt.pair"), ICON_LINK, ButtonStyle::Accent, !valid }, { T("act.cancel"), ICON_X, ButtonStyle::Glass, false } }, width);
        if ((b == 0 || enter) && valid)
        {
            m_bt->AnswerPrompt(m_prompt.token, true, m_promptInput);
            answered = true;
        }
        else if (b == 1)
        {
            m_bt->AnswerPrompt(m_prompt.token, false, std::string());
            answered = true;
        }
        break;
    }
    case bt::PromptKind::Authorize:
    case bt::PromptKind::AuthorizeService:
    {
        int b = ButtonRow({ { T("prompt.allow"), ICON_CHECK, ButtonStyle::Good, false }, { T("prompt.deny"), ICON_BAN, ButtonStyle::Glass, false } }, width, true);
        if (b >= 0)
        {
            m_bt->AnswerPrompt(m_prompt.token, b == 0, std::string());
            answered = true;
        }
        break;
    }
    }
    if (answered)
    {
        m_promptOpen = false;
        if (m_dialogBeforePrompt != Dialog::None && Dev(m_deviceBeforePrompt))
            OpenDialog(m_dialogBeforePrompt, m_deviceBeforePrompt, true);
        else
            CloseDialog(true);
        m_dialogBeforePrompt = Dialog::None;
    }
}

// ---------------------------------------------------------------------------
// Device details
// ---------------------------------------------------------------------------

void App::DrawDeviceDialog(float width)
{
    const Palette& p = P();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bt::Device* dp = Dev(m_dialogDevice);
    if (!dp)
    {
        PugParams pp;
        pp.colors = p.pug;
        pp.mood = PugMood::Sad;
        pp.time = Time();
        ImVec2 pos = ImGui::GetCursorScreenPos();
        DrawPug(dl, ImVec2(pos.x + width * 0.5f, pos.y + S(40)), S(80), pp);
        ImGui::Dummy(ImVec2(width, S(90)));
        CenteredText(fonts::Bold, fonts::kBody, p.text, T("dlg.gone"), width);
        if (ButtonRow({ { T("act.close"), nullptr, ButtonStyle::Glass, false } }, width) == 0)
            CloseDialog();
        return;
    }
    const bt::Device d = *dp;   // copy: actions below may change the device list
    const bt::Caps caps = m_bt->Capabilities();
    Flow flow = FlowOf(d.id);

    // Header.
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float av = S(88);
    DrawDeviceAvatar(dl, ImVec2(pos.x + width * 0.5f, pos.y + av * 0.5f), av, d, DeviceMood(d));
    ImGui::SetCursorScreenPos(ImVec2(pos.x + width - S(36), pos.y - S(6)));
    if (IconButton("##x", ICON_X, 36.0f, ButtonStyle::Ghost, T("act.close")))
        CloseDialog();
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + av + S(6)));
    if (m_renaming)
    {
        float fw = std::min(width, S(360));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - fw) * 0.5f);
        ImGui::SetNextItemWidth(fw);
        ImGui::PushFont(fonts::Bold, 19.0f);
        if (m_renameFocus)
        {
            ImGui::SetKeyboardFocusHere();
            m_renameFocus = false;
        }
        bool enter = ImGui::InputTextWithHint("##rename", T("dlg.rename.hint"), m_renameBuf, sizeof(m_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopFont();
        int b = ButtonRow({ { T("dlg.rename.save"), ICON_CHECK, ButtonStyle::Accent, false }, { T("act.cancel"), nullptr, ButtonStyle::Glass, false } }, width);
        if (b == 0 || enter)
        {
            m_bt->SetAlias(d.id, m_renameBuf);
            m_renaming = false;
        }
        else if (b == 1)
            m_renaming = false;
    }
    else
    {
        std::string name = DeviceName(d);
        CenteredText(fonts::Black, 25.0f, bt::IsNameless(d) ? p.textDim : p.text, name.c_str(), width);
        if (caps.alias)
        {
            ButtonOpts o;
            o.style = ButtonStyle::Ghost;
            o.small = true;
            o.icon = ICON_TAG;
            ImVec2 bs = ButtonSize(T("dlg.rename"), o);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - bs.x) * 0.5f);
            if (Button(T("dlg.rename"), o))
            {
                std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", bt::DisplayName(d).c_str());
                m_renaming = true;
                m_renameFocus = true;
            }
        }
    }

    // Badges.
    {
        std::vector<std::pair<std::string, ImVec4>> badges;
        if (d.connected) badges.push_back({ T("dev.state.connected"), p.good });
        if (d.paired) badges.push_back({ T("dev.state.paired"), p.accent });
        if (d.trusted) badges.push_back({ T("dlg.badge.trusted"), p.accent });
        if (d.blocked) badges.push_back({ T("dev.state.blocked"), p.bad });
        if (bt::IsNameless(d)) badges.push_back({ T("dev.badge.hidden"), p.warn });
        if (d.transport == bt::Transport::LE) badges.push_back({ "Bluetooth LE", p.textDim });
        else if (d.transport == bt::Transport::Classic) badges.push_back({ "Classic", p.textDim });
        else if (d.transport == bt::Transport::Dual) badges.push_back({ "Dual mode", p.textDim });
        if (d.battery >= 0) badges.push_back({ std::string(ICON_BATTERY " ") + std::to_string(d.battery) + "%", d.battery < 20 ? p.bad : p.good });
        float total = 0.0f;
        for (auto& b : badges)
            total += BadgeSize(b.first.c_str()).x + S(6);
        ImVec2 bp = ImGui::GetCursorScreenPos();
        float x = bp.x + std::max(0.0f, (width - total + S(6)) * 0.5f);
        for (auto& b : badges)
        {
            DrawBadge(dl, ImVec2(x, bp.y), b.first.c_str(), b.second, false);
            x += BadgeSize(b.first.c_str()).x + S(6);
        }
        if (!badges.empty())
            ImGui::Dummy(ImVec2(width, S(24)));
    }
    ImGui::Dummy(ImVec2(0, S(2)));

    // The main action.
    {
        ButtonOpts o;
        o.large = true;
        o.size = ImVec2(width, 0.0f);
        const char* label = nullptr;
        if (flow != Flow::None)
        {
            const char* fk = flow == Flow::Pairing ? "flow.pairing" : flow == Flow::Connecting ? "flow.connecting" : flow == Flow::Disconnecting ? "flow.disconnecting" : "flow.removing";
            o.disabled = true;
            o.style = ButtonStyle::Glass;
            std::string l = std::string(T(fk)) + "###main";
            Button(l.c_str(), o);
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            PawLoader(dl, ImVec2(mn.x + S(40), (mn.y + mx.y) * 0.5f), S(12), p.accent);
            if (flow == Flow::Pairing)
            {
                ButtonOpts c;
                c.style = ButtonStyle::Ghost;
                c.small = true;
                ImVec2 cs = ButtonSize(T("act.cancel"), c);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - cs.x) * 0.5f);
                if (Button(T("act.cancel"), c))
                    CancelPairing(d.id);
            }
        }
        else
        {
            if (!d.paired)
            {
                label = T("dlg.pair_connect");
                o.icon = ICON_LINK;
                o.style = ButtonStyle::Accent;
            }
            else if (!d.connected)
            {
                label = T("act.connect");
                o.icon = ICON_LINK;
                o.style = ButtonStyle::Accent;
            }
            else
            {
                label = T("act.disconnect");
                o.icon = ICON_UNLINK;
                o.style = ButtonStyle::Glass;
            }
            if (Button(label, o))
            {
                if (d.connected)
                    DisconnectDevice(d.id);
                else
                    ConnectDevice(d.id);
            }
        }
    }

    // What went wrong last time.
    auto err = m_errors.find(d.id);
    if (err != m_errors.end() && flow == Flow::None)
    {
        bt::ErrorInfo info = bt::ExplainError(err->second.errName, err->second.errMsg);
        ImVec2 ep = ImGui::GetCursorScreenPos();
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        ImGui::SetCursorScreenPos(ImVec2(ep.x + S(14), ep.y + S(12)));
        ImGui::BeginGroup();
        float tw = width - S(28);
        TextColored(fonts::Bold, fonts::kBody, p.bad, (std::string(ICON_CIRCLE_ALERT "  ") + T(info.titleKey)).c_str(), tw);
        TextColored(fonts::Regular, fonts::kSmall, p.textDim, T(info.hintKey), tw);
        ButtonOpts o;
        o.small = true;
        o.style = ButtonStyle::Ghost;
        o.icon = ICON_CIRCLE_HELP;
        if (Button(T("toast.what"), o))
            ShowError(Fmt(T(err->second.op == bt::Op::Connect ? "toast.connect_failed" : "toast.pair_failed"), { err->second.name }),
                      err->second.errName, err->second.errMsg, d.id, err->second.op);
        ImGui::EndGroup();
        ImVec2 gmax = ImGui::GetItemRectMax();
        dl->ChannelsSetCurrent(0);
        dl->AddRectFilled(ep, ImVec2(ep.x + width, gmax.y + S(12)), Col(p.bad, p.dark ? 0.16f : 0.10f), S(16));
        dl->ChannelsMerge();
        ImGui::SetCursorScreenPos(ImVec2(ep.x, gmax.y + S(12)));
        ImGui::Dummy(ImVec2(width, S(2)));
    }

    // Switches.
    if (d.paired && (caps.trust || caps.block))
    {
        ImGui::Dummy(ImVec2(0, S(2)));
        bool v = d.trusted;
        if (caps.trust && ToggleRow("##trusted", T("dlg.trusted"), T("dlg.trusted.desc"), &v))
            m_bt->SetTrusted(d.id, v);
        v = d.blocked;
        if (caps.block && ToggleRow("##blocked", T("dlg.blocked"), T("dlg.blocked.desc"), &v))
            m_bt->SetBlocked(d.id, v);
    }

    // The nerdy details, folded away so the dialog fits (click a value to copy it).
    ImGui::Dummy(ImVec2(0, S(2)));
    float lw = S(150);
    if (Disclosure("##details", ICON_INFO, T("dlg.details"), &m_showDetails, T("dlg.details.copy")))
    {
        InfoRow(T("dlg.address"), d.address.empty() ? "-" : d.address.c_str(), lw);
        InfoRow(T("dlg.kind"), T(bt::KindKey(d.kind)), lw);
        if (d.rssi != bt::kNoRssi)
        {
            char s[48];
            std::snprintf(s, sizeof(s), "%d dBm", d.rssi);
            InfoRow(T("dlg.signal"), s, lw);
        }
        if (d.cod)
            InfoRow(T("dlg.class"), bt::ClassDescription(d.cod).c_str(), lw);
        if (d.appearance)
            InfoRow(T("dlg.appearance"), bt::AppearanceDescription(d.appearance).c_str(), lw);
        if (!d.modalias.empty())
            InfoRow(T("dlg.maker"), bt::ModaliasDescription(d.modalias).c_str(), lw);
        if (!d.uuids.empty())
        {
            std::string services;
            for (const std::string& u : d.uuids)
            {
                std::string n = bt::ServiceName(u);
                if (!services.empty())
                    services += ", ";
                services += n;
            }
            InfoRow(T("dlg.services"), services.c_str(), lw);
        }
    }

    // Footer.
    ImGui::Dummy(ImVec2(0, S(6)));
    std::vector<Btn> footer;
    bool canForget = d.paired || d.trusted || d.blocked;
    if (canForget)
        footer.push_back({ T("act.forget"), ICON_TRASH_2, ButtonStyle::Danger, flow != Flow::None });
    footer.push_back({ T("act.close"), nullptr, ButtonStyle::Glass, false });
    int b = ButtonRow(footer, width, true);
    if (canForget && b == 0)
        OpenDialog(Dialog::Forget, d.id);
    else if (b == (canForget ? 1 : 0))
        CloseDialog();
}

void App::DrawForgetDialog(float width)
{
    const Palette& p = P();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bt::Device* d = Dev(m_dialogDevice);
    if (!d)
    {
        CloseDialog(true);
        return;
    }
    std::string id = d->id;
    ImVec2 pos = ImGui::GetCursorScreenPos();
    DrawDeviceAvatar(dl, ImVec2(pos.x + width * 0.5f, pos.y + S(40)), S(80), *d, PugMood::Sad);
    ImGui::Dummy(ImVec2(width, S(88)));
    CenteredText(fonts::Black, 23.0f, p.text, Fmt(T("forget.title"), { DeviceName(*d) }).c_str(), width);
    CenteredText(fonts::Regular, fonts::kBody, p.textDim, T("forget.text"), width);
    ImGui::Dummy(ImVec2(0, S(6)));
    int b = ButtonRow({ { T("act.forget"), ICON_TRASH_2, ButtonStyle::Danger, false }, { T("act.cancel"), nullptr, ButtonStyle::Glass, false } }, width, true);
    if (b == 0)
    {
        ForgetDevice(id);
        CloseDialog();
    }
    else if (b == 1)
        OpenDialog(Dialog::Device, id, true);
}

void App::DrawErrorDialog(float width)
{
    const Palette& p = P();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bt::ErrorInfo info = bt::ExplainError(m_errorName, m_errorMsg);
    const bt::Device* d = Dev(m_errorDevice);

    ImVec2 pos = ImGui::GetCursorScreenPos();
    PugParams pp;
    pp.colors = d ? AvatarColors(appui::Hash(d->address)) : p.pug;
    pp.mood = PugMood::Sad;
    pp.accessory = PugAccessory::Doctor;
    pp.time = Time();
    DrawPug(dl, ImVec2(pos.x + width * 0.5f, pos.y + S(42)), S(84), pp);
    ImGui::Dummy(ImVec2(width, S(92)));
    if (!m_errorTitle.empty())
        CenteredText(fonts::Bold, fonts::kSmall, p.textDim, m_errorTitle.c_str(), width);
    CenteredText(fonts::Black, 23.0f, p.text, T(info.titleKey), width);
    CenteredText(fonts::Regular, fonts::kBody, p.textDim, T(info.hintKey), width);

    if (info.suggestCloser || info.suggestForget)
    {
        ImGui::Dummy(ImVec2(0, S(2)));
        if (info.suggestCloser)
            TextColored(fonts::Regular, fonts::kSmall + 0.5f, p.text, (std::string(ICON_PAW_PRINT "  ") + T("error.tip.closer")).c_str(), width);
        if (info.suggestForget)
            TextColored(fonts::Regular, fonts::kSmall + 0.5f, p.text, (std::string(ICON_PAW_PRINT "  ") + T("error.tip.forget")).c_str(), width);
    }

    // What the Bluetooth stack actually said, for the curious and for bug reports.
    if (!m_errorName.empty() || !m_errorMsg.empty())
    {
        ImGui::Dummy(ImVec2(0, S(2)));
        std::string tech = m_errorName + (m_errorMsg.empty() ? "" : "\n" + m_errorMsg);
        ImVec2 tp = ImGui::GetCursorScreenPos();
        ImVec2 ts = TextSize(fonts::Regular, 13.0f, tech.c_str(), width - S(64));
        ImVec2 tmax(tp.x + width, tp.y + ts.y + S(18));
        dl->AddRectFilled(tp, tmax, Col(p.dark ? ImVec4(0, 0, 0, 0.30f) : ImVec4(0.25f, 0.15f, 0.10f, 0.07f)), S(12));
        DrawText(dl, fonts::Regular, 13.0f, ImVec2(tp.x + S(12), tp.y + S(9)), Col(p.textDim), tech.c_str(), width - S(64));
        ImGui::SetCursorScreenPos(ImVec2(tmax.x - S(40), tp.y + (tmax.y - tp.y - S(32)) * 0.5f));
        if (IconButton("##copyerr", ICON_COPY, 32.0f, ButtonStyle::Ghost, T("doc.copy")))
        {
            ImGui::SetClipboardText(tech.c_str());
            AddToast(Toast::Kind::Info, T("doc.copied"), "");
        }
        ImGui::SetCursorScreenPos(ImVec2(tp.x, tmax.y));
        ImGui::Dummy(ImVec2(width, S(4)));
    }

    std::vector<Btn> buttons;
    bool retry = d && (m_errorOp == bt::Op::Pair || m_errorOp == bt::Op::Connect);
    bool forget = d && info.suggestForget && d->paired;
    if (retry)
        buttons.push_back({ T("toast.retry"), ICON_REFRESH_CW, ButtonStyle::Accent, false });
    if (forget)
        buttons.push_back({ T("error.forget_repair"), ICON_ROTATE_CCW, ButtonStyle::Glass, false });
    buttons.push_back({ T("tab.doctor"), ICON_STETHOSCOPE, ButtonStyle::Glass, false });
    buttons.push_back({ T("act.close"), nullptr, ButtonStyle::Glass, false });
    int b = ButtonRow(buttons, width);
    if (b < 0)
        return;
    std::string id = m_errorDevice;
    int idx = 0;
    if (retry && b == idx++)
    {
        CloseDialog(true);
        if (m_errorOp == bt::Op::Pair)
            PairDevice(id, true);
        else
            ConnectDevice(id);
        return;
    }
    if (forget && b == idx++)
    {
        CloseDialog(true);
        ForgetDevice(id);
        StartScan(45.0);
        AddToast(Toast::Kind::Info, T("error.forget_repair.toast"), T("error.forget_repair.text"));
        return;
    }
    if (b == idx++)
    {
        CloseDialog();
        GoTo(Screen::Doctor);
        return;
    }
    CloseDialog();
}

void App::DrawLanguageDialog(float width)
{
    const Palette& p = P();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    TextColored(fonts::Black, 24.0f, p.text, T("set.language"), width);
    TextColored(fonts::Regular, fonts::kSmall + 0.5f, p.textDim, T("lang.dialog.subtitle"), width);
    ImGui::Dummy(ImVec2(0, S(2)));
    float h = std::clamp(vp->Size.y - S(330), S(200), S(430));
    std::string before = m_langPick;
    bool confirmed = LanguagePicker("dialog", width, h, m_langPick);
    if (m_langPick != before && !m_langPick.empty())
        SetLanguage(m_langPick);   // preview
    ImGui::Dummy(ImVec2(0, S(2)));
    int b = ButtonRow({ { T("lang.use"), ICON_CHECK, ButtonStyle::Accent, m_langPick.empty() }, { T("act.cancel"), nullptr, ButtonStyle::Glass, false } }, width, true);
    if ((b == 0 || confirmed) && !m_langPick.empty())
    {
        SetLanguage(m_langPick);
        m_settings.language = I18n::Get().CurrentCode();
        SaveSettings();
        m_langBefore.clear();   // keep it
        sound::Play(Sfx::Success);
        CloseDialog(true);
    }
    else if (b == 1)
        CloseDialog();
}

void App::DrawAboutDialog(float width)
{
    const Palette& p = P();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 pc(pos.x + width * 0.5f, pos.y + S(56));
    m_heroPug.Update(pc, S(100));
    PugParams pp;
    pp.colors = p.pug;
    pp.mood = PugMood::Love;
    pp.accessory = PugAccessory::PartyHat;
    pp.tongue = 1.0f;
    m_heroPug.Fill(pp);
    DrawPug(dl, pc, S(100), pp);
    ImGui::SetCursorScreenPos(ImVec2(pc.x - S(50), pc.y - S(50)));
    if (ImGui::InvisibleButton("##aboutpug", ImVec2(S(100), S(100))))
        PokePug(m_heroPug, pc, S(100));
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + S(118)));
    CenteredText(fonts::Black, 30.0f, p.text, "BluePug", width);
    CenteredText(fonts::Bold, fonts::kSmall, p.textDim, (std::string(T("about.version")) + " " BLUEPUG_VERSION).c_str(), width);
    CenteredText(fonts::Regular, fonts::kBody, p.text, T("about.text"), width);
    ImGui::Dummy(ImVec2(0, S(4)));
    SectionHeader(ICON_HEART, T("about.credits"));
    TextColored(fonts::Bold, fonts::kSmall, p.text, T("about.sounds"), width);
    TextColored(fonts::Regular, 13.0f, p.textDim,
                "earshot by Leonxlnx (MIT) rendered the clicks, toggles, chimes and the key. "
                "Recordings found on Openverse (Freesound, CC0 1.0): \"Pug Woof 2\" by RICHERlandTV, "
                "\"pug roncando\" by Isaroru, \"Glass Tap\" by Unicornaphobist, "
                "\"The Best Bubble Pop Sound For Game and UI\" by el_boss, \"Single Water Drop\" by paespedro.",
                width);
    TextColored(fonts::Bold, fonts::kSmall, p.text, T("about.libs"), width);
    TextColored(fonts::Regular, 13.0f, p.textDim,
                "Dear ImGui (MIT) · GLFW (zlib) · glad · miniaudio (MIT-0) · stb (public domain) · "
                "Nunito font (SIL OFL 1.1) · Lucide icons (ISC)",
                width);
    ImGui::Dummy(ImVec2(0, S(4)));
    if (ButtonRow({ { T("act.close"), nullptr, ButtonStyle::Glass, false } }, width) == 0)
        CloseDialog();
}

// ---------------------------------------------------------------------------
// Toasts
// ---------------------------------------------------------------------------

void App::DrawToasts()
{
    float dt = ImGui::GetIO().DeltaTime;
    for (Toast& t : m_toasts)
        if (!t.closing && m_now - t.born - t.paused > t.life)
        {
            t.closing = true;
            t.closedAt = m_now;
        }
    m_toasts.erase(std::remove_if(m_toasts.begin(), m_toasts.end(), [&](const Toast& t) { return t.closing && m_now - t.closedAt > 0.35; }),
                   m_toasts.end());
    if (m_toasts.empty())
        return;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const Palette& p = P();
    const float tw = std::min(S(380), vp->WorkSize.x - S(32));
    const float gap = S(10);
    const float right = vp->WorkPos.x + vp->WorkSize.x - S(16);
    const float bottom = vp->WorkPos.y + vp->WorkSize.y - S(16);

    // Stack from the bottom up, newest at the bottom.
    struct Slot { Toast* t; float y, h, vis, x; };
    std::vector<Slot> slots;
    float y = bottom;
    for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it)
    {
        Toast& t = *it;
        float h = t.height > 0.0f ? t.height : S(80);
        float in = ReducedMotion() ? 1.0f : Saturate((float)(m_now - t.born) / 0.35f);
        float out = t.closing ? Saturate((float)(m_now - t.closedAt) / 0.30f) : 0.0f;
        float vis = EaseOutCubic(in) * (1.0f - EaseInOutCubic(out));
        float slotH = (h + gap) * (t.closing ? (1.0f - EaseInOutCubic(out)) : 1.0f);
        float x = right - tw + (1.0f - EaseOutBack(in, 1.3f)) * (tw * 0.6f) + EaseInOutCubic(out) * S(60);
        slots.push_back({ &t, y - h, h, vis, x });
        y -= slotH;
    }
    float topY = std::max(vp->WorkPos.y, y - S(12));
    ImGui::SetNextWindowPos(ImVec2(right - tw - S(12), topY));
    ImGui::SetNextWindowSize(ImVec2(tw + S(24), bottom - topY + S(12)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##toasts", nullptr, appui::kHostFlags | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    // Above the app (and below a dialog, which is brought forward after this).
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    glass::CaptureBackdrop(dl);   // toasts float over the app: let them refract it

    std::string openErrorFor;
    for (Slot& s : slots)
    {
        Toast& t = *s.t;
        ImGui::PushID((int)t.id);
        appui::Fade fade(s.vis);
        ImVec2 mn(s.x, s.y), mx(s.x + tw, s.y + s.h);
        glass::Material m = DialogMaterial();
        m.shadowSize = S(18);
        glass::Panel(dl, mn, mx, S(22), m);

        ImVec4 col = t.kind == Toast::Kind::Good ? p.good : (t.kind == Toast::Kind::Bad ? p.bad : p.accent);
        const char* icon = t.kind == Toast::Kind::Good ? ICON_CIRCLE_CHECK : (t.kind == Toast::Kind::Bad ? ICON_CIRCLE_ALERT : ICON_PAW_PRINT);
        ImVec2 ic(mn.x + S(30), mn.y + S(30));
        dl->AddCircleFilled(ic, S(16), Col(col, p.dark ? 0.25f : 0.18f));
        DrawTextCentered(dl, fonts::Regular, 18.0f, ImVec2(ic.x, ic.y + 1.0f), Col(col), icon);

        float tx = mn.x + S(56);
        float textW = tw - S(56) - S(40);
        ImGui::SetCursorScreenPos(ImVec2(tx, mn.y + S(14)));
        ImGui::BeginGroup();
        TextColored(fonts::Bold, fonts::kBody - 0.5f, p.text, t.title.c_str(), textW);
        if (!t.text.empty())
            TextColored(fonts::Regular, fonts::kSmall, p.textDim, t.text.c_str(), textW);
        bool hasErr = !t.errName.empty() || !t.errMsg.empty();
        if (hasErr || t.retry)
        {
            ButtonOpts o;
            o.small = true;
            o.style = ButtonStyle::Glass;
            if (hasErr)
            {
                o.icon = ICON_CIRCLE_HELP;
                if (Button(T("toast.what"), o))
                    openErrorFor = std::to_string(t.id);
                ImGui::SameLine();
            }
            if (t.retry && Dev(t.deviceId))
            {
                o.icon = ICON_REFRESH_CW;
                o.style = ButtonStyle::Accent;
                if (Button(T("toast.retry"), o))
                {
                    t.closing = true;
                    t.closedAt = m_now;
                    if (t.op == bt::Op::Pair)
                        PairDevice(t.deviceId, true);
                    else
                        ConnectDevice(t.deviceId);
                }
            }
        }
        ImGui::EndGroup();
        float contentH = ImGui::GetItemRectMax().y - mn.y + S(14);
        t.height = std::max(S(60), contentH);

        ImGui::SetCursorScreenPos(ImVec2(mx.x - S(36), mn.y + S(8)));
        if (IconButton("##close", ICON_X, 28.0f, ButtonStyle::Ghost, nullptr))
        {
            t.closing = true;
            t.closedAt = m_now;
        }
        if (ImGui::IsMouseHoveringRect(mn, mx) && ImGui::IsWindowHovered())
            t.paused += dt;
        ImGui::PopID();
    }
    ImGui::End();

    if (!openErrorFor.empty())
        for (Toast& t : m_toasts)
            if (std::to_string(t.id) == openErrorFor)
            {
                t.closing = true;
                t.closedAt = m_now;
                ShowError(t.title, t.errName, t.errMsg, t.deviceId, t.op);
                break;
            }
}
