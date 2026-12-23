#pragma once

#include "netdevil/zone/luz/luz_types.h"
#include "netdevil/zone/lvl/lvl_types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace zone_editor {

// A scene of the zone file whose own file is missing or could not be read.
struct UnreadScene {
    uint32_t index = 0;
    std::string filename;
    std::string reason;
    bool exists = false;
};

class ZoneDocument {
public:
    // Throws what the zone file's reader throws; the document keeps what it had then.
    bool load(const std::filesystem::path& luz_path, const std::filesystem::path& res_dir);
    bool load_from_cdclient(const std::string& cdclient_luz_path, const std::filesystem::path& res_dir);
    // Both throw what the writers throw, before any file is written.
    bool save();
    bool save_as(const std::filesystem::path& dir);

    bool is_loaded() const { return loaded_; }
    const std::filesystem::path& luz_path() const { return luz_path_; }
    const std::filesystem::path& res_dir() const { return res_dir_; }

    lu::assets::LuzFile& luz() { return luz_; }
    const lu::assets::LuzFile& luz() const { return luz_; }

    bool has_scene(uint32_t idx) const { return scenes_.count(idx) > 0; }
    lu::assets::LvlFile& scene(uint32_t idx) { return scenes_.at(idx); }
    const lu::assets::LvlFile& scene(uint32_t idx) const { return scenes_.at(idx); }
    uint32_t scene_count() const { return static_cast<uint32_t>(luz_.scenes.size()); }

    // An ID no loaded scene uses. The client turns every ID into one of its own by setting
    // bit 46 (0x103bd4c), so two objects with the same ID would collide.
    uint64_t unused_object_id() const;

    const std::vector<UnreadScene>& unread_scenes() const { return unread_scenes_; }

    void mark_luz_modified() { luz_modified_ = true; }
    void mark_scene_modified(uint32_t idx) { modified_scenes_.insert(idx); }
    bool is_modified() const { return luz_modified_ || !modified_scenes_.empty(); }

private:
    // Where each scene's file belongs. Follows changed file names in the zone file. Throws if
    // two scenes would share a file or a renamed one would replace a file that is not its own.
    std::map<uint32_t, std::filesystem::path> scene_targets() const;

    bool loaded_ = false;
    std::filesystem::path luz_path_;
    std::filesystem::path res_dir_;

    lu::assets::LuzFile luz_;
    std::map<uint32_t, lu::assets::LvlFile> scenes_;
    std::map<uint32_t, std::filesystem::path> scene_paths_;
    std::map<uint32_t, std::string> scene_names_;  // the file names scene_paths_ was made from
    std::map<uint32_t, std::set<std::filesystem::path>> own_files_;  // read or written for a scene
    std::vector<UnreadScene> unread_scenes_;

    bool luz_modified_ = false;
    std::set<uint32_t> modified_scenes_;
};

} // namespace zone_editor
