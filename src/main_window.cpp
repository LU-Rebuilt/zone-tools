#include "main_window.h"
#include "zone_undo_commands.h"
#include "file_browser.h"

#include "netdevil/zone/luz/luz_json.h"
#include "netdevil/zone/lvl/lvl_json.h"

#include <QMenuBar>
#include <QMenu>
#include <QSplitter>
#include <QMessageBox>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QFileDialog>
#include <QStatusBar>
#include <QUndoView>
#include <QVBoxLayout>
#include <QWidget>

#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <QCloseEvent>

namespace zone_editor {

// Proxy model that keeps parent nodes visible when any descendant matches the filter.
class TreeFilterProxy : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool filterAcceptsRow(int source_row, const QModelIndex& source_parent) const override {
        if (filterRegularExpression().pattern().isEmpty()) return true;
        QModelIndex idx = sourceModel()->index(source_row, 0, source_parent);
        if (matches(idx)) return true;
        return has_matching_child(idx);
    }

private:
    bool matches(const QModelIndex& idx) const {
        // Check both columns (name and summary)
        for (int col = 0; col < sourceModel()->columnCount(idx.parent()); ++col) {
            QModelIndex ci = sourceModel()->index(idx.row(), col, idx.parent());
            if (ci.data().toString().contains(filterRegularExpression())) return true;
        }
        return false;
    }

    bool has_matching_child(const QModelIndex& parent) const {
        int rows = sourceModel()->rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            QModelIndex child = sourceModel()->index(r, 0, parent);
            if (matches(child) || has_matching_child(child)) return true;
        }
        return false;
    }
};

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("LU Zone Editor");
    resize(1400, 800);

    // Undo stack
    undo_stack_ = new QUndoStack(this);

    // Menu bar
    auto* file_menu = menuBar()->addMenu("&File");
    file_menu->addAction("&Open Client...", Qt::CTRL | Qt::Key_O, this, &MainWindow::on_open_client);
    file_menu->addSeparator();
    file_menu->addAction("&Save", Qt::CTRL | Qt::Key_S, this, &MainWindow::on_save);
    file_menu->addAction("Save &As...", Qt::CTRL | Qt::SHIFT | Qt::Key_S, this, &MainWindow::on_save_as);
    file_menu->addSeparator();
    file_menu->addAction("&Export to JSON...", Qt::CTRL | Qt::Key_E, this, &MainWindow::on_export_json);
    file_menu->addAction("&Import from JSON...", Qt::CTRL | Qt::Key_I, this, &MainWindow::on_import_json);
    file_menu->addSeparator();
    file_menu->addAction("&Quit", Qt::CTRL | Qt::Key_Q, this, &QWidget::close);

    auto* edit_menu = menuBar()->addMenu("&Edit");
    auto* undo_action = undo_stack_->createUndoAction(this, "&Undo");
    undo_action->setShortcut(QKeySequence::Undo);
    edit_menu->addAction(undo_action);
    auto* redo_action = undo_stack_->createRedoAction(this, "&Redo");
    redo_action->setShortcut(QKeySequence::Redo);
    edit_menu->addAction(redo_action);
    edit_menu->addSeparator();

    // Edit history dock
    undo_view_ = new QUndoView(undo_stack_);
    undo_view_->setEmptyLabel("<no changes>");
    undo_dock_ = new QDockWidget("Edit History", this);
    undo_dock_->setWidget(undo_view_);
    addDockWidget(Qt::RightDockWidgetArea, undo_dock_);
    edit_menu->addAction(undo_dock_->toggleViewAction());

    // Layout: 3-way horizontal splitter
    auto* splitter = new QSplitter(Qt::Horizontal);
    setCentralWidget(splitter);

    // Left: zone list
    zone_list_ = new ZoneListPanel;
    splitter->addWidget(zone_list_);

    // Center: search box + tree view
    tree_model_ = new ZoneTreeModel(this);
    tree_proxy_ = new TreeFilterProxy(this);
    tree_proxy_->setSourceModel(tree_model_);
    tree_proxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    tree_proxy_->setFilterKeyColumn(-1); // handled by custom filterAcceptsRow

    search_box_ = new QLineEdit;
    search_box_->setPlaceholderText("Search zone...");
    search_box_->setClearButtonEnabled(true);

    tree_view_ = new QTreeView;
    tree_view_->setModel(tree_proxy_);
    tree_view_->setHeaderHidden(false);
    tree_view_->setAlternatingRowColors(true);
    tree_view_->setContextMenuPolicy(Qt::CustomContextMenu);

    auto* center = new QWidget;
    auto* center_layout = new QVBoxLayout(center);
    center_layout->setContentsMargins(0, 0, 0, 0);
    center_layout->setSpacing(2);
    center_layout->addWidget(search_box_);
    center_layout->addWidget(tree_view_);
    splitter->addWidget(center);

    // Right: properties
    properties_ = new PropertiesPanel;
    properties_->set_undo_stack(undo_stack_);
    splitter->addWidget(properties_);

    splitter->setSizes({250, 600, 400});

    // Connections
    connect(zone_list_, &ZoneListPanel::zone_selected, this, &MainWindow::on_zone_selected);
    connect(tree_view_->selectionModel(), &QItemSelectionModel::currentChanged,
            this, &MainWindow::on_tree_selection_changed);
    connect(properties_, &PropertiesPanel::data_changed, this, [this]() {
        rebuild_tree();
        update_title();
    });
    connect(tree_view_, &QTreeView::customContextMenuRequested, this, &MainWindow::on_tree_context_menu);
    connect(search_box_, &QLineEdit::textChanged, this, [this](const QString& text) {
        tree_proxy_->setFilterFixedString(text);
        if (!text.isEmpty()) tree_view_->expandAll();
    });

    statusBar()->showMessage("Open a client directory to get started.");
}

// Rebuild after an edit, with the same nodes open and the same one selected. Nodes are known
// by their place in the tree, since an edit can change their name.
void MainWindow::rebuild_tree() {
    std::vector<std::vector<int>> open;
    auto path_of = [](QModelIndex i) {
        std::vector<int> path;
        for (; i.isValid(); i = i.parent()) path.insert(path.begin(), i.row());
        return path;
    };
    std::function<void(const QModelIndex&)> collect = [&](const QModelIndex& parent) {
        for (int r = 0; r < tree_proxy_->rowCount(parent); ++r) {
            const QModelIndex i = tree_proxy_->index(r, 0, parent);
            if (!tree_view_->isExpanded(i)) continue;
            open.push_back(path_of(i));
            collect(i);
        }
    };
    collect({});
    const auto current = path_of(tree_view_->currentIndex());
    const int scroll = tree_view_->verticalScrollBar()->value();

    // The properties shown stay: they belong to the node that is selected again.
    const QSignalBlocker block(tree_view_->selectionModel());
    tree_model_->rebuild();
    auto find = [&](const std::vector<int>& path) {
        QModelIndex i;
        for (int row : path) {
            i = tree_proxy_->index(row, 0, i);
            if (!i.isValid()) break;
        }
        return i;
    };
    for (const auto& path : open)
        if (const QModelIndex i = find(path); i.isValid()) tree_view_->expand(i);
    if (!search_box_->text().isEmpty()) tree_view_->expandAll();
    if (const QModelIndex i = find(current); i.isValid() && !current.empty()) tree_view_->setCurrentIndex(i);
    tree_view_->verticalScrollBar()->setValue(scroll);
    tree_view_->viewport()->update();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    event->setAccepted(may_drop_changes());
}

// Asks what to do with unsaved changes. False: the user cancelled, or saving failed.
bool MainWindow::may_drop_changes() {
    properties_->commit_pending();
    if (!doc_.is_modified()) return true;
    auto result = QMessageBox::question(this, "Unsaved Changes",
        "There are unsaved changes. Save them first?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (result == QMessageBox::Save) return save();
    return result == QMessageBox::Discard;
}

QString MainWindow::unread_scene_list() const {
    QString list;
    for (auto& s : doc_.unread_scenes()) {
        list += QString("\n- scene %1, %2: %3").arg(s.index)
            .arg(QString::fromStdString(s.filename), QString::fromStdString(s.reason));
    }
    return list;
}

void MainWindow::open_client_dir(const std::string& path) {
    if (!may_drop_changes()) return;
    if (!client_.open(path)) {
        QMessageBox::critical(this, "Error",
            QString("Failed to open client at %1.\n"
                    "No zones or database found. Make sure this is a LEGO Universe client directory.")
            .arg(QString::fromStdString(path)));
        return;
    }

    QSettings settings;
    settings.setValue("last_client_dir", QString::fromStdString(path));

    zone_list_->set_context(&client_);
    tree_model_->set_document(nullptr);
    undo_stack_->clear();
    doc_ = ZoneDocument{};
    current_zone_id_ = -1;
    properties_->set_client_context(&client_);
    properties_->clear();

    statusBar()->showMessage(
        QString("Loaded %1 zones from %2")
        .arg(client_.zones().size())
        .arg(QString::fromStdString(path)));

    update_title();
}

void MainWindow::on_open_client() {
    QSettings settings;
    QString last = settings.value("last_client_dir").toString();

    QString dir = QFileDialog::getExistingDirectory(this, "Open Client Directory", last);
    if (dir.isEmpty()) return;

    open_client_dir(dir.toStdString());
}

void MainWindow::on_save() {
    save();
}

bool MainWindow::save() {
    if (!doc_.is_loaded()) return false;
    properties_->commit_pending();
    QString error = "A file could not be written.";
    bool ok = false;
    try {
        ok = doc_.save();
    } catch (const std::exception& e) {
        error = e.what();
    }
    update_title();
    if (ok) {
        statusBar()->showMessage("Saved.");
    } else {
        QMessageBox::critical(this, "Error", "Failed to save zone files.\n" + error);
    }
    return ok;
}

void MainWindow::on_save_as() {
    if (!doc_.is_loaded()) return;
    properties_->commit_pending();
    if (!doc_.unread_scenes().empty()) {
        auto result = QMessageBox::warning(this, "Unread Scenes",
            "These scenes could not be read. Their files are copied unchanged; "
            "missing files will be missing in the copy too." + unread_scene_list() +
            "\n\nSave anyway?",
            QMessageBox::Save | QMessageBox::Cancel);
        if (result != QMessageBox::Save) return;
    }
    QString dir = QFileDialog::getExistingDirectory(this, "Save Zone To Directory");
    if (dir.isEmpty()) return;
    QString error = "A file could not be written.";
    try {
        if (doc_.save_as(dir.toStdString())) {
            statusBar()->showMessage("Saved to " + dir);
            return;
        }
    } catch (const std::exception& e) {
        error = e.what();
    }
    QMessageBox::critical(this, "Error", "Failed to save zone files.\n" + error);
}

void MainWindow::on_zone_selected(int zone_id, const QString& luz_path) {
    if (!may_drop_changes()) {
        zone_list_->select_zone(current_zone_id_);
        return;
    }

    QString error = "The zone file is missing or empty.";
    bool ok = false;
    try {
        ok = doc_.load_from_cdclient(luz_path.toStdString(), client_.res_dir());
    } catch (const std::exception& e) {
        error = e.what();
    }
    if (!ok) {
        zone_list_->select_zone(current_zone_id_);
        QMessageBox::critical(this, "Error",
            QString("Failed to load zone %1.\n%2").arg(zone_id).arg(error));
        return;
    }
    current_zone_id_ = zone_id;
    undo_stack_->clear();

    tree_model_->set_document(&doc_, &client_);
    properties_->clear();

    tree_view_->expandToDepth(1);

    statusBar()->showMessage(
        QString("Zone %1: %2 scenes, %3 paths")
        .arg(zone_id)
        .arg(doc_.scene_count())
        .arg(doc_.luz().paths.size()));

    update_title();

    if (!doc_.unread_scenes().empty()) {
        QMessageBox::warning(this, "Unread Scenes",
            "These scenes could not be read. They are not shown and cannot be edited. "
            "Save leaves their files alone; a JSON export will not have them." + unread_scene_list());
    }
}

void MainWindow::on_tree_selection_changed() {
    auto proxy_idx = tree_view_->currentIndex();
    if (!proxy_idx.isValid()) {
        properties_->clear();
        return;
    }
    auto* node = tree_model_->node_at(tree_proxy_->mapToSource(proxy_idx));
    properties_->show_node(node, &doc_);
}

void MainWindow::update_title() {
    QString title = "LU Zone Editor";
    if (doc_.is_loaded()) {
        title += " - " + QString::fromStdString(doc_.luz_path().filename().string());
        if (doc_.is_modified()) title += " *";
    }
    setWindowTitle(title);
}

void MainWindow::on_export_json() {
    if (!doc_.is_loaded()) return;
    properties_->commit_pending();
    if (!doc_.unread_scenes().empty()) {
        auto result = QMessageBox::warning(this, "Unread Scenes",
            "These scenes could not be read and will NOT be in the JSON file:" +
            unread_scene_list() + "\n\nExport the rest?",
            QMessageBox::Yes | QMessageBox::Cancel);
        if (result != QMessageBox::Yes) return;
    }

    QString path = QFileDialog::getSaveFileName(this, "Export Zone to JSON", {},
        "JSON Files (*.json);;All Files (*)");
    if (path.isEmpty()) return;

    try {
        nlohmann::json j;
        j["luz"] = doc_.luz();

        nlohmann::json scenes_json = nlohmann::json::object();
        for (uint32_t i = 0; i < doc_.scene_count(); ++i) {
            if (doc_.has_scene(i)) {
                scenes_json[std::to_string(i)] = doc_.scene(i);
            }
        }
        j["scenes"] = scenes_json;

        const std::string text = j.dump(2);
        std::ofstream out(path.toStdString());
        if (!out) throw std::runtime_error("cannot write file");
        out << text << '\n';
        out.close();
        if (out.fail()) throw std::runtime_error("cannot write file");

        statusBar()->showMessage("Exported to " + path);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, "Export Error", e.what());
    }
}

void MainWindow::on_import_json() {
    if (!doc_.is_loaded()) {
        QMessageBox::information(this, "Import", "Load a zone first, then import JSON to overwrite it.");
        return;
    }
    if (!may_drop_changes()) return;

    QString path = QFileDialog::getOpenFileName(this, "Import Zone from JSON", {},
        "JSON Files (*.json);;All Files (*)");
    if (path.isEmpty()) return;

    try {
        std::ifstream in(path.toStdString());
        if (!in) throw std::runtime_error("cannot open file");

        nlohmann::json j;
        in >> j;

        // Read everything first: an error must not leave half of the import behind.
        std::optional<lu::assets::LuzFile> luz;
        std::map<uint32_t, lu::assets::LvlFile> scenes;
        QStringList skipped;
        if (j.contains("luz")) luz = j.at("luz").get<lu::assets::LuzFile>();
        if (j.contains("scenes")) {
            for (auto& [key, val] : j.at("scenes").items()) {
                uint32_t idx = std::stoul(key);
                if (doc_.has_scene(idx)) scenes[idx] = val.get<lu::assets::LvlFile>();
                else skipped << QString::fromStdString(key);
            }
        }
        if (!skipped.isEmpty()) {
            auto result = QMessageBox::warning(this, "Import",
                "The loaded zone has no readable scene for these scenes of the JSON file. "
                "They will NOT be imported: " + skipped.join(", ") + "\n\nImport the rest?",
                QMessageBox::Yes | QMessageBox::Cancel);
            if (result != QMessageBox::Yes) return;
        }

        if (luz && luz->scenes.size() < doc_.scene_count()) {
            auto result = QMessageBox::warning(this, "Import",
                QString("The JSON file has %1 scenes and the loaded zone %2. The scenes beyond are no longer part of the "
                        "zone, and their files are left as they are.\n\nImport it?").arg(luz->scenes.size()).arg(doc_.scene_count()),
                QMessageBox::Yes | QMessageBox::Cancel);
            if (result != QMessageBox::Yes) return;
        }
        // "Discard" means the edits: scenes the JSON does not have come from their files again.
        if (doc_.is_modified()) {
            const auto zone = doc_.luz_path();
            doc_.load(zone, doc_.res_dir());
        }

        if (luz) {
            doc_.luz() = std::move(*luz);
            doc_.mark_luz_modified();
        }
        for (auto& [idx, scene] : scenes) {
            doc_.scene(idx) = std::move(scene);
            doc_.mark_scene_modified(idx);
        }

        undo_stack_->clear();
        tree_model_->set_document(&doc_, &client_);
        properties_->clear();
        update_title();
        statusBar()->showMessage("Imported from " + path);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, "Import Error", e.what());
    }
}

void MainWindow::on_tree_context_menu(const QPoint& pos) {
    auto proxy_idx = tree_view_->indexAt(pos);
    if (!proxy_idx.isValid() || !doc_.is_loaded()) return;

    auto* node = tree_model_->node_at(tree_proxy_->mapToSource(proxy_idx));
    if (!node) return;

    auto refresh = [this]() {
        rebuild_tree();
        on_tree_selection_changed();
        update_title();
    };

    QMenu menu;

    if (node->type == NodeType::ObjectsGroup && node->scene_index >= 0) {
        int si = node->scene_index;
        menu.addAction("Add Object", [=, this]() {
            lu::assets::LvlObject obj{};
            obj.object_id = doc_.unused_object_id();
            obj.lot = 1;
            obj.scale = 1.0f;
            auto& objs = doc_.scene(si).objects;
            objs.push_back(obj);
            doc_.mark_scene_modified(si);
            undo_stack_->push(new AddObjectCmd(
                "Add Object",
                [this, si]() -> std::vector<lu::assets::LvlObject>& { return doc_.scene(si).objects; },
                obj, static_cast<int>(objs.size()) - 1,
                [this, si]() { doc_.mark_scene_modified(si); }, refresh));
            refresh();
        });
    }

    if (node->type == NodeType::Object && node->scene_index >= 0) {
        int si = node->scene_index;
        int oi = node->index;
        menu.addAction("Remove Object", [=, this]() {
            undo_stack_->push(new RemoveObjectCmd(
                "Remove Object",
                [this, si]() -> std::vector<lu::assets::LvlObject>& { return doc_.scene(si).objects; },
                oi,
                [this, si]() { doc_.mark_scene_modified(si); }, refresh));
            doc_.scene(si).objects.erase(doc_.scene(si).objects.begin() + oi);
            doc_.mark_scene_modified(si);
            refresh();
        });
    }

    if (node->type == NodeType::PathsGroup) {
        menu.addAction("Add Path", [=, this]() {
            lu::assets::LuzPath path{};
            path.path_version = 18;
            path.name = "new_path";
            auto& paths = doc_.luz().paths;
            paths.push_back(path);
            doc_.mark_luz_modified();
            undo_stack_->push(new AddPathCmd(
                "Add Path",
                [this]() -> std::vector<lu::assets::LuzPath>& { return doc_.luz().paths; },
                path, static_cast<int>(paths.size()) - 1,
                [this]() { doc_.mark_luz_modified(); }, refresh));
            refresh();
        });
    }

    if (node->type == NodeType::Path) {
        int pi = node->index;
        menu.addAction("Remove Path", [=, this]() {
            undo_stack_->push(new RemovePathCmd(
                "Remove Path",
                [this]() -> std::vector<lu::assets::LuzPath>& { return doc_.luz().paths; },
                pi,
                [this]() { doc_.mark_luz_modified(); }, refresh));
            doc_.luz().paths.erase(doc_.luz().paths.begin() + pi);
            doc_.mark_luz_modified();
            refresh();
        });
    }

    if (node->type == NodeType::WaypointsGroup && node->path_index >= 0) {
        int pi = node->path_index;
        menu.addAction("Add Waypoint", [=, this]() {
            lu::assets::LuzWaypoint wp{};
            auto& wps = doc_.luz().paths[pi].waypoints;
            wps.push_back(wp);
            doc_.mark_luz_modified();
            undo_stack_->push(new AddWaypointCmd(
                "Add Waypoint",
                [this, pi]() -> std::vector<lu::assets::LuzWaypoint>& { return doc_.luz().paths[pi].waypoints; },
                wp, static_cast<int>(wps.size()) - 1,
                [this]() { doc_.mark_luz_modified(); }, refresh));
            refresh();
        });
    }

    if (node->type == NodeType::Waypoint && node->path_index >= 0) {
        int pi = node->path_index;
        int wi = node->index;
        menu.addAction("Remove Waypoint", [=, this]() {
            undo_stack_->push(new RemoveWaypointCmd(
                "Remove Waypoint",
                [this, pi]() -> std::vector<lu::assets::LuzWaypoint>& { return doc_.luz().paths[pi].waypoints; },
                wi,
                [this]() { doc_.mark_luz_modified(); }, refresh));
            doc_.luz().paths[pi].waypoints.erase(doc_.luz().paths[pi].waypoints.begin() + wi);
            doc_.mark_luz_modified();
            refresh();
        });
    }

    if (!menu.isEmpty()) {
        menu.exec(tree_view_->viewport()->mapToGlobal(pos));
    }
}

} // namespace zone_editor
