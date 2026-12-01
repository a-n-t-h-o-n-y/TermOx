#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include <ox/ox.hpp>

namespace {
std::size_t heap_allocations = 0;
}

// Count ordinary C++ allocation calls in the single-threaded benchmark executable.
auto operator new(std::size_t bytes) -> void*
{
    auto* memory = std::malloc(bytes == 0 ? 1 : bytes);
    if (!memory) { throw std::bad_alloc{}; }
    ++heap_allocations;
    return memory;
}
auto operator new[](std::size_t bytes) -> void* { return ::operator new(bytes); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace {
using Clock = std::chrono::steady_clock;
std::size_t checksum = 0;

template <typename Function>
void measure(std::string const& name, int iterations, Function work)
{
    for (auto i = 0; i < 10; ++i) {
        checksum += work(i);
    }
    auto samples = std::vector<double>{};
    auto const before = checksum;
    auto allocations = std::size_t{0};
    for (auto sample = 0; sample < 5; ++sample) {
        auto const start = Clock::now();
        auto const allocation_start = heap_allocations;
        for (auto i = 0; i < iterations; ++i) {
            checksum += work(i);
        }
        allocations += heap_allocations - allocation_start;
        auto const elapsed =
            std::chrono::duration<double, std::micro>(Clock::now() - start);
        samples.push_back(elapsed.count() / iterations);
    }
    std::ranges::sort(samples);
    std::cout << name << ',' << iterations << ',' << std::fixed << std::setprecision(3)
              << samples[2] << ',' << checksum - before << ','
              << (double)allocations / (iterations * 5) << '\n';
}

struct Tree : ox::Widget {
    std::vector<std::unique_ptr<ox::Widget>> children;
    auto get_children() -> zzz::Generator<ox::Widget&> override
    {
        for (auto& child : children) {
            co_yield *child;
        }
    }
};

void text_benchmarks()
{
    auto document = std::string{};
    for (auto i = 0; i < 1000; ++i) {
        document += "The quick brown fox jumps over the lazy dog. 界 é\tend\n";
    }
    auto layout = ox::TextLayout{};
    layout.update(document, 40);
    measure("text.position.1000-lines", 5000, [&](int i) {
        auto const row = (std::size_t)i % layout.lines().size();
        auto const point = layout.position(layout.lines()[row].end);
        return (std::size_t)(point.x + point.y);
    });
    measure("text.offset.1000-lines", 5000, [&](int i) {
        return layout.offset({i % 40, i % (int)layout.lines().size()});
    });
    auto wide = std::string(10000, 'x');
    layout.update(wide, 0, ox::TextWrap::None);
    measure("text.position.10000-columns", 1000, [&](int i) {
        return (std::size_t)layout.position((std::size_t)(i * 7919) % wide.size()).x;
    });
    measure("text.offset.10000-columns", 1000,
            [&](int i) { return layout.offset({(i * 7919) % (int)wide.size(), 0}); });
    measure("text.layout.rebuild", 100,
            [&](int i) { return (std::size_t)layout.update(document, 40 + i % 2); });
    measure("text.layout.unchanged", 5000,
            [&](int) { return (std::size_t)layout.update(document, 41); });
    auto editor = ox::TextEdit{document, true, 100};
    editor.set_caret(editor.boundaries()[editor.boundaries().size() / 2]);
    measure("text.edit.insert-erase", 100, [&](int) {
        editor.insert("x");
        editor.erase_backward();
        return editor.text().size();
    });
}

void editing_benchmarks()
{
    for (auto lines : {1000, 10000}) {
        auto document = std::string{};
        for (auto i = 0; i < lines; ++i) {
            document += "The quick brown fox jumps over the lazy dog. 界 é	end\n";
        }
        auto const iterations = lines == 1000 ? 100 : 25;
        auto const suffix = std::to_string(lines);
        for (auto position : {"begin", "middle", "end"}) {
            auto edit = ox::TextEdit{document};
            auto const offset = std::string_view{position} == "begin" ? 0
                                : std::string_view{position} == "end"
                                    ? edit.text().size()
                                    : edit.boundaries()[edit.boundaries().size() / 2];
            edit.set_caret(offset);
            measure("editing.insert-erase." + suffix + "." + position, iterations,
                    [&](int) {
                        edit.insert("x");
                        edit.erase_backward();
                        return edit.text().size() + edit.caret();
                    });
        }
        auto edit = ox::TextEdit{document};
        edit.set_caret(edit.boundaries()[edit.boundaries().size() / 2]);
        edit.insert("x");
        measure("editing.undo-redo." + suffix, iterations, [&](int) {
            edit.undo();
            edit.redo();
            return edit.text().size() + edit.caret();
        });
        edit.undo();
        auto const begin = edit.caret();
        auto end = begin;
        for (auto i = 0; i < 10; ++i) {
            end = document.find('\n', end) + 1;
        }
        edit.set_caret(end, true);
        measure("editing.selection." + suffix, iterations, [&](int) {
            edit.insert("replacement\n界é");
            edit.undo();
            return edit.text().size() + edit.caret() + edit.anchor();
        });
        edit.set_caret(begin);
        measure("editing.paste." + suffix, iterations, [&](int) {
            edit.paste({"paste\n\xf0\x9f", true, false});
            edit.paste({"\x99\x82", false, true});
            edit.undo();
            return edit.text().size() + edit.caret();
        });
    }
    auto line = ox::TextEdit{std::string(10000, 'x')};
    line.set_caret(5000);
    measure("editing.insert-erase.single-line", 100, [&](int) {
        line.insert("x");
        line.erase_backward();
        return line.text().size() + line.caret();
    });
    auto edit = ox::TextEdit{std::string(10000, 'x'), true, 0};
    edit.set_caret(5000);
    measure("editing.insert-erase.no-history", 100, [&](int) {
        edit.insert("x");
        edit.erase_backward();
        return edit.text().size() + edit.caret();
    });
}

auto layout_checksum(ox::TextLayout const& layout) -> std::size_t
{
    auto result = std::size_t{0};
    for (auto const& line : layout.lines()) {
        result += line.begin + line.end + line.next + (std::size_t)line.columns;
    }
    auto const caret = layout.position(layout.text().size());
    return result + (std::size_t)(caret.x + caret.y);
}

void layout_benchmarks()
{
    for (auto count : {1000, 10000}) {
        auto document = std::string{};
        for (auto i = 0; i < count; ++i) {
            document += "The quick brown fox jumps over the lazy dog. 界 é\tend\n";
        }
        auto layout = ox::TextLayout{};
        auto const iterations = count == 1000 ? 50 : 10;
        auto const suffix = std::to_string(count);
        layout.update(document, 40);
        measure("layout.resize." + suffix, iterations, [&](int i) {
            layout.update(document, 40 + i % 2);
            return layout_checksum(layout);
        });
        measure("layout.wrap." + suffix, iterations, [&](int i) {
            layout.update(document, 40, i % 2 ? ox::TextWrap::Any : ox::TextWrap::Word);
            return layout_checksum(layout);
        });
        measure("layout.tabs." + suffix, iterations, [&](int i) {
            layout.update(document, 40, ox::TextWrap::Word, {}, 4 + 4 * (i % 2));
            return layout_checksum(layout);
        });
        measure("layout.policy." + suffix, iterations, [&](int i) {
            layout.update(document, 40, ox::TextWrap::Word,
                          {.ambiguous = i % 2 ? esc::AmbiguousWidth::Two
                                              : esc::AmbiguousWidth::One});
            return layout_checksum(layout);
        });
        measure("layout.text-change." + suffix, iterations, [&](int i) {
            document[0] = i % 2 ? 'Q' : 'T';
            layout.update(document, 40);
            return layout_checksum(layout);
        });
        measure("layout.unchanged." + suffix, iterations * 10,
                [&](int) { return (std::size_t)layout.update(document, 40); });
        measure("layout.cold." + suffix, iterations, [&](int) {
            auto fresh = ox::TextLayout{};
            fresh.update(document, 40);
            return layout_checksum(fresh);
        });
        measure("layout.rows-only." + suffix, iterations, [&](int) {
            auto const rows = ox::layout_text(document, 40);
            auto result = std::size_t{0};
            for (auto const& line : rows) {
                result += line.begin + line.end + line.next + (std::size_t)line.columns;
            }
            return result;
        });
    }
}

void routing_benchmarks()
{
    for (auto count : {100, 1000}) {
        auto root = Tree{};
        arrange(root, {root.at(), {80, 24}});
        for (auto i = 0; i < count; ++i) {
            auto child = std::make_unique<ox::Widget>(ox::FocusPolicy::Strong);
            ox::arrange(*child, {{i % 80, i / 80}, {1, 1}});
            root.children.push_back(std::move(child));
        }
        auto app = ox::Application{root};
        measure("routing.idle." + std::to_string(count), 100,
                [&](int) { return (std::size_t)app.step().repaint; });
        measure("routing.key." + std::to_string(count), 100, [&](int) {
            return (std::size_t)app
                .dispatch(ox::KeyEvent{.key = esc::KeyCode::ArrowRight})
                .handled;
        });
        auto const point = root.children.back()->at();
        measure("routing.mouse." + std::to_string(count), 100, [&](int) {
            return (std::size_t)app
                .dispatch(ox::MouseMove{.at = point, .held_button = {}})
                .handled;
        });
        measure("routing.tab." + std::to_string(count), 100, [&](int) {
            return (std::size_t)app.dispatch(ox::KeyEvent{.key = esc::KeyCode::Tab})
                .handled;
        });
        measure("routing.paste." + std::to_string(count), 100, [&](int) {
            return (std::size_t)app.dispatch(esc::PasteChunk{"text", true, true})
                .handled;
        });
        measure("routing.reorder." + std::to_string(count), 100, [&](int) {
            std::rotate(root.children.begin(), root.children.begin() + 1,
                        root.children.end());
            root.children_changed();
            return (std::size_t)app.step().repaint;
        });
    }
    auto root = Tree{};
    arrange(root, {root.at(), {80, 24}});
    auto* parent = &root;
    for (auto i = 0; i < 32; ++i) {
        auto child = std::make_unique<Tree>();
        ox::arrange(*child, {{0, 0}, root.size()});
        auto* next = child.get();
        parent->children.push_back(std::move(child));
        parent = next;
    }
    auto leaf = std::make_unique<ox::Widget>(ox::FocusPolicy::Strong);
    ox::arrange(*leaf, {{0, 0}, root.size()});
    parent->children.push_back(std::move(leaf));
    for (auto i = 0; i < 1000; ++i) {
        root.children.push_back(std::make_unique<ox::Widget>());
    }
    auto app = ox::Application{root};
    measure("routing.key.depth32", 100, [&](int) {
        return (std::size_t)app.dispatch(ox::KeyEvent{.key = esc::KeyCode::ArrowRight})
            .handled;
    });
}

auto terminal_profile() -> esc::TerminalProfile
{
    auto profile = esc::TerminalProfile{};
    profile.control = true;
    profile.colors = esc::ColorSupport::TrueColor;
    profile.traits = ox::Trait::Bold;
    return profile;
}

void paint_benchmarks()
{
    for (auto size : {ox::Area{80, 24}, ox::Area{200, 60}}) {
        auto frame = ox::Frame{size};
        auto renderer = ox::Renderer{terminal_profile()};
        auto const suffix =
            std::to_string(size.width) + "x" + std::to_string(size.height);
        measure("paint.clear." + suffix, 1000, [&](int i) {
            frame.clear({.traits = i % 2 ? ox::Trait::Bold : ox::Trait::None});
            return frame.row(0)[0].columns;
        });
        // Toggle content so drawing cannot become an identical-write benchmark.
        measure("paint.draw." + suffix, 100, [&](int i) {
            for (int y = 0; y < size.height; ++y) {
                for (int x = 0; x < size.width; ++x) {
                    frame.write({x, y}, i % 2 ? U"x" : U"y");
                }
            }
            return frame.row(0)[0].text[0];
        });
        auto canvas = ox::Canvas{frame};
        for (auto const& [name, a, b] : std::array{std::tuple{"ascii", U"x", U"y"},
                                                   std::tuple{"braille", U"⠿", U"⣿"},
                                                   std::tuple{"combining", U"é", U"á"},
                                                   std::tuple{"wide", U"界", U"語"}}) {
            measure("paint.canvas." + std::string{name} + "." + suffix, 100,
                    [&](int i) {
                        for (int y = 0; y < size.height; ++y)
                            for (int x = 0; x < size.width;
                                 x += name == std::string_view{"wide"} ? 2 : 1)
                                canvas.write({x, y}, i % 2 ? a : b);
                        return frame.row(0)[0].text[0];
                    });
        }
        auto other = frame;
        measure("paint.compare.equal." + suffix, 1000, [&](int) {
            auto equal = std::size_t{0};
            for (int y = 0; y < size.height; ++y) {
                equal += std::ranges::equal(frame.row(y), other.row(y));
            }
            return equal;
        });
        measure("paint.encode.full." + suffix, 100, [&](int) {
            renderer.invalidate();
            return renderer.render(frame).size();
        });
    }
}

void application_benchmarks()
{
    struct Stripe : ox::Widget {
        char32_t mark = U'a';
        void toggle()
        {
            mark = mark == U'a' ? U'b' : U'a';
            request_repaint();
        }
        auto paint(ox::Canvas canvas) -> ox::Cursor override
        {
            ox::fill(canvas, mark);
            return {};
        }
    };
    auto stripes = ox::Column{std::array<Stripe, 60>{}};
    auto striped_app = ox::Application{stripes};
    striped_app.dispatch(esc::Resize{{200, 60}});
    striped_app.paint();
    measure("application.single_row.200x60", 100, [&](int) {
        auto& stripe = ox::get_child<30>(stripes);
        stripe.toggle();
        striped_app.paint();
        return striped_app.loop().screen[ox::Point{0, 30}].text.front();
    });
    auto document = std::string{};
    for (int i = 0; i < 1000; ++i) {
        document += std::to_string(i) +
                    ": The quick brown fox jumps over the lazy dog. 界 é\tend\n";
    }
    for (auto size : {ox::Area{80, 24}, ox::Area{200, 60}}) {
        auto widget =
            ox::TextBox{{.text = document, .focus_policy = ox::FocusPolicy::Strong}};
        auto app = ox::Application{widget};
        auto renderer = ox::Renderer{terminal_profile()};
        app.dispatch(esc::Resize{size.width, size.height});
        app.paint();
        checksum += renderer.render(app.loop().screen, app.loop().cursor).size();
        auto const suffix =
            std::to_string(size.width) + "x" + std::to_string(size.height);
        auto present = [&](bool expected = true) {
            auto const painted = app.paint();
            if (painted != expected) {
                throw std::logic_error{"Unexpected paint state"};
            }
            return painted
                       ? renderer.render(app.loop().screen, app.loop().cursor).size() +
                             1
                       : 0;
        };
        measure("application.idle." + suffix, 100, [&](int) {
            app.step();
            return present(false);
        });
        measure("application.repaint." + suffix, 100, [&](int) {
            app.request_repaint();
            return present();
        });
        measure("application.edit." + suffix, 100, [&](int i) {
            app.post(ox::KeyEvent{.key = i % 2 ? esc::Key{esc::KeyCode::Backspace}
                                               : esc::Key{U'x'}});
            app.step();
            return present();
        });
        // Alternate offsets to bound the workload and keep every scroll visible.
        measure("application.scroll." + suffix, 100, [&](int i) {
            app.post(ox::MouseWheel{.at = {0, 0}, .dy = i % 2 ? -1 : 1});
            app.step();
            return present();
        });
        measure("application.resize." + suffix, 100, [&](int i) {
            app.post(esc::Resize{size.width - i % 2, size.height - i % 2});
            app.step();
            return present();
        });
    }
    for (auto size : {ox::Area{200, 60}, ox::Area{480, 160}}) {
        auto widget = ox::Widget{};
        auto app = ox::Application{widget};
        app.set_theme(ox::Theme::dark());
        app.dispatch(esc::Resize{size});
        measure("application.themed-background." + std::to_string(size.width) + "x" +
                    std::to_string(size.height),
                100, [&](int) {
                    app.request_repaint();
                    app.paint();
                    auto const& cell = app.loop().screen[{0, 0}];
                    return cell.columns + cell.style.background.index();
                });
    }
}

void renderer_benchmarks()
{
    auto profile = esc::TerminalProfile{};
    profile.control = true;
    profile.colors = esc::ColorSupport::TrueColor;
    profile.traits = ox::Trait::Bold;
    for (auto size : {ox::Area{80, 24}, ox::Area{200, 60}}) {
        auto frame = ox::Frame{size};
        auto renderer = ox::Renderer{profile};
        checksum += renderer.render(frame).size();
        auto const suffix =
            std::to_string(size.width) + "x" + std::to_string(size.height);
        measure("renderer.unchanged." + suffix, 1000,
                [&](int) { return renderer.render(frame).size(); });
        measure("renderer.single-cell." + suffix, 1000, [&](int i) {
            frame.write({size.width / 2, size.height / 2}, i % 2 ? U"x" : U"y");
            return renderer.render(frame).size();
        });
        measure("renderer.clear-paint." + suffix, 100, [&](int) {
            frame.clear();
            for (int y = 0; y < size.height; ++y) {
                frame.write({size.width / 2, y}, U"x");
            }
            return renderer.render(frame).size();
        });
        measure("renderer.full-frame." + suffix, 100, [&](int i) {
            frame.clear({.traits = i % 2 ? ox::Trait::Bold : ox::Trait::None});
            return renderer.render(frame).size();
        });
    }
}
void table_benchmarks()
{
    for (auto count : {100, 10000, 100000}) {
        auto rows = std::vector<std::vector<std::string>>{};
        rows.reserve((std::size_t)count);
        for (int i = 0; i < count; ++i) {
            rows.push_back({"Item " + std::to_string(i),
                            "界 é 👩‍💻 long text", std::to_string(i)});
        }
        auto table = ox::DataTable{
            {.columns = {{.heading = "Name", .size = ox::SizePolicy::fixed(18)},
                         {.heading = "Description", .size = ox::SizePolicy::fixed(32)},
                         {.heading = "Count",
                          .size = ox::SizePolicy::fixed(10),
                          .align = ox::Align::Right}},
             .rows = std::move(rows)}};
        ox::arrange(table, {{}, {80, 24}});
        auto frame = ox::Frame{table.size()};
        auto const suffix = std::to_string(count);
        measure("table.repaint." + suffix, 100, [&](int) {
            table.paint(ox::Canvas{frame});
            return (std::size_t)frame[ox::Point{1, 2}].text.front();
        });
        measure("table.scroll." + suffix, 100, [&](int i) {
            table.set_scroll_offset({0, i % 10});
            table.paint(ox::Canvas{frame});
            return (std::size_t)frame[ox::Point{1, 2}].text.front();
        });
        auto app = ox::Application{table};
        auto renderer = ox::Renderer{terminal_profile()};
        app.dispatch(esc::Resize{table.size()});
        app.paint();
        checksum += renderer.render(app.loop().screen, app.loop().cursor).size();
        measure("table.application." + suffix, 100, [&](int) {
            app.request_repaint();
            app.step();
            if (!app.paint()) { throw std::logic_error{"Missing table repaint"}; }
            return renderer.render(app.loop().screen, app.loop().cursor).size() + 1;
        });
    }
}

void view_benchmarks()
{
    for (auto count : {1000, 10000}) {
        auto text = std::string{};
        for (int i = 0; i < count; ++i) {
            text += "Record " + std::to_string(i) +
                    ": status received from worker; value=12345; 界 é\n";
        }
        auto list = ox::ListView{};
        list.set_items(std::vector<ox::ListItem>((std::size_t)count, {"steady width"}));
        measure("views.list.append_erase." + std::to_string(count), 10, [&](int) {
            list.insert_item(list.items().size(), {"a longer temporary row"});
            auto width = list.content_size().width;
            list.erase_item(list.items().size() - 1);
            return width + list.content_size().width;
        });
        auto log = ox::LogView{{.max_lines = (std::size_t)count,
                                .follow_tail = false,
                                .wrap = ox::TextWrap::None}};
        ox::arrange(log, {{}, {80, 24}});
        log.append(text);
        measure("views.log.append." + std::to_string(count), 10, [&](int) {
            log.append("Newest record: status received from worker; value=12345; 界 é");
            return log.size_bytes();
        });
        auto root = ox::Column{ox::LogView{{.max_lines = (std::size_t)count,
                                            .follow_tail = false,
                                            .wrap = ox::TextWrap::None}},
                               ox::Label{"Status"}};
        auto& app_log = ox::get_child<0>(root);
        auto app = ox::Application{root};
        app.dispatch(esc::Resize{{80, 24}});
        app_log.append(text);
        app.step();
        measure("views.log.application." + std::to_string(count), 10, [&](int) {
            app_log.append(
                "Newest record: status received from worker; value=12345; 界 é");
            app.step();
            return app_log.size_bytes();
        });
        auto children = std::vector<ox::TreeNode>{};
        for (int i = 0; i < count; ++i) {
            children.push_back({"Node " + std::to_string(i)});
        }
        auto tree =
            ox::TreeView{{.nodes = {{"Root", true, true, std::move(children)}}}};
        ox::arrange(tree, {{}, {80, 24}});
        measure("views.tree.select." + std::to_string(count), 100, [&](int i) {
            tree.select({0, (std::size_t)(count - 1 - i % 2)});
            return tree.current_path()->back() + 1;
        });
        measure("views.tree.expand." + std::to_string(count), 10, [&](int) {
            tree.set_expanded({0}, false);
            tree.set_expanded({0}, true);
            return tree.list().items().size();
        });
        auto frame = ox::Frame{{80, 24}};
        measure("views.tree.paint." + std::to_string(count), 100, [&](int) {
            for (auto& child : tree.get_children()) {
                child.paint(ox::Canvas{frame});
            }
            return frame[ox::Point{3, 0}].text.size();
        });
        auto commands = std::vector<std::shared_ptr<ox::Command>>{};
        for (int i = 0; i < count; ++i) {
            commands.push_back(
                ox::command({.text = "Command " + std::to_string(i) + " 界",
                             .keywords = "open workspace search status"}));
        }
        auto palette = ox::CommandPalette{std::move(commands)};
        ox::arrange(palette, {{}, {80, 24}});
        measure("views.palette.filter." + std::to_string(count), 20, [&](int i) {
            palette.query.set_text(i % 2 ? "workspace" : "status");
            return palette.matches().size();
        });
        measure("views.palette.ranked." + std::to_string(count), 20, [&](int i) {
            palette.query.set_text(i % 2 ? "command 1" : "command 2");
            return palette.matches().size();
        });
        measure("views.palette.no_match." + std::to_string(count), 20, [&](int i) {
            palette.query.set_text(i % 2 ? "zzzz" : "xxxx");
            return palette.matches().size() + 1;
        });
    }
}

}  // namespace

int main(int argc, char** argv)
{
    auto const views_only = argc == 2 && std::string_view{argv[1]} == "--views";
    auto const paint_only = argc == 2 && std::string_view{argv[1]} == "--paint";
    auto const application_only =
        argc == 2 && std::string_view{argv[1]} == "--application";
    auto const renderer_only = argc == 2 && std::string_view{argv[1]} == "--renderer";
    auto const routing_only = argc == 2 && std::string_view{argv[1]} == "--routing";
    auto const editing_only = argc == 2 && std::string_view{argv[1]} == "--editing";
    auto const table_only = argc == 2 && std::string_view{argv[1]} == "--table";
    auto const layout_only = argc == 2 && std::string_view{argv[1]} == "--layout";
    if (argc > 1 && !routing_only && !editing_only && !layout_only && !renderer_only &&
        !paint_only && !application_only && !table_only && !views_only) {
        return 2;
    }
    std::cout << "workload,iterations,median_us_per_operation,checksum,allocations_per_"
                 "operation\n";
    if (views_only) { view_benchmarks(); }
    else if (table_only) {
        table_benchmarks();
    }
    else if (paint_only) {
        paint_benchmarks();
    }
    else if (application_only) {
        application_benchmarks();
    }
    else if (renderer_only) {
        renderer_benchmarks();
    }
    else if (layout_only) {
        layout_benchmarks();
    }
    else if (editing_only) {
        editing_benchmarks();
    }
    else {
        if (!routing_only) { text_benchmarks(); }
        routing_benchmarks();
        if (!routing_only) {
            renderer_benchmarks();
            paint_benchmarks();
            application_benchmarks();
        }
    }
    std::cerr << "checksum=" << checksum << '\n';
}
