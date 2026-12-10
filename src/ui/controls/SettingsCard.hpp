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
// Custom Native SettingsCardControl (Community Toolkit Specification)
// ---------------------------------------------------------------------------
class SettingsCardControl final : public Element {
  public:
    SettingsCardControl() = default;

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

    /// Replaces the right-hand content element, detaching any previous child.
    void set_content(std::unique_ptr<Element> child) {
        if (content_) set_parent_of(*content_, nullptr);
        if (child) set_parent_of(*child, this);
        content_ = std::move(child);
        mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    }

    void set_on_click(Action on_click) { on_click_ = std::move(on_click); }

    [[nodiscard]] bool focusable() const override { return is_enabled() && static_cast<bool>(on_click_); }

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
    static constexpr float kWrapThreshold = 476.0f;
    static constexpr float kWrapNoIconThreshold = 286.0f;
    static constexpr float kVerticalHeaderContentSpacing = 12.0f;
    static constexpr float kCardPad = 16.0f;
    static constexpr float kMinCardHeight = 68.0f;

    Size measure_override(Size available, const MeasureContext& context) const override {
        const float width = std::isfinite(available.width) ? available.width : 400.0f;
        const bool wrapped = content_ && (width < kWrapThreshold);
        const bool show_icon = !icon_.empty() && !(wrapped && width < kWrapNoIconThreshold);
        const float icon_slot = show_icon ? (icon_size_ + 16.0f) : 0.0f;

        if (content_) {
            const float avail_w =
                wrapped ? (std::max)(0.0f, width - kCardPad * 2.0f - icon_slot) : (std::max)(0.0f, width - 240.0f);
            content_size_ = content_->measure(Size{avail_w, Unbounded}, context);
        } else {
            content_size_ = {};
        }

        const float text_w = wrapped ? (std::max)(0.0f, width - kCardPad * 2.0f - icon_slot)
                                     : (std::max)(0.0f, width - kCardPad * 2.0f - icon_slot -
                                                            (content_ ? (content_size_.width + 16.0f) : 0.0f));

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

        float total_h = kMinCardHeight;
        if (wrapped) {
            const float header_row_h = (std::max)(show_icon ? icon_size_ : 0.0f, text_block_h);
            const float spacing = (header_row_h > 0.0f) ? kVerticalHeaderContentSpacing : 0.0f;
            total_h = (std::max)(kMinCardHeight, kCardPad * 2.0f + header_row_h + spacing + content_size_.height);
        } else {
            total_h = (std::max)(kMinCardHeight, text_block_h + 28.0f);
            if (content_) {
                total_h = (std::max)(total_h, content_size_.height + 24.0f);
            }
        }

        return Size{width, total_h};
    }

    void arrange_override(const Rect& final_rect, const ArrangeContext&) override {
        card_rect_ = final_rect;
        const float width = final_rect.width;
        const bool wrapped = content_ && (width < kWrapThreshold);
        const bool show_icon = !icon_.empty() && !(wrapped && width < kWrapNoIconThreshold);

        float cur_x = final_rect.left() + kCardPad;
        if (show_icon) {
            const float icon_y =
                wrapped ? (final_rect.top() + kCardPad) : (final_rect.top() + (final_rect.height - icon_size_) * 0.5f);
            icon_rect_ = Rect{cur_x, icon_y, icon_size_, icon_size_};
            cur_x += icon_size_ + 16.0f;
        } else {
            icon_rect_ = {};
        }

        if (wrapped) {
            const float text_w = (std::max)(0.0f, final_rect.right() - kCardPad - cur_x);
            float cur_y = final_rect.top() + kCardPad;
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
            const float content_y = (cur_y > final_rect.top() + kCardPad) ? (cur_y + kVerticalHeaderContentSpacing)
                                                                          : (final_rect.top() + kCardPad);
            const float cw = (std::min)(content_size_.width, text_w);
            content_rect_ = Rect{cur_x, content_y, cw, content_size_.height};
            content_->arrange(content_rect_);
        } else {
            if (content_) {
                const Size desired = content_size_;
                const float cx = final_rect.right() - kCardPad - desired.width;
                const float cy = final_rect.top() + (final_rect.height - desired.height) * 0.5f;
                content_rect_ = Rect{cx, cy, desired.width, desired.height};
                content_->arrange(content_rect_);
            } else {
                content_rect_ = {};
            }

            const float text_right = content_ ? content_rect_.left() - 16.0f : final_rect.right() - kCardPad;
            const float text_w = (std::max)(0.0f, text_right - cur_x);
            const float text_block_h = header_text_h_ + (desc_text_h_ > 0.0f ? (2.0f + desc_text_h_) : 0.0f);
            float cur_y = final_rect.top() + (final_rect.height - text_block_h) * 0.5f;

            if (description_.empty()) {
                header_text_rect_ = Rect{cur_x, cur_y, text_w, header_text_h_};
                desc_text_rect_ = {};
            } else {
                header_text_rect_ = Rect{cur_x, cur_y, text_w, header_text_h_};
                desc_text_rect_ = Rect{cur_x, header_text_rect_.bottom() + 2.0f, text_w, desc_text_h_};
            }
        }
    }

    void render_override(Renderer& renderer, const RenderContext& context) const override {
        if (visibility() != Visibility::Visible) return;
        const Theme& theme = context.theme;
        const float radius = 4.0f;

        // WinUI 3 Card Background & Stroke (CardStrokeColorDefault)
        // No hover effect on plain SettingsCard; only clickable cards interact
        Color bg;
        Color stroke_color;
        if (theme.dark) {
            bg = (on_click_ && hovered_) ? Color::from_rgba(255, 255, 255, 18) : Color::from_rgba(255, 255, 255, 14);
            stroke_color = Color::from_rgba(0, 0, 0, 88);
        } else {
            bg = (on_click_ && hovered_) ? Color::from_rgba(255, 255, 255, 220) : Color::from_rgba(255, 255, 255, 180);
            stroke_color = Color::from_rgba(0, 0, 0, 28);
        }

        // Fill card face
        renderer.fill_rounded_rect(card_rect_, radius, bg);
        stroke_rounded_rect_inside(renderer, card_rect_, radius, stroke_color, 1.0f);

        // Draw Icon (hidden in RightWrappedNoIcon state)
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

        // Render content (e.g. ToggleSwitch)
        if (content_) {
            content_->render(renderer, context);
        }
    }

    void for_each_child(ChildVisitor visit) const override {
        if (content_) visit(*content_);
    }

    void hit_test_children(Point p, std::vector<Element*>& out) const override {
        if (content_ && content_rect_.contains(p)) {
            out.push_back(content_.get());
        }
    }

    bool pointer_override(const PointerEvent& e) override {
        if (!is_enabled()) return false;

        if (content_ && content_rect_.contains(e.position)) {
            return false;
        }

        const bool inside = card_rect_.contains(e.position);
        switch (e.action) {
        case PointerAction::Move:
            if (hovered_ != inside) {
                hovered_ = inside;
                mark_dirty(DirtyFlags::Visual);
            }
            break;
        case PointerAction::Down:
            if (e.button == PointerButton::Left && inside) {
                pointer_down_ = true;
                mark_dirty(DirtyFlags::Visual);
                return true;
            }
            break;
        case PointerAction::Up:
            if (e.button == PointerButton::Left && pointer_down_) {
                pointer_down_ = false;
                mark_dirty(DirtyFlags::Visual);
                if (inside && on_click_) {
                    on_click_();
                }
                return true;
            }
            break;
        case PointerAction::Leave:
            if (hovered_ || pointer_down_) {
                hovered_ = false;
                pointer_down_ = false;
                mark_dirty(DirtyFlags::Visual);
            }
            break;
        default:
            break;
        }
        return inside;
    }

    bool key_override(const KeyEvent& e) override {
        if (e.action == KeyAction::Down && on_click_ && (e.key == Key::Enter || e.key == Key::Space)) {
            on_click_();
            return true;
        }
        return false;
    }

  private:
    std::string header_;
    std::string description_;
    IconSource icon_{};
    float icon_size_{20.0f};
    std::unique_ptr<Element> content_{};
    Action on_click_{};

    mutable Size content_size_{};
    mutable float header_text_h_ = 20.0f;
    mutable float desc_text_h_ = 0.0f;

    bool hovered_ = false;
    bool pointer_down_ = false;

    Rect card_rect_{};
    Rect icon_rect_{};
    Rect header_text_rect_{};
    Rect desc_text_rect_{};
    Rect content_rect_{};
};

/// Declarative spec for a single-row Fluent settings card.
struct SettingsCard {
    LIBWINUI_NO_UNIQUE_ADDRESS detail::DesignatedOnly designated_only_{};

    std::string header;
    std::string description = "";
    IconSource icon{};
    Spec content{};
    Action on_click{};
    Binding<bool> visible{true};

    std::unique_ptr<Element> build() && {
        auto node = std::make_unique<SettingsCardControl>();
        node->set_header(std::move(header));
        node->set_description(std::move(description));
        node->set_icon(std::move(icon));
        node->set_on_click(std::move(on_click));
        node->set_margin(Edges{.bottom = 4.0f});

        if (content) {
            node->set_content(content.take());
        }

        apply(visible, *node, [raw = node.get()](bool vis) {
            raw->set_visibility(vis ? Visibility::Visible : Visibility::Collapsed);
            raw->invalidate_layout();
        });

        return node;
    }
};

} // namespace ui
