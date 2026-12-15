// SPDX-License-Identifier: GPL-3.0-or-later
//
// AniList GraphQL client for anime metadata, matching StreamBert's ANILIST_QUERY in api.js: one
// search query carrying titles, description, cover/banner, genres, episodes, relations (SEQUEL
// chain, so multi-season series become an ordered season list, as buildAnilistSeasons does).
//
// Anime metadata language is not localized; descriptions are plain text after clean_anilist().
#pragma once

#include "wnk/net/http.hpp"

#include <string>
#include <vector>

namespace streambert {

struct AniListMedia {
    int id = 0;              // AniList media id (what anime sources' anime routes take)
    std::string title;       // english, else romaji
    std::string title_romaji;
    std::string description;
    std::string cover;       // extraLarge
    std::string banner;
    std::vector<std::string> genres;
    float score = 0;         // averageScore 0..100, scaled to 0..10
    int episodes = 0;
    std::string status;
    int start_year = 0;
    int start_month = 0;
};

// One walked SEQUEL entry (buildAnilistSeasons' output shape).
struct AniListSeason {
    int season_num = 0;
    int id = 0;
    std::string title;
    int episodes = 0;
    int year = 0, month = 0;
};

struct AniListResult {
    bool ok = false;
    wnk::net::NetError error = wnk::net::NetError::None;
    long status = 0;
    std::string bad_data;
    AniListMedia media;
    std::vector<AniListSeason> seasons;  // empty when the SEQUEL chain adds nothing
};

// Strips HTML and attribution lines (cleanAnilistDescription in api.js).
std::string clean_anilist(std::string desc);

// Parses one Media reply (the JSON of `data` -> Media).
bool parse_anilist_media(const std::string &json, AniListMedia *out, std::vector<AniListSeason> *seasons,
                         std::string *why);

// One blocking GraphQL search against https://graphql.anilist.co. Call on a worker.
AniListResult anilist_search(std::shared_ptr<wnk::net::HttpTransport> http, const std::string &title,
                             const wnk::async::CancellationToken &t);

}  // namespace streambert
