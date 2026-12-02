#include "sister_audio/voice_speakers.hpp"
#include "sister_audio/voice_quality.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <iomanip>
#include <sstream>
#include <map>
#include <vector>

using nlohmann::json;
namespace sister_audio {
json speaker_windows(const json& asr) {
    const double duration = asr.at("audio_seconds").get<double>();
    if (!std::isfinite(duration) || duration <= 0 || duration > 3600) {
        throw std::runtime_error("Invalid audio duration");
    }
    if (asr.value("timestamp_granularity", "") != "word") {
        throw std::runtime_error("Word timestamps required");
    }
    json windows = json::array();
    double previous = 0;
    for (const auto& word : asr.at("chunks")) {
        const auto times = word.value("timestamp", json::array());
        json start = nullptr, end = nullptr;
        if (times.is_array() && times.size() == 2 && times[0].is_number() && times[1].is_number()) {
            const auto a = times[0].get<double>(), b = times[1].get<double>();
            if (std::isfinite(a) && std::isfinite(b) && a >= previous && b > a && b <= duration) {
                start = a; end = b; previous = b;
            }
        }
        const auto text = word.value("text", "");
        if (text.empty()) { continue; }
        if (!start.is_null() && !windows.empty() && !windows.back()["end_seconds"].is_null() &&
            start.get<double>() - windows.back()["end_seconds"].get<double>() <= .6 &&
            end.get<double>() - windows.back()["start_seconds"].get<double>() <= 4) {
            windows.back()["text"] = windows.back()["text"].get<std::string>() + text;
            windows.back()["end_seconds"] = end;
        } else {
            windows.push_back({{"text", text}, {"start_seconds", start}, {"end_seconds", end}});
        }
        if (windows.size() > 4000) { throw std::runtime_error("Too many speech windows"); }
    }
    return windows;
}

json match_speakers(const json& windows, const json& features, const json& profiles) {
    // Experimental policy, deliberately distinct from a calibrated identity decision.
    constexpr double minimum_cosine = .86, minimum_margin = .08;
    if (features.at("windows").size() != windows.size() || features.at("references").size() != profiles.size()) {
        throw std::runtime_error("Inconsistent speaker features");
    }
    json result = windows;
    const bool references_usable = std::all_of(features.at("references").begin(), features.at("references").end(),
        [](const auto& reference) { return reference.value("available", false); });
    bool any_window_usable = false;
    const auto group_key = [](const json& profile) {
        const auto name = profile.value("speaker_name", "");
        return name.empty() ? "profile:" + profile.at("profile_id").get<std::string>() : "speaker:" + name;
    };
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto& segment = result[i];
        segment["speaker"] = {{"status", "unidentified"}, {"profile_id", nullptr}, {"label", "Voz não identificada"},
                              {"speaker_id", nullptr}, {"cosine_similarity", nullptr}, {"margin", nullptr}};
        segment["human_review"] = {{"status", "pending"}, {"profile_id", nullptr}, {"label", nullptr}};
        segment["comparison"] = {{"reason", "features_unavailable"}, {"candidates", json::array()}};
        const auto& feature = features.at("windows")[i];
        if (profiles.empty()) { segment["comparison"]["reason"] = "not_requested"; continue; }
        if (!references_usable) { segment["comparison"]["reason"] = "reference_unavailable"; continue; }
        if (segment["start_seconds"].is_null()) { segment["comparison"]["reason"] = "missing_time"; continue; }
        if (segment["end_seconds"].get<double>() - segment["start_seconds"].get<double>() < 1.5) {
            segment["comparison"]["reason"] = "too_short"; continue;
        }
        if (!feature.value("available", false)) { continue; }
        std::vector<std::pair<double, std::size_t>> scores;
        for (std::size_t j = 0; j < profiles.size(); ++j) {
            const auto& reference = features.at("references")[j];
            if (!reference.value("available", false)) { continue; }
            try {
                scores.emplace_back(voice_cosine_similarity(feature.at("embedding").get<std::vector<double>>(),
                                                            reference.at("embedding").get<std::vector<double>>()), j);
            } catch (const std::exception&) { scores.clear(); break; }
        }
        if (scores.empty()) { segment["comparison"]["reason"] = "invalid_features"; continue; }
        any_window_usable = true;
        std::sort(scores.begin(), scores.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        const double best = scores[0].first;
        // Several explicit references of one person must not compete with each
        // other. Compare the best score of each operator-declared speaker.
        const auto best_key = group_key(profiles[scores[0].second]);
        const auto runner = std::find_if(scores.begin() + 1, scores.end(), [&](const auto& score) {
            return group_key(profiles[score.second]) != best_key;
        });
        const double margin = runner != scores.end() ? best - runner->first : 2.;
        auto& speaker = segment["speaker"];
        speaker["cosine_similarity"] = best;
        speaker["margin"] = runner != scores.end() ? json(margin) : json(nullptr);
        for (const auto& [score, index] : scores) {
            segment["comparison"]["candidates"].push_back({{"profile_id", profiles[index].at("profile_id")},
                {"label", profiles[index].at("label")}, {"cosine_similarity", score}});
        }
        segment["comparison"]["reason"] = best < minimum_cosine ? "low_similarity" : "ambiguous";
        if (best >= minimum_cosine && margin >= minimum_margin) {
            const auto& profile = profiles[scores[0].second];
            speaker["status"] = "suggested";
            speaker["profile_id"] = profile.at("profile_id");
            const auto representative = std::find_if(profiles.begin(), profiles.end(), [&](const auto& candidate) {
                return group_key(candidate) == best_key;
            });
            speaker["speaker_id"] = representative->at("profile_id");
            speaker["label"] = profile.value("speaker_name", profile.at("label").get<std::string>());
            segment["comparison"]["reason"] = "suggested";
        }
    }
    json compared = json::array(), reference_comparisons = json::array();
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        compared.push_back({{"profile_id", profiles[i].at("profile_id")}, {"label", profiles[i].at("label")},
                            {"available", features.at("references")[i].value("available", false)}});
        if (profiles[i].contains("speaker_name")) { compared.back()["speaker_name"] = profiles[i].at("speaker_name"); }
        for (std::size_t j = 0; j < i; ++j) {
            if (!features.at("references")[i].value("available", false) ||
                !features.at("references")[j].value("available", false)) { continue; }
            try {
                const auto score = voice_cosine_similarity(features.at("references")[i].at("embedding").get<std::vector<double>>(),
                                                          features.at("references")[j].at("embedding").get<std::vector<double>>());
                reference_comparisons.push_back({{"first_profile_id", profiles[j].at("profile_id")},
                    {"first_label", profiles[j].at("label")}, {"second_profile_id", profiles[i].at("profile_id")},
                    {"second_label", profiles[i].at("label")}, {"cosine_similarity", score}});
            } catch (const std::exception&) { /* Unusable reference already prevents suggestions. */ }
        }
    }
    return {{"schema", "sister.voice-speakers/1.0"}, {"segments", result}, {"available", references_usable && any_window_usable},
            {"compared_profiles", compared},
            {"reference_comparisons", reference_comparisons},
            {"model", features.value("model", "microsoft/wavlm-base-plus-sv")},
            {"revision", features.value("revision", json(nullptr))},
            {"policy", {{"minimum_cosine", minimum_cosine}, {"minimum_margin", minimum_margin},
                         {"pt_br_calibration", false}, {"identity_confirmed", false}}},
            {"limitations", {"Experimental matching of word-aligned windows, not speaker-turn diarization",
                             "Short, mixed or overlapping speech can remain unknown or be misattributed",
                             "Cosine similarity is not a probability of identity; human review is required"}}};
}

json diarize_speakers(const json& segments, const json& features, unsigned expected_speakers) {
    if (expected_speakers > 12) throw std::runtime_error("Invalid expected speaker count");
    if (expected_speakers) {
        // Operator-guided spherical k-means uses all usable windows together,
        // avoiding the arrival-order drift of the automatic online estimate.
        json result = segments;
        if (features.at("windows").size() != result.size()) throw std::runtime_error("Invalid diarization features");
        std::vector<std::vector<double>> vectors;
        std::vector<std::size_t> indices;
        for (std::size_t i = 0; i < result.size(); ++i) {
            auto& s = result[i];
            s["diarization"] = {{"cluster_id", nullptr}, {"label", "Voz não separada"}, {"status", "unavailable"}};
            if (!features["windows"][i].value("available", false) || s["start_seconds"].is_null() ||
                s["end_seconds"].get<double>() - s["start_seconds"].get<double>() < 1.5) continue;
            try {
                auto v = features["windows"][i].at("embedding").get<std::vector<double>>();
                voice_cosine_similarity(v, v);
                if (!vectors.empty() && v.size() != vectors[0].size()) continue;
                double energy = 0;
                for (auto x : v) energy += x*x;
                for (auto& x : v) x /= std::sqrt(energy);
                vectors.push_back(v); indices.push_back(i);
            } catch (const std::exception&) { /* Unusable windows remain unassigned. */ }
        }
        std::vector<std::vector<double>> centers;
        if (!vectors.empty()) centers.push_back(vectors.front());
        while (centers.size() < expected_speakers && centers.size() < vectors.size()) {
            double farthest = 1.; std::size_t chosen = 0;
            for (std::size_t i = 0; i < vectors.size(); ++i) {
                double nearest = -1.;
                for (const auto& c : centers) nearest = std::max(nearest, voice_cosine_similarity(vectors[i], c));
                if (nearest < farthest) { farthest = nearest; chosen = i; }
            }
            if (farthest >= 1. - 1e-8) break; // Do not invent distinct groups from identical evidence.
            centers.push_back(vectors[chosen]);
        }
        std::vector<std::size_t> assignments(vectors.size(), centers.size());
        for (unsigned iteration = 0; iteration < 100 && !centers.empty(); ++iteration) {
            bool changed = false;
            std::vector<std::vector<double>> sums(centers.size(), std::vector<double>(centers[0].size()));
            std::vector<unsigned> counts(centers.size());
            for (std::size_t i = 0; i < vectors.size(); ++i) {
                double best = -2.; std::size_t chosen = 0;
                for (std::size_t j = 0; j < centers.size(); ++j) {
                    const auto score = voice_cosine_similarity(vectors[i], centers[j]);
                    if (score > best) { best = score; chosen = j; }
                }
                changed = changed || assignments[i] != chosen; assignments[i] = chosen; counts[chosen]++;
                for (std::size_t k = 0; k < vectors[i].size(); ++k) sums[chosen][k] += vectors[i][k];
            }
            for (std::size_t j = 0; j < centers.size(); ++j) {
                double energy = 0; for (auto x : sums[j]) energy += x*x;
                if (counts[j] && energy > 1e-12) {
                    for (auto& x : sums[j]) x /= std::sqrt(energy);
                    centers[j] = sums[j];
                }
            }
            if (!changed) break;
        }
        std::map<std::size_t, std::size_t> numbering;
        json descriptions = json::array();
        for (std::size_t i = 0; i < assignments.size(); ++i) {
            const auto assigned = assignments[i]; auto& s = result[indices[i]];
            if (!numbering.contains(assigned)) {
                const auto n = numbering.size(); numbering[assigned] = n;
                descriptions.push_back({{"cluster_id", "voice-" + std::to_string(n+1)}, {"label", "Voz " + std::to_string(n+1)},
                    {"segment_count", 0}, {"start_seconds", s["start_seconds"]}, {"end_seconds", s["end_seconds"]}});
            }
            auto& description = descriptions[numbering[assigned]];
            description["segment_count"] = description["segment_count"].get<unsigned>() + 1;
            description["end_seconds"] = s["end_seconds"];
            s["diarization"] = {{"cluster_id", description["cluster_id"]}, {"label", description["label"]}, {"status", "estimated"}};
        }
        return {{"segments", result}, {"diarization", {{"available", !descriptions.empty()}, {"clusters", descriptions},
            {"method", "operator_guided_spherical_kmeans"}, {"expected_speakers", expected_speakers}, {"count_source", "operator"},
            {"maximum_clusters", 12}, {"pt_br_calibration", false}, {"speaker_turn_boundaries", false}, {"overlapping_speech_separated", false}}}};
    }
    // Experimental online cosine clustering, independent of named references.
    // Mixed/short windows are not reliable speaker turns. Keep this evidence
    // separate from known-voice matching and from human identity corrections.
    constexpr double threshold = .75;
    constexpr std::size_t maximum = 12;
    struct Cluster { std::vector<double> sum; std::size_t count; double start, end; };
    std::vector<Cluster> clusters;
    json result = segments;
    if (features.at("windows").size() != result.size()) { throw std::runtime_error("Invalid diarization features"); }
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto& segment = result[i];
        segment["diarization"] = {{"cluster_id", nullptr}, {"label", "Voz não separada"}, {"status", "unavailable"}};
        const auto& feature = features.at("windows")[i];
        if (!feature.value("available", false) || segment["start_seconds"].is_null() ||
            segment["end_seconds"].get<double>() - segment["start_seconds"].get<double>() < 1.5) { continue; }
        try {
            auto vector = feature.at("embedding").get<std::vector<double>>();
            voice_cosine_similarity(vector, vector); // validate size, energy and finite values
            double norm = 0;
            for (const auto value : vector) { norm += value * value; }
            norm = std::sqrt(norm);
            for (auto& value : vector) { value /= norm; }
            std::size_t chosen = clusters.size();
            double best = threshold;
            for (std::size_t j = 0; j < clusters.size(); ++j) {
                const auto score = voice_cosine_similarity(vector, clusters[j].sum);
                if (score >= best) { chosen = j; best = score; }
            }
            if (chosen == clusters.size()) {
                if (clusters.size() >= maximum) { segment["diarization"]["status"] = "cluster_limit"; continue; }
                clusters.push_back({vector, 0, segment["start_seconds"], segment["end_seconds"]});
            } else {
                for (std::size_t k = 0; k < vector.size(); ++k) { clusters[chosen].sum[k] += vector[k]; }
            }
            auto& cluster = clusters[chosen]; cluster.count++; cluster.end = segment["end_seconds"];
            segment["diarization"] = {{"cluster_id", "voice-" + std::to_string(chosen + 1)},
                {"label", "Voz " + std::to_string(chosen + 1)}, {"status", "estimated"}};
        } catch (const std::exception&) { /* Preserve the transcript when inference features are unusable. */ }
    }
    json descriptions = json::array();
    for (std::size_t i = 0; i < clusters.size(); ++i) {
        descriptions.push_back({{"cluster_id", "voice-" + std::to_string(i + 1)}, {"label", "Voz " + std::to_string(i + 1)},
            {"segment_count", clusters[i].count}, {"start_seconds", clusters[i].start}, {"end_seconds", clusters[i].end}});
    }
    return {{"segments", result}, {"diarization", {{"available", !clusters.empty()}, {"clusters", descriptions},
        {"method", "online_cosine_clustering"}, {"minimum_cosine", threshold}, {"maximum_clusters", maximum},
        {"pt_br_calibration", false}, {"speaker_turn_boundaries", false}, {"overlapping_speech_separated", false}}}};
}

std::string speaker_srt(const json& report) {
    const auto format = [](double seconds) {
        const auto ms = static_cast<long long>(std::llround(seconds * 1000));
        std::ostringstream stream;
        stream << std::setfill('0') << std::setw(2) << ms / 3600000 << ':'
               << std::setw(2) << (ms / 60000) % 60 << ':' << std::setw(2) << (ms / 1000) % 60
               << ',' << std::setw(3) << ms % 1000;
        return stream.str();
    };
    std::ostringstream result;
    unsigned index = 0;
    for (const auto& segment : report.at("segments")) {
        if (segment["start_seconds"].is_null() || segment["end_seconds"].is_null()) { continue; }
        const auto& speaker = segment["speaker"];
        auto label = speaker["status"] == "suggested" ? "Possível: " + speaker["label"].get<std::string>() : "Voz não identificada";
        if (speaker["status"] != "suggested" && segment.contains("diarization") &&
            !segment["diarization"]["cluster_id"].is_null()) {
            label = segment["diarization"]["label"].get<std::string>() + " (não identificada)";
        }
        const auto cluster=segment.value("diarization",json::object()).value("cluster_id",json());
        const auto groups=report.value("group_reviews",json::object());
        if(cluster.is_string()&&groups.contains(cluster.get<std::string>())&&segment["diarization"].value("review_recommended",false))
            label="Possível: "+groups[cluster.get<std::string>()].at("label").get<std::string>()+" (conferir)";
        if(segment.contains("context_suggestion"))
            label="Possível: "+segment["context_suggestion"].at("label").get<std::string>()+" (continuidade; conferir)";
        if(!report.value("reference_identification",json::object()).value("stale",false)&&segment.contains("reference_identity")&&segment["reference_identity"]["status"]=="suggested")label="Possível: "+segment["reference_identity"]["label"].get<std::string>();
        std::string text=segment["text"].get<std::string>();
        if(segment.contains("human_review")&&segment["human_review"].value("status",std::string("pending"))!="pending") {
            const auto& review=segment["human_review"];
            label=review.value("label",std::string("Voz não identificada"));
            if(review.contains("parts")) {
                text.clear();for(const auto& part:review["parts"]) {if(!text.empty())text+=' ';text+=part["label"].get<std::string>()+": "+part["text"].get<std::string>();}
                label.clear();
            }
        }
        std::replace(label.begin(), label.end(), '\n', ' ');
        std::replace(label.begin(), label.end(), '\r', ' ');
        result << ++index << '\n' << format(segment["start_seconds"]) << " --> " << format(segment["end_seconds"])
               << '\n' << (label.empty() ? "" : label+": ") << text << "\n\n";
    }
    return result.str();
}
}
