// SPDX-License-Identifier: GPL-3.0-or-later
//
// AniList GraphQL client (see anilist.hpp).
#include "anilist.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

namespace streambert {

namespace {

using nlohmann::json;

const char *kCat = "streambert.anilist";
const char *kApi = "https://graphql.anilist.co";

// StreamBert's ANILIST_QUERY, trimmed to the fields the native UI shows and the season walk needs.
const char *kQuery = R"GQL(query ($search: String) {
  Media(search: $search, type: ANIME, sort: SEARCH_MATCH) {
    id
    title { romaji english native }
    description(asHtml: false)
    coverImage { extraLarge }
    bannerImage
    genres
    averageScore
    episodes
    status
    startDate { year month }
    relations {
      edges {
        relationType
        node { id type format episodes startDate { year month } title { romaji english } }
      }
    }
  }
})GQL";

std::string str_or(const json &j, const char *key, const char *fallback = "") {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
}

int int_or(const json &j, const char *key, int fallback = 0) {
    const auto it = j.find(key);
    if (it == j.end()) return fallback;
    if (it->is_number_integer()) return it->get<int>();
    if (it->is_number_float()) return static_cast<int>(it->get<double>());
    return fallback;
}

}  // namespace

std::string clean_anilist(std::string desc) {
    if (desc.empty()) return desc;
    // Split on '<' and drop each tag chunk, as api.js does (immune to malformed tags).
    std::string clean;
    size_t start = 0;
    while (start <= desc.size()) {
        const size_t lt = desc.find('<', start);
        if (lt == std::string::npos) {
            clean += desc.substr(start);
            break;
        }
        clean += desc.substr(start, lt - start);
        const size_t gt = desc.find('>', lt);
        if (gt == std::string::npos) break;
        start = gt + 1;
    }
    size_t pos = clean.find("(Source:");
    if (pos != std::string::npos) clean.resize(pos);
    pos = clean.find("Note:");
    if (pos != std::string::npos) clean.resize(pos);
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '\n' || clean.back() == '\r' ||
                              clean.back() == '\t')) {
        clean.pop_back();
    }
    return clean;
}

bool parse_anilist_media(const std::string &json_text, AniListMedia *out, std::vector<AniListSeason> *seasons,
                         std::string *why) {
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *why = "not a JSON object";
        return false;
    }
    const auto data = j.find("data");
    if (data == j.end() || !data->is_object()) {
        *why = "no data object";
        return false;
    }
    const auto media = data->find("Media");
    if (media == data->end() || !media->is_object() || media->is_null()) {
        *why = "no Media in data";
        return false;
    }
    const json &m = *media;
    AniListMedia &md = *out;
    md.id = int_or(m, "id");
    if (md.id == 0) {
        *why = "no id";
        return false;
    }
    const auto title = m.find("title");
    if (title != m.end() && title->is_object()) {
        md.title_romaji = str_or(*title, "romaji");
        md.title = str_or(*title, "english");
        if (md.title.empty()) md.title = md.title_romaji;
    }
    md.description = clean_anilist(str_or(m, "description"));
    const auto cover = m.find("coverImage");
    if (cover != m.end() && cover->is_object()) md.cover = str_or(*cover, "extraLarge");
    md.banner = str_or(m, "bannerImage");
    const auto genres = m.find("genres");
    if (genres != m.end() && genres->is_array()) {
        for (const auto &g : *genres) {
            if (g.is_string()) md.genres.push_back(g.get<std::string>());
        }
    }
    md.score = static_cast<float>(static_cast<double>(int_or(m, "averageScore")) / 10.0);
    md.episodes = int_or(m, "episodes");
    md.status = str_or(m, "status");
    const auto sd = m.find("startDate");
    if (sd != m.end() && sd->is_object()) {
        md.start_year = int_or(*sd, "year");
        md.start_month = int_or(*sd, "month");
    }
    // The SEQUEL chain: direct TV-format sequels of this entry, sorted by air date with the main
    // entry first in that order, numbered from 1 (buildAnilistSeasons).
    if (seasons != nullptr) {
        struct Entry {
            int id, episodes, year, month;
            std::string title;
        };
        Entry main{md.id, md.episodes, md.start_year != 0 ? md.start_year : 9999, md.start_month, md.title};
        std::vector<Entry> all{main};
        const auto relations = m.find("relations");
        if (relations != m.end() && relations->is_object()) {
            const auto edges = relations->find("edges");
            if (edges != relations->end() && edges->is_array()) {
                for (const auto &e : *edges) {
                    if (!e.is_object()) continue;
                    if (str_or(e, "relationType") != "SEQUEL") continue;
                    const auto node = e.find("node");
                    if (node == e.end() || !node->is_object()) continue;
                    if (str_or(*node, "type") != "ANIME") continue;
                    const std::string format = str_or(*node, "format");
                    if (format != "TV" && format != "TV_SHORT") continue;
                    Entry s;
                    s.id = int_or(*node, "id");
                    s.episodes = int_or(*node, "episodes");
                    const auto nt = node->find("title");
                    if (nt != node->end() && nt->is_object()) {
                        s.title = str_or(*nt, "english");
                        if (s.title.empty()) s.title = str_or(*nt, "romaji");
                    }
                    const auto nsd = node->find("startDate");
                    if (nsd != node->end() && nsd->is_object()) {
                        s.year = int_or(*nsd, "year");
                        s.month = int_or(*nsd, "month");
                    }
                    if (s.year == 0) s.year = 9999;
                    all.push_back(std::move(s));
                }
            }
        }
        std::sort(all.begin(), all.end(), [](const Entry &a, const Entry &b) {
            return a.year != b.year ? a.year < b.year : a.month < b.month;
        });
        seasons->clear();
        int num = 1;
        for (const Entry &e : all) {
            AniListSeason s;
            s.season_num = num++;
            s.id = e.id;
            s.episodes = e.episodes;
            s.year = e.year;
            s.month = e.month;
            s.title = e.title;
            seasons->push_back(std::move(s));
        }
    }
    return true;
}

AniListResult anilist_search(std::shared_ptr<wnk::net::HttpTransport> http, const std::string &title,
                             const wnk::async::CancellationToken &t) {
    AniListResult r;
    if (!http) {
        r.error = wnk::net::NetError::Unsupported;
        return r;
    }
    json body;
    body["query"] = kQuery;
    body["variables"] = json{{"search", title}};
    wnk::net::HttpRequest req;
    req.method = "POST";
    req.url = kApi;
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("Accept", "application/json");
    req.body = body.dump();
    req.timeout_ms = 15000;
    const wnk::net::HttpResponse res = http->perform(req, t);
    r.error = res.error;
    r.status = res.status;
    r.ok = res.ok();
    if (!r.ok) return r;
    if (!parse_anilist_media(res.body, &r.media, &r.seasons, &r.bad_data)) r.ok = false;
    return r;
}

}  // namespace streambert
