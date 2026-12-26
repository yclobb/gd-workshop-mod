#pragma once
// Shared PowerPoint-style gradient editor: drag stops along the bar, tap the bar to add one, tap a pile of stacked
// stops to cycle through them. Used by Menu Background and Gradients.
#include "ui.hpp"

struct GradStop { float pos; ccColor3B c; };

inline ccColor3B sampleStops(std::vector<GradStop> st, float t) {
    std::sort(st.begin(), st.end(), [](GradStop const& a, GradStop const& b) { return a.pos < b.pos; });
    t = std::clamp(t, 0.f, 1.f);
    if (t <= st.front().pos) return st.front().c;
    for (size_t i = 1; i < st.size(); i++) if (t <= st[i].pos) {
        float k = (t - st[i - 1].pos) / std::max(1e-4f, st[i].pos - st[i - 1].pos); auto& a = st[i - 1].c; auto& b = st[i].c;
        return {(GLubyte)(a.r + (b.r - a.r) * k), (GLubyte)(a.g + (b.g - a.g) * k), (GLubyte)(a.b + (b.b - a.b) * k)};
    }
    return st.back().c;
}

// Touches are FORWARDED by the owning popup (touchBegan/Moved/Ended): no own touch delegate, so popup touch priority
// can never steal the drag, and the editor must survive popup rebuilds while a finger is down.
class GradientEditor : public CCNode {
    std::vector<GradStop>* m_stops = nullptr;
    std::function<void(bool)> m_changed;      // arg: final (touch released) vs live drag
    float m_w = 280.f, m_h = 18.f;
    int m_sel = 0; bool m_drag = false; bool m_moved = false;
    CCNode* m_vis = nullptr;
    float handleY(int i) const { // stacked stops (same position) get stepped down so every one stays visible and tappable
        int depth = 0;
        for (int j = 0; j < i; j++) if (std::abs((*m_stops)[j].pos - (*m_stops)[i].pos) * m_w < 9.f) depth++;
        return -12.f - depth * 13.f;
    }
public:
    static GradientEditor* create(std::vector<GradStop>* stops, float width, std::function<void(bool)> changed) {
        auto r = new GradientEditor(); r->m_stops = stops; r->m_w = width; r->m_changed = std::move(changed);
        if (r->init()) { r->autorelease(); return r; } delete r; return nullptr;
    }
    bool init() override {
        if (!CCNode::init()) return false;
        this->ignoreAnchorPointForPosition(false); this->setAnchorPoint({.5f, .5f}); this->setContentSize({m_w, m_h});
        m_vis = CCNode::create(); this->addChild(m_vis);
        redraw();
        return true;
    }
    int selected() const { return std::clamp(m_sel, 0, (int)m_stops->size() - 1); }
    void select(int i) { m_sel = i; redraw(); }
    void redraw() {
        m_vis->removeAllChildren();
        auto& st = *m_stops; m_sel = selected();
        auto frame = CCLayerColor::create({0, 0, 0, 200}, m_w + 4, m_h + 4); frame->setPosition({-2, -2}); m_vis->addChild(frame);
        const int cells = 70;
        for (int i = 0; i < cells; i++) {
            auto c = sampleStops(st, (i + .5f) / cells);
            auto l = CCLayerColor::create({c.r, c.g, c.b, 255}, m_w / cells + .6f, m_h); l->setPosition({i * m_w / cells, 0}); m_vis->addChild(l);
        }
        for (int pass = 0; pass < 2; pass++) for (int i = 0; i < (int)st.size(); i++) {
            if ((i == m_sel) != (pass == 1)) continue;       // draw the selected one last (on top)
            float x = st[i].pos * m_w, y = handleY(i);
            bool s = i == m_sel;
            auto stem = CCLayerColor::create(s ? ccColor4B{80, 255, 80, 255} : ccColor4B{255, 255, 255, 200}, s ? 2.f : 1.f, -y - 4.f + m_h * 0.f);
            stem->setPosition({x - (s ? 1.f : .5f), y + 5.f}); m_vis->addChild(stem);
            float hs = s ? 13.f : 10.f;
            auto border = CCLayerColor::create(s ? ccColor4B{80, 255, 80, 255} : ccColor4B{20, 20, 20, 255}, hs + 3, hs + 3);
            border->setPosition({x - (hs + 3) / 2, y - (hs + 3) / 2}); m_vis->addChild(border);
            auto sw = CCLayerColor::create({st[i].c.r, st[i].c.g, st[i].c.b, 255}, hs, hs); sw->setPosition({x - hs / 2, y - hs / 2}); m_vis->addChild(sw);
        }
    }
    std::vector<GradStop>* stops() const { return m_stops; }
    bool dragging() const { return m_drag; }
    bool touchBegan(CCTouch* t) {
        if (!isVisible() || !m_stops || !getParent()) return false;
        auto p = this->convertToNodeSpace(t->getLocation());
        auto& st = *m_stops;
        // handles first (closest wins; tapping the selected one in a pile picks the next one in that pile)
        std::vector<int> hit;
        for (int i = 0; i < (int)st.size(); i++) if (std::abs(p.x - st[i].pos * m_w) < 9.f && std::abs(p.y - handleY(i)) < 9.f) hit.push_back(i);
        if (!hit.empty()) {
            auto it = std::find(hit.begin(), hit.end(), m_sel);
            m_sel = it == hit.end() ? hit[0] : hit[(it - hit.begin() + 1) % hit.size()];
            if (it != hit.end() && hit.size() == 1) m_sel = hit[0];
            m_drag = true; m_moved = false; redraw(); if (m_changed) m_changed(false);
            return true;
        }
        // the bar itself: add a stop right there with the colour already showing there
        if (p.x >= -4 && p.x <= m_w + 4 && p.y >= -4 && p.y <= m_h + 4) {
            if (st.size() >= 8) return true;
            float pos = std::clamp(p.x / m_w, 0.f, 1.f);
            st.push_back({pos, sampleStops(st, pos)}); m_sel = (int)st.size() - 1;
            m_drag = true; m_moved = true; redraw(); if (m_changed) m_changed(false);
            return true;
        }
        return false;
    }
    void touchMoved(CCTouch* t) {
        if (!m_drag) return;
        auto p = this->convertToNodeSpace(t->getLocation());
        (*m_stops)[selected()].pos = std::round(std::clamp(p.x / m_w, 0.f, 1.f) * 100.f) / 100.f;
        m_moved = true; redraw(); if (m_changed) m_changed(false);
    }
    void touchEnded() { if (m_drag) { m_drag = false; if (m_changed) m_changed(true); } }
};

// Popup glue: forwards touches to its editor first (declare `GradientEditor* m_ed` in the popup).
#define GRADEDIT_TOUCH_FORWARD(BASE) \
    bool m_edTouch = false; \
    bool ccTouchBegan(CCTouch* t, CCEvent* e) override { if (m_ed && m_ed->touchBegan(t)) { m_edTouch = true; return true; } return BASE::ccTouchBegan(t, e); } \
    void ccTouchMoved(CCTouch* t, CCEvent* e) override { if (m_edTouch) { if (m_ed) m_ed->touchMoved(t); return; } BASE::ccTouchMoved(t, e); } \
    void ccTouchEnded(CCTouch* t, CCEvent* e) override { if (m_edTouch) { m_edTouch = false; if (m_ed) m_ed->touchEnded(); return; } BASE::ccTouchEnded(t, e); } \
    void ccTouchCancelled(CCTouch* t, CCEvent* e) override { if (m_edTouch) { m_edTouch = false; if (m_ed) m_ed->touchEnded(); return; } BASE::ccTouchCancelled(t, e); }
