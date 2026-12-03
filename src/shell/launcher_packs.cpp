// The launcher's packs: their cards, and making, changing, exporting and
// deleting them.
#include "launcher.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "app_product.hpp"
#include "asset_provider.hpp"
#include "edition.hpp"
#include "editor_document.hpp"
#include "file_io.hpp"
#include "game_session.hpp"
#include "gameplay_visual_assets.hpp"
#include "library.hpp"
#include "pack.hpp"
#include "png.hpp"
#include "replay.hpp"
#include "road_format.hpp"
#include "road_stats.hpp"
#include "trash.hpp"

namespace shell {

const skyroads::LibraryEntry* Launcher::own_pack(const std::string& id) const {
    const skyroads::LibraryEntry* e = library_.find(id);
    return e && e->own_pack() ? e : nullptr;
}

std::vector<std::uint8_t> Launcher::pack_thumbnail(const skyroads::LibraryEntry& entry) {
    const skyroads::Pack& pack = *entry.pack_data;
    if (const auto* png = pack.title_image()) {
        try {
            return skyroads::resize_cover(skyroads::decode_png(*png), 320, 200).pixels;
        } catch (const std::exception& error) {
            SDL_Log("title image of %s: %s", pack.details.name.c_str(), error.what());
        }
    }
    if (pack.maps.empty()) return {};
    try {
        skyroads::ProductResources* res = resources_for(entry);
        if (res == nullptr) return {};
        const skyroads::PackMap& first = pack.maps.front();
        const std::size_t world = std::size_t(std::clamp(first.look.world, 0, skyroads::kPackWorlds - 1));
        const auto art = looks_.visuals(res->visuals(), pack, first);
        const skyroads::GameplayVisualAssets& v = art ? *art : res->visuals();
        return skyroads::indexed_to_rgba(v.base_frame(world), v.palette(first.road.palette, world));
    } catch (const std::exception& error) {
        SDL_Log("pack picture of %s: %s", pack.details.name.c_str(), error.what());
        return {};
    }
}

skyroads::LauncherCard Launcher::pack_card(const skyroads::LibraryEntry& e) {
    skyroads::LauncherCard c;
    c.id = e.id;
    c.title = e.title;
    c.subtitle = e.subtitle;
    c.source = e.source_label();
    c.pack = true;
    c.own_pack = e.own_pack();
    c.deletable = pack_deletable(e);
    c.playable = e.report.playable() && e.provider != nullptr;
    if (!e.pack_data) return c;
    const skyroads::Pack& pack = *e.pack_data;
    c.author = pack.details.author;
    c.description = pack.details.description;
    c.base_note = e.base_note;
    c.roads = pack.maps.size();
    skyroads::RoadStats stats;
    std::set<std::string> runs;
    if (c.playable) {
        stats = skyroads::RoadStats(store_.installation_dir(e) / "stats.json");
        if (!stats.load_problem().empty()) SDL_Log("%s", stats.load_problem().c_str());
        runs = slots_with_runs(e);
    }
    c.edition = pack.details.base_edition;
    std::size_t index = 0;
    for (const auto& m : pack.maps) {
        skyroads::LauncherMap lm;
        lm.id = m.id;
        lm.name = m.name;
        lm.section = m.section;
        lm.world = m.look.world;
        lm.game = m.look.game == pack.details.base_edition ? std::string() : m.look.game;
        lm.own_picture = !m.look.image.empty();
        lm.look_label = looks_.label(pack, m);
        if (!lm.own_picture && c.playable) lm.look_note = looks_.note(pack, m);
        // As the map is now: a record of an earlier version does not count.
        const skyroads::RoadRecord& r =
            stats.road(m.id, skyroads::road_digest(pack_map_level(m.road, index++)));
        lm.stats.attempts = r.attempts;
        lm.stats.completions = r.completions;
        lm.stats.best_ticks = r.best_ticks;
        lm.stats.ghost = runs.count(m.id) > 0;
        c.completed += r.completions ? 1u : 0u;
        c.maps.push_back(std::move(lm));
    }
    auto it = thumbnails_.find(e.id);
    if (it == thumbnails_.end()) it = thumbnails_.emplace(e.id, pack_thumbnail(e)).first;
    c.thumbnail = it->second;
    return c;
}

void Launcher::reopen(const std::string& id, std::size_t map) {
    thumbnails_.erase(id);
    preview_key_.clear();
    refresh();
    view_.select_id(id);
    view_.open_page(map);
}

std::string Launcher::create_pack(const std::string& name, const skyroads::LibraryEntry* base) {
    const std::string title = name.empty() ? "My pack" : name;
    skyroads::Pack pack = skyroads::Pack::create(title);
    if (base == nullptr) {
        for (const auto& e : library_.entries()) {
            if (!e.pack && e.report.playable() && e.report.profile) {
                if (base == nullptr || e.report.profile->id == "classic-en") base = &e;
            }
        }
    }
    if (base != nullptr && base->report.profile) pack.details.base_edition = base->report.profile->id;
    std::filesystem::create_directories(library_.user_packs_root());
    pack.save(skyroads::unused_pack_folder(library_.user_packs_root(), title));
    return pack.details.id;
}

std::vector<skyroads::PackMap> Launcher::maps_from(const skyroads::LibraryEntry& source,
                                                   const std::vector<std::size_t>& roads) {
    std::vector<skyroads::PackMap> out;
    if (source.pack) {
        for (std::size_t r : roads) {
            if (r >= 1 && r <= source.pack_data->maps.size()) out.push_back(source.pack_data->maps[r - 1]);
        }
        return out;
    }
    const auto all = skyroads::decode_roads_archive(source.provider->read_required("ROADS.LZS"));
    for (std::size_t r : roads) {
        if (r < 1 || r >= all.size() || !all[r].present) continue;
        skyroads::PackMap m;
        m.name = "Road " + std::to_string(r);
        m.look.world = int((r - 1) / 3);
        if (source.report.profile) m.look.game = source.report.profile->id;
        m.road = all[r];
        out.push_back(std::move(m));
    }
    return out;
}

void Launcher::copy_maps(const skyroads::CopyMaps& command) {
    const skyroads::LibraryEntry* source = library_.find(command.source);
    if (source == nullptr || (!source->pack && !source->provider)) return;
    std::string target = command.target_pack;
    if (target.empty()) {
        target = create_pack(command.new_pack_name, source->pack ? library_.find(source->base_entry_id) : source);
    }
    refresh();
    const skyroads::LibraryEntry* dest = own_pack(target);
    if (dest == nullptr) throw std::runtime_error("Not your pack");
    skyroads::Pack pack = skyroads::Pack::load(dest->pack_folder);
    const std::size_t first = pack.maps.size();
    for (auto& m : maps_from(*source, command.roads)) {
        if (m.look.game == pack.details.base_edition) m.look.game.clear();
        // An own picture travels with the map.
        const std::vector<std::uint8_t>* picture = nullptr;
        if (!m.look.image.empty() && source->pack_data) {
            const auto pic = source->pack_data->files.find(m.look.image);
            if (pic != source->pack_data->files.end()) picture = &pic->second;
        }
        m.look.image.clear();
        const std::size_t at = pack.add_map(std::move(m.road), m.name, m.look);
        pack.maps[at].definitive_only = m.definitive_only;
        if (picture) pack.set_map_picture(at, *picture);
    }
    const std::size_t added = pack.maps.size() - first;
    if (added == 0) return;
    pack.save(dest->pack_folder);
    reopen(target, first + 1);
    view_.set_status(added == 1 ? "Copied to " + pack.details.name
                                : "Copied " + std::to_string(added) + (source->pack ? " maps to " : " roads to ") + pack.details.name);
    // One road copied: straight into the editor on the copy.
    if (added == 1 && !source->pack) edit_map(target, first + 1);
}

void Launcher::pack_action(const skyroads::PackEdit& command) {
    using A = skyroads::PackAction;
    const skyroads::LibraryEntry* entry = library_.find(command.pack);
    if (entry == nullptr || !entry->pack_data) return;
    if (command.action == A::ExportZip) {
        file_requests_[platform_.ask_save_file("ZIP archive", "zip", entry->title + ".zip")] =
            {FileRequest::Purpose::ExportZip, entry->id, {}};
        return;
    }
    if (command.action == A::EditCopy) {
        skyroads::Pack copy = *entry->pack_data;
        copy.details.id = skyroads::new_pack_id();
        std::filesystem::create_directories(library_.user_packs_root());
        copy.save(skyroads::unused_pack_folder(library_.user_packs_root(), copy.details.name));
        reopen(copy.details.id, 1);
        view_.set_status("This copy is yours to edit");
        return;
    }
    if (command.action == A::DeletePack) {
        // Its folder or ZIP, to the Recycle Bin (Windows) or deleted.
        if (!pack_deletable(*entry)) return;
        const std::filesystem::path path = entry->own_pack() ? entry->pack_folder : entry->source;
        const std::string title = entry->title;
        if (const std::string problem = move_to_trash(path); !problem.empty()) {
            view_.set_status(title + " was not deleted: " + problem);
            return;
        }
        refresh();
        view_.set_status(kDeletesToTrash ? title + " is in the Recycle Bin" : title + " deleted");
        return;
    }
    if (!entry->own_pack()) return;
    const std::filesystem::path folder = entry->pack_folder;
    skyroads::Pack pack = skyroads::Pack::load(folder);
    const std::size_t i = command.map ? command.map - 1 : 0;
    const bool has_map = command.map >= 1 && command.map <= pack.maps.size();
    std::size_t show = command.map;
    switch (command.action) {
    case A::NewMap: {
        skyroads::PackLook look;
        if (has_map) look = pack.maps[i].look;
        const std::size_t at = pack.add_map(skyroads::EditorDocument().road(),
                                            "Map " + std::to_string(pack.maps.size() + 1), look,
                                            has_map ? i + 1 : pack.maps.size());
        pack.save(folder);
        reopen(entry->id, at + 1);
        edit_map(command.pack, at + 1);
        return;
    }
    case A::RenameMap:
        if (!has_map || command.text.empty()) return;
        pack.maps[i].name = command.text;
        pack.maps[i].road.name = command.text;
        break;
    case A::DuplicateMap:
        if (!has_map) return;
        show = pack.duplicate_map(i) + 1;
        break;
    case A::MoveUp:
        if (!has_map || i == 0) return;
        pack.move_map(i, i - 1);
        show = i;
        break;
    case A::MoveDown:
        if (!has_map || i + 1 >= pack.maps.size()) return;
        pack.move_map(i, i + 1);
        show = i + 2;
        break;
    case A::RemoveMap:
        if (!has_map) return;
        pack.remove_map(i);
        show = std::min(command.map, pack.maps.size());
        break;
    case A::SetSection:
        if (!has_map) return;
        pack.maps[i].section = command.text;
        break;
    case A::SetWorld:
        if (!has_map) return;
        pack.clear_map_picture(i);
        pack.maps[i].look.world = std::clamp(command.world, 0, skyroads::kPackWorlds - 1);
        pack.maps[i].look.game = command.edition == pack.details.base_edition ? std::string() : command.edition;
        break;
    case A::ChoosePicture:
        if (!has_map) return;
        file_requests_[platform_.ask_open_file("PNG picture", "png")] =
            {FileRequest::Purpose::MapPicture, entry->id, pack.maps[i].id};
        return;
    case A::SetName:
        if (command.text.empty()) return;
        pack.details.name = command.text;
        break;
    case A::SetAuthor: pack.details.author = command.text; break;
    case A::SetDescription: pack.details.description = command.text; break;
    case A::ChooseTitleImage:
        file_requests_[platform_.ask_open_file("PNG picture", "png")] =
            {FileRequest::Purpose::TitleImage, entry->id, {}};
        return;
    case A::ClearTitleImage: pack.files.erase(skyroads::kPackTitleImage); break;
    case A::ExportDos: {
        const auto base = library_.find(entry->base_entry_id);
        if (base == nullptr) throw std::runtime_error("Needs a SkyRoads game in your library");
        const auto problems = pack.dos_export_problems(base->provider->read_required("ROADS.LZS"));
        if (!problems.empty()) {
            view_.set_status(problems.front());
            return;
        }
        file_requests_[platform_.ask_save_file("SkyRoads roads", "lzs", "ROADS.LZS")] =
            {FileRequest::Purpose::ExportDos, entry->id, {}};
        return;
    }
    case A::DeletePack:
    case A::ExportZip:
    case A::EditCopy: return;
    }
    pack.save(folder);
    if (i == 0) thumbnails_.erase(entry->id);
    reopen(entry->id, show);
}

bool Launcher::pack_deletable(const skyroads::LibraryEntry& e) const {
    if (!e.pack) return false;
    if (e.own_pack()) return true;
    std::error_code ec;
    if (e.source.empty() || !std::filesystem::exists(e.source, ec)) return false;
    if (skyroads::looks_like_distribution(e.source)) return false;
    for (const auto& other : library_.entries()) {
        if (&other != &e && other.source == e.source) return false;
    }
    if (std::filesystem::is_directory(e.source, ec)) {
        return e.zip_prefix.empty() && std::filesystem::exists(e.source / skyroads::kPackManifestName, ec);
    }
    return true;  // a ZIP of its own
}

void Launcher::file_chosen(const ProductPlatform::FileChoice& choice) {
    const auto asked = file_requests_.find(choice.request);
    if (asked == file_requests_.end()) return;  // not asked for here
    const FileRequest request = std::move(asked->second);
    file_requests_.erase(asked);
    if (choice.path.empty()) return;  // cancelled
    using P = FileRequest::Purpose;
    const std::string& id = request.pack;
    const skyroads::LibraryEntry* entry = library_.find(id);
    if (entry == nullptr || !entry->pack_data) return;
    const std::filesystem::path file = skyroads::path_from_utf8(choice.path);
    const bool picture = request.purpose == P::TitleImage || request.purpose == P::MapPicture;
    try {
        switch (request.purpose) {
        case P::TitleImage: {
            if (!entry->own_pack()) break;
            std::vector<std::uint8_t> bytes = skyroads::read_file(file);
            (void)skyroads::decode_png(bytes);  // must be a picture we can show
            skyroads::Pack pack = skyroads::Pack::load(entry->pack_folder);
            pack.files[skyroads::kPackTitleImage] = std::move(bytes);
            pack.save(entry->pack_folder);
            reopen(id, 0);
            view_.set_status("Title picture set");
            break;
        }
        case P::MapPicture: {
            if (!entry->own_pack()) break;
            skyroads::Pack pack = skyroads::Pack::load(entry->pack_folder);
            const std::optional<std::size_t> index = import_map_picture(pack, request.map, file);
            if (!index) return;
            pack.save(entry->pack_folder);
            reopen(id, *index + 1);
            view_.set_status("Background set");
            break;
        }
        case P::ExportZip: {
            std::filesystem::path out = file;
            if (out.extension().empty()) out += ".zip";
            entry->pack_data->export_zip(out);
            view_.set_status("Exported " + skyroads::path_utf8(out.filename()));
            break;
        }
        case P::ExportDos: {
            const auto base = library_.find(entry->base_entry_id);
            if (base == nullptr) return;
            const auto bytes = entry->pack_data->dos_roads_archive(base->provider->read_required("ROADS.LZS"));
            skyroads::write_file_atomic(file, bytes);
            view_.set_status("Saved for the original game");
            break;
        }
        }
    } catch (const std::exception& error) {
        static constexpr const char* kWhat[] = {"title", "bg", "zip", "dos"};
        SDL_Log("%s for %s failed: %s", kWhat[std::size_t(request.purpose)], entry->title.c_str(), error.what());
        view_.set_status(picture ? "That picture couldn't be used" : "That couldn't be saved");
    }
}

} // namespace shell
