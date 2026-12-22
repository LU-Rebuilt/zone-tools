#include "zone_document.h"
#include "path_resolve.h"

#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/luz/luz_writer.h"
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace zone_editor {

static std::vector<uint8_t> read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static bool write_file(const fs::path& path, const std::vector<uint8_t>& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
    out.close();  // a full disk can show up only here
    return !out.fail();
}

bool ZoneDocument::load_from_cdclient(const std::string& cdclient_luz_path, const fs::path& res_dir) {
    fs::path maps_dir = res_dir / "maps";
    fs::path resolved = zone_tools::resolve_case_insensitive(maps_dir, cdclient_luz_path);
    return load(resolved, res_dir);
}

bool ZoneDocument::load(const fs::path& luz_path, const fs::path& res_dir) {
    auto luz_data = read_file(luz_path);
    if (luz_data.empty()) return false;

    // Read into a new document, so that a file that cannot be read leaves this one as it is.
    ZoneDocument doc;
    doc.luz_path_ = luz_path;
    doc.res_dir_ = res_dir;
    doc.luz_ = lu::assets::luz_parse(luz_data);

    fs::path luz_dir = luz_path.parent_path();

    for (uint32_t i = 0; i < static_cast<uint32_t>(doc.luz_.scenes.size()); ++i) {
        const std::string& filename = doc.luz_.scenes[i].filename;
        if (filename.empty()) continue;  // zone files before version 30 name no scene files

        fs::path scene_path = zone_tools::resolve_case_insensitive(luz_dir, filename);
        doc.scene_paths_[i] = scene_path;
        doc.scene_names_[i] = filename;

        if (!fs::exists(scene_path)) {
            doc.unread_scenes_.push_back({i, filename, "file not found", false});
            continue;
        }

        try {
            doc.scenes_[i] = lu::assets::lvl_parse(read_file(scene_path));
        } catch (const std::exception& e) {
            doc.unread_scenes_.push_back({i, filename, e.what(), true});
        }
    }

    doc.loaded_ = true;
    *this = std::move(doc);
    return true;
}

uint64_t ZoneDocument::unused_object_id() const {
    constexpr uint64_t kSceneObject = uint64_t(1) << 46;
    uint64_t highest = 0;
    for (const auto& [idx, scene] : scenes_)
        for (const auto& object : scene.objects) highest = std::max(highest, object.object_id & ~kSceneObject);
    return highest + 1;
}

fs::path ZoneDocument::scene_target(uint32_t idx) const {
    const fs::path& now = scene_paths_.at(idx);
    if (!scenes_.count(idx) || idx >= luz_.scenes.size() || luz_.scenes[idx].filename == scene_names_.at(idx)) return now;
    std::string name = luz_.scenes[idx].filename;
    std::replace(name.begin(), name.end(), '\\', '/');
    const fs::path target = luz_path_.parent_path() / name;
    if (name.empty() || (fs::exists(target) && !(fs::exists(now) && fs::equivalent(target, now))))
        throw std::runtime_error("Scene " + std::to_string(idx) + " cannot be renamed to \"" + name + "\": " +
                                 (name.empty() ? "the name is empty." : "that file already exists."));
    return target;
}

bool ZoneDocument::save() {
    if (!loaded_) return false;

    // A renamed scene is written under its new name. Its old file stays.
    std::map<uint32_t, fs::path> targets;
    for (const auto& [idx, path] : scene_paths_) {
        targets[idx] = scene_target(idx);
        if (targets[idx] != path) modified_scenes_.insert(idx);
    }

    // Build every file before writing the first: the writers throw for data they cannot store.
    std::vector<uint8_t> luz_data;
    if (luz_modified_) luz_data = lu::assets::luz_write(luz_);
    std::map<uint32_t, std::vector<uint8_t>> scene_data;
    for (uint32_t idx : modified_scenes_) {
        if (!scenes_.count(idx) || !scene_paths_.count(idx)) continue;
        scene_data[idx] = lu::assets::lvl_write(scenes_.at(idx));
    }

    if (luz_modified_) {
        if (!write_file(luz_path_, luz_data)) return false;
        luz_modified_ = false;
    }
    for (auto& [idx, data] : scene_data) {
        if (!write_file(targets.at(idx), data)) return false;
        scene_paths_[idx] = targets.at(idx);
        scene_names_[idx] = luz_.scenes.at(idx).filename;
    }
    modified_scenes_.clear();
    return true;
}

bool ZoneDocument::save_as(const fs::path& dir) {
    if (!loaded_) return false;

    auto new_scene_path = [&](uint32_t idx) {
        return dir / fs::relative(scene_target(idx), luz_path_.parent_path());
    };

    auto luz_data = lu::assets::luz_write(luz_);
    std::map<uint32_t, std::vector<uint8_t>> scene_data;
    for (auto& [idx, scene] : scenes_) {
        if (scene_paths_.count(idx)) scene_data[idx] = lu::assets::lvl_write(scene);
    }
    // A scene that could not be read goes along as it is.
    for (auto& unread : unread_scenes_) {
        if (unread.exists) scene_data[unread.index] = read_file(scene_paths_.at(unread.index));
    }

    if (!write_file(dir / luz_path_.filename(), luz_data)) return false;
    for (auto& [idx, data] : scene_data) {
        if (!write_file(new_scene_path(idx), data)) return false;
    }

    return true;
}

} // namespace zone_editor
