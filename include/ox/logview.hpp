/** @file
 * Bounded read-only streaming text, selection, and tail following.
 */
#pragma once
#include <deque>
#include <map>
#include <ox/detail/width_policy.hpp>
#include <ox/text_view.hpp>
#include <ox/widget.hpp>

namespace ox {
/** Each record owns its text and Unicode layout. Evicting a record preserves
 * selection and scroll positions in the surviving text. */
class LogView : public Widget {
   public:
    using Widget::handle;
    /** Display options shared by construction and live styling. Call refresh() after
     * direct edits. */
    struct Presentation {
        /// Horizontal alignment of each visual row.
        Align align = Align::Left;
        /// Base style for the log surface and text.
        Style style = {};
        /// Patch applied to selected graphemes.
        StylePatch selection_style = {.background = {},
                                      .foreground = {},
                                      .enabled = Trait::Inverse,
                                      .disabled = {}};
        /// Additional patch while the log owns focus.
        StylePatch focused_style = {};
        /// Additional patch while the log is unfocused.
        StylePatch blurred_style = {};
        /// Additional patch for an unfocused selection.
        StylePatch inactive_selection_style = {};
        /// Text displayed when the log has no records.
        std::string placeholder;
        /// Patch applied to the placeholder.
        StylePatch placeholder_style = {.background = {},
                                        .foreground = colors::bright_black,
                                        .enabled = {},
                                        .disabled = {}};
        /// Show one-based logical line numbers in a fixed gutter.
        bool line_numbers = false;
        /// Patch applied to the line-number gutter.
        StylePatch gutter_style = {};
        /// Highlight the visual row containing the caret.
        bool highlight_line = false;
        /// Patch applied to the highlighted row.
        StylePatch current_line_style = {};
    };
    /// Initial retention, scrolling, presentation, and allocation settings.
    struct Options {
        /// Maximum retained logical lines. Must be positive.
        std::size_t max_lines = 10000;
        /// Keep the newest rows in view on append.
        bool follow_tail = true;
        /// Wrapping mode for each retained record.
        TextWrap wrap = TextWrap::Word;
        /// Initial visual configuration.
        Presentation presentation = {};
        /// Keyboard and pointer focus eligibility.
        FocusPolicy focus_policy = FocusPolicy::Strong;
        /// Horizontal allocation constraints.
        SizePolicy width_policy = SizePolicy::flex();
        /// Vertical allocation constraints.
        SizePolicy height_policy = SizePolicy::flex();
    };
    /// Create an empty tail-following log with default settings.
    LogView();
    /// Create an empty log with the supplied retention and display settings.
    explicit LogView(Options);

    /// Live visual configuration. Call refresh() after direct edits.
    Presentation presentation;
    /// Current visual wrapping mode.
    auto wrap() const -> TextWrap { return wrap_; }
    /// Reflow retained records under the new wrapping mode.
    void set_wrap(TextWrap);

    /** Read-only logical lines excluding their LF separators. Invalidated by mutation.
     */
    auto lines() const
    {
        return records_ | std::views::transform([](auto const& r) {
                   auto line = r.layout.text();
                   return line.substr(0, line.size() - 1);
               });
    }
    /** Materialize a UTF-8 snapshot including each retained line's trailing LF. */
    auto text() const -> std::string;
    /// Retained UTF-8 byte count, including terminating line feeds. Constant time.
    auto size_bytes() const -> std::size_t;
    /// Current retention limit in logical lines.
    auto max_lines() const -> std::size_t { return max_lines_; }
    /// Change the positive retention limit and immediately evict excess oldest lines.
    void set_max_lines(std::size_t);
    /// Whether appended rows automatically scroll into view.
    auto follows_tail() const -> bool { return follow_tail_; }
    /// Enable or pause tail following. Enabling scrolls to the end immediately.
    auto set_follow_tail(bool) -> bool;
    /// Append UTF-8 text as LF-separated records. An unterminated final line gains an
    /// LF.
    void append(std::string_view);
    /// Discard all records, selection and scroll position.
    void clear();

    /** Selection offsets count UTF-8 bytes from the oldest retained line. */
    auto selection() const -> std::pair<std::size_t, std::size_t>
    { return std::minmax(anchor_, caret_); }
    /// Byte offset of the active end of the selection.
    auto caret() const -> std::size_t { return caret_; }
    /// Move to a grapheme boundary, optionally extending the existing selection.
    auto set_caret(std::size_t offset, bool extend = false) -> bool;
    /// Select all retained text, including the final line feed.
    auto select_all() -> bool;
    /// Copy the selected UTF-8 text to the application clipboard.
    auto copy() -> bool;

    /// Scrollable extent in terminal cells, including the final caret row.
    auto content_size() const -> Area;
    /// Visible text area in cells after reserving the optional gutter.
    auto viewport_size() const -> Area;
    /// Current scroll origin in content coordinates.
    auto scroll_offset() const -> Point { return scroll_; }
    /// Clamp the requested offset. Scrolling away from the end pauses tail following.
    auto set_scroll_offset(Point) -> bool;
    /// Emits offset, content extent and viewport extent when they change.
    sl::Signal<void(Point, Area, Area)> on_scroll;
    /// Emits the new tail-following state after a transition.
    sl::Signal<void(bool)> on_follow;
    /// Emits the number of input records after a successful append, including
    /// evictions.
    sl::Signal<void(std::size_t)> on_append;
    /** Emitted after append, eviction or clear changes the retained content. */
    sl::Signal<void()> on_change;

    auto measure(Area, esc::WidthPolicy = {}) const -> Area override;
    auto paint(Canvas) -> Cursor override;
    auto handle(KeyEvent const&) -> EventResponse override;
    auto handle(MousePress const&) -> EventResponse override;
    auto handle(MouseMove const&) -> EventResponse override;
    auto handle(MouseRelease const&) -> EventResponse override;
    auto handle(MouseWheel const&) -> EventResponse override;
    auto handle(esc::PasteChunk const&) -> EventResponse override
    { return {.handled = true}; }

   protected:
    void on_arrange(Rect) override;

   private:
    struct Record {
        TextLayout layout;
        // Absolute starts avoid renumbering surviving records after eviction.
        std::size_t byte, row;
        int width;
    };
    std::deque<Record> records_;
    std::map<int, std::size_t> widths_;
    std::size_t max_lines_;
    bool follow_tail_;
    TextWrap wrap_;
    detail::OwnedWidthPolicy policy_;
    int layout_width_ = 0;
    Point scroll_{};
    std::size_t caret_ = 0, anchor_ = 0;
    std::optional<int> preferred_column_;
    std::optional<std::tuple<Point, Area, Area>> notified_;
    Point last_click_{};
    std::chrono::steady_clock::time_point click_time_{};
    int clicks_ = 0;
    static void add_record(std::deque<Record>& records,
                           std::map<int, std::size_t>& widths,
                           std::string_view terminated,
                           int width,
                           TextWrap wrap,
                           esc::WidthPolicy policy);
    void trim(std::size_t count);
    void reflow(int width, TextWrap wrap, esc::WidthPolicy policy);
    auto gutter_width() const -> int;
    void settle_scroll();
    void notify_scroll();
    void changed(Area previous, std::optional<std::size_t> appended = {});
    auto record_at_byte(std::size_t) const -> Record const*;
    auto position(std::size_t) const -> Point;
    auto offset(Point content) const -> std::size_t;
    auto hit(Point local) const -> std::size_t;
    auto slice(std::size_t first, std::size_t last) const -> std::string;
};
}  // namespace ox
