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
// SettingsExpander Item
// ---------------------------------------------------------------------------
struct SettingsExpanderItem {
    std::string header;
    std::string description{};
    Spec content{};
    Action on_click = nullptr;
    Binding<bool> visible{true};
};

// ---------------------------------------------------------------------------
// SettingsSubcardRowControl (Custom subcard row for clickable items)
// ---------------------------------------------------------------------------
class SettingsSubcardRowControl final : public Element {
  public:
    SettingsSubcardRowControl(std::string header, std::unique_ptr<Element> content, Action on_click, bool top_border)
        : header_(std::move(header)), content_(std::move(content)), on_click_(std::move(on_click)),
          top_border_(top_border) {
        if (content_) set_parent_of(*content_, this);
        if (on_click_) set_cursor(CursorShape::Hand);
    }

    void for_each_child(ChildVisitor visit) const override {
        if (content_) visit(*content_);
    }

    void hit_test_children(Point p, std::vector<Element*>& out) const override {
        if (!on_click_ && content_ && content_->bounds().contains(p)) {
            out.push_back(content_.get());
        }
    }

    void set_is_last(bool v) { is_last_ = v; }

    [[nodiscard]] bool focusable() const override { return is_enabled() && static_cast<bool>(on_click_); }

    Size measure_override(Size available, const MeasureContext& context) const override {
        if (content_) {
            content_size_ = content_->measure(Size{available.width, 50.0f}, context);
        }
        return Size{available.width, 50.0f};
    }

    void arrange_override(const Rect& final_rect, const ArrangeContext& context) override {
        if (content_) {
            float cw = content_size_.width > 0.0f ? content_size_.width : 16.0f;
            float ch = content_size_.height > 0.0f ? content_size_.height : 16.0f;
            float cy = final_rect.y + (final_rect.height - ch) * 0.5f;
            float cx = final_rect.right() - 52.0f - cw;
            content_->arrange(Rect{cx, cy, cw, ch});
        }
    }

    bool pointer_override(const PointerEvent& e) override {
        if (!on_click_) return false;

        const bool in_bounds = bounds().contains(e.position);
        switch (e.action) {
        case PointerAction::Move:
            if (hovered_ != in_bounds) {
                hovered_ = in_bounds;
                mark_dirty(DirtyFlags::Visual);
            }
            break;
        case PointerAction::Leave:
            if (hovered_ || pointer_down_) {
                hovered_ = false;
                pointer_down_ = false;
                mark_dirty(DirtyFlags::Visual);
            }
            break;
        case PointerAction::Down:
            if (e.button == PointerButton::Left && in_bounds) {
                pointer_down_ = true;
                mark_dirty(DirtyFlags::Visual);
                return true;
            }
            break;
        case PointerAction::Up:
            if (pointer_down_) {
                pointer_down_ = false;
                mark_dirty(DirtyFlags::Visual);
                if (in_bounds && on_click_) {
                    on_click_();
                    return true;
                }
            }
            break;
        }
        return false;
    }

    bool key_override(const KeyEvent& e) override {
        if (e.action == KeyAction::Down && on_click_ && (e.key == Key::Enter || e.key == Key::Space)) {
            on_click_();
            return true;
        }
        return false;
    }

    void render_override(Renderer& renderer, const RenderContext& context) const override {
        if (visibility() != Visibility::Visible) return;
        const Theme& theme = context.theme;
        const Rect b = bounds();

        // 1. Hover background (subtle overlay matching expander hover; bottom-rounded on last item)
        if (on_click_ && hovered_) {
            Color hover_color = theme.dark ? Color::from_rgba(255, 255, 255, 9) : Color::from_rgba(255, 255, 255, 80);
            if (is_last_) {
                renderer.fill_rounded_rect(b, 4.0f, hover_color);
            } else {
                renderer.fill_rounded_rect(b, 0.0f, hover_color);
            }
        }

        // 2. Top hairline divider (matches SettingsExpanderControl & Border item dividers)
        if (top_border_) {
            Color divider_color = theme.dark ? Color::from_rgba(0, 0, 0, 64) : Color::from_rgba(0, 0, 0, 15);
            renderer.fill_rounded_rect(Rect{b.left(), b.top(), b.width, 1.0f}, 0.0f, divider_color);
        }

        // 3. Header text
        TextStyle header_style = theme.text_style;
        header_style.horizontal = TextAlign::Leading;
        header_style.vertical = TextAlign::Center;
        float right_limit = b.right() - 52.0f;
        if (content_) {
            right_limit = content_->bounds().left() - 8.0f;
        }
        Rect text_rect{b.left() + 52.0f, b.top(), (std::max)(0.0f, right_limit - (b.left() + 52.0f)), b.height};
        renderer.draw_text(header_, text_rect, theme.colors().text, header_style);

        // 4. Content (icon / badge / controls)
        if (content_) {
            content_->render(renderer, context);
        }
    }

  private:
    std::string header_;
    std::unique_ptr<Element> content_{nullptr};
    mutable Size content_size_{};
    Action on_click_{nullptr};
    bool top_border_{false};
    bool is_last_{false};
    bool hovered_{false};
    bool pointer_down_{false};
};

// ---------------------------------------------------------------------------
// Custom Native SettingsExpanderControl (Community Toolkit Specification)
// ---------------------------------------------------------------------------
class SettingsExpanderControl final : public Element {
  public:
    SettingsExpanderControl() = default;

    void set_header(std::string text) {
        header_ = std::move(text);
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    }

    void set_description(std::string desc) {
        description_ = std::move(desc);
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    }

    void set_icon(IconSource icon) {
        icon_ = std::move(icon);
        mark_dirty(DirtyFlags::Visual);
    }

    [[nodiscard]] const IconSource& icon() const { return icon_; }

    void set_icon_size(float size) {
        if (size > 0.0f) {
            icon_size_ = size;
            mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
        }
    }

    void set_expanded_immediate(bool exp) {
        is_expanded_ = exp;
        anim_progress_ = exp ? 1.0f : 0.0f;
        anim_velocity_ = 0.0f;
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    }

    void set_expanded(bool exp) {
        if (is_expanded_ == exp) return;
        is_expanded_ = exp;
        request_tick();
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
        if (on_expanded_changed_) {
            on_expanded_changed_(exp);
        }
    }

    [[nodiscard]] bool is_expanded() const { return is_expanded_; }

    void on_expanded_changed(Callback<void(bool)> handler) { on_expanded_changed_ = std::move(handler); }

    /// Replaces the right-hand header content element, detaching any previous child.
    void set_header_content(std::unique_ptr<Element> child) {
        if (header_content_) set_parent_of(*header_content_, nullptr);
        if (child) set_parent_of(*child, this);
        header_content_ = std::move(child);
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    }

    /// Replaces the expandable drawer content element, detaching any previous child.
    void set_content(std::unique_ptr<Element> content) {
        if (content_) set_parent_of(*content_, nullptr);
        if (content) set_parent_of(*content, this);
        content_ = std::move(content);
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    }

    [[nodiscard]] bool focusable() const override { return is_enabled(); }

    void invalidate_layout() {
        invalidate_measure();
        mark_dirty(DirtyFlags::Measure | DirtyFlags::Layout | DirtyFlags::Visual);
        if (auto* sc = dynamic_cast<StackControl*>(parent())) {
            const float s = sc->spacing();
            sc->set_spacing(s + 0.01f);
            sc->set_spacing(s);
        }
    }

  protected:
    void tick_override(Duration delta) override {
        const float target = is_expanded_ ? 1.0f : 0.0f;
        float dt = static_cast<float>(delta.count() / 1000.0);
        if (dt <= 0.0f) return;
        if (dt > 0.05f) dt = 0.05f; // Cap to 50ms for numerical stability

        // Spring physics parameters: subtle, smooth, organic Fluent motion
        // omega_n = 20.0 rad/s (~230ms settling), damping ratio zeta = 0.92 (soft cushion arrival, no harsh bounce)
        constexpr float stiffness = 400.0f;
        constexpr float damping = 36.8f;

        const float prev_progress = anim_progress_;
        // Sub-step integration (4ms) for rock-solid stability across 60Hz/120Hz/144Hz monitors
        constexpr float sub_step = 0.004f;
        while (dt > 0.0f) {
            const float step = (std::min)(dt, sub_step);
            const float force = -stiffness * (anim_progress_ - target);
            const float damp = -damping * anim_velocity_;
            const float accel = force + damp;
            anim_velocity_ += accel * step;
            anim_progress_ += anim_velocity_ * step;
            dt -= step;
        }

        // Settling threshold
        bool keep_ticking = false;
        if (std::abs(anim_progress_ - target) < 0.001f && std::abs(anim_velocity_) < 0.005f) {
            anim_progress_ = target;
            anim_velocity_ = 0.0f;
        } else {
            keep_ticking = true;
            request_tick();
        }

        if (keep_ticking || std::abs(anim_progress_ - prev_progress) > 1e-5f) {
            mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
        }
    }

    static constexpr float kWrapThreshold = 476.0f;
    static constexpr float kWrapNoIconThreshold = 286.0f;
    static constexpr float kVerticalHeaderContentSpacing = 12.0f;
    static constexpr float kPad = 16.0f;
    static constexpr float kChevronSize = 28.0f;
    static constexpr float kChevronGap = 8.0f;
    static constexpr float kMinHeaderHeight = 68.0f;

    Size measure_override(Size available, const MeasureContext& context) const override {
        const float width = std::isfinite(available.width) ? available.width : 400.0f;
        const bool wrapped = header_content_ && (width < kWrapThreshold);
        const bool show_icon = !icon_.empty() && !(wrapped && width < kWrapNoIconThreshold);
        const float icon_slot = show_icon ? (icon_size_ + 16.0f) : 0.0f;
        const float chevron_slot = kChevronSize + kChevronGap;

        if (header_content_) {
            const float hc_avail = wrapped ? (std::max)(0.0f, width - kPad * 2.0f - icon_slot - chevron_slot)
                                           : (std::max)(0.0f, width - 240.0f);
            header_content_size_ = header_content_->measure(Size{hc_avail, Unbounded}, context);
        } else {
            header_content_size_ = {};
        }

        const float text_w =
            wrapped ? (std::max)(0.0f, width - kPad * 2.0f - icon_slot - chevron_slot)
                    : (std::max)(0.0f, width - kPad * 2.0f - icon_slot - chevron_slot -
                                           (header_content_ ? (header_content_size_.width + 16.0f) : 0.0f));

        TextStyle header_style = context.theme.text_style;
        header_style.wrapping = TextWrapping::Wrap;
        header_text_h_ =
            header_.empty() ? 0.0f
                            : (std::max)(20.0f, context.measurer.measure_wrapped(header_, header_style, text_w).height);

        TextStyle desc_style = context.theme.text_style;
        desc_style.font_size = 12.0f;
        desc_style.wrapping = TextWrapping::Wrap;
        desc_text_h_ =
            description_.empty()
                ? 0.0f
                : (std::max)(18.0f, context.measurer.measure_wrapped(description_, desc_style, text_w).height);

        const float text_block_h = header_text_h_ + (desc_text_h_ > 0.0f ? (2.0f + desc_text_h_) : 0.0f);

        if (wrapped) {
            const float header_row_h = (std::max)(show_icon ? icon_size_ : 0.0f, text_block_h);
            const float spacing = (header_row_h > 0.0f) ? kVerticalHeaderContentSpacing : 0.0f;
            header_h_ =
                (std::max)(kMinHeaderHeight, kPad * 2.0f + header_row_h + spacing + header_content_size_.height);
        } else {
            header_h_ = (std::max)(kMinHeaderHeight, text_block_h + 28.0f);
            if (header_content_) {
                header_h_ = (std::max)(header_h_, header_content_size_.height + 24.0f);
            }
        }

        float content_h = 0.0f;
        if (content_) {
            content_size_ = content_->measure(Size{width, Unbounded}, context);
            const float t = (std::clamp)(anim_progress_, 0.0f, 1.01f);
            content_h = content_size_.height * t;
        }

        return Size{width, header_h_ + content_h};
    }

    void arrange_override(const Rect& final_rect, const ArrangeContext&) override {
        const float width = final_rect.width;
        const float header_h = header_h_;
        const bool wrapped = header_content_ && (width < kWrapThreshold);
        const bool show_icon = !icon_.empty() && !(wrapped && width < kWrapNoIconThreshold);

        header_rect_ = Rect{final_rect.left(), final_rect.top(), width, header_h};

        // Chevron Button area on far right: 28x28, vertically centered in single-row mode or top-aligned when wrapped
        const float chevron_y =
            wrapped ? (final_rect.top() + kPad) : (final_rect.top() + (header_h - kChevronSize) * 0.5f);
        chevron_rect_ = Rect{final_rect.right() - kPad - kChevronSize, chevron_y, kChevronSize, kChevronSize};

        // Left Icon & Text layout
        float cur_x = final_rect.left() + kPad;
        if (show_icon) {
            const float icon_y =
                wrapped ? (final_rect.top() + kPad) : (final_rect.top() + (header_h - icon_size_) * 0.5f);
            icon_rect_ = Rect{cur_x, icon_y, icon_size_, icon_size_};
            cur_x += icon_size_ + 16.0f;
        } else {
            icon_rect_ = {};
        }

        if (wrapped) {
            const float text_w = (std::max)(0.0f, chevron_rect_.left() - kChevronGap - cur_x);
            float cur_y = final_rect.top() + kPad;
            if (!header_.empty()) {
                header_text_rect_ = Rect{cur_x, cur_y, text_w, header_text_h_};
                cur_y += header_text_h_;
            } else {
                header_text_rect_ = {};
            }
            if (!description_.empty()) {
                if (!header_.empty()) cur_y += 2.0f;
                desc_text_rect_ = Rect{cur_x, cur_y, text_w, desc_text_h_};
                cur_y += desc_text_h_;
            } else {
                desc_text_rect_ = {};
            }
            const float hc_y =
                (cur_y > final_rect.top() + kPad) ? (cur_y + kVerticalHeaderContentSpacing) : (final_rect.top() + kPad);
            const float hc_w = (std::min)(header_content_size_.width, text_w);
            header_content_rect_ = Rect{cur_x, hc_y, hc_w, header_content_size_.height};
            header_content_->arrange(header_content_rect_);
        } else {
            if (header_content_) {
                const Size desired = header_content_size_;
                const float hc_x = chevron_rect_.left() - kChevronGap - desired.width;
                const float hc_y = final_rect.top() + (header_h - desired.height) * 0.5f;
                header_content_rect_ = Rect{hc_x, hc_y, desired.width, desired.height};
                header_content_->arrange(header_content_rect_);
            } else {
                header_content_rect_ = {};
            }

            const float text_right =
                header_content_ ? header_content_rect_.left() - 16.0f : chevron_rect_.left() - 16.0f;
            const float text_w = (std::max)(0.0f, text_right - cur_x);
            const float text_block_h = header_text_h_ + (desc_text_h_ > 0.0f ? (2.0f + desc_text_h_) : 0.0f);
            float cur_y = final_rect.top() + (header_h - text_block_h) * 0.5f;

            if (description_.empty()) {
                header_text_rect_ = Rect{cur_x, cur_y, text_w, header_text_h_};
                desc_text_rect_ = {};
            } else {
                header_text_rect_ = Rect{cur_x, cur_y, text_w, header_text_h_};
                desc_text_rect_ = Rect{cur_x, header_text_rect_.bottom() + 2.0f, text_w, desc_text_h_};
            }
        }

        const float current_content_h = (std::max)(0.0f, final_rect.height - header_h);
        if (content_ && current_content_h > 0.0f) {
            content_rect_ = Rect{final_rect.left(), final_rect.top() + header_h, final_rect.width, current_content_h};
            // Arrange child with full natural height so items remain stably laid out while clipping reveals them
            content_->arrange(
                Rect{final_rect.left(), final_rect.top() + header_h, final_rect.width, content_size_.height});
        } else {
            content_rect_ = {};
        }
    }

    void render_override(Renderer& renderer, const RenderContext& context) const override {
        if (visibility() != Visibility::Visible) return;
        const Theme& theme = context.theme;
        const float radius = 4.0f;
        const float current_content_h = content_rect_.height;
        const bool open = anim_progress_ > 0.001f && current_content_h > 0.0f;

        // Base container background and border
        Color base_bg;
        Color stroke_color;
        Color divider_stroke;
        if (theme.dark) {
            base_bg = Color::from_rgba(255, 255, 255, 14);
            stroke_color = Color::from_rgba(0, 0, 0, 88);
            divider_stroke = Color::from_rgba(0, 0, 0, 64);
        } else {
            base_bg = Color::from_rgba(255, 255, 255, 180);
            stroke_color = Color::from_rgba(0, 0, 0, 28);
            divider_stroke = Color::from_rgba(0, 0, 0, 15);
        }

        const Rect total_card_rect{header_rect_.left(), header_rect_.top(), header_rect_.width,
                                   header_rect_.height + current_content_h};

        if (!open) {
            // Collapsed state: Behaves like a SettingsCard
            Color bg;
            if (theme.dark) {
                // Slightly increased hover color (alpha 23 -> #343434, base is alpha 14 -> #2C2C2C)
                bg = hovered_ ? Color::from_rgba(255, 255, 255, 23) : base_bg;
            } else {
                bg = hovered_ ? Color::from_rgba(255, 255, 255, 220) : base_bg;
            }

            // Fill card face
            renderer.fill_rounded_rect(total_card_rect, radius, bg);

            // Draw outer border in original color, just like expanded state
            stroke_rounded_rect_inside(renderer, total_card_rect, radius, stroke_color, 1.0f);
        } else {
            // Expanded state:
            // 1. Fill the drawer / content area below the header with base_bg (rounded bottom corners)
            fill_partial_rounded_rect(renderer, content_rect_, radius, base_bg, false, true);

            // 2. Fill the header with header_color ONLY (NO double blending over base_bg!)
            // Subtle +2 RGB units: alpha 14 -> alpha 16 in dark mode (#2C2C2C -> #2E2E2E)
            Color header_color;
            if (theme.dark) {
                if (hovered_) {
                    header_color = Color::from_rgba(255, 255, 255, 23);
                } else {
                    const float clamped_p = (std::clamp)(anim_progress_, 0.0f, 1.0f);
                    const uint8_t alpha =
                        static_cast<uint8_t>(14.0f + 2.0f * clamped_p); // very subtle 14 -> 16 (#2C2C2C -> #2E2E2E)
                    header_color = Color::from_rgba(255, 255, 255, alpha);
                }
            } else {
                if (hovered_) {
                    header_color = Color::from_rgba(255, 255, 255, 220);
                } else {
                    const float clamped_p = (std::clamp)(anim_progress_, 0.0f, 1.0f);
                    const uint8_t alpha = static_cast<uint8_t>(180.0f + 6.0f * clamped_p);
                    header_color = Color::from_rgba(255, 255, 255, alpha);
                }
            }

            fill_partial_rounded_rect(renderer, header_rect_, radius, header_color, true, false);

            // Outer border around the whole expanded container
            stroke_rounded_rect_inside(renderer, total_card_rect, radius, stroke_color, 1.0f);

            // Crisp 1px hairline divider between header and drawer items when open
            const float line_y = header_rect_.bottom() - 0.5f;
            renderer.stroke_line(Point{header_rect_.left(), line_y}, Point{header_rect_.right(), line_y},
                                 divider_stroke, 1.0f);
        }

        // Draw Icon if present (hidden in RightWrappedNoIcon state)
        if (!icon_.empty() && !icon_rect_.empty()) {
            icon_.draw_in_slot(renderer, icon_rect_, theme.colors().text, icon_size_, theme.icon_font_family);
        }

        // Draw Header text
        if (!header_.empty()) {
            TextStyle header_style = theme.text_style;
            header_style.horizontal = TextAlign::Leading;
            header_style.vertical = TextAlign::Center;
            header_style.wrapping = TextWrapping::Wrap;
            renderer.draw_text(header_, header_text_rect_, theme.colors().text, header_style);
        }

        // Draw Description text
        if (!description_.empty()) {
            TextStyle desc_style = theme.text_style;
            desc_style.font_size = 12.0f;
            desc_style.horizontal = TextAlign::Leading;
            desc_style.vertical = TextAlign::Center;
            desc_style.wrapping = TextWrapping::Wrap;
            renderer.draw_text(description_, desc_text_rect_, theme.colors().text_secondary, desc_style);
        }

        // Draw Chevron Expander Button
        if (chevron_hovered_) {
            Color chevron_bg = theme.dark ? Color::from_rgba(255, 255, 255, 20) : Color::from_rgba(0, 0, 0, 18);
            renderer.fill_rounded_rect(chevron_rect_, 4.0f, chevron_bg);
        }

        // Requirement 6: Arrow icon has smooth rotation animation when expanding & collapsing
        const Color chevron_color = chevron_hovered_ ? theme.colors().text : theme.colors().text_secondary;
        const Point chevron_center{chevron_rect_.left() + chevron_rect_.width * 0.5f,
                                   chevron_rect_.top() + chevron_rect_.height * 0.5f};
        const float angle = (std::clamp)(anim_progress_, 0.0f, 1.0f) * 180.0f;

        if (std::abs(angle) > 0.1f) {
            const Matrix rot = Matrix::translation(-chevron_center.x, -chevron_center.y) * Matrix::rotation(angle) *
                               Matrix::translation(chevron_center.x, chevron_center.y);
            renderer.push_transform(rot);
            ui::draw_icon(renderer, IconGlyph{U'\uE70D', "Segoe Fluent Icons", 14.0f}, chevron_rect_, chevron_color,
                          14.0f, theme.icon_font_family);
            renderer.pop_transform();
        } else {
            ui::draw_icon(renderer, IconGlyph{U'\uE70D', "Segoe Fluent Icons", 14.0f}, chevron_rect_, chevron_color,
                          14.0f, theme.icon_font_family);
        }

        // Render child components
        if (header_content_) {
            header_content_->render(renderer, context);
        }

        if (open && content_) {
            renderer.push_clip(content_rect_);
            content_->render(renderer, context);
            renderer.pop_clip();
        }
    }

    void for_each_child(ChildVisitor visit) const override {
        if (header_content_) visit(*header_content_);
        if (content_) visit(*content_);
    }

    void hit_test_children(Point p, std::vector<Element*>& out) const override {
        if (header_content_ && header_content_rect_.contains(p)) {
            out.push_back(header_content_.get());
        }
        if (anim_progress_ > 0.9f && content_ && content_rect_.contains(p)) {
            out.push_back(content_.get());
        }
    }

    bool pointer_override(const PointerEvent& e) override {
        if (!is_enabled()) return false;

        // Give priority to the interactive header content (e.g. ToggleSwitch)
        if (header_content_ && header_content_rect_.contains(e.position)) {
            if (hovered_ || chevron_hovered_) {
                hovered_ = false;
                chevron_hovered_ = false;
                mark_dirty(DirtyFlags::Visual);
            }
            return false;
        }

        const bool in_header = header_rect_.contains(e.position);
        const bool in_chevron = chevron_rect_.contains(e.position);

        switch (e.action) {
        case PointerAction::Move: {
            bool changed = false;
            if (hovered_ != in_header) {
                hovered_ = in_header;
                changed = true;
            }
            if (chevron_hovered_ != in_chevron) {
                chevron_hovered_ = in_chevron;
                changed = true;
            }
            if (changed) {
                mark_dirty(DirtyFlags::Visual);
            }
            break;
        }
        case PointerAction::Down:
            if (e.button == PointerButton::Left && in_header) {
                pointer_down_ = true;
                mark_dirty(DirtyFlags::Visual);
                return true;
            }
            break;
        case PointerAction::Up:
            if (e.button == PointerButton::Left && pointer_down_) {
                pointer_down_ = false;
                if (in_header) {
                    set_expanded(!is_expanded_);
                }
                mark_dirty(DirtyFlags::Visual);
                return true;
            }
            break;
        case PointerAction::Leave:
            if (hovered_ || chevron_hovered_ || pointer_down_) {
                hovered_ = false;
                chevron_hovered_ = false;
                pointer_down_ = false;
                mark_dirty(DirtyFlags::Visual);
            }
            break;
        default:
            break;
        }
        return in_header;
    }

    bool key_override(const KeyEvent& e) override {
        if (e.action == KeyAction::Down && is_enabled() && (e.key == Key::Space || e.key == Key::Enter)) {
            set_expanded(!is_expanded_);
            return true;
        }
        return false;
    }

  private:
    std::string header_;
    std::string description_;
    IconSource icon_{};
    float icon_size_{20.0f};
    bool is_expanded_ = false;
    float anim_progress_ = 0.0f;
    float anim_velocity_ = 0.0f;

    std::unique_ptr<Element> header_content_{};
    std::unique_ptr<Element> content_{};

    mutable Size header_content_size_{};
    mutable Size content_size_{};
    mutable float header_h_ = kMinHeaderHeight;
    mutable float header_text_h_ = 20.0f;
    mutable float desc_text_h_ = 0.0f;

    Callback<void(bool)> on_expanded_changed_{};

    bool hovered_ = false;
    bool chevron_hovered_ = false;
    bool pointer_down_ = false;

    Rect header_rect_{};
    Rect icon_rect_{};
    Rect header_text_rect_{};
    Rect desc_text_rect_{};
    Rect header_content_rect_{};
    Rect chevron_rect_{};
    Rect content_rect_{};
};

// ---------------------------------------------------------------------------
// SettingsExpander Spec (Fluent Design Declarative API)
// ---------------------------------------------------------------------------
struct SettingsExpander {
    LIBWINUI_NO_UNIQUE_ADDRESS detail::DesignatedOnly designated_only_{};

    std::string header;
    std::string description = "";
    IconSource icon{};
    float icon_size = 0.0f;
    Property<bool>& is_expanded;
    Spec header_content{};
    Spec content{};
    std::vector<SettingsExpanderItem> items{};
    Binding<TransitionList> children_transitions{};
    Binding<bool> visible{true};

    std::unique_ptr<Element> build() && {
        auto node = std::make_unique<SettingsExpanderControl>();
        node->set_header(std::move(header));
        node->set_description(std::move(description));
        if (icon_size > 0.0f) {
            node->set_icon_size(icon_size);
        } else if (!icon.empty() && icon.glyph() == nullptr) {
            node->set_icon_size(36.0f);
        }
        node->set_icon(std::move(icon));
        node->set_expanded_immediate(is_expanded.get());
        node->set_margin(Edges{.bottom = 4.0f});

        if (header_content) {
            node->set_header_content(header_content.take());
        }

        if (content) {
            node->set_content(content.take());
        } else if (!items.empty()) {
            auto drawer_el = ui::build(VerticalStack{
                .spacing = 0.0f,
                .children_transitions = std::move(children_transitions),
            });
            auto* drawer_stack = dynamic_cast<StackControl*>(drawer_el.get());
            auto row_ptrs = std::make_shared<std::vector<BorderControl*>>();

            auto update_dividers = [row_ptrs, has_click_before = (items.size() > 0 && items[0].on_click != nullptr)]() {
                bool seen_visible = has_click_before;
                for (auto* r : *row_ptrs) {
                    if (!r) continue;
                    const bool vis = (r->visibility() == Visibility::Visible);
                    r->set_border_thickness((vis && seen_visible) ? Edges{.top = 1.0f} : Edges{});
                    if (vis) seen_visible = true;
                }
            };

            for (std::size_t i = 0; i < items.size(); ++i) {
                auto& item = items[i];
                if (item.on_click) {
                    auto row_el = std::make_unique<SettingsSubcardRowControl>(
                        item.header, item.content ? item.content.take() : nullptr, std::move(item.on_click), i > 0);
                    row_el->set_is_last(i + 1 == items.size());
                    if (drawer_stack) drawer_stack->add(std::move(row_el));
                } else {
                    SpecList row_elements;
                    if (!item.description.empty()) {
                        row_elements.push_back(VerticalStack{
                            .spacing = 2.0f,
                            .vertical_alignment = Alignment::Center,
                            .content =
                                {
                                    Text{
                                        .text = item.header,
                                        .role = TextRole::Body,
                                        .vertical_alignment = Alignment::Center,
                                    },
                                    Text{
                                        .text = item.description,
                                        .role = TextRole::Caption,
                                        .foreground = [](const Theme& t) { return t.colors().text_secondary; },
                                        .vertical_alignment = Alignment::Center,
                                    },
                                },
                        });
                    } else {
                        row_elements.push_back(Text{
                            .text = item.header,
                            .vertical_alignment = Alignment::Center,
                        });
                    }

                    if (!item.header.empty()) {
                        row_elements.push_back(Spacer{});
                    }
                    if (item.content) {
                        row_elements.push_back(std::move(item.content));
                    }

                    const bool has_desc = !item.description.empty();
                    auto row_content = HorizontalStack{
                        .child_alignment = Alignment::Center,
                        .min_height = has_desc ? 56.0f : 50.0f,
                        .vertical_alignment = Alignment::Center,
                        .content = std::move(row_elements),
                    };

                    auto border_el = ui::build(Border{
                        .border_brush =
                            [](const Theme& t) {
                                return t.dark ? Color::from_rgba(0, 0, 0, 64) : Color::from_rgba(0, 0, 0, 15);
                            },
                        .border_thickness = (i > 0) ? Edges{.top = 1.0f} : Edges{},
                        .padding = Edges{.left = 52.0f,
                                         .top = has_desc ? 6.0f : 0.0f,
                                         .right = 52.0f,
                                         .bottom = has_desc ? 6.0f : 0.0f},
                        .min_height = has_desc ? 56.0f : 50.0f,
                        .content = std::move(row_content),
                    });

                    if (auto* bptr = dynamic_cast<BorderControl*>(border_el.get())) {
                        row_ptrs->push_back(bptr);
                        apply(item.visible, *bptr, [bptr, update_dividers](bool vis) {
                            bptr->set_visibility(vis ? Visibility::Visible : Visibility::Collapsed);
                            update_dividers();
                        });
                    }
                    if (drawer_stack) drawer_stack->add(std::move(border_el));
                }
            }

            update_dividers();
            node->set_content(std::move(drawer_el));
        }

        // Two-way synchronization with Property<bool>
        node->on_expanded_changed([&prop = is_expanded](bool exp) { prop = exp; });

        node->add_subscription(is_expanded.observe([raw = node.get()](bool exp) { raw->set_expanded(exp); }));

        apply(visible, *node, [raw = node.get()](bool vis) {
            raw->set_visibility(vis ? Visibility::Visible : Visibility::Collapsed);
            raw->invalidate_layout();
        });

        return node;
    }
};

} // namespace ui
