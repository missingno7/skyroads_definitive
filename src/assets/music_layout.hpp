// Which MUZAX songs an edition plays in its menus and on its roads.
//
// The choice is compiled into each executable, not stored in MUZAX.LZS:
// main_menu() and gomenu() call play_song(menu), and sky2.c picks a road's
// song as play_song(first + rnd() % count). Read from every executable
// (tools/edition_code_diff.py; docs/accuracy/editions.md section 4.1):
//
//   menu 2, roads 1 + rnd() % 9   1993 English, German full, German CD,
//                                  German demo, coin-op
//   menu 1, roads 2 + rnd() % 12  English and German Xmas, French, Sony
//                                  English and German, Xmas shareware
//   menu 1, roads 2 + rnd() % 6   1992 Cosmonaut 2 beta
//
// So the German builds play songs 1..9 of their fourteen-song archive, and
// the beta plays songs 2..7 of its eight.
#pragma once

#include <cstddef>
#include <cstdint>

namespace skyroads {

struct MusicLayout {
    std::uint16_t menu_song = 1;
    std::uint16_t first_road_song = 2;
    std::uint16_t road_songs = 12;

    bool operator==(const MusicLayout& o) const {
        return menu_song == o.menu_song && first_road_song == o.first_road_song &&
               road_songs == o.road_songs;
    }
    bool operator!=(const MusicLayout& o) const { return !(*this == o); }

    // Every song it names is in an archive of `song_count` songs.
    bool fits(std::size_t song_count) const {
        return road_songs > 0 && menu_song < song_count &&
               std::size_t(first_road_song) + road_songs <= song_count;
    }
};

inline constexpr MusicLayout kMusicLayout1993{2, 1, 9};
inline constexpr MusicLayout kMusicLayoutXmas{1, 2, 12};
inline constexpr MusicLayout kMusicLayoutBeta{1, 2, 6};

// For data no known executable belongs to: the layout of the builds that
// shipped an archive of this size (ten songs: 1993; fourteen: the Xmas-era
// builds; eight: the beta).
inline MusicLayout music_layout_for_song_count(std::size_t song_count) {
    if (song_count == 8) return kMusicLayoutBeta;
    if (song_count == 10) return kMusicLayout1993;
    return kMusicLayoutXmas;
}

} // namespace skyroads
