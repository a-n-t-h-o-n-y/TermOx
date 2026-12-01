#include <ox/widget.hpp>

#include <memory>

#include <ox/application.hpp>
#include <ox/focus.hpp>

namespace ox {
auto Widget::effect_handler() const -> std::function<void(EventResponse)>
{
    return application_ ? application_->loop().effect_handler() : std::function<void(EventResponse)>{};
}

Widget::Widget(FocusPolicy fp, SizePolicy width, SizePolicy height)
    : focus_policy_{fp}, width_policy_{width}, height_policy_{height}
{}

Widget::Widget(Widget&& other)
    : disabled_style{other.disabled_style},
      focus_policy_{other.focus_policy_},
      width_policy_{other.width_policy_},
      height_policy_{other.height_policy_},
      visible_{other.visible_},
      enabled_{other.enabled_},
      overlay_{other.overlay_},
      modal_{other.modal_},
      overlay_order_{other.overlay_order_},
      shortcuts_{std::move(other.shortcuts_)},
      tree_index_{other.tree_index_},
      bounds_{other.bounds_},
      focused_{std::exchange(other.focused_, false)},
      input_enabled_{other.input_enabled_},
      lifetime_{std::move(other.lifetime_)},
      application_{std::exchange(other.application_, nullptr)},
      timers_{std::move(other.timers_)},
      animations_{std::move(other.animations_)}
{
    if (!lifetime_) { lifetime_ = std::make_shared<Widget*>(this); }
    *lifetime_ = this;
    request_layout();
}

auto Widget::operator=(Widget&& other) -> Widget&
{
    if (this == &other) { return *this; }
    request_layout();
    other.request_layout();
    for (auto const& entry : animations_) {
        if (auto a = entry.lock()) {
            a->owner = nullptr;
            a->tween.reset(a->tween.target());
        }
    }
    if (lifetime_) { *lifetime_ = nullptr; }
    for (auto const& entry : timers_) {
        if (auto timer = entry.lock()) {
            timer->deadline.reset();
            timer->owner = nullptr;
        }
    }
    focus_policy_ = other.focus_policy_;
    width_policy_ = other.width_policy_;
    height_policy_ = other.height_policy_;
    visible_ = other.visible_;
    enabled_ = other.enabled_;
    overlay_ = other.overlay_;
    modal_ = other.modal_;
    overlay_order_ = other.overlay_order_;
    shortcuts_ = std::move(other.shortcuts_);
    disabled_style = other.disabled_style;
    focused_ = std::exchange(other.focused_, false);
    input_enabled_ = other.input_enabled_;
    tree_index_ = other.tree_index_;
    bounds_ = other.bounds_;

    application_ = std::exchange(other.application_, nullptr);
    animations_ = std::move(other.animations_);
    timers_ = std::move(other.timers_);
    lifetime_ = std::move(other.lifetime_);
    if (!lifetime_) { lifetime_ = std::make_shared<Widget*>(this); }
    *lifetime_ = this;

    return *this;
}

void Widget::routing_changed()
{
    if (application_) application_->invalidate_tree();
}

void Widget::set_visible(bool value)
{
    if (visible_ == value) return;
    visible_ = value;
    request_layout();
}
void Widget::set_enabled(bool value)
{
    if (enabled_ == value) return;
    enabled_ = value;
    routing_changed();
}
void Widget::set_modal(bool value)
{
    if (modal_ == value) return;
    modal_ = value;
    routing_changed();
}
void Widget::set_overlay(bool value)
{
    if (overlay_ == value) return;
    overlay_ = value;
    request_layout();
}
void Widget::set_focus_policy(FocusPolicy value)
{
    if (focus_policy_ == value) return;
    focus_policy_ = value;
    routing_changed();
}
void Widget::set_width_policy(SizePolicy value)
{
    if (width_policy_ == value) return;
    width_policy_ = value;
    request_layout();
}
void Widget::set_height_policy(SizePolicy value)
{
    if (height_policy_ == value) return;
    height_policy_ = value;
    request_layout();
}
void Widget::set_shortcuts(ShortcutHandler handler)
{
    shortcuts_ = std::move(handler);
    routing_changed();
}

void arrange(Widget& widget, Rect bounds)
{
    validate(bounds.size);
    auto const previous = std::exchange(widget.bounds_, bounds);
    if (previous != bounds) widget.routing_changed();
    widget.request_repaint();
    widget.on_arrange(previous);
}

void Widget::request_repaint()
{
    if (application_) { application_->repaint_widget(*this); }
}

void Widget::request_layout()
{
    if (application_) { application_->request_layout(); }
}

auto Widget::clipboard() -> Clipboard&
{
    if (!application_) {
        throw std::logic_error{"Clipboard requires an attached widget"};
    }
    return application_->clipboard;
}
auto Widget::theme() const -> Theme const&
{
    static auto const plain = Theme::plain();
    return application_ ? application_->theme() : plain;
}
auto Widget::glyph_width_policy() const -> esc::WidthPolicy
{
    return application_ ? application_->loop().screen.width_policy()
                        : esc::WidthPolicy{};
}

auto Widget::screen_size() const -> Area
{ return application_ ? application_->loop().screen.size() : size(); }
auto Widget::global_bounds() const -> Rect
{ return application_ ? application_->bounds(*this) : bounds(); }
auto Widget::request_focus() -> bool { return request_focus(*this); }
auto Widget::request_focus(Widget& target) -> bool
{
    if (!application_ || !application_->can_focus(target)) { return false; }
    application_->set_focus(target);
    return true;
}

void Widget::bring_to_front()
{
    if (application_) { application_->raise_overlay(*this); }
}

auto Widget::capture_pointer(MouseButton button) -> bool
{ return application_ && application_->capture_pointer(*this, button); }
void Widget::release_pointer()
{
    if (application_) { application_->release_pointer(*this); }
}
auto Widget::is_pointer_captured() const -> bool
{ return application_ && application_->pointer_capture() == track(*this); }

Widget::~Widget()
{
    routing_changed();
    for (auto const& entry : timers_) {
        if (auto timer = entry.lock()) {
            timer->deadline.reset();
            timer->owner = nullptr;
        }
    }
    for (auto const& entry : animations_) {
        if (auto a = entry.lock()) {
            a->owner = nullptr;
            a->tween.reset(a->tween.target());
        }
    }
    if (lifetime_) { *lifetime_ = nullptr; }
}

}  // namespace ox
