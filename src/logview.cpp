#include <ox/logview.hpp>

#include <algorithm>
#include <limits>
#include <ox/clipboard.hpp>
#include <ox/label.hpp>
#include <ox/put.hpp>
#include <ox/scroll.hpp>
#include <ox/selection.hpp>
#include <stdexcept>

namespace ox {
namespace {
auto row_count(TextLayout const& layout) -> std::size_t
{
    return layout.lines().size() - 1;
}  // The trailing empty row belongs to the next record.

auto checked_add(std::size_t a, std::size_t b) -> std::size_t
{
    if (b > std::numeric_limits<std::size_t>::max() - a)
        throw std::length_error{"Log extent overflow"};
    return a + b;
}

auto relative(std::size_t position, std::size_t base) -> std::size_t
{ return position > base ? position - base : 0; }
}  // namespace

LogView::LogView() : LogView{Options{}} {}
LogView::LogView(Options x)
    : Widget{x.focus_policy, x.width_policy, x.height_policy},
      presentation{std::move(x.presentation)},
      max_lines_{x.max_lines},
      follow_tail_{x.follow_tail},
      wrap_{x.wrap}
{
    if (!max_lines_) throw std::invalid_argument{"Log capacity must be positive"};
    (void)layout_text({}, 0, wrap_);
}

auto LogView::size_bytes() const -> std::size_t
{
    if (records_.empty()) return 0;
    auto const& last = records_.back();
    return last.byte - records_.front().byte + last.layout.text().size();
}

auto LogView::content_size() const -> Area
{
    int width = widths_.empty() ? 0 : widths_.rbegin()->first;
    if (presentation.align == Align::Right)
        width = std::max(width, viewport_size().width);
    auto rows = records_.empty() ? 0
                                 : records_.back().row - records_.front().row +
                                       row_count(records_.back().layout);
    return {width < std::numeric_limits<int>::max() ? width + 1 : width, (int)rows + 1};
}

void LogView::add_record(std::deque<Record>& records,
                         std::map<int, std::size_t>& widths,
                         std::string_view terminated,
                         int width,
                         TextWrap wrap,
                         esc::WidthPolicy policy)
{
    std::size_t byte = 0, row = 0;
    if (!records.empty()) {
        auto const& last = records.back();
        byte = checked_add(last.byte, last.layout.text().size());
        row = checked_add(last.row, row_count(last.layout));
    }
    auto& record = records.emplace_back();
    try {
        record.layout.update(terminated, width, wrap, policy);
        record.byte = byte;
        record.row = row;
        checked_add(byte, terminated.size());
        auto end = checked_add(row, row_count(record.layout));
        if (end - records.front().row >= (std::size_t)std::numeric_limits<int>::max())
            throw std::length_error{"Too many log rows"};
        record.width = text_content_size(record.layout).width;
        ++widths[record.width];
    }
    catch (...) {
        records.pop_back();
        throw;
    }
}

void LogView::trim(std::size_t count)
{
    std::size_t bytes = 0, rows = 0;
    while (count--) {
        auto const& record = records_.front();
        bytes += record.layout.text().size();
        rows += row_count(record.layout);
        auto it = widths_.find(record.width);
        if (--it->second == 0) widths_.erase(it);
        records_.pop_front();
    }
    caret_ = relative(caret_, bytes);
    anchor_ = relative(anchor_, bytes);
    scroll_.y = (int)relative((std::size_t)scroll_.y, rows);
}

void LogView::append(std::string_view input)
{
    auto before = content_size();
    auto previous = records_.size();
    auto count = (std::size_t)std::count(input.begin(), input.end(), '\n');
    if (input.empty() || input.back() != '\n') ++count;
    auto skip = relative(count, max_lines_);
    try {
        do {
            auto end = input.find('\n');
            auto line = input.substr(0, end);
            validate_row_text(line);
            if (skip) { --skip; }
            else if (end == input.npos) {
                auto terminated = std::string{line};
                terminated += '\n';
                add_record(records_, widths_, terminated, layout_width_, wrap_,
                           policy_.get());
            }
            else {
                add_record(records_, widths_, input.substr(0, end + 1), layout_width_,
                           wrap_, policy_.get());
            }
            if (end == input.npos) break;
            input.remove_prefix(end + 1);
        } while (!input.empty());
    }
    catch (...) {
        while (records_.size() > previous) {
            auto it = widths_.find(records_.back().width);
            if (--it->second == 0) widths_.erase(it);
            records_.pop_back();
        }
        throw;
    }
    trim(relative(records_.size(), max_lines_));
    changed(before, count);
}

void LogView::set_max_lines(std::size_t n)
{
    if (!n) throw std::invalid_argument{"Log capacity must be positive"};
    max_lines_ = n;
    if (records_.size() <= n) return;
    auto before = content_size();
    trim(records_.size() - n);
    changed(before);
}

void LogView::clear()
{
    if (records_.empty()) return;
    auto before = content_size();
    trim(records_.size());
    changed(before);
}

auto LogView::gutter_width() const -> int
{
    if (!presentation.line_numbers) return 0;
    int width = 2;
    for (auto n = records_.size() + 1; n >= 10; n /= 10)
        ++width;
    return width;
}

auto LogView::viewport_size() const -> Area
{ return {std::max(0, size().width - gutter_width()), size().height}; }

void LogView::settle_scroll()
{
    auto content = content_size();
    scroll_.x = clamp_scroll(scroll_.x, content.width, viewport_size().width);
    scroll_.y = clamp_scroll(follow_tail_ ? content.height : scroll_.y, content.height,
                             size().height);
}

void LogView::notify_scroll()
{
    auto state = std::tuple{scroll_, content_size(), viewport_size()};
    if (state == notified_) return;
    notified_ = state;
    std::apply([this](auto... values) { on_scroll(values...); }, state);
}

void LogView::changed(Area previous, std::optional<std::size_t> appended)
{
    reflow(viewport_size().width, wrap_, glyph_width_policy());
    if (previous != content_size() || presentation.line_numbers) request_layout();
    request_repaint();
    settle_scroll();
    auto lifetime = track(*this);
    notify_scroll();
    if (auto* self = lifetime.try_get()) self->on_change();
    if (auto* self = lifetime.try_get(); self && appended) self->on_append(*appended);
}

auto LogView::set_follow_tail(bool follow) -> bool
{
    if (std::exchange(follow_tail_, follow) == follow) return false;
    auto lifetime = track(*this);
    settle_scroll();
    request_repaint();
    notify_scroll();
    if (auto* self = lifetime.try_get(); self && self->follow_tail_ == follow)
        self->on_follow(follow);
    return true;
}

auto LogView::set_scroll_offset(Point at) -> bool
{
    auto content = content_size();
    at = {clamp_scroll(at.x, content.width, viewport_size().width),
          clamp_scroll(at.y, content.height, size().height)};
    if (at == scroll_) return false;
    scroll_ = at;
    bool pause = follow_tail_ && at.y < std::max(0, content.height - size().height);
    if (pause) follow_tail_ = false;
    request_repaint();
    auto lifetime = track(*this);
    notify_scroll();
    if (auto* self = lifetime.try_get(); self && pause && !self->follow_tail_)
        self->on_follow(false);
    return true;
}

void LogView::reflow(int width, TextWrap wrap, esc::WidthPolicy policy)
{
    if (wrap == wrap_ && (width == layout_width_ || wrap == TextWrap::None) &&
        detail::same_width_policy(policy, policy_.get()))
        return;
    // Stage the new index. A rejected width override leaves the old geometry usable.
    (void)layout_text({}, width, wrap, policy);
    std::deque<Record> records;
    std::map<int, std::size_t> widths;
    for (auto const& r : records_)
        add_record(records, widths, r.layout.text(), width, wrap, policy);
    policy_.set(policy);
    records_.swap(records);
    widths_.swap(widths);
    layout_width_ = width;
    wrap_ = wrap;
}

void LogView::set_wrap(TextWrap wrap)
{
    if (wrap == wrap_) return;
    reflow(viewport_size().width, wrap, glyph_width_policy());
    request_layout();
    settle_scroll();
    notify_scroll();
}

void LogView::on_arrange(Rect)
{
    reflow(viewport_size().width, wrap_, glyph_width_policy());
    settle_scroll();
    notify_scroll();
}

auto LogView::measure(Area available, esc::WidthPolicy policy) const -> Area
{
    validate(available);
    int gutter = gutter_width();
    available.width = std::max(0, available.width - gutter);
    auto with_gutter = [gutter](int width) {
        if (width > std::numeric_limits<int>::max() - gutter)
            throw std::length_error{"Log width overflow"};
        return width + gutter;
    };
    if (records_.empty() && !presentation.placeholder.empty()) {
        auto natural = measure_text(presentation.placeholder, available, wrap_, policy);
        return {with_gutter(natural.width), natural.height};
    }
    if ((wrap_ == TextWrap::None || available.width == layout_width_) &&
        detail::same_width_policy(policy, policy_.get()))
        return {with_gutter(widths_.empty() ? 0 : widths_.rbegin()->first),
                content_size().height};
    auto rows = std::size_t{1};
    int width = 0;
    for (auto const& r : records_) {
        auto lines = layout_text(r.layout.text(), available.width, wrap_, policy);
        rows = checked_add(rows, lines.size() - 1);
        for (auto line : lines)
            width = std::max(width, line.columns);
    }
    if (rows > (std::size_t)std::numeric_limits<int>::max())
        throw std::length_error{"Too many log rows"};
    return {with_gutter(width), (int)rows};
}

auto LogView::record_at_byte(std::size_t byte) const -> Record const*
{
    if (byte > size_bytes()) throw std::out_of_range{"Log byte offset"};
    if (byte == size_bytes()) return nullptr;
    auto it = std::ranges::upper_bound(records_, records_.front().byte + byte, {},
                                       &Record::byte);
    return &*std::prev(it);
}

auto LogView::position(std::size_t byte) const -> Point
{
    auto* r = record_at_byte(byte);
    if (!r)
        return {align_offset(presentation.align, viewport_size().width, 0),
                content_size().height - 1};
    auto p = r->layout.position(byte - (r->byte - records_.front().byte));
    p.x += align_offset(presentation.align,
                        std::max(viewport_size().width, r->layout.lines()[p.y].columns),
                        r->layout.lines()[p.y].columns);
    p.y += (int)(r->row - records_.front().row);
    return p;
}

auto LogView::offset(Point p) const -> std::size_t
{
    auto y = std::clamp(p.y, 0, content_size().height - 1);
    if (y == content_size().height - 1) return size_bytes();
    auto row = records_.front().row + (std::size_t)y;
    auto const& r =
        *std::prev(std::ranges::upper_bound(records_, row, {}, &Record::row));
    y = (int)(row - r.row);
    int columns = r.layout.lines()[y].columns;
    int origin = align_offset(presentation.align,
                              std::max(viewport_size().width, columns), columns);
    return r.byte - records_.front().byte +
           r.layout.offset({std::max(p.x, 0) - origin, y});
}

auto LogView::hit(Point local) const -> std::size_t
{
    auto sum = [](int a, int b) {
        return (int)std::clamp<std::int64_t>((std::int64_t)a + b, 0,
                                             std::numeric_limits<int>::max());
    };
    return offset(
        {sum(std::max(0, local.x) - std::min(size().width, gutter_width()), scroll_.x),
         sum(local.y, scroll_.y)});
}

auto LogView::slice(std::size_t first, std::size_t last) const -> std::string
{
    std::string result;
    if (first == last) return result;
    result.reserve(last - first);
    auto begin = records_.front().byte + first, end = records_.front().byte + last;
    auto it = std::prev(std::ranges::upper_bound(records_, begin, {}, &Record::byte));
    for (; it != records_.end() && it->byte < end; ++it) {
        auto start = std::max(begin, it->byte);
        result += it->layout.text().substr(start - it->byte, end - start);
    }
    return result;
}

auto LogView::text() const -> std::string { return slice(0, size_bytes()); }

auto LogView::set_caret(std::size_t at, bool extend) -> bool
{
    auto p = position(at);  // validates UTF-8 grapheme boundary
    if (at == caret_ && (extend || anchor_ == at)) return false;
    caret_ = at;
    if (!extend) anchor_ = at;
    preferred_column_.reset();
    request_repaint();
    auto content = content_size();
    int x = scroll_to_show(scroll_.x, p.x, 1, content.width, viewport_size().width);
    if (auto* record = record_at_byte(at)) {
        auto local = at - (record->byte - records_.front().byte);
        x = text_scroll(record->layout, local, viewport_size(), presentation.align,
                        {scroll_.x, 0}).x;
    }
    set_scroll_offset({x, scroll_to_show(scroll_.y, p.y, 1, content.height, size().height)});
    return true;
}

auto LogView::select_all() -> bool
{
    if (anchor_ == 0 && caret_ == size_bytes()) return false;
    anchor_ = 0;
    request_repaint();
    set_caret(size_bytes(), true);
    return true;
}

auto LogView::copy() -> bool
{
    auto [first, last] = selection();
    if (first == last) return false;
    auto write = clipboard().write;
    if (!write) throw std::invalid_argument{"Clipboard writer is empty"};
    write(slice(first, last));
    return true;
}

auto LogView::paint(Canvas c) -> Cursor
{
    auto gutter = std::min(c.size().width, gutter_width());
    auto view = c.subcanvas({gutter, 0}, {c.size().width - gutter, c.size().height});
    reflow(view.size().width, wrap_, c.width_policy());
    settle_scroll();
    auto normal =
        appearance(presentation.style | (is_focused() ? presentation.focused_style
                                                      : presentation.blurred_style),
                   Surface::Raised);
    auto selected =
        theme_selection(normal, presentation.selection_style, theme(), is_focused());
    if (!is_focused()) selected = selected | presentation.inactive_selection_style;
    fill(c, U' ' | normal);
    auto muted =
        appearance(presentation.style, Surface::Muted) | presentation.gutter_style;
    auto margin = c.subcanvas({}, {gutter, c.size().height});
    if (gutter) fill(margin, muted);
    auto caret_row = position(caret_).y;
    auto active = normal;
    if (theme().styled)
        active.background = mix_color(normal.background, theme().palette.selection, .4);
    active = active | presentation.current_line_style;
    if (is_focused() && presentation.highlight_line)
        fill(view.subcanvas({0, caret_row - scroll_.y}, {view.size().width, 1}),
             active);
    if (records_.empty() && !presentation.placeholder.empty()) {
        TextLayout placeholder;
        placeholder.update(presentation.placeholder, view.size().width, wrap_,
                           c.width_policy());
        auto ink = normal | presentation.placeholder_style;
        paint_text(view, placeholder, presentation.align, {}, ink, ink);
    }
    auto number = [&](int y, std::string_view label) {
        if (gutter)
            put_label(margin.subcanvas({0, y}, {gutter - 1, 1}), label, Align::Right,
                      muted);
    };
    if (gutter)
        number(content_size().height - 1 - scroll_.y,
               std::to_string(records_.size() + 1));
    auto clip = c.visible();
    if (!records_.empty() && clip.size.height) {
        auto const& front = records_.front();
        auto first = checked_add(front.row, (std::size_t)scroll_.y + clip.at.y);
        auto end = checked_add(first, (std::size_t)clip.size.height);
        auto it =
            std::prev(std::ranges::upper_bound(records_, first, {}, &Record::row));
        auto [a, b] = selection();
        for (; it != records_.end() && it->row < end; ++it) {
            auto byte = it->byte - front.byte;
            auto from = relative(first, it->row);
            auto to = std::min(row_count(it->layout), end - it->row);
            for (auto i = from; i < to; ++i) {
                auto cols = it->layout.lines()[i].columns;
                auto x = align_offset(presentation.align,
                                      std::max(view.size().width, cols), cols) -
                         scroll_.x;
                auto y = (int)(it->row - front.row + i) - scroll_.y;
                if (gutter) {
                    if (i == 0)
                        number(y, std::to_string(it - records_.begin() + 1));
                    else
                        number(y, theme().ascii ? ">" : "↪");
                }
                auto ink = is_focused() && presentation.highlight_line &&
                                   y == caret_row - scroll_.y
                               ? active
                               : normal;
                put_text_line(view, {x, y}, it->layout, i, ink, selected,
                              {relative(a, byte), relative(b, byte)});
            }
        }
    }
    auto p = position(caret_);
    Point local{p.x - scroll_.x, p.y - scroll_.y};
    return view.contains(local) ? Cursor{translate(local, {gutter, 0})} : Cursor{};
}

auto LogView::handle(MouseWheel const& e) -> EventResponse
{
    auto c = content_size();
    auto changed =
        set_scroll_offset({scroll_by(scroll_.x, e.dx, c.width, viewport_size().width),
                           scroll_by(scroll_.y, e.dy, c.height, size().height)});
    return {.handled = changed};
}
auto LogView::handle(MousePress const& e) -> EventResponse
{
    if (!is_enabled() || e.button != MouseButton::Left) return {};
    auto at = hit(e.at);
    auto now = std::chrono::steady_clock::now();
    clicks_ = !e.modifiers.shift && e.at == last_click_ &&
                      now - click_time_ < std::chrono::milliseconds{400}
                  ? clicks_ % 3 + 1
                  : 1;
    last_click_ = e.at;
    click_time_ = now;
    auto lifetime = track(*this);
    auto* r = record_at_byte(at);
    auto gutter_click = e.at.x >= 0 && e.at.x < gutter_width();
    if ((gutter_click || clicks_ > 1) && r) {
        auto byte = r->byte - records_.front().byte;
        TextEdit line{r->layout.text()};
        if (!gutter_click && clicks_ == 2)
            line.select_word(at - byte);
        else
            line.select_line(at - byte);
        anchor_ = byte + line.anchor();
        request_repaint();
        set_caret(byte + line.caret(), true);
    }
    else
        set_caret(at, e.modifiers.shift);
    if (auto* self = lifetime.try_get()) self->capture_pointer();
    return {.handled = true};
}
auto LogView::handle(MouseMove const& e) -> EventResponse
{
    if (!is_pointer_captured() || (e.held_button && e.held_button != MouseButton::Left))
        return {};
    set_caret(hit(e.at), true);
    return {.handled = true};
}
auto LogView::handle(MouseRelease const& e) -> EventResponse
{
    if ((e.button && e.button != MouseButton::Left) || !is_pointer_captured())
        return {};
    release_pointer();
    return {.handled = true};
}

auto LogView::handle(KeyEvent const& e) -> EventResponse
{
    if (!is_enabled() || e.action == KeyAction::Release) return {};
    auto shift = e.modifiers.shift;
    auto ctrl = e.modifiers.ctrl;
    auto matches = [&](auto key, Modifiers m = {}) {
        return e.matches(key, m, e.action);
    };
    if (matches(U'c', {.ctrl = true})) {
        copy();
        return {.handled = true};
    }
    if (matches(U'a', {.ctrl = true})) {
        select_all();
        return {.handled = true};
    }
    auto mods = Modifiers{.shift = shift, .ctrl = ctrl};
    auto p = position(caret_);
    auto target = caret_;
    auto column = std::optional<int>{};
    if (matches(KeyCode::Home, mods) || matches(KeyCode::End, mods)) {
        bool home = matches(KeyCode::Home, mods);
        target = ctrl ? (home ? 0 : size_bytes())
                      : offset({home ? 0 : std::numeric_limits<int>::max(), p.y});
    }
    else if (matches(KeyCode::ArrowLeft, mods) || matches(KeyCode::ArrowRight, mods)) {
        bool left = matches(KeyCode::ArrowLeft, mods);
        if (!shift && anchor_ != caret_)
            target = left ? selection().first : selection().second;
        else if ((left && caret_) || (!left && caret_ < size_bytes())) {
            auto* r = record_at_byte(left ? caret_ - 1 : caret_);
            auto base = r->byte - records_.front().byte;
            if (ctrl) {
                TextEdit line{r->layout.text()};
                line.set_caret(caret_ - base);
                if (left)
                    line.move_left(false, true);
                else
                    line.move_right(false, true);
                target = base + line.caret();
            }
            else {
                auto boundaries = r->layout.boundaries();
                auto it = std::ranges::lower_bound(boundaries, caret_ - base);
                target = base + *(left ? std::prev(it) : std::next(it));
            }
        }
    }
    else if (auto dy = row_navigation(e, std::max(1, size().height)); dy && !ctrl) {
        column = preferred_column_.value_or(p.x);
        auto y = (int)std::clamp<std::int64_t>((std::int64_t)p.y + *dy, 0,
                                               content_size().height - 1);
        target = offset({*column, y});
    }
    else
        return {};
    auto lifetime = track(*this);
    set_caret(target, shift);
    if (auto* self = lifetime.try_get()) self->preferred_column_ = column;
    return {.handled = true};
}
}  // namespace ox
