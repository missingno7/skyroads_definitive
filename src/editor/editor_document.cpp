#include "editor_document.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace skyroads {

namespace {

constexpr std::uint64_t kNeverClean = std::numeric_limits<std::uint64_t>::max();

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return s;
}

std::filesystem::path canonical_or_absolute(const std::filesystem::path& p) {
    std::error_code ec;
    auto c = std::filesystem::weakly_canonical(p, ec);
    if (ec) c = std::filesystem::absolute(p, ec);
    return c.lexically_normal();
}

// Case-insensitive on Windows-style file systems; prefix match on path elements.
bool path_within(const std::filesystem::path& child, const std::filesystem::path& parent) {
    auto c = child.begin();
    for (auto p = parent.begin(); p != parent.end(); ++p, ++c) {
        if (p->empty()) continue;
        if (c == child.end()) return false;
        if (upper(c->string()) != upper(p->string())) return false;
    }
    return true;
}

// Original-feeling but independently chosen starter palette (VGA 6-bit).
LevelPalette default_palette() {
    LevelPalette p{};
    const VgaColor base[16] = {
        {0, 0, 0},     {12, 44, 52}, {0, 34, 6},   {44, 46, 52}, {30, 30, 34}, {58, 30, 38},
        {60, 50, 44},  {50, 32, 20}, {22, 22, 24}, {16, 20, 56}, {18, 56, 20}, {48, 50, 54},
        {56, 16, 14},  {58, 40, 58}, {20, 38, 44}, {54, 54, 56},
    };
    for (int i = 0; i < 16; ++i) p[std::size_t(i)] = base[i];
    p[kWallColour] = {58, 40, 30};
    p[kTunnelColour] = {40, 44, 60};
    ray_trace_palette(p);
    return p;
}

} // namespace

bool palette_equal(const LevelPalette& a, const LevelPalette& b) {
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].red != b[i].red || a[i].green != b[i].green || a[i].blue != b[i].blue) return false;
    }
    return true;
}

// ------------------------------------------------------------------ files

std::vector<std::uint8_t> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) throw std::runtime_error("cannot read " + path.string());
    return bytes;
}

void write_file_atomic(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path tmp = path;
    tmp += ".tmp~";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + tmp.string());
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        if (!out) throw std::runtime_error("cannot write " + tmp.string());
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            throw std::runtime_error("cannot replace " + path.string());
        }
    }
}

bool looks_like_distribution(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return false;
    bool marker = false;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        const std::string n = upper(e.path().filename().string());
        if (n == "PACK.JSON" || n == "CAMPAIGN.JSON") return false;  // a map pack
        if (n == "ROADS.LZS" || n == "TREKDAT.LZS" || n == "SKYROADS.EXE" || n == "CONVROAD.EXE") marker = true;
    }
    return marker;
}

// --------------------------------------------------------------- geometry

CellRect CellRect::span(CellPos a, CellPos b) {
    const std::size_t r0 = std::min(a.row, b.row), r1 = std::max(a.row, b.row);
    const std::size_t l0 = std::min(a.lane, b.lane), l1 = std::max(a.lane, b.lane);
    return {r0, l0, r1 - r0 + 1, l1 - l0 + 1};
}

// --------------------------------------------------------------- document

EditorDocument::EditorDocument() : EditorDocument(blank_road()) {}

EditorDocument::EditorDocument(RoadDocument road, DocumentSource source)
    : road_(std::move(road)), source_(std::move(source)) {
    if (source_.kind == DocumentSource::Kind::RoFile) save_path_ = source_.file;
    if (source_.kind == DocumentSource::Kind::Archive && !source_.file.empty()) {
        protect_path(source_.file);
        if (source_.file.has_parent_path()) protect_path(source_.file.parent_path());
    }
    if (!source_.file.empty() && source_.file.has_parent_path() &&
        looks_like_distribution(source_.file.parent_path())) {
        protect_path(source_.file.parent_path());
        if (source_.kind == DocumentSource::Kind::RoFile) save_path_.clear();
    }
}

RoadDocument EditorDocument::blank_road(std::size_t rows) {
    RoadDocument r;
    r.config = {8, 200, 60};
    r.palette = default_palette();
    r.rows.assign(std::max<std::size_t>(1, std::min(rows, kMaxEditorRows)), RoadRow{});
    for (std::size_t i = 0; i < r.rows.size(); ++i) {
        r.rows[i][2] = 3;
        r.rows[i][3] = (i / 4) % 2 ? 4 : 1;
        r.rows[i][4] = 3;
    }
    r.name = "untitled";
    return r;
}

std::uint16_t EditorDocument::cell(std::size_t row, std::size_t lane) const {
    if (row >= road_.rows.size() || lane >= kRoadLanes) return 0;
    return road_.rows[row][lane];
}

// ---- op application / recording

void EditorDocument::apply(const Op& op, bool forward) {
    if (const auto* c = std::get_if<CellOp>(&op)) {
        road_.rows[c->row][c->lane] = forward ? c->after : c->before;
    } else if (const auto* r = std::get_if<RowsOp>(&op)) {
        const auto& remove = forward ? r->removed : r->inserted;
        const auto& insert = forward ? r->inserted : r->removed;
        auto at = road_.rows.begin() + std::ptrdiff_t(r->at);
        at = road_.rows.erase(at, at + std::ptrdiff_t(remove.size()));
        road_.rows.insert(at, insert.begin(), insert.end());
    } else if (const auto* p = std::get_if<PaletteOp>(&op)) {
        road_.palette = forward ? p->after : p->before;
    } else if (const auto* g = std::get_if<ConfigOp>(&op)) {
        road_.config = forward ? g->after : g->before;
    } else if (const auto* n = std::get_if<NameOp>(&op)) {
        road_.name = forward ? n->after : n->before;
    }
    ++revision_;
}

void EditorDocument::record(Op op, const std::string& label, const std::string& coalesce) {
    if (group_depth_ > 0) {
        if (pending_.label.empty()) pending_.label = label;
        if (const auto* c = std::get_if<CellOp>(&op)) {
            const std::size_t key = c->row * 8 + c->lane;
            const auto it = pending_cells_.find(key);
            if (it != pending_cells_.end()) {
                std::get<CellOp>(pending_.ops[it->second]).after = c->after;
                return;
            }
            pending_cells_[key] = pending_.ops.size();
        } else {
            pending_cells_.clear();  // row indices may have shifted
        }
        pending_.ops.push_back(std::move(op));
        return;
    }
    Step s;
    s.label = label;
    s.coalesce = coalesce;
    s.ops.push_back(std::move(op));
    push_step(std::move(s));
}

void EditorDocument::push_step(Step step) {
    if (step.ops.empty()) return;
    redo_.clear();
    if (!step.coalesce.empty() && !undo_.empty() && undo_.back().coalesce == step.coalesce) {
        Step& top = undo_.back();
        // Keep the oldest `before`, take the newest `after` for same-kind ops.
        if (top.ops.size() == 1 && step.ops.size() == 1 && top.ops[0].index() == step.ops[0].index()) {
            if (auto* p = std::get_if<PaletteOp>(&top.ops[0])) {
                p->after = std::get<PaletteOp>(step.ops[0]).after;
            } else if (auto* g = std::get_if<ConfigOp>(&top.ops[0])) {
                g->after = std::get<ConfigOp>(step.ops[0]).after;
            } else if (auto* n = std::get_if<NameOp>(&top.ops[0])) {
                n->after = std::get<NameOp>(step.ops[0]).after;
            } else {
                top.ops.push_back(std::move(step.ops[0]));
            }
        } else {
            for (auto& op : step.ops) top.ops.push_back(std::move(op));
        }
        top.id = next_id_++;
        return;
    }
    step.id = next_id_++;
    undo_.push_back(std::move(step));
    trim_history();
}

void EditorDocument::trim_history() {
    if (undo_.size() <= history_limit_) return;
    const auto drop = std::ptrdiff_t(undo_.size() - history_limit_);
    // The state after the last dropped step becomes the oldest reachable one.
    base_id_ = undo_[std::size_t(drop - 1)].id;
    undo_.erase(undo_.begin(), undo_.begin() + drop);
}

void EditorDocument::begin_group(const std::string& label) {
    if (group_depth_++ == 0) {
        pending_ = Step{};
        pending_.label = label;
        pending_cells_.clear();
    }
}

void EditorDocument::end_group() {
    if (group_depth_ == 0) return;
    if (--group_depth_ == 0) {
        Step s = std::move(pending_);
        pending_ = Step{};
        pending_cells_.clear();
        // A group whose cell ops all ended where they started is a no-op.
        bool changed = false;
        for (const auto& op : s.ops) {
            const auto* c = std::get_if<CellOp>(&op);
            if (!c || c->before != c->after) {
                changed = true;
                break;
            }
        }
        if (changed) push_step(std::move(s));
    }
}

void EditorDocument::cancel_group() {
    if (group_depth_ == 0) return;
    group_depth_ = 0;
    Step s = std::move(pending_);
    pending_ = Step{};
    pending_cells_.clear();
    for (auto it = s.ops.rbegin(); it != s.ops.rend(); ++it) apply(*it, false);
}

bool EditorDocument::undo() {
    if (group_depth_ > 0 || undo_.empty()) return false;
    Step s = std::move(undo_.back());
    undo_.pop_back();
    for (auto it = s.ops.rbegin(); it != s.ops.rend(); ++it) apply(*it, false);
    redo_.push_back(std::move(s));
    return true;
}

bool EditorDocument::redo() {
    if (group_depth_ > 0 || redo_.empty()) return false;
    Step s = std::move(redo_.back());
    redo_.pop_back();
    for (const auto& op : s.ops) apply(op, true);
    s.coalesce.clear();  // never merge new edits into a redone step
    undo_.push_back(std::move(s));
    return true;
}

void EditorDocument::set_history_limit(std::size_t steps) {
    history_limit_ = std::max<std::size_t>(1, steps);
    trim_history();
}

void EditorDocument::clear_history() {
    const bool was_dirty = dirty();
    undo_.clear();
    redo_.clear();
    base_id_ = next_id_++;
    saved_id_ = was_dirty ? kNeverClean : base_id_;
}

bool EditorDocument::dirty() const { return top_id() != saved_id_; }

void EditorDocument::mark_clean() {
    saved_id_ = top_id();
    // Further edits must not merge into the saved step.
    if (!undo_.empty()) undo_.back().coalesce.clear();
}

// ---- cell edits

bool EditorDocument::set_cell_raw(std::size_t row, std::size_t lane, std::uint16_t word, const std::string& label) {
    if (row >= road_.rows.size() || lane >= kRoadLanes) return false;
    const std::uint16_t before = road_.rows[row][lane];
    if (before == word) return true;
    CellOp op{row, lane, before, word};
    apply(op, true);
    record(op, label);
    return true;
}

bool EditorDocument::set_cell(std::size_t row, std::size_t lane, std::uint16_t word) {
    return set_cell_raw(row, lane, word, "set cell");
}

bool EditorDocument::paint(std::size_t row, std::size_t lane, const CellBrush& brush) {
    if (row >= road_.rows.size() || lane >= kRoadLanes) return false;
    return set_cell_raw(row, lane, brush.apply(road_.rows[row][lane]), "paint");
}

std::size_t EditorDocument::fill(const CellRect& rect, const CellBrush& brush) {
    std::size_t changed = 0;
    begin_group("fill");
    for (std::size_t r = rect.row; r < rect.row + rect.rows && r < road_.rows.size(); ++r) {
        for (std::size_t l = rect.lane; l < rect.lane + rect.lanes && l < kRoadLanes; ++l) {
            const std::uint16_t before = road_.rows[r][l];
            set_cell_raw(r, l, brush.apply(before), "fill");
            if (road_.rows[r][l] != before) ++changed;
        }
    }
    end_group();
    return changed;
}

std::size_t EditorDocument::clear(const CellRect& rect) {
    CellBrush erase;
    erase.erase = true;
    begin_group("clear");
    const std::size_t n = fill(rect, erase);
    end_group();
    return n;
}

// ---- clipboard

CellBlock EditorDocument::copy(const CellRect& rect) const {
    CellBlock b;
    b.rows = rect.rows;
    b.lanes = std::min(rect.lanes, rect.lane < kRoadLanes ? kRoadLanes - rect.lane : 0);
    b.cells.reserve(b.rows * b.lanes);
    for (std::size_t r = 0; r < b.rows; ++r) {
        for (std::size_t l = 0; l < b.lanes; ++l) b.cells.push_back(cell(rect.row + r, rect.lane + l));
    }
    if (b.lanes == 0) b.rows = 0;
    return b;
}

CellBlock EditorDocument::cut(const CellRect& rect) {
    clipboard_ = copy(rect);
    begin_group("cut");
    clear(rect);
    end_group();
    return clipboard_;
}

bool EditorDocument::paste(std::size_t row, std::size_t lane, const CellBlock& block, bool skip_empty) {
    if (block.empty() || lane >= kRoadLanes || block.cells.size() < block.rows * block.lanes) return false;
    const std::size_t end = row + block.rows;
    if (end > kMaxEditorRows) return false;
    begin_group("paste");
    if (end > road_.rows.size()) resize_rows(end);
    for (std::size_t r = 0; r < block.rows; ++r) {
        for (std::size_t l = 0; l < block.lanes && lane + l < kRoadLanes; ++l) {
            const std::uint16_t w = block.at(r, l);
            if (skip_empty && w == 0) continue;
            set_cell_raw(row + r, lane + l, w, "paste");
        }
    }
    end_group();
    return true;
}

bool EditorDocument::duplicate_rows(std::size_t first, std::size_t count) {
    if (count == 0 || first >= road_.rows.size()) return false;
    count = std::min(count, road_.rows.size() - first);
    if (road_.rows.size() + count > kMaxEditorRows) return false;
    std::vector<RoadRow> copy(road_.rows.begin() + std::ptrdiff_t(first),
                              road_.rows.begin() + std::ptrdiff_t(first + count));
    return splice_rows(first + count, {}, std::move(copy), "duplicate rows");
}

// ---- rows

bool EditorDocument::splice_rows(std::size_t at, std::vector<RoadRow> removed, std::vector<RoadRow> inserted,
                                 const std::string& label) {
    if (at > road_.rows.size() || at + removed.size() > road_.rows.size()) return false;
    if (removed.empty() && inserted.empty()) return false;
    RowsOp op{at, std::move(removed), std::move(inserted)};
    apply(op, true);
    record(std::move(op), label);
    return true;
}

bool EditorDocument::insert_rows(std::size_t at, std::size_t count) {
    if (count == 0 || at > road_.rows.size() || road_.rows.size() + count > kMaxEditorRows) return false;
    return splice_rows(at, {}, std::vector<RoadRow>(count, RoadRow{}), count == 1 ? "insert row" : "insert rows");
}

bool EditorDocument::delete_rows(std::size_t at, std::size_t count) {
    if (count == 0 || at >= road_.rows.size()) return false;
    count = std::min(count, road_.rows.size() - at);
    std::vector<RoadRow> removed(road_.rows.begin() + std::ptrdiff_t(at),
                                 road_.rows.begin() + std::ptrdiff_t(at + count));
    return splice_rows(at, std::move(removed), {}, count == 1 ? "delete row" : "delete rows");
}

bool EditorDocument::resize_rows(std::size_t count) {
    if (count > kMaxEditorRows) return false;
    if (count > road_.rows.size()) return insert_rows(road_.rows.size(), count - road_.rows.size());
    if (count < road_.rows.size()) return delete_rows(count, road_.rows.size() - count);
    return true;
}

std::size_t EditorDocument::stage_length() const {
    for (std::size_t r = road_.rows.size(); r-- > 0;) {
        for (const auto c : road_.rows[r]) {
            if (c != 0) return r + 1;
        }
    }
    return 1;
}

bool EditorDocument::trim_trailing_empty_rows() {
    const std::size_t len = std::min(stage_length(), road_.rows.size());
    if (len >= road_.rows.size()) return false;
    return delete_rows(len, road_.rows.size() - len);
}

// ---- palette / config

bool EditorDocument::set_palette_entry(std::uint8_t index, VgaColor color, bool derive_shades) {
    if (index >= road_.palette.size()) return false;
    PaletteOp op{road_.palette, road_.palette};
    op.after[index] = {std::uint8_t(color.red & 63u), std::uint8_t(color.green & 63u),
                       std::uint8_t(color.blue & 63u)};
    if (derive_shades) derive_shades_from(op.after, index);
    if (palette_equal(op.after, op.before)) return true;
    apply(op, true);
    record(std::move(op), "palette " + std::to_string(index), "palette:" + std::to_string(index));
    return true;
}

bool EditorDocument::set_palette(const LevelPalette& palette, const std::string& label) {
    PaletteOp op{road_.palette, palette};
    if (palette_equal(op.after, op.before)) return true;
    apply(op, true);
    record(std::move(op), label);
    return true;
}

bool EditorDocument::rederive_all_shades() {
    LevelPalette p = road_.palette;
    ray_trace_palette(p);
    return set_palette(p, "derive shades");
}

bool EditorDocument::set_config(const LevelConfig& config) {
    if (config == road_.config) return true;
    std::string key = "config";
    if (config.gravity != road_.config.gravity && config.fuel_distance == road_.config.fuel_distance &&
        config.oxygen_time == road_.config.oxygen_time) {
        key = "config:gravity";
    } else if (config.gravity == road_.config.gravity && config.fuel_distance != road_.config.fuel_distance &&
               config.oxygen_time == road_.config.oxygen_time) {
        key = "config:fuel";
    } else if (config.gravity == road_.config.gravity && config.fuel_distance == road_.config.fuel_distance) {
        key = "config:oxygen";
    }
    ConfigOp op{road_.config, config};
    apply(op, true);
    const std::string label = key == "config:gravity" ? "gravity" : key == "config:fuel" ? "fuel" :
                              key == "config:oxygen" ? "oxygen" : "level settings";
    record(op, label, key);
    return true;
}

bool EditorDocument::set_gravity(std::uint16_t v) {
    LevelConfig c = road_.config;
    c.gravity = v;
    return set_config(c);
}

bool EditorDocument::set_fuel_distance(std::uint16_t v) {
    LevelConfig c = road_.config;
    c.fuel_distance = v;
    return set_config(c);
}

bool EditorDocument::set_oxygen_time(std::uint16_t v) {
    LevelConfig c = road_.config;
    c.oxygen_time = v;
    return set_config(c);
}

bool EditorDocument::set_name(const std::string& name) {
    if (name == road_.name) return true;
    NameOp op{road_.name, name};
    apply(op, true);
    record(std::move(op), "rename", "name");
    return true;
}

// ---- validation

std::size_t EditorDocument::packed_size() const {
    std::vector<std::uint8_t> cells;
    cells.reserve(road_.rows.size() * kRoadRowBytes);
    for (const auto& row : road_.rows) {
        for (const auto c : row) {
            cells.push_back(std::uint8_t(c));
            cells.push_back(std::uint8_t(c >> 8));
        }
    }
    return kRoadsLevelHeaderBytes + kRoadsCodecHeaderBytes + encode_lzs(cells, kRoadPackWidths).size();
}

std::vector<RoadIssue> EditorDocument::validate(std::size_t* packed_bytes) const {
    if (packed_bytes) *packed_bytes = 0;
    using S = RoadIssue::Severity;
    std::vector<RoadIssue> issues = validate_road(road_);
    const LevelConfig& c = road_.config;
    if (c.gravity < kEditorGravityMin || c.gravity > kEditorGravityMax) {
        issues.push_back({S::Warning, "gravity " + std::to_string(c.gravity) +
                                          " is outside the original editor range 4..20", 0, 0});
    }
    if (c.fuel_distance < kEditorFuelMin || c.fuel_distance > kEditorFuelMax) {
        issues.push_back({S::Warning, "fuel " + std::to_string(c.fuel_distance) +
                                          " is outside the original editor range 1..1000", 0, 0});
    }
    if (c.oxygen_time < kEditorOxygenMin || c.oxygen_time > kEditorOxygenMax) {
        issues.push_back({S::Warning, "oxygen " + std::to_string(c.oxygen_time) +
                                          " is outside the original editor range 1..800", 0, 0});
    }
    std::size_t tunnel_roofs = 0, first_r = 0, first_l = 0;
    for (std::size_t r = 0; r < road_.rows.size(); ++r) {
        for (std::size_t l = 0; l < kRoadLanes; ++l) {
            const std::uint16_t w = road_.rows[r][l];
            if (cell_word_valid(w) && normalized_cell(w) != w) {
                if (tunnel_roofs++ == 0) {
                    first_r = r;
                    first_l = l;
                }
            }
        }
    }
    if (tunnel_roofs) {
        issues.push_back({S::Warning, std::to_string(tunnel_roofs) +
                                          " tunnel cell(s) carry a top colour; ROADS.LZS packing clears it",
                          first_r, first_l});
    }
    if (!road_.rows.empty() && stage_length() < road_.rows.size()) {
        issues.push_back({S::Warning, std::to_string(road_.rows.size() - stage_length()) +
                                          " trailing empty row(s): the original editor saves only up to the last "
                                          "non-empty row",
                          stage_length(), 0});
    }
    // The ship starts at row 3 (kGameplayStart = 3 << 16), mid-lane 3.
    if (road_.rows.size() > 3 && (road_.rows[3][3] & 0xFu) == 0 && (road_.rows[3][3] & 0xF00u) == 0) {
        issues.push_back({S::Warning, "no deck under the start position (row 3, lane 4)", 3, 3});
    }
    bool has_errors = false;
    for (const auto& i : issues) has_errors = has_errors || i.severity == S::Error;
    if (!has_errors && !road_.rows.empty()) {
        const std::size_t packed = packed_size();
        if (packed_bytes) *packed_bytes = packed;
        if (packed + kRoadsDirectoryEntryBytes * 31 > kRoadsArchiveLimit) {
            issues.push_back({S::Error, "packed road is " + std::to_string(packed) +
                                            " bytes: it cannot fit a 64 KiB ROADS.LZS", 0, 0});
        }
    }
    return issues;
}

// ---- files

EditorDocument EditorDocument::load_ro(const std::filesystem::path& path) {
    RoadDocument road = parse_ro(read_file_bytes(path));
    road.name = path.stem().string();
    DocumentSource src;
    src.kind = DocumentSource::Kind::RoFile;
    src.file = path;
    return EditorDocument(std::move(road), src);
}

EditorDocument EditorDocument::from_archive_bytes(const std::vector<std::uint8_t>& archive, std::size_t index,
                                                  const std::filesystem::path& origin) {
    const RoadsArchive a = RoadsArchive::parse(archive);
    if (index >= a.level_count()) throw std::out_of_range("road index is not in the archive");
    RoadDocument road = road_from_decoded(a.decode(index));
    road.name = index == 0 ? std::string("attract road") : "road " + std::to_string(index);
    DocumentSource src;
    src.kind = DocumentSource::Kind::Archive;
    src.file = origin;
    src.archive_index = index;
    return EditorDocument(std::move(road), src);
}

EditorDocument EditorDocument::import_from_archive(const std::filesystem::path& archive, std::size_t index) {
    return from_archive_bytes(read_file_bytes(archive), index, archive);
}

void EditorDocument::protect_path(const std::filesystem::path& path) {
    if (path.empty()) return;
    const auto p = canonical_or_absolute(path);
    for (const auto& q : protected_) {
        if (q == p) return;
    }
    protected_.push_back(p);
}

bool EditorDocument::is_protected(const std::filesystem::path& path) const {
    const auto p = canonical_or_absolute(path);
    for (const auto& q : protected_) {
        if (path_within(p, q)) return true;
    }
    return p.has_parent_path() && looks_like_distribution(p.parent_path());
}

void EditorDocument::save_ro(const std::filesystem::path& path) {
    if (path.empty()) throw std::runtime_error("no save path");
    if (is_protected(path)) {
        throw std::runtime_error("refusing to write original game data: " + path.string());
    }
    write_file_atomic(path, write_ro(road_));
    save_path_ = path;
    if (road_.name.empty() || road_.name == "untitled") road_.name = path.stem().string();
    mark_clean();
}

void EditorDocument::save() {
    if (save_path_.empty()) throw std::runtime_error("document has no save path; use Save As");
    save_ro(save_path_);
}

std::vector<std::uint8_t> EditorDocument::archive_with(const std::vector<std::uint8_t>& base_archive,
                                                       std::size_t index) const {
    std::vector<RoadDocument> roads = decode_roads_archive(base_archive);
    if (index > roads.size()) throw std::out_of_range("road index is past the end of the archive");
    if (index == roads.size()) roads.push_back(road_);
    else roads[index] = road_;
    RoadDocument& placed = roads[index];
    normalize_road_cells(placed);
    std::vector<std::uint8_t> out = build_roads_archive(roads);  // throws past 64 KiB
    return out;
}

void EditorDocument::export_to_archive(const std::filesystem::path& base_archive, std::size_t index,
                                       const std::filesystem::path& out_archive) const {
    if (is_protected(out_archive)) {
        throw std::runtime_error("refusing to write original game data: " + out_archive.string());
    }
    write_file_atomic(out_archive, archive_with(read_file_bytes(base_archive), index));
}

} // namespace skyroads
