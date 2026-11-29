// core/launcher/launcher_panel.cpp - the game page's message panel: one
// message at a time, centred below the boxes, in Spyro 3's dialogue box
// (launcher_shape_panel) and the body font, with the error's id and URL on
// its footer line when it has one, a link to the error's troubleshooting entry
// (contract in launcher_internal.h).
//
// The panel lies between the box row and the window's bottom margin, never
// over the row, at most 40% of the window's height, and its width keeps clear
// of the bottom corner chips. The page raises and scales the row so the panel
// holds its whole text up to that height (launcher_panel_row_limit). Text
// taller than the panel scrolls in a viewport above the footer, so the footer
// (the reference and the details actions) stays visible. Each
// paragraph is broken by the panel's own line breaker: at spaces, and inside
// a word longer than the line at its last path separator that fits.
#include "launcher_internal.h"
#include "openpete_env_rows.h"
#include "launcher_shapes.h"
#include "launcher_sky.h"

#include "imgui.h"
#include "imgui_internal.h"   /* ImGuiButtonFlags_PressedOnClick */

#include <SDL3/SDL.h>

#include "openpete_error_ids.h"
#include "openpete_log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

/* Layout px: the message's text size (as ProggyClean, launcher_push_body_font),
 * the footer's, the padding inside the box, the gap between lines, the gap
 * below the box row, the bottom margin, the gap kept to a corner chip, the
 * scroll bar's width; the panel's widest, of the window width, and its
 * tallest, of the window height. */
constexpr float kTextPx = 12.0f;
constexpr float kRefPx = 8.0f;
constexpr float kPadX = 18.0f, kPadY = 12.0f;
constexpr float kLineGap = 4.0f;
constexpr float kBelowRow = 14.0f;
constexpr float kMargin = 12.0f;
constexpr float kChipGap = 8.0f;
constexpr float kBarW = 3.0f;
constexpr float kMaxW = 0.86f;
constexpr float kMaxH = 0.40f;
constexpr ImU32 kTextCol = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kRefCol = IM_COL32(168, 152, 201, 255);
constexpr ImU32 kDetailCol = IM_COL32(205, 195, 230, 255);

struct Panel {
    bool shown = false;
    bool quits = false;        /* the dismissal quits the launcher */
    int err = -1;              /* the openpete_error_t of the reference line, -1 for none */
    std::string text;          /* lines separated by '\n' */
    std::string details;       /* the long tail behind the Details action; "" for none */
    bool details_open = false; /* the details show below the message */
    bool drawn = false;        /* the raised message was drawn once */
    bool settled = false;      /* it was drawn once with the page settled */
    bool fill_drawn = false;   /* its fill was drawn once */
    bool full = false;         /* the last draw's dome cover was 1 */
    int drawn_frame = -1;      /* imgui's frame count at the last draw */
    bool link_hovered = false; /* the pointer was over the reference line in the last draw */
    float scroll = 0.0f;       /* the viewport's offset into the text, window px */
    float scroll_max = 0.0f;   /* the last draw's text height past the viewport */
    float step = 0.0f;         /* the last draw's line pitch: one scroll step */
};
Panel s_panel;

/* One line of the panel as laid out: its text, size, colour and measured size. */
struct Line {
    std::string text;
    float px;
    ImU32 col;
    ImVec2 sz;
    bool centred;   /* a paragraph that fits one line draws centred; a broken one as a block */
};

/* The message laid out for one present, window px. */
struct Layout {
    std::vector<Line> lines;
    float w;         /* the box's width */
    float content;   /* the text's height */
    float foot;      /* the footer's height, 0 for none */
    float chrome;    /* the box's height besides the text: the padding, and the footer with its gap */
    float want;      /* the box's height for the whole text, at most kMaxH of the window */
};

/* The panel's geometry for one draw, window px. */
struct Geo {
    float x0, y0, x1, y1;   /* the box */
    float vy0, vy1;         /* the text viewport */
    float fy;               /* the footer line's top */
};

/** @brief Split text into its paragraphs at each newline character.
 *
 * @param text The text.
 * @return The paragraphs, at least one. */
std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    size_t at = 0;
    for (size_t nl; (nl = text.find('\n', at)) != std::string::npos; at = nl + 1) out.push_back(text.substr(at, nl - at));
    out.push_back(text.substr(at));
    return out;
}

/** @brief Measure a string's width in the current font.
 *
 * @param s The string.
 * @return Its width in window px. */
float width_of(const std::string& s) { return ImGui::CalcTextSize(s.c_str()).x; }

/** @brief Return the byte length of the longest prefix of a word that fits a width, ending after a path separator when one fits, never inside a UTF-8 sequence, and at least one character.
 *
 * @param w The word, in the current font.
 * @param wrap The width.
 * @return The prefix length, at most the word's. */
size_t fit_prefix(const std::string& w, float wrap) {
    size_t fit = 0, sep = 0;
    for (size_t i = 1; i <= w.size(); i++) {
        if (i < w.size() && ((unsigned char)w[i] & 0xC0) == 0x80) continue;
        if (width_of(w.substr(0, i)) > wrap) break;
        fit = i;
        if (strchr("/\\_-.:", w[i - 1])) sep = i;
    }
    if (fit == 0) {
        fit = 1;
        while (fit < w.size() && ((unsigned char)w[fit] & 0xC0) == 0x80) fit++;
    }
    return sep ? sep : fit;
}

/** @brief Break one paragraph into lines no wider than a width, in the current font: at spaces, and a word wider than the width at its last path separator that fits (fit_prefix).
 *
 * @param para The paragraph.
 * @param wrap The width in window px.
 * @param out Receives the lines; an empty paragraph gives one empty line. */
void break_paragraph(const std::string& para, float wrap, std::vector<std::string>& out) {
    std::string cur;
    size_t at = 0;
    const size_t first = out.size();
    while (at <= para.size()) {
        size_t sp = para.find(' ', at);
        if (sp == std::string::npos) sp = para.size();
        std::string word = para.substr(at, sp - at);
        at = sp + 1;
        const std::string joined = cur.empty() ? word : cur + " " + word;
        if (width_of(joined) <= wrap) {
            cur = joined;
            continue;
        }
        if (!cur.empty()) out.push_back(cur);
        cur.clear();
        while (width_of(word) > wrap) {
            const size_t n = fit_prefix(word, wrap);
            out.push_back(word.substr(0, n));
            word.erase(0, n);
        }
        cur = word;
    }
    if (!cur.empty() || out.size() == first) out.push_back(cur);
}

/** @brief Append a text's lines at one size and colour, each paragraph broken to the wrap width.
 *
 * @param text The text, paragraphs separated by newline characters.
 * @param px The text size in window px.
 * @param col The colour.
 * @param wrap The wrap width in window px.
 * @param lines Receives the lines with their sizes. */
void add_lines(const std::string& text, float px, ImU32 col, float wrap, std::vector<Line>& lines) {
    launcher_push_body_font(px);
    for (const std::string& para : lines_of(text)) {
        std::vector<std::string> parts;
        break_paragraph(para, wrap, parts);
        for (const std::string& p : parts)
            lines.push_back({p, px, col, ImGui::CalcTextSize(p.c_str()), parts.size() == 1});
    }
    ImGui::PopFont();
}

/** @brief Return the panel's widest half-width: kMaxW of the window, narrowed to keep kChipGap from each bottom corner chip drawn this present.
 *
 * The corner chips draw before the page's content, so their rects are in
 * this present's element manifest (launcher_manifest_find).
 * @param w The window width.
 * @param scale Window pixels per layout pixel.
 * @return The half-width in window px. */
float half_width(float w, float scale) {
    float half = 0.5f * w * kMaxW;
    const float cx = 0.5f * w;
    for (const char* id : {"status.shaders.panel", "status.skybox.panel"}) {
        float r[4];
        if (!launcher_manifest_find(id, r)) continue;
        const float clear = r[0] >= cx ? r[0] - cx : cx - r[2];
        half = std::min(half, clear - kChipGap * scale);
    }
    return std::max(half, 0.25f * w);
}

/** @brief Measure the footer: the error reference and the details actions, one line at kRefPx.
 *
 * @param scale Window pixels per layout pixel.
 * @param ref Receives the reference text, "" without an error.
 * @param acts Receives the actions' texts, empty without details.
 * @return The footer's size, zero without either. */
ImVec2 footer_size(float scale, std::string& ref, std::vector<std::string>& acts) {
    ref.clear();
    acts.clear();
    if (s_panel.err >= 0) {
        const openpete_error_t e = (openpete_error_t)s_panel.err;
        ref = std::string(openpete_error_id(e)) + "   " + openpete_error_url(e);
    }
    if (!s_panel.details.empty()) acts = {s_panel.details_open ? "Hide details" : "Details", "Copy details"};
    if (ref.empty() && acts.empty()) return ImVec2(0, 0);
    launcher_push_body_font(kRefPx * scale);
    const float gap = width_of("   ");
    float w = ref.empty() ? -gap : width_of(ref);
    for (const std::string& a : acts) w += gap + width_of(a);
    const float h = ImGui::GetFontSize();
    ImGui::PopFont();
    return ImVec2(w, h);
}

/** @brief Place the box: its top kBelowRow below @p top, its height the layout's (at most kMaxH of the window), its bottom at most kMargin above the window's bottom, the text viewport between the top padding and the footer.
 *
 * A box whose space is too small for one line keeps its least height and
 * rises above @p top only then.
 * @param d The window size.
 * @param scale Window pixels per layout pixel.
 * @param top The bottom of the box row.
 * @param l The layout.
 * @return The geometry. */
Geo place(ImVec2 d, float scale, float top, const Layout& l) {
    const float pad = kPadY * scale, gap = kLineGap * scale;
    const float bottom = d.y - kMargin * scale;
    const float y0 = std::max(0.0f, std::min(top + kBelowRow * scale, bottom - l.chrome - l.lines[0].sz.y));
    const float h = std::min(l.want, bottom - y0);
    Geo g;
    g.x0 = (d.x - l.w) * 0.5f;
    g.x1 = g.x0 + l.w;
    g.y0 = y0;
    g.y1 = y0 + h;
    g.vy0 = y0 + pad;
    g.fy = g.y1 - pad - l.foot;
    g.vy1 = l.foot > 0.0f ? g.fy - gap : g.y1 - pad;
    return g;
}


/** @brief Make a footer text a link: an invisible button over its rect, the hand cursor and an underline while hovered.
 *
 * @param id The button's and the manifest's id.
 * @param x The text's left edge in window pixels.
 * @param y Its top edge.
 * @param sz Its size.
 * @param col The underline's colour.
 * @param scale Window pixels per layout pixel.
 * @param hovered Receives whether the pointer is over it.
 * @return true when it was pressed this frame. */
bool link(const char* id, float x, float y, ImVec2 sz, ImU32 col, float scale, bool& hovered) {
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    const std::string bid = std::string("##") + id;
    const bool pressed = ImGui::InvisibleButton(bid.c_str(), ImVec2(std::max(1.0f, sz.x), std::max(1.0f, sz.y)),
                                                (ImGuiButtonFlags)ImGuiButtonFlags_PressedOnClick);
    hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float u = std::max(1.0f, std::round(0.5f * scale));
        ImGui::GetWindowDrawList()->AddLine(ImVec2(x, y + sz.y), ImVec2(x + sz.x, y + sz.y), col, u);
    }
    launcher_manifest_item(id, "text", x, y, x + sz.x, y + sz.y);
    return pressed;
}

/** @brief Act on a press of the reference link: open the error's troubleshooting URL; log each start of a hover.
 *
 * @param hovered The pointer is over the link.
 * @param pressed The link was pressed this frame. */
void ref_link_acted(bool hovered, bool pressed) {
    const openpete_error_t e = (openpete_error_t)s_panel.err;
    if (hovered && !s_panel.link_hovered)
        OPL_INFO_F("launcher", "error panel link: hovered, the hand cursor shows (%s)", openpete_error_id(e));
    s_panel.link_hovered = hovered;
    if (pressed) {
        OPL_INFO_F("launcher", "error panel link: pressed (%s)", openpete_error_id(e));
        launcher_open_url(openpete_error_url(e), "error panel link");
    }
}

/** @brief Act on a press of a details action: show or hide the details, or copy them to the clipboard.
 *
 * @param copy true for the copy action. */
void details_acted(bool copy) {
    if (copy) {
        const bool ok = SDL_SetClipboardText(s_panel.details.c_str());
        OPL_INFO_F("launcher", "error panel details: copied %zu bytes to the clipboard%s", s_panel.details.size(),
                   ok ? "" : " (failed)");
        return;
    }
    s_panel.details_open = !s_panel.details_open;
    s_panel.scroll = 0.0f;
    OPL_INFO_F("launcher", "error panel details: %s", s_panel.details_open ? "shown" : "hidden");
}

/** @brief Draw the footer centred at its line: the reference link, then the details actions.
 *
 * @param g The geometry.
 * @param d The window size.
 * @param scale Window pixels per layout pixel.
 * @return true when a footer link was pressed this frame. */
bool draw_footer(const Geo& g, ImVec2 d, float scale) {
    std::string ref;
    std::vector<std::string> acts;
    const ImVec2 fs = footer_size(scale, ref, acts);
    if (fs.x <= 0.0f) return false;
    launcher_push_body_font(kRefPx * scale);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float gap = width_of("   ");
    float x = std::max(g.x0 + kPadX * scale, (d.x - fs.x) * 0.5f);
    bool pressed_any = false, hovered = false;
    if (!ref.empty()) {
        const ImVec2 sz = ImGui::CalcTextSize(ref.c_str());
        dl->AddText(ImVec2(x, g.fy), kRefCol, ref.c_str());
        const bool p = link("panel.error.ref", x, g.fy, sz, kRefCol, scale, hovered);
        ref_link_acted(hovered, p);
        pressed_any |= p;
        x += sz.x + gap;
    }
    for (size_t i = 0; i < acts.size(); i++) {
        const ImVec2 sz = ImGui::CalcTextSize(acts[i].c_str());
        dl->AddText(ImVec2(x, g.fy), kDetailCol, acts[i].c_str());
        const bool p = link(i ? "panel.error.copy" : "panel.error.details", x, g.fy, sz, kDetailCol, scale, hovered);
        if (p) details_acted(i == 1);
        pressed_any |= p;
        x += sz.x + gap;
    }
    ImGui::PopFont();
    return pressed_any;
}

/** @brief Draw the text lines inside the viewport at the scroll offset, clipped to it; record each visible line's visible rect in the element manifest.
 *
 * @param lines The lines.
 * @param g The geometry.
 * @param d The window size.
 * @param scale Window pixels per layout pixel. */
void draw_body(const std::vector<Line>& lines, const Geo& g, ImVec2 d, float scale) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(ImVec2(g.x0, g.vy0), ImVec2(g.x1, g.vy1), true);
    float y = g.vy0 - s_panel.scroll;
    for (size_t i = 0; i < lines.size(); i++) {
        const Line& l = lines[i];
        const float x = l.centred ? (d.x - l.sz.x) * 0.5f : g.x0 + kPadX * scale;
        if (y + l.sz.y > g.vy0 && y < g.vy1) {
            launcher_push_body_font(l.px);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, y), l.col, l.text.c_str());
            ImGui::PopFont();
            const std::string id = "panel.error.line." + std::to_string(i);
            launcher_manifest_item(id.c_str(), "text", x, std::max(y, g.vy0), x + l.sz.x, std::min(y + l.sz.y, g.vy1));
        }
        y += l.sz.y + kLineGap * scale;
    }
    dl->PopClipRect();
}

/** @brief Draw the scroll bar at the box's right padding when the text is taller than the viewport, and take the wheel over the box.
 *
 * While the page's row eases (launcher_page_animating) the viewport is
 * short of its settled height; text that fits the settled height draws no
 * bar then.
 * @param g The geometry.
 * @param l The layout.
 * @param scale Window pixels per layout pixel. */
void scroll_bar(const Geo& g, const Layout& l, float scale) {
    const float view = g.vy1 - g.vy0, content = l.content;
    /* Half a pixel absorbs the float error of a viewport sized to the text (place). */
    s_panel.scroll_max = content - view > 0.5f ? content - view : 0.0f;
    s_panel.scroll = std::clamp(s_panel.scroll, 0.0f, s_panel.scroll_max);
    if (s_panel.scroll_max <= 0.0f || (launcher_page_animating() && l.chrome + content <= l.want)) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseWheel != 0.0f && ImGui::IsMouseHoveringRect(ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), false))
        (void)launcher_panel_scroll(io.MouseWheel > 0.0f ? -3 : 3);
    const float bx = g.x1 - 0.5f * kPadX * scale, bw = kBarW * scale;
    const float th = std::max(view * view / content, 2.0f * bw);
    const float ty = g.vy0 + (view - th) * (s_panel.scroll / s_panel.scroll_max);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(bx - 0.5f * bw, g.vy0), ImVec2(bx + 0.5f * bw, g.vy1), IM_COL32(255, 255, 255, 40), bw);
    dl->AddRectFilled(ImVec2(bx - 0.5f * bw, ty), ImVec2(bx + 0.5f * bw, ty + th), kRefCol, bw);
    launcher_manifest_item("panel.error.scroll", "bar", bx - 0.5f * bw, g.vy0, bx + 0.5f * bw, g.vy1);
}

/** @brief Log the first draw of a raised message, its first draw with the page settled (launcher_page_animating), and the first draw of its fill.
 *
 * @param g The geometry.
 * @param n The text's line count.
 * @param content The text's height.
 * @param d The window size.
 * @param cover The sky's dome cover. */
void log_draw(const Geo& g, size_t n, float content, ImVec2 d, float cover) {
    if (!s_panel.drawn) {
        s_panel.drawn = true;
        OPL_INFO_F("launcher", "error panel drawn: %zu lines in %.0f,%.0f-%.0f,%.0f of %.0fx%.0f, text %.0f px in a "
                   "%.0f px viewport, dome cover %.2f, fill drawn", n, g.x0, g.y0, g.x1, g.y1, d.x, d.y, content,
                   g.vy1 - g.vy0, cover);
    }
    if (!s_panel.settled && !launcher_page_animating()) {
        s_panel.settled = true;
        OPL_INFO_F("launcher", "error panel settled: %zu lines in %.0f,%.0f-%.0f,%.0f of %.0fx%.0f, text %.0f px in a "
                   "%.0f px viewport%s", n, g.x0, g.y0, g.x1, g.y1, d.x, d.y, content, g.vy1 - g.vy0,
                   s_panel.scroll_max > 0.0f ? ", scrolls" : ", whole");
    }
    if (!s_panel.fill_drawn) {
        s_panel.fill_drawn = true;
        OPL_INFO_F("launcher", "error panel fill drawn at %.2f opacity (dome cover %.2f)", kChipAlpha, cover);
    }
}

/** @brief Read the harness variable OPENPETE_LAUNCHER_ERROR_INJECT=<surface>:<text> for one surface: the text, "\n" in it a newline, or with a leading @ the named file's contents.
 *
 * @param where The surface name.
 * @param text Receives the text.
 * @return true when the variable names @p where. */
bool inject_for(const char* where, std::string& text) {
    const char* e = op_envrow_get("OPENPETE_LAUNCHER_ERROR_INJECT");
    const size_t n = strlen(where);
    if (!e || strncmp(e, where, n) != 0 || e[n] != ':') return false;
    std::string v = e + n + 1;
    if (!v.empty() && v[0] == '@') {
        std::string body;
        if (FILE* f = fopen(v.c_str() + 1, "rb")) {
            char buf[4096];
            for (size_t got; (got = fread(buf, 1, sizeof buf, f)) > 0;) body.append(buf, got);
            fclose(f);
        }
        while (!body.empty() && body.back() == '\n') body.pop_back();
        v = body;
    }
    text.clear();
    for (size_t i = 0; i < v.size(); i++) {
        const bool nl = v[i] == '\\' && i + 1 < v.size() && v[i + 1] == 'n';
        text += nl ? '\n' : v[i];
        i += nl ? 1 : 0;
    }
    OPL_INFO_F("launcher", "error inject: surface %s, %zu bytes (OPENPETE_LAUNCHER_ERROR_INJECT)", where, text.size());
    return true;
}

/** @brief Lay out the shown message for the window: its lines broken to the panel's width, the details' when open, and the heights.
 *
 * @param d The window size.
 * @param scale Window pixels per layout pixel.
 * @return The layout; its lines hold at least one line. */
Layout lay_out(ImVec2 d, float scale) {
    Layout l;
    l.w = 2.0f * half_width(d.x, scale);
    const float wrap = l.w - 2.0f * kPadX * scale;
    add_lines(s_panel.text, kTextPx * scale, kTextCol, wrap, l.lines);
    if (s_panel.details_open) add_lines(s_panel.details, kRefPx * 1.25f * scale, kDetailCol, wrap, l.lines);
    l.content = kLineGap * scale * (float)(l.lines.size() - 1);
    for (const Line& ln : l.lines) l.content += ln.sz.y;
    std::string ref;
    std::vector<std::string> acts;
    l.foot = footer_size(scale, ref, acts).y;
    l.chrome = 2.0f * kPadY * scale + (l.foot > 0.0f ? l.foot + kLineGap * scale : 0.0f);
    l.want = std::min(l.chrome + l.content, kMaxH * d.y);
    return l;
}

}  // namespace

void launcher_panel_raise(int err, const char* text, bool quits) {
    s_panel = {};
    s_panel.shown = true;
    s_panel.quits = quits;
    s_panel.err = err;
    s_panel.text = text ? text : "";
    std::string flat = s_panel.text;
    std::replace(flat.begin(), flat.end(), '\n', ' ');
    OPL_INFO_F("launcher", "error panel raised%s: %s%s%s", quits ? " (its dismissal quits)" : "", flat.c_str(),
               err >= 0 ? " " : "", err >= 0 ? openpete_error_ref((openpete_error_t)err) : "");
}

void launcher_panel_set_details(const char* details) {
    if (!s_panel.shown) return;
    s_panel.details = details ? details : "";
    s_panel.details_open = false;
    OPL_INFO_F("launcher", "error panel details: %s", s_panel.details.c_str());
}

bool launcher_panel_shown(void) { return s_panel.shown; }

bool launcher_panel_quits(void) { return s_panel.shown && s_panel.quits; }

bool launcher_panel_full(void) { return launcher_panel_drawn() && s_panel.full; }

bool launcher_panel_drawn(void) { return s_panel.shown && s_panel.drawn_frame == ImGui::GetFrameCount(); }

bool launcher_panel_scroll(int lines) {
    if (!s_panel.shown || s_panel.scroll_max <= 0.0f) return false;
    s_panel.scroll = std::clamp(s_panel.scroll + (float)lines * s_panel.step, 0.0f, s_panel.scroll_max);
    OPL_INFO_F("launcher", "error panel scrolled %s to %.0f of %.0f px", lines < 0 ? "up" : "down", s_panel.scroll,
               s_panel.scroll_max);
    return true;
}

bool launcher_panel_open_ref(void) {
    if (!s_panel.shown || s_panel.err < 0) return false;
    const openpete_error_t e = (openpete_error_t)s_panel.err;
    OPL_INFO_F("launcher", "error panel link: activated (%s)", openpete_error_id(e));
    launcher_open_url(openpete_error_url(e), "error panel link");
    return true;
}

void launcher_panel_dismiss(const char* why) {
    if (!s_panel.shown) return;
    OPL_INFO_F("launcher", "error panel dismissed (%s)%s", why, s_panel.quits ? "; the launcher quits" : "");
    s_panel.shown = false;
}

float launcher_panel_row_limit(float scale) {
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    if (!s_panel.shown) return d.y;
    return d.y - (kMargin + kBelowRow) * scale - lay_out(d, scale).want;
}

bool launcher_panel_draw(float scale, float top) {
    if (!s_panel.shown) return false;
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const Layout l = lay_out(d, scale);
    s_panel.step = l.lines[0].sz.y + kLineGap * scale;
    const Geo g = place(d, scale, top, l);
    const float cover = launcher_sky_cover();
    s_panel.full = cover >= 1.0f;
    s_panel.drawn_frame = ImGui::GetFrameCount();
    launcher_shape_panel("panel.error", ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), scale, kChipAlpha);
    scroll_bar(g, l, scale);
    draw_body(l.lines, g, d, scale);
    const bool pressed = draw_footer(g, d, scale);
    log_draw(g, l.lines.size(), l.content, d, cover);
    return pressed;
}

void launcher_panel_build_failed(const char* game, const char* name, const char* step, bool kept) {
    const char* log = openpete_log_file_path();
    const std::string title = name && *name ? name : game;
    std::string inj;
    const bool injected = inject_for("build", inj) || inject_for("buildgone", inj);
    const std::string at = injected ? inj : (step && *step ? step : "start");
    const std::string where = " (step: " + at + ").\nThe log file names the failure (Details). ";
    const std::string text = kept ? title + " could not be built from its disc" + where +
                                        "Choose the box to try again, or add another copy of the disc."
                                  : "This copy of " + title + " could not be added" + where +
                                        "Choose the box to try another copy of the disc.";
    if (launcher_screens() && kept) launcher_page_set_failed(game, true);
    launcher_panel_raise(OP_E_MODULE, text.c_str(), false);
    launcher_panel_set_details(log && *log ? log : "openpete.log");
}

void launcher_panel_inject(void) {
    std::string t;
    if (inject_for("panel", t)) launcher_panel_raise(OP_E_INGEST, t.c_str(), false);
    else if (inject_for("noref", t)) launcher_panel_raise(-1, t.c_str(), false);
    else if (const char* e = op_envrow_get("OPENPETE_LAUNCHER_ERROR_INJECT"); e && strncmp(e, "build", 5) == 0)
        launcher_panel_build_failed("spyro-1", "Spyro the Dragon", "", e[5] == ':');
}

bool launcher_panel_inject_refusal(std::string& text) { return inject_for("refuse", text); }

void launcher_open_url(const char* url, const char* who) {
    const char* stub = op_envrow_get("OPENPETE_LAUNCHER_OPEN_URL_STUB");
    if (stub && *stub && *stub != '0') {
        OPL_INFO_F("launcher", "%s: opened %s (stubbed: nothing opened)", who, url);
        return;
    }
    if (SDL_OpenURL(url)) OPL_INFO_F("launcher", "%s: opened %s", who, url);
    else OPL_WARN_F("launcher", "%s: could not open %s: %s", who, url, SDL_GetError());
}
