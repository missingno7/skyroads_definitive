// The launcher's replay browser (LibraryView::show_runs): its menus, the
// commands it hands the shell, and scrolling a list longer than the screen.
#include <iostream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include "library_view.hpp"

using namespace skyroads;
using K = LauncherInput::Kind;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

std::vector<LauncherRun> sample_runs(std::size_t n) {
    std::vector<LauncherRun> runs;
    for (std::size_t i = 0; i < n; ++i) {
        LauncherRun r;
        r.label = "Run " + std::to_string(i);
        r.detail = "0:1" + std::to_string(i % 10) + ".00";
        r.path = "replays/recent/ROAD03-" + std::to_string(i) + ".srrun";
        runs.push_back(r);
    }
    return runs;
}

// The replay a command is about; fails with `what` when it is another kind.
const ReplayOp& replay(const LauncherCommand& command, const char* what) {
    const ReplayOp* op = std::get_if<ReplayOp>(&command);
    check(op != nullptr, what);
    return *op;
}

bool nothing(const LauncherCommand& command) {
    return std::holds_alternative<std::monostate>(command);
}

LauncherCommand press(LibraryView& view, UiCanvas& canvas, K kind, float y = 0) {
    view.draw(canvas, 0.0);  // lays the modal out (rows that fit)
    return view.handle(LauncherInput{kind, 0, y});
}

} // namespace

int main() {
    try {
        UiCanvas canvas;
        canvas.resize(640, 400);

        // Watch from a short list.
        {
            LibraryView view;
            view.show_runs("game", 3, "Replays: Road 3", sample_runs(3));
            check(view.modal_open(), "the list opens");
            press(view, canvas, K::Down);
            const LauncherCommand none = press(view, canvas, K::Confirm);  // run menu
            check(nothing(none) && view.modal_open(), "a run opens its menu");
            const LauncherCommand chosen = press(view, canvas, K::Confirm);
            const ReplayOp& watch = replay(chosen, "Watch is about a replay");
            check(watch.action == RunAction::Watch && watch.id == "game" && watch.road == 3 &&
                      watch.file == "replays/recent/ROAD03-1.srrun",
                  "Watch names the run");
            check(!view.modal_open(), "the list closes to watch");

            view.show_runs("game", 3, "Replays: Road 3", sample_runs(3));
            press(view, canvas, K::Confirm);
            press(view, canvas, K::Down);              // Race against it
            const LauncherCommand second = press(view, canvas, K::Confirm);
            const ReplayOp& race = replay(second, "Race against it is about a replay");
            check(race.action == RunAction::Race && race.file == "replays/recent/ROAD03-0.srrun",
                  "Race against it names the run");
        }

        // A saved run: rename and delete (with a confirmation).
        {
            LibraryView view;
            auto runs = sample_runs(2);
            runs[0].saved = true;
            runs[0].name = "Mine";
            view.show_runs("game", 3, "Replays", runs);
            press(view, canvas, K::Confirm);           // Watch, Race, Rename..., Delete..., Back
            press(view, canvas, K::Down);
            press(view, canvas, K::Down);
            press(view, canvas, K::Confirm);           // Rename... opens the prompt
            check(view.filter_editing(), "rename prompt takes text");
            view.handle(LauncherInput{K::Text, 0, 0, "!"});
            const LauncherCommand typed = press(view, canvas, K::Confirm);
            const ReplayOp& rename = replay(typed, "Rename is about a replay");
            check(rename.action == RunAction::Rename && rename.name == "Mine!", "Rename carries the new name");

            view.show_runs("game", 3, "Replays", runs);
            press(view, canvas, K::Confirm);
            press(view, canvas, K::Down);
            press(view, canvas, K::Down);
            press(view, canvas, K::Down);
            press(view, canvas, K::Confirm);           // Delete... asks first
            const LauncherCommand keep = press(view, canvas, K::Back);
            check(nothing(keep) && !view.modal_open(), "Back deletes nothing");

            view.show_runs("game", 3, "Replays", runs);
            press(view, canvas, K::Confirm);
            press(view, canvas, K::Down);
            press(view, canvas, K::Down);
            press(view, canvas, K::Down);
            press(view, canvas, K::Confirm);
            const LauncherCommand confirmed = press(view, canvas, K::Confirm);
            const ReplayOp& del = replay(confirmed, "Delete is about a replay");
            check(del.action == RunAction::Delete && del.file == runs[0].path, "Delete after confirming");
        }

        // A run of an older road version cannot be watched; it can be kept.
        {
            LibraryView view;
            auto runs = sample_runs(1);
            runs[0].watchable = false;
            view.show_runs("game", 3, "Replays", runs);
            press(view, canvas, K::Confirm);
            const LauncherCommand keep = press(view, canvas, K::Confirm);
            check(replay(keep, "an old run can be kept").action == RunAction::Keep,
                  "first choice of an old run is Save replay");
        }

        // A long list scrolls: End reaches the last run, the wheel moves the
        // view, "Back" returns to the same row.
        {
            LibraryView view;
            const auto runs = sample_runs(60);
            view.show_runs("game", 3, "Replays", runs);
            press(view, canvas, K::End);
            press(view, canvas, K::Confirm);
            const LauncherCommand last = press(view, canvas, K::Confirm);
            check(replay(last, "the last run").file == runs[59].path, "End selects the last run");

            view.show_runs("game", 3, "Replays", runs);
            press(view, canvas, K::Wheel, -1);
            press(view, canvas, K::Wheel, -1);
            press(view, canvas, K::Confirm);
            const LauncherCommand scrolled = press(view, canvas, K::Confirm);
            check(replay(scrolled, "a run after the wheel").file == runs[6].path,
                  "the wheel scrolls and keeps the cursor visible");

            view.show_runs("game", 3, "Replays", runs, 25);
            press(view, canvas, K::Confirm);
            press(view, canvas, K::Down);              // Race against it
            press(view, canvas, K::Down);              // Keep a copy
            press(view, canvas, K::Down);              // Delete...
            press(view, canvas, K::Down);              // Back to the list
            press(view, canvas, K::Confirm);
            check(view.modal_open(), "back in the list");
            press(view, canvas, K::Confirm);
            const LauncherCommand again = press(view, canvas, K::Confirm);
            check(replay(again, "the run of that row").file == runs[25].path, "the list reopens on its row");

            view.show_runs("game", 3, "Replays", runs, 25);
            press(view, canvas, K::PageDown);
            press(view, canvas, K::Confirm);
            const LauncherCommand paged = press(view, canvas, K::Confirm);
            const std::string& file = replay(paged, "a run a screen down").file;
            check(file != runs[25].path && file != runs[26].path, "Page Down moves by a screen");
        }

        // No runs yet: the list says so and closes.
        {
            LibraryView view;
            view.show_runs("game", 3, "Replays", {});
            check(view.modal_open(), "empty list shown");
            press(view, canvas, K::Back);
            check(!view.modal_open(), "and closed");
        }

        // Text is UTF-8 and drawn a glyph a character: a name with accents
        // is as wide as its letters, is never cut inside one, and a prompt
        // takes the characters the font can show.
        {
            // "Zlutoucky" with its Czech accents: 9 letters in 13 bytes.
            const std::string name = "\xC5\xBDlu\xC5\xA5ou\xC4\x8Dk\xC3\xBD";
            check(name.size() == 13 && UiCanvas::length(name) == 9 && UiCanvas::text_width(name, 1) == 9 * 8 &&
                      UiCanvas::text_width(name, 2) == 9 * 16,
                  "an accented name is measured by character");
            const std::string longer = name + " k\xC5\xAF\xC5\x88 \xC3\xBAp\xC4\x9Bl";  // " kun upel" with accents
            for (int width = 0; width <= int(UiCanvas::length(longer)) * 8 + 8; ++width) {
                const std::string cut = UiCanvas::clipped(longer, 1, width);
                check(UiCanvas::typed(cut) == cut && int(UiCanvas::length(cut)) * 8 <= width,
                      "a clipped name holds whole characters and fits");
                for (const std::string& line : UiCanvas::wrap(longer, 1, width)) {
                    check(UiCanvas::typed(line) == line && !line.empty(), "wrapped lines hold whole characters");
                }
            }
            check(UiCanvas::clipped(longer, 1, 8 * 8) == "\xC5\xBDlu\xC5\xA5o...", "five letters and an ellipsis");
            // Typed: letters the font shows are kept (as UTF-8), the rest left out.
            check(UiCanvas::typed("a\xC5\xBD\xE4\xB8\xAD" "b\xF0\x9F\x98\x80\t\xC3\xA9") == "a\xC5\xBD" "b\xC3\xA9",
                  "only characters with a glyph are typed");
            std::string text = "a\xC5\xBD";
            UiCanvas::erase_last(text);
            check(text == "a", "Backspace removes a whole character");
            // A pack named in a prompt.
            LibraryView view;
            LauncherCard game;
            game.id = "game";
            game.title = "SkyRoads";
            view.set_cards({game});
            press(view, canvas, K::End);
            press(view, canvas, K::Confirm);  // the New pack tile: its name
            check(view.filter_editing(), "the New pack prompt takes text");
            view.handle(LauncherInput{K::Text, 0, 0, name + "\xE4\xB8\xAD!"});
            view.handle(LauncherInput{K::Text, 0, 0, "\xC5\xBD"});
            press(view, canvas, K::Backspace);
            const LauncherCommand made = press(view, canvas, K::Confirm);
            const CreatePack* pack = std::get_if<CreatePack>(&made);
            check(pack != nullptr && pack->name == name + "!", "a prompt keeps what the font can show, as UTF-8");
        }

        std::cout << "PASS library-view\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL library-view: " << error.what() << '\n';
        return 1;
    }
}
