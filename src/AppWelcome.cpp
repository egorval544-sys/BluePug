// First run: the pug says "Привет Мопс!", then you pick a language (with a
// search), and only then come the Bluetooth things.

#include "App.h"

#include "AppCommon.h"
#include "I18n.h"
#include "Platform.h"
#include "Sound.h"
#include "ui/Anim.h"
#include "ui/Fonts.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

using namespace ui;

namespace {

const char* const kHello = "Привет Мопс!";

// Draws text letter by letter: every letter pops in after the previous one
// and then bobs on a gentle wave.
void WavyText(ImDrawList* dl, ImFont* font, float size, ImVec2 center, ImU32 col, const char* text, float t, float start)
{
    const float px = S(size);
    const char* end = text + std::strlen(text);
    float total = font->CalcTextSizeA(px, FLT_MAX, 0.0f, text, end).x;
    float x = center.x - total * 0.5f;
    int i = 0;
    for (const char* s = text; s < end; i++)
    {
        unsigned int c = 0;
        int n = ImTextCharFromUtf8(&c, s, end);
        if (n <= 0)
            break;
        float w = font->CalcTextSizeA(px, FLT_MAX, 0.0f, s, s + n).x;
        float lt = (t - start - i * 0.055f) / 0.45f;
        if (lt > 0.0f && c != ' ')
        {
            float sc = EaseOutBack(Saturate(lt), 2.4f);
            float bob = ReducedMotion() ? 0.0f : std::sin(t * 2.6f - i * 0.45f) * S(4.0f) * Saturate(lt - 1.0f);
            float h = px * sc;
            float cw = font->CalcTextSizeA(h, FLT_MAX, 0.0f, s, s + n).x;
            ImVec2 pos(x + (w - cw) * 0.5f, center.y - h * 0.5f + bob + (px - h) * 0.15f);
            dl->AddText(font, h, pos, col, s, s + n);
        }
        x += w;
        s += n;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// "Привет Мопс!"
// ---------------------------------------------------------------------------

void App::DrawHello()
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Palette& p = P();
    const float t = (float)(m_now - m_helloSince);
    const float W = vp->WorkSize.x, H = vp->WorkSize.y;
    const ImVec2 origin = vp->WorkPos;

    // The pug says it as soon as it has landed.
    if (!m_spoke && t > 0.55f)
    {
        m_spoke = true;
        SayHello();
    }

    // Glass card.
    float cw = std::min(W - S(40), S(640));
    float pugSize = std::clamp(std::min(W * 0.26f, H * 0.30f), S(120), S(230));
    float contentH = pugSize * 1.15f + S(78) + S(34) + S(56) + S(54) + S(70);
    float ch = std::min(H - S(40), contentH + S(40));
    ImVec2 cmin(origin.x + (W - cw) * 0.5f, origin.y + (H - ch) * 0.5f);
    ImVec2 cmax(cmin.x + cw, cmin.y + ch);
    float appear = EaseOutCubic(Saturate(t / 0.5f));
    {
        appui::Fade f(appear);
        Card(cmin, cmax, 1.0f, S(36));
    }

    float y = cmin.y + (ch - contentH) * 0.5f + S(10);
    const float cx = (cmin.x + cmax.x) * 0.5f;

    // The pug drops in and lands with a squash.
    float drop = 1.0f - EaseOutBack(Saturate(t / 0.6f), 1.4f);
    ImVec2 pc(cx, y + pugSize * 0.55f - drop * S(120));
    m_heroPug.Update(pc, pugSize);
    PugParams pp;
    pp.colors = p.pug;
    pp.mood = (m_now - m_lastSpeak < 1.6) ? PugMood::Happy : PugMood::Idle;
    pp.tongue = pp.mood == PugMood::Happy ? 1.0f : 0.25f;
    pp.alpha = Saturate(t / 0.25f);
    pp.tilt = ReducedMotion() ? 0.0f : std::sin(t * 1.3f) * 0.06f;
    m_heroPug.Fill(pp);
    DrawPug(dl, pc, pugSize, pp);

    // Click the pug: it barks again.
    ImGui::SetCursorScreenPos(ImVec2(pc.x - pugSize * 0.5f, pc.y - pugSize * 0.45f));
    if (ImGui::InvisibleButton("##heropug", ImVec2(pugSize, pugSize * 0.9f)))
    {
        PokePug(m_heroPug, pc, pugSize);
        if (m_now - m_lastSpeak > 2.0)
            SayHello();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    y += pugSize * 1.15f;

    // "Привет Мопс!" in big wavy letters.
    WavyText(dl, fonts::Black, 52.0f, ImVec2(cx, y + S(36)), Col(p.text), kHello, t, 0.45f);
    y += S(78);

    // ...and the same in every other language, one after another.
    {
        std::vector<const Language*> list;
        for (const Language& l : I18n::Get().Languages())
            if (!l.greeting.empty() && l.code != "ru" && (!l.cjk || fonts::HasCjk()))
                list.push_back(&l);
        if (!list.empty() && t > 1.4f)
        {
            float period = 1.9f;
            float k = (t - 1.4f) / period;
            size_t idx = (size_t)k % list.size();
            float ph = k - std::floor(k);
            float a = Saturate(ph / 0.15f) * Saturate((1.0f - ph) / 0.15f);
            float rise = (1.0f - Saturate(ph / 0.15f)) * S(6);
            DrawTextCentered(dl, fonts::Bold, 21.0f, ImVec2(cx, y + S(14) + rise), Col(p.textDim, a), list[idx]->greeting.c_str());
            MarkAnimating();
        }
    }
    y += S(34);

    {
        appui::Fade f(Saturate((t - 1.0f) / 0.5f));
        DrawTextCentered(dl, fonts::Regular, fonts::kBody, ImVec2(cx, y + S(26)), Col(p.textDim), T("hello.subtitle"), cw - S(80));
    }
    y += S(56) + S(14);

    // Buttons (they arrive last, so the greeting gets its moment).
    {
        float a = Saturate((t - 1.2f) / 0.4f);
        appui::Fade f(a);
        ButtonOpts go;
        go.style = ButtonStyle::Accent;
        go.large = true;
        go.silent = true;
        std::string label = std::string(T("hello.start")) + "  " ICON_ARROW_RIGHT;
        ImVec2 bs = ButtonSize(label.c_str(), go);
        bs.x = std::max(bs.x, S(220));
        go.size = bs;
        float again = S(54);
        float total = bs.x + S(12) + again;
        ImGui::SetCursorScreenPos(ImVec2(cx - total * 0.5f, y));
        go.disabled = a < 0.5f;
        if (Button(label.c_str(), go) || (a >= 1.0f && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))))
        {
            sound::Play(sound::Sfx::Open);
            m_langSearch[0] = 0;
            GoTo(Screen::Language);
        }
        ImGui::SetCursorScreenPos(ImVec2(cx - total * 0.5f + bs.x + S(12), y));
        if (IconButton("##again", ICON_VOLUME_2, 54.0f, ButtonStyle::Glass, T("hello.again"), a < 0.5f))
        {
            m_lastSpeak = -100.0;
            SayHello();
        }
    }

    // Paw prints walk along the bottom of the card.
    if (!ReducedMotion())
    {
        float py = cmax.y - S(26);
        int n = 9;
        float span = cw - S(120);
        float cycle = std::fmod(t * 0.55f, 1.6f);
        for (int i = 0; i < n; i++)
        {
            float pt = cycle * n - i;
            float a = Saturate(pt) * Saturate(1.0f - (pt - 3.0f) / 2.0f) * 0.35f;
            if (a <= 0.01f)
                continue;
            float x = cmin.x + S(60) + span * (float)i / (float)(n - 1);
            DrawPaw(dl, ImVec2(x, py + ((i % 2) ? -S(5) : S(5))), S(14), Col(p.textFaint, a * appear), 1.57f);
        }
        MarkAnimating();
    }
}

// ---------------------------------------------------------------------------
// Language choice (required before anything else)
// ---------------------------------------------------------------------------

void App::DrawLanguage()
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Palette& p = P();
    const float t = (float)(m_now - m_screenSince);
    const float W = vp->WorkSize.x, H = vp->WorkSize.y;
    const ImVec2 origin = vp->WorkPos;

    float cw = std::min(W - S(40), S(660));
    float ch = std::min(H - S(40), S(760));
    ImVec2 cmin(origin.x + (W - cw) * 0.5f, origin.y + (H - ch) * 0.5f);
    ImVec2 cmax(cmin.x + cw, cmin.y + ch);
    float appear = EaseOutCubic(Saturate(t / 0.4f));
    appui::Fade fade(appear);
    Card(cmin, cmax, 1.0f, S(36));

    const float pad = S(30);
    float x = cmin.x + pad, y = cmin.y + pad;
    float inner = cw - pad * 2.0f;

    // Header: a curious pug and the question, in the highlighted language.
    float pugSize = S(76);
    ImVec2 pc(x + pugSize * 0.5f, y + pugSize * 0.5f);
    m_heroPug.Update(pc, pugSize);
    PugParams pp;
    pp.colors = p.pug;
    pp.mood = m_langPick.empty() ? PugMood::Sniff : PugMood::Happy;
    pp.tongue = 0.5f;
    pp.tilt = ReducedMotion() ? 0.0f : std::sin((float)m_now * 1.1f) * 0.08f;
    m_heroPug.Fill(pp);
    DrawPug(dl, pc, pugSize, pp);
    ImGui::SetCursorScreenPos(ImVec2(pc.x - pugSize * 0.5f, pc.y - pugSize * 0.5f));
    if (ImGui::InvisibleButton("##langpug", ImVec2(pugSize, pugSize)))
        PokePug(m_heroPug, pc, pugSize);
    float tx = x + pugSize + S(18);
    float tw = inner - pugSize - S(18);
    DrawText(dl, fonts::Black, fonts::kTitle + 2.0f, ImVec2(tx, y + S(4)), Col(p.text), Ellipsize(fonts::Black, fonts::kTitle + 2.0f, T("lang.title"), tw));
    DrawText(dl, fonts::Regular, fonts::kBody, ImVec2(tx, y + S(44)), Col(p.textDim), T("lang.subtitle"), tw);
    y += pugSize + S(18);

    // The list with search.
    float buttonH = S(54);
    float listH = cmax.y - pad - buttonH - S(18) - y;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    std::string before = m_langPick;
    bool confirmed = LanguagePicker("first", inner, listH, m_langPick);
    if (m_langPick != before && !m_langPick.empty())
        SetLanguage(m_langPick);   // live preview: the whole screen switches language

    // Continue (only with a language picked: there's no way around it).
    ButtonOpts go;
    go.style = ButtonStyle::Accent;
    go.large = true;
    go.silent = true;
    go.disabled = m_langPick.empty();
    go.size = ImVec2(inner, buttonH);
    std::string label;
    if (I18n::Get().Find(m_langPick))
        label = std::string(T("lang.continue")) + "  " ICON_ARROW_RIGHT "###continue";
    else
        label = std::string(T("lang.pick_first")) + "###continue";
    ImGui::SetCursorScreenPos(ImVec2(x, cmax.y - pad - buttonH));
    if ((Button(label.c_str(), go) || confirmed) && !m_langPick.empty())
    {
        SetLanguage(m_langPick);
        FinishFirstRun();
    }
}

bool App::LanguagePicker(const char* id, float width, float height, std::string& picked)
{
    I18n& i18n = I18n::Get();
    const Palette& p = P();
    static const std::string suggested = platform::SystemLanguage();
    ImGui::PushID(id);
    ImVec2 start = ImGui::GetCursorScreenPos();
    bool confirmed = false;

    // Typing anywhere goes into the search.
    bool focus = m_langFocus;
    m_langFocus = false;
    bool changed = SearchField("##search", m_langSearch, sizeof(m_langSearch), T("lang.search"), width, focus, true);
    if (m_langSearchSet)   // text set from outside (script); treat it like typing
    {
        m_langSearchSet = false;
        changed = true;
    }

    std::vector<int> results = i18n.Search(m_langSearch, suggested);
    if (changed && m_langSearch[0] && !results.empty())
    {
        picked = i18n.Languages()[(size_t)results[0]].code;   // best match, so Enter takes it
        m_langScrollToPick = 3;
    }

    // Arrow keys move the highlight, Enter confirms.
    if (!results.empty())
    {
        int cur = -1;
        for (size_t i = 0; i < results.size(); i++)
            if (i18n.Languages()[(size_t)results[i]].code == picked)
                cur = (int)i;
        int next = cur;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
            next = cur < 0 ? 0 : std::min(cur + 1, (int)results.size() - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
            next = cur < 0 ? 0 : std::max(cur - 1, 0);
        if (next != cur)
        {
            picked = i18n.Languages()[(size_t)results[(size_t)next]].code;
            m_langScrollToPick = 3;
            sound::Play(sound::Sfx::Tab, 0.6f);
        }
        if (!picked.empty() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)))
            confirmed = true;
    }

    float top = start.y + S(44) + S(12);
    ImGui::SetCursorScreenPos(ImVec2(start.x, top));
    float listH = std::max(S(80), height - (top - start.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, S(4)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, S(6)));
    ImGui::BeginChild("##langs", ImVec2(width, listH), ImGuiChildFlags_None, appui::kListFlags);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rowH = S(60);
    const float rowW = ImGui::GetContentRegionAvail().x - S(6);

    if (results.empty())
    {
        ImVec2 c(ImGui::GetCursorScreenPos().x + rowW * 0.5f, ImGui::GetCursorScreenPos().y + S(70));
        PugParams pp;
        pp.colors = p.pug;
        pp.mood = PugMood::Sad;
        pp.time = Time();
        DrawPug(dl, c, S(70), pp);
        DrawTextCentered(dl, fonts::Bold, fonts::kBody, ImVec2(c.x, c.y + S(62)), Col(p.text), T("lang.none"));
        DrawTextCentered(dl, fonts::Regular, fonts::kSmall, ImVec2(c.x, c.y + S(86)), Col(p.textDim), T("lang.none.hint"), rowW - S(40));
        ImGui::Dummy(ImVec2(rowW, S(190)));
    }

    for (size_t i = 0; i < results.size(); i++)
    {
        const Language& l = i18n.Languages()[(size_t)results[i]];
        bool sel = l.code == picked;
        ImGui::PushID(l.code.c_str());
        ImVec2 pos = ImGui::GetCursorScreenPos();
        bool clicked = ImGui::InvisibleButton("##row", ImVec2(rowW, rowH));
        bool hovered = ImGui::IsItemHovered();
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            confirmed = true;
        if (clicked && !sel)
        {
            picked = l.code;
            sound::Play(sound::Sfx::Tab);
        }
        if (sel && m_langScrollToPick > 0)
        {
            ImGui::SetScrollHereY(0.5f);
            m_langScrollToPick--;
        }
        if (hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImVec2 mx(pos.x + rowW, pos.y + rowH);
        float hov = Approach(ImGui::GetID("##hov"), hovered ? 1.0f : 0.0f, 16.0f);
        float on = Approach(ImGui::GetID("##sel"), sel ? 1.0f : 0.0f, 14.0f);
        if (on > 0.01f)
        {
            glass::Material m = AccentMaterial(p.accent, on);
            m.tint.w = 0.30f;
            m.shadow = 0.08f;
            glass::Panel(dl, pos, mx, rowH * 0.5f, m);
        }
        else if (hov > 0.01f)
            dl->AddRectFilled(pos, mx, Col(p.hover, hov), rowH * 0.5f);

        // Code bubble, names, greeting.
        float bub = rowH * 0.66f;
        ImVec2 bc(pos.x + S(10) + bub * 0.5f, pos.y + rowH * 0.5f);
        glass::Material bm = ControlMaterial();
        bm.rim = bub * 0.4f;
        bm.shadowSize = S(4);
        glass::Panel(dl, ImVec2(bc.x - bub * 0.5f, bc.y - bub * 0.5f), ImVec2(bc.x + bub * 0.5f, bc.y + bub * 0.5f), bub * 0.5f, bm);
        std::string code = l.code.substr(0, 3);
        for (char& c : code)
            c = (char)std::toupper((unsigned char)c);
        DrawTextCentered(dl, fonts::Black, 13.5f, bc, Col(p.text), code.c_str());

        bool showNative = !l.cjk || fonts::HasCjk();
        float tx = bc.x + bub * 0.5f + S(14);
        float right = mx.x - S(16) - (sel ? S(30) : 0.0f);
        const char* title = showNative ? l.name.c_str() : l.english.c_str();
        DrawText(dl, fonts::Bold, fonts::kBody, ImVec2(tx, pos.y + S(9)), Col(p.text), Ellipsize(fonts::Bold, fonts::kBody, title, right - tx));
        std::string sub = showNative && l.english != l.name ? l.english : std::string();
        if (l.code == suggested)
            sub += (sub.empty() ? "" : " · ") + std::string(T("lang.suggested"));
        if (!sub.empty())
            DrawText(dl, fonts::Regular, fonts::kSmall, ImVec2(tx, pos.y + S(32)), Col(p.textDim), Ellipsize(fonts::Regular, fonts::kSmall, sub.c_str(), right - tx));
        if (showNative && !l.greeting.empty() && rowW > S(430))
        {
            float gw = std::min(TextSize(fonts::Regular, fonts::kSmall, l.greeting.c_str()).x, rowW * 0.34f);
            const char* g = Ellipsize(fonts::Regular, fonts::kSmall, l.greeting.c_str(), gw);
            DrawText(dl, fonts::Regular, fonts::kSmall, ImVec2(right - gw, pos.y + rowH * 0.5f - S(9)), Col(p.textFaint, 1.0f - 0.4f * on), g);
        }
        if (sel)
            DrawTextCentered(dl, fonts::Bold, 20.0f, ImVec2(mx.x - S(24), pos.y + rowH * 0.5f), Col(p.accent), ICON_CHECK);
        ImGui::PopID();
    }
    bool pickListed = false;
    for (int r : results)
        pickListed = pickListed || i18n.Languages()[(size_t)r].code == picked;
    if (!pickListed)
        m_langScrollToPick = 0;   // nothing to scroll to
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopID();
    return confirmed;
}
