#include <zzz/test.hpp>

#include <functional>
#include <list>
#include <ox/ox.hpp>

using namespace ox;

namespace {
struct Probe : Widget {
   public:
    using Widget::handle;
    std::vector<Area> old_sizes;
    explicit Probe(SizePolicy policy = SizePolicy::flex(),
                   SizePolicy height = SizePolicy::flex())
        : Widget{FocusPolicy::None, policy, height}
    {}
    void on_arrange(Rect previous) override { old_sizes.push_back(previous.size); }
};
}  // namespace

TEST(row_adapts_tuple_children_and_notifies_with_previous_sizes)
{
    auto row = Row{Probe{SizePolicy::fixed(2)}, Probe{}, Probe{SizePolicy::fixed(1)}};
    arrange(row, {row.at(), {10, 3}});
    ASSERT((get_child<0>(row).size() == Area{2, 3}));
    ASSERT((get_child<1>(row).at() == Point{2, 0}));
    ASSERT((get_child<1>(row).size() == Area{7, 3}));
    ASSERT((get_child<2>(row).at() == Point{9, 0}));
    ASSERT((get_child<1>(row).old_sizes == std::vector<Area>{{0, 0}}));
    arrange(row, {row.at(), {3, 1}});
    ASSERT((get_child<1>(row).size() == Area{0, 1}));
    ASSERT((get_child<1>(row).old_sizes.back() == Area{7, 3}));
}

TEST(column_adapts_dynamic_children_and_filters_inactive_policies)
{
    auto column = Column<std::vector<Probe>>{};
    column.emplace_child(SizePolicy::flex(), SizePolicy::fixed(2));
    column.emplace_child(SizePolicy{-1, -2, -3}).set_visible(false);
    column.emplace_child();
    arrange(column, {column.at(), {5, 8}});
    ASSERT((column.child_at(0).size() == Area{5, 2}));
    ASSERT((column.child_at(2).at() == Point{0, 2}));
    ASSERT((column.child_at(2).size() == Area{5, 6}));
    ASSERT(column.child_at(1).old_sizes.empty());
    column.child_at(0).set_visible(false);
    arrange(column, column.bounds());
    ASSERT((column.child_at(2).at() == Point{0, 0}));
    ASSERT((column.child_at(2).size() == Area{5, 8}));
}

TEST(nested_layouts_refresh_even_when_parent_size_is_unchanged)
{
    auto head =
        Column{Row{Probe{}, Probe{}}, Probe{SizePolicy::flex(), SizePolicy::fixed(1)}};
    arrange(head, {head.at(), {9, 5}});
    auto& row = get_child<0>(head);
    ASSERT((get_child<0>(row).size() == Area{5, 4}));
    get_child<0>(row).set_width_policy(SizePolicy::fixed(2));
    arrange(head, head.bounds());
    ASSERT((get_child<0>(row).size() == Area{2, 4}));
    ASSERT((get_child<1>(row).at() == Point{2, 0}));
    ASSERT((get_child<1>(row).size() == Area{7, 4}));
}

TEST(layout_validation_precedes_changes_to_child_geometry)
{
    auto row = Row{Probe{}, Probe{SizePolicy::fixed(-1)}};
    ASSERT_THROWS((arrange(row, {row.at(), {8, 3}})), std::invalid_argument);
    ASSERT((get_child<0>(row).size() == Area{0, 0}));
    ASSERT(get_child<0>(row).old_sizes.empty());
    get_child<1>(row).set_width_policy(SizePolicy::flex());
    ASSERT_THROWS((arrange(row, {row.at(), {-1, 3}})), std::invalid_argument);
    ASSERT(get_child<0>(row).old_sizes.empty());
}

TEST(suspended_uses_explicit_area_and_clamps_then_centers)
{
    auto suspended = Suspended{Probe{}, Area{4, 2}};
    arrange(suspended, {suspended.at(), {9, 7}});
    ASSERT((suspended.child.at() == Point{2, 2}));
    ASSERT((suspended.child.size() == Area{4, 2}));
    arrange(suspended, {suspended.at(), {2, 1}});
    ASSERT((suspended.child.at() == Point{0, 0}));
    ASSERT((suspended.child.size() == Area{2, 1}));
    ASSERT((suspended.child.old_sizes.back() == Area{4, 2}));
    suspended.requested_size = {1, 0};
    arrange(suspended, suspended.bounds());
    ASSERT((suspended.child.size() == Area{1, 0}));
    ASSERT_THROWS((Suspended{Probe{}, Area{-1, 1}}), std::invalid_argument);
}

namespace {
struct LayoutHook : Widget {
    using Widget::handle;
    std::function<void()> action;
    int arrangements = 0;
    void on_arrange(Rect) override
    {
        ++arrangements;
        auto callback = action;  // A callback can relocate/destroy this hook.
        if (callback) { callback(); }
    }
};
}  // namespace

TEST(layout_refresh_handles_arrays_lists_empty_tuples_and_const_child_access)
{
    auto row = Row{std::array{Probe{SizePolicy::fixed(1)}, Probe{}}};
    arrange(row, {{}, {6, 2}});
    ASSERT((get_child<1>(std::as_const(row)).size() == Area{5, 2}));
    get_child<0>(row).set_width_policy(SizePolicy::fixed(3));
    row.refresh();
    ASSERT((get_child<1>(row).at() == Point{3, 0}));
    auto column = Column<std::list<Probe>>{};
    column.emplace_child();
    column.emplace_child();
    arrange(column, {{}, {2, 5}});
    ASSERT((std::as_const(column).child_at(0).size() == Area{2, 3}));
    auto empty = Row{std::tuple<>{}};
    arrange(empty, {{}, {2, 3}});
    int count = 0;
    for (auto const& child : std::as_const(empty).get_children()) {
        (void)child;
        ++count;
    }
    ASSERT(count == 0);
    auto border = Column{Probe{}, Probe{}} | Border{};
    arrange(border, {{}, {8, 6}});
    ASSERT((get_child<0>(std::as_const(border)).size() == Area{6, 2}));
}

TEST(layout_reentrant_refresh_replans_after_child_growth_and_policy_changes)
{
    auto row = Row<std::vector<LayoutHook>>{};
    row.emplace_child();
    row.emplace_child();
    bool changed = false;
    row.child_at(0).action = [&] {
        if (std::exchange(changed, true)) { return; }
        row.emplace_child();  // Relocates both existing children.
        row.child_at(0).set_width_policy(SizePolicy::fixed(2));
        row.refresh();
    };
    arrange(row, {{}, {10, 2}});
    ASSERT(row.child_storage().size() == 3);
    ASSERT((row.child_at(0).size() == Area{2, 2}));
    ASSERT((row.child_at(1).bounds() == Rect{{2, 0}, {4, 2}}));
    ASSERT((row.child_at(2).bounds() == Rect{{6, 0}, {4, 2}}));
    ASSERT(row.child_at(1).arrangements == 1 && row.child_at(2).arrangements == 1);
    row.child_at(0).action = [&] { row.refresh(); };  // Redundant requests must settle.
    row.refresh();
    ASSERT(row.child_at(1).arrangements == 2);
}

TEST(layout_callbacks_can_remove_children_without_dereferencing_stale_targets)
{
    auto row = Row<std::vector<LayoutHook>>{};
    row.edit_children([&](auto& children) { children.resize(3); });
    bool changed = false;
    row.child_at(0).action = [&] {
        if (std::exchange(changed, true)) { return; }
        row.edit_children([&](auto& children) { children.erase(children.begin() + 1); });
        row.refresh();
    };
    arrange(row, {{}, {10, 1}});
    ASSERT(row.child_storage().size() == 2);
    ASSERT((row.child_at(1).bounds() == Rect{{5, 0}, {5, 1}}));
    ASSERT(row.child_at(1).arrangements == 1);
}

TEST(layout_callbacks_can_move_or_destroy_the_parent)
{
    auto row = Row{LayoutHook{}, LayoutHook{}};
    auto destination = Row{LayoutHook{}, LayoutHook{}};
    get_child<0>(row).action = [&] { destination = std::move(row); };
    arrange(row, {{}, {8, 2}});
    ASSERT((get_child<1>(destination).bounds() == Rect{{4, 0}, {4, 2}}));
    get_child<0>(destination).action = {};
    destination.refresh();
    ASSERT(get_child<1>(destination).arrangements == 2);
    auto owner = std::make_unique<Row<std::vector<LayoutHook>>>();
    owner->emplace_child();
    owner->child_at(0).action = [&] { owner.reset(); };
    arrange(*owner, {{}, {4, 2}});
    ASSERT(!owner);
    auto sliced_row = Row{LayoutHook{}, LayoutHook{}};
    auto sliced = std::optional<Widget>{};
    get_child<0>(sliced_row).action = [&] {
        sliced.emplace(std::move(static_cast<Widget&>(sliced_row)));
    };
    arrange(sliced_row, {{}, {8, 2}});
    ASSERT(sliced && get_child<1>(sliced_row).arrangements == 0);
}

TEST(layout_throwing_callbacks_reset_arrangement_state_for_recovery)
{
    auto throwing = Row{LayoutHook{}, LayoutHook{}};
    get_child<0>(throwing).action = [] { throw std::runtime_error{"layout hook"}; };
    ASSERT_THROWS(arrange(throwing, {{}, {8, 2}}), std::runtime_error);
    get_child<0>(throwing).action = {};
    throwing.refresh();
    ASSERT((get_child<1>(throwing).bounds() == Rect{{4, 0}, {4, 2}}));
}

TEST(dynamic_child_edits_automatically_schedule_layout_and_paint)
{
    auto row = Row<std::vector<Label>>{};
    row.emplace_child("a");
    arrange(row, {{}, {4, 1}});
    auto app = Application{row};
    app.dispatch(esc::Resize{row.size()});
    app.paint();
    row.emplace_child("b");
    ASSERT(app.loop().needs_repaint());
    ASSERT(app.paint());
    ASSERT((app.loop().screen[Point{0, 0}].text == U"a"));
    ASSERT((app.loop().screen[Point{2, 0}].text == U"b"));
    row.child_at(0).set_visible(false);
    app.paint();
    ASSERT((app.loop().screen[Point{1, 0}].text == U"b"));
}

TEST(replacing_an_attached_child_arranges_and_attaches_the_new_identity)
{
    auto row = Row{Label{"old"}, Label{"end"}};
    Application app{row};
    app.dispatch(esc::Resize{{8, 1}});
    app.paint();
    auto& field = get_child<0>(row);
    auto previous = track(field);
    field = Label{"new"};
    field.set_width_policy(SizePolicy::fixed(3));
    ASSERT(app.paint());
    ASSERT(!previous.valid() && app.is_interactive(field));
    ASSERT((field.size() == Area{3, 1}));
    ASSERT((app.loop().screen[Point{0, 0}].text == U"n"));
}

TEST(layout_refresh_settles_after_a_child_is_moved_out_without_replacing_its_slot)
{
    auto row = Row{Probe{}, Probe{}};
    arrange(row, {{}, {8, 2}});
    auto extracted = std::move(get_child<0>(row));
    row.refresh();
    ASSERT((extracted.bounds() == Rect{{0, 0}, {4, 2}}));
    ASSERT(get_child<1>(row).old_sizes.size() == 2);
}
