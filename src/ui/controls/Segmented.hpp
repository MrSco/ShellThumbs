// SPDX-License-Identifier: MIT
#pragma once

#include <winui/winui.hpp>
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <algorithm>
#include <cmath>

namespace ui {

// ---------------------------------------------------------------------------
// Segmented: Windows Community Toolkit Segmented Control
// ---------------------------------------------------------------------------
class SegmentedControl final : public Element {
  public:
    SegmentedControl(std::vector<std::string> items, std::size_t selected_index, Callback<void(std::size_t)> on_changed)
        : items_(std::move(items)), selected_index_(selected_index), on_changed_(std::move(on_changed)) {
        set_cursor(CursorShape::Hand);
    }

    void set_selected_index(std::size_t idx) {
        if (idx >= items_.size() || idx == selected_index_) return;
        selected_index_ = idx;
        pill_scale_ = 0.0f;
        pill_target_ = 1.0f;
        request_tick();
        mark_dirty(DirtyFlags::Visual);
    }

    [[nodiscard]] bool focusable() const override { return is_enabled() && items_.size() > 1; }

  protected:
    Size measure_override(Size, const MeasureContext& context) const override {
        float total_w = 0.0f;
        seg_widths_.clear();
        TextStyle ts = context.theme.text_style;
        ts.font_size = 13.0f;
        for (const auto& label : items_) {
            const float tw = context.measurer.measure(label, ts).width;
            const float sw = (std::max)(56.0f, tw + 26.0f);
            seg_widths_.push_back(sw);
            total_w += sw;
        }
        total_w_ = total_w;
        return Size{total_w, 32.0f};
    }

    void arrange_override(const Rect& final_rect, const ArrangeContext&) override {
        seg_rects_.clear();
        float x = final_rect.x;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            const float sw = (i < seg_widths_.size()) ? seg_widths_[i] : 64.0f;
            seg_rects_.push_back(Rect{x, final_rect.y, sw, final_rect.height});
            x += sw;
        }
    }

    void render_override(Renderer& renderer, const RenderContext& context) const override {
        const auto& theme = context.theme;
        const float radius = 5.0f;
        const Rect track_rc{bounds().x, bounds().y,
                            (std::min)(bounds().width, total_w_ > 0.0f ? total_w_ : bounds().width), bounds().height};

        // Outer track background + 1px border (Community Toolkit Segmented)
        const Color track_bg = theme.dark ? Color::from_rgba(255, 255, 255, 8) : Color::from_rgba(0, 0, 0, 6);
        const Color track_stroke = theme.dark ? Color::from_rgba(255, 255, 255, 18) : Color::from_rgba(0, 0, 0, 16);
        renderer.fill_rounded_rect(track_rc, radius, track_bg);
        stroke_rounded_rect_inside(renderer, track_rc, radius, track_stroke, 1.0f);

        // Hover indicator on unselected segments (4px top/bottom, 2px left/right; shrinks on press/hold)
        if (hover_index_ >= 0 && hover_index_ < static_cast<int>(seg_rects_.size()) &&
            static_cast<std::size_t>(hover_index_) != selected_index_) {
            const Color hov_bg = theme.dark ? Color::from_rgba(255, 255, 255, 10) : Color::from_rgba(0, 0, 0, 8);
            const Rect& hr = seg_rects_[hover_index_];
            const float hx = (std::max)(0.0f, hov_inset_ - 2.0f);
            const float hy = hov_inset_;
            const Rect hov_rc{hr.x + hx, hr.y + hy, (std::max)(0.0f, hr.width - 2.0f * hx),
                              (std::max)(0.0f, hr.height - 2.0f * hy)};
            renderer.fill_rounded_rect(hov_rc, 4.0f, hov_bg);
        }

        // Selected segment elevated pill + bottom accent indicator
        if (selected_index_ < seg_rects_.size()) {
            const Rect& sr = seg_rects_[selected_index_];
            const Rect sel_rc{sr.x, sr.y + 1.0f, sr.width, (std::max)(0.0f, sr.height - 2.0f)};
            const Color sel_bg =
                theme.dark ? Color::from_rgba(255, 255, 255, 19) : Color::from_rgba(255, 255, 255, 225);
            const Color sel_stroke = theme.dark ? Color::from_rgba(255, 255, 255, 14) : Color::from_rgba(0, 0, 0, 12);
            renderer.fill_rounded_rect(sel_rc, 4.0f, sel_bg);
            stroke_rounded_rect_inside(renderer, sel_rc, 4.0f, sel_stroke, 1.0f);

            // Center-scaled horizontal bottom accent pill (0 -> 100% on switch, smoothly down to 40% on hold)
            const Rect& base_rc = seg_rects_[selected_index_];
            const float full_w = (std::min)(18.0f, (std::max)(8.0f, base_rc.width - 16.0f));
            const float cur_w = full_w * (std::clamp)(pill_scale_, 0.0f, 1.0f);
            if (cur_w > 0.5f) {
                const float ind_x = base_rc.x + (base_rc.width - cur_w) * 0.5f;
                const float ind_y = bounds().bottom() - 4.0f;
                renderer.fill_rounded_rect(Rect{ind_x, ind_y, cur_w, 3.0f}, 1.5f, theme.colors().accent);
            }
        }

        // Labels
        TextStyle ts = theme.text_style;
        ts.font_size = 13.0f;
        ts.horizontal = TextAlign::Center;
        ts.vertical = TextAlign::Center;
        for (std::size_t i = 0; i < items_.size() && i < seg_rects_.size(); ++i) {
            const bool is_sel = (i == selected_index_);
            const Color fg = is_sel ? theme.colors().text : theme.colors().text_secondary;
            renderer.draw_text(items_[i], seg_rects_[i], fg, ts);
        }
    }

    void tick_override(Duration delta) override {
        const float dt = (std::min)(0.05f, static_cast<float>(delta.count()) / 1000.0f);
        if (dt <= 0.0f) return;

        bool keep_ticking = false;

        auto step_toward = [&](float& val, float target, float speed) {
            const float diff = target - val;
            if (std::abs(diff) <= 0.004f) {
                val = target;
            } else {
                val += diff * (std::min)(1.0f, dt * speed);
                keep_ticking = true;
            }
        };

        const float pill_speed =
            (pressed_index_ >= 0 && static_cast<std::size_t>(pressed_index_) == selected_index_) ? 8.5f : 24.0f;
        const float hov_speed =
            (pressed_index_ >= 0 && static_cast<std::size_t>(pressed_index_) != selected_index_) ? 10.0f : 26.0f;
        step_toward(pill_scale_, pill_target_, pill_speed);
        step_toward(hov_inset_, hov_inset_target_, hov_speed);

        if (keep_ticking) {
            request_tick();
            mark_dirty(DirtyFlags::Visual);
        }
    }

    bool pointer_override(const PointerEvent& e) override {
        if (!is_enabled()) return false;
        const int hit = hit_segment(e.position);
        switch (e.action) {
        case PointerAction::Move:
            if (hover_index_ != hit) {
                hover_index_ = hit;
                hov_inset_ = 4.0f;
                hov_inset_target_ = 4.0f;
                mark_dirty(DirtyFlags::Visual);
            }
            return hit >= 0;
        case PointerAction::Leave:
            hover_index_ = -1;
            pressed_index_ = -1;
            pill_target_ = 1.0f;
            hov_inset_target_ = 4.0f;
            request_tick();
            mark_dirty(DirtyFlags::Visual);
            return false;
        case PointerAction::Down:
            if (e.button == PointerButton::Left && hit >= 0) {
                pressed_index_ = hit;
                if (static_cast<std::size_t>(hit) == selected_index_) {
                    pill_target_ = 0.40f;
                } else {
                    hov_inset_target_ = 7.0f;
                }
                capture_pointer();
                request_tick();
                return true;
            }
            return false;
        case PointerAction::Up:
            if (e.button == PointerButton::Left) {
                const bool ok = (pressed_index_ >= 0 && pressed_index_ == hit);
                pressed_index_ = -1;
                hov_inset_target_ = 4.0f;
                release_pointer();
                if (ok && static_cast<std::size_t>(hit) != selected_index_) {
                    set_selected_index(static_cast<std::size_t>(hit));
                    if (on_changed_) on_changed_(static_cast<std::size_t>(hit));
                } else {
                    pill_target_ = 1.0f;
                    request_tick();
                }
                return true;
            }
            return false;
        default:
            return false;
        }
    }

    bool key_override(const KeyEvent& e) override {
        if (!is_enabled() || e.action != KeyAction::Down || items_.size() < 2) return false;
        std::size_t next = selected_index_;
        if (e.key == Key::ArrowLeft) {
            if (selected_index_ > 0) next = selected_index_ - 1;
        } else if (e.key == Key::ArrowRight) {
            if (selected_index_ + 1 < items_.size()) next = selected_index_ + 1;
        } else if (e.key == Key::Home) {
            next = 0;
        } else if (e.key == Key::End) {
            next = items_.size() - 1;
        } else {
            return false;
        }
        if (next != selected_index_) {
            set_selected_index(next);
            if (on_changed_) on_changed_(next);
        }
        return true;
    }

  private:
    int hit_segment(Point p) const {
        for (int i = 0; i < static_cast<int>(seg_rects_.size()); ++i) {
            if (seg_rects_[i].contains(p)) return i;
        }
        return -1;
    }

    std::vector<std::string> items_;
    std::size_t selected_index_ = 0;
    mutable float total_w_ = 0.0f;
    mutable std::vector<float> seg_widths_;
    std::vector<Rect> seg_rects_;
    int hover_index_ = -1;
    int pressed_index_ = -1;
    float pill_scale_ = 1.0f;
    float pill_target_ = 1.0f;
    float hov_inset_ = 4.0f;
    float hov_inset_target_ = 4.0f;
    Callback<void(std::size_t)> on_changed_;
};

/// Declarative spec for a Windows Community Toolkit-style segmented selector control.
struct Segmented {
    using control_type = SegmentedControl;
    LIBWINUI_NO_UNIQUE_ADDRESS detail::DesignatedOnly designated_only_{};

    std::vector<std::string> items;
    TwoWayField<std::size_t> selected_index{std::size_t{0}};
    ui::Callback<void(std::size_t)> on_selection_changed{};

    Style style{};
    Binding<std::optional<Thickness>> margin{};
    Binding<std::optional<float>> width{}, height{}, min_width{}, min_height{};
    Binding<std::optional<float>> max_width{}, max_height{};
    Binding<std::optional<Alignment>> horizontal_alignment{}, vertical_alignment{};
    Binding<bool> visible{true};
    Binding<bool> enabled{true};
    Binding<std::string> tool_tip{};
    Accessibility accessibility{};
    ControlOut<Segmented> control{};

    [[nodiscard]] std::unique_ptr<Element> build() && {
        const auto write = ui::shared_writer(selected_index);
        auto changed = ui::write_back(write, std::move(on_selection_changed));
        auto node = std::make_unique<SegmentedControl>(std::move(items), 0, std::move(changed));
        node->set_horizontal_alignment(Alignment::Leading);
        apply(selected_index, *node, [raw = node.get()](std::size_t idx) { raw->set_selected_index(idx); });
        apply(enabled, *node, [raw = node.get()](bool en) { raw->set_enabled(en); });
        apply_common(*this, *node);
        ui::publish_control(control, node.get());
        return node;
    }
};

} // namespace ui
