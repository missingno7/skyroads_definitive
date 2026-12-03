// Editable road document for the integrated track editor.
//
// Wraps a RoadDocument with the editing operations of the original stage
// editor (original/editor.c) plus modern ones: rectangular selections,
// fill, clipboard, bounded undo/redo with coalesced drag strokes, dirty
// tracking, validation and file I/O. Never overwrites original game data:
// archives are only read, and saves to protected locations are refused.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "road_cell_semantics.hpp"
#include "road_format.hpp"

namespace skyroads {

// 0xFFFF / 14: the most rows a 16-bit decoded road length can describe.
inline constexpr std::size_t kMaxEditorRows = 0xFFFFu / kRoadRowBytes;
inline constexpr std::size_t kRoadsArchiveLimit = 0xFFFFu;

// Original stage editor bounds (editor.c `bound(...)`).
inline constexpr std::uint16_t kEditorGravityMin = 4, kEditorGravityMax = 20;
inline constexpr std::uint16_t kEditorFuelMin = 1, kEditorFuelMax = 1000;
inline constexpr std::uint16_t kEditorOxygenMin = 1, kEditorOxygenMax = 800;

struct CellPos {
    std::size_t row = 0;
    std::size_t lane = 0;
    bool operator==(const CellPos& o) const { return row == o.row && lane == o.lane; }
};

// Inclusive-exclusive rectangle in road coordinates (rows x lanes).
struct CellRect {
    std::size_t row = 0, lane = 0, rows = 0, lanes = 0;

    static CellRect span(CellPos a, CellPos b);  // corners in any order
    static CellRect whole_rows(std::size_t first, std::size_t count) { return {first, 0, count, kRoadLanes}; }
    bool empty() const { return rows == 0 || lanes == 0; }
    bool contains(std::size_t r, std::size_t l) const {
        return r >= row && r < row + rows && l >= lane && l < lane + lanes;
    }
    bool full_width() const { return lane == 0 && lanes == kRoadLanes; }
    bool operator==(const CellRect& o) const {
        return row == o.row && lane == o.lane && rows == o.rows && lanes == o.lanes;
    }
};

struct CellBlock {
    std::size_t rows = 0, lanes = 0;
    std::vector<std::uint16_t> cells;  // row-major, rows x lanes

    bool empty() const { return rows == 0 || lanes == 0; }
    std::uint16_t at(std::size_t r, std::size_t l) const { return cells[r * lanes + l]; }
};

struct DocumentSource {
    enum class Kind { New, RoFile, Archive } kind = Kind::New;
    std::filesystem::path file;     // .RO file or archive the road came from
    std::size_t archive_index = 0;  // for Archive
};

class EditorDocument {
public:
    static constexpr std::size_t kDefaultHistoryLimit = 1000;

    EditorDocument();  // a new blank road (blank_road())
    explicit EditorDocument(RoadDocument road, DocumentSource source = {});

    // A playable starter road: `rows` rows with a three-lane runway, a
    // default ray-traced palette and mid-range config.
    static RoadDocument blank_road(std::size_t rows = 100);

    // ---------------------------------------------------------------- access
    const RoadDocument& road() const { return road_; }
    std::size_t rows() const { return road_.rows.size(); }
    std::uint16_t cell(std::size_t row, std::size_t lane) const;  // 0 outside
    RoadCellFields fields(std::size_t row, std::size_t lane) const { return decode_cell(cell(row, lane)); }
    const DocumentSource& source() const { return source_; }
    // Where Save writes (empty: needs Save As).
    const std::filesystem::path& save_path() const { return save_path_; }
    // Monotonic counter bumped by every change (also undo/redo), for caches.
    std::uint64_t revision() const { return revision_; }

    // ------------------------------------------------------------ cell edits
    // Each call is one undo step unless issued inside begin_group/end_group.
    // Return false (and change nothing) when the target is out of range.
    bool set_cell(std::size_t row, std::size_t lane, std::uint16_t word);
    bool paint(std::size_t row, std::size_t lane, const CellBrush& brush);
    std::size_t fill(const CellRect& rect, const CellBrush& brush);  // cells changed
    std::size_t clear(const CellRect& rect);

    // ------------------------------------------------------------- clipboard
    CellBlock copy(const CellRect& rect) const;  // cells outside the road read 0
    void copy_to_clipboard(const CellRect& rect) { clipboard_ = copy(rect); }
    CellBlock cut(const CellRect& rect);  // copies to the clipboard and clears
    // Pastes with the block's top-left (lowest row, leftmost lane) at
    // (row, lane); grows the road when the block reaches past its end and
    // clips lanes beyond the seventh. skip_empty leaves cells under empty
    // (0) block cells unchanged.
    bool paste(std::size_t row, std::size_t lane, const CellBlock& block, bool skip_empty = false);
    bool paste_clipboard(std::size_t row, std::size_t lane, bool skip_empty = false) {
        return paste(row, lane, clipboard_, skip_empty);
    }
    const CellBlock& clipboard() const { return clipboard_; }
    void set_clipboard(CellBlock block) { clipboard_ = std::move(block); }
    // Inserts a copy of rows [first, first+count) right after them.
    bool duplicate_rows(std::size_t first, std::size_t count);

    // ------------------------------------------------------------------ rows
    // Inserts `count` blank rows before `at` (editor.c Ins, with memmove
    // semantics: the original's overlapping memcpy is undefined behaviour).
    bool insert_rows(std::size_t at, std::size_t count = 1);
    bool delete_rows(std::size_t at, std::size_t count = 1);  // editor.c Del
    bool resize_rows(std::size_t count);
    // editor.c stage_len(): rows up to the last non-empty one (min 1).
    std::size_t stage_length() const;
    bool trim_trailing_empty_rows();

    // -------------------------------------------------------- palette/config
    // derive_shades re-runs editor.c ray_trace() for the shades of a base
    // entry (1..15, 61, 68). Consecutive edits of one entry coalesce.
    bool set_palette_entry(std::uint8_t index, VgaColor color, bool derive_shades = true);
    bool set_palette(const LevelPalette& palette, const std::string& label = "set palette");
    bool rederive_all_shades();  // editor.c ray_trace() over the whole palette
    // Consecutive changes of the same field coalesce into one undo step.
    bool set_config(const LevelConfig& config);
    bool set_gravity(std::uint16_t v);
    bool set_fuel_distance(std::uint16_t v);
    bool set_oxygen_time(std::uint16_t v);
    bool set_name(const std::string& name);

    // --------------------------------------------------------------- history
    // Groups nest; everything between the outermost begin and end is one
    // undo step (drag paints, multi-cell operations).
    void begin_group(const std::string& label);
    void end_group();
    // Drops the open group: its changes are reverted and leave no undo step
    // (a stroke that turned out to be the start of a two-finger gesture).
    void cancel_group();
    bool in_group() const { return group_depth_ > 0; }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    bool undo();
    bool redo();
    std::string undo_label() const { return undo_.empty() ? std::string() : undo_.back().label; }
    std::string redo_label() const { return redo_.empty() ? std::string() : redo_.back().label; }
    std::size_t undo_depth() const { return undo_.size(); }
    std::size_t redo_depth() const { return redo_.size(); }
    void set_history_limit(std::size_t steps);
    std::size_t history_limit() const { return history_limit_; }
    void clear_history();

    bool dirty() const;
    void mark_clean();

    // ------------------------------------------------------------ validation
    // validate_road() plus original-DOS compatibility warnings (editor
    // bounds, 500-row converter buffer, 64 KiB archive, tunnel roofs that
    // convroad clears, trailing empty rows, start position without deck).
    // `packed_bytes` (optional) receives packed_size(), or 0 when the road
    // has errors and was not packed.
    std::vector<RoadIssue> validate(std::size_t* packed_bytes = nullptr) const;
    // Size of this road's ROADS.LZS record (header + LZS stream). Slow on
    // long roads: cache by revision().
    std::size_t packed_size() const;

    // ----------------------------------------------------------------- files
    static EditorDocument load_ro(const std::filesystem::path& path);
    static EditorDocument import_from_archive(const std::filesystem::path& archive, std::size_t index);
    static EditorDocument from_archive_bytes(const std::vector<std::uint8_t>& archive, std::size_t index,
                                             const std::filesystem::path& origin = {});

    // Writes .RO bytes (write_ro) to `path` atomically, then makes it the
    // save path and marks the document clean. Throws when `path` is protected.
    void save_ro(const std::filesystem::path& path);
    void save();  // to save_path(); throws when there is none

    // Returns `base_archive` with road `index` replaced (index == count
    // appends). Throws when the result exceeds 64 KiB.
    std::vector<std::uint8_t> archive_with(const std::vector<std::uint8_t>& base_archive,
                                           std::size_t index) const;
    // Reads `base_archive`, replaces road `index` and writes `out_archive`
    // (never a protected path; base_archive may only be written back when
    // it is not protected).
    void export_to_archive(const std::filesystem::path& base_archive, std::size_t index,
                           const std::filesystem::path& out_archive) const;

    // Locations writes are refused in. Directories protect everything below
    // them. The source of an imported archive and every directory that looks
    // like a game distribution (holds ROADS.LZS, TREKDAT.LZS, SKYROADS.EXE or
    // CONVROAD.EXE) are always protected.
    void protect_path(const std::filesystem::path& path);
    const std::vector<std::filesystem::path>& protected_paths() const { return protected_; }
    bool is_protected(const std::filesystem::path& path) const;

private:
    struct CellOp {
        std::size_t row, lane;
        std::uint16_t before, after;
    };
    struct RowsOp {
        std::size_t at;
        std::vector<RoadRow> removed, inserted;
    };
    struct PaletteOp {
        LevelPalette before, after;
    };
    struct ConfigOp {
        LevelConfig before, after;
    };
    struct NameOp {
        std::string before, after;
    };
    using Op = std::variant<CellOp, RowsOp, PaletteOp, ConfigOp, NameOp>;
    struct Step {
        std::string label;
        std::string coalesce;
        std::vector<Op> ops;
        std::uint64_t id = 0;
    };

    void apply(const Op& op, bool forward);
    void record(Op op, const std::string& label, const std::string& coalesce = {});
    void push_step(Step step);
    bool set_cell_raw(std::size_t row, std::size_t lane, std::uint16_t word, const std::string& label);
    bool splice_rows(std::size_t at, std::vector<RoadRow> removed_check, std::vector<RoadRow> inserted,
                     const std::string& label);
    void trim_history();
    // Id of the step whose result is the current state (base_id_ when the
    // undo stack is empty: the oldest reachable state).
    std::uint64_t top_id() const { return undo_.empty() ? base_id_ : undo_.back().id; }

    RoadDocument road_;
    DocumentSource source_;
    std::filesystem::path save_path_;
    std::vector<std::filesystem::path> protected_;
    CellBlock clipboard_;

    std::vector<Step> undo_, redo_;
    Step pending_;
    std::unordered_map<std::size_t, std::size_t> pending_cells_;  // row*8+lane -> op index
    int group_depth_ = 0;
    std::size_t history_limit_ = kDefaultHistoryLimit;
    std::uint64_t next_id_ = 1;
    std::uint64_t base_id_ = 0;
    std::uint64_t saved_id_ = 0;  // top step id when last saved
    std::uint64_t revision_ = 0;
};

std::vector<std::uint8_t> read_file_bytes(const std::filesystem::path& path);
// Writes via a temporary sibling and rename.
void write_file_atomic(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes);
bool palette_equal(const LevelPalette& a, const LevelPalette& b);
// True for a directory that holds original game data markers (and is not a
// campaign package).
bool looks_like_distribution(const std::filesystem::path& dir);

} // namespace skyroads
