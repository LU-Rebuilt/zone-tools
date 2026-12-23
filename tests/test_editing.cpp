// Edits through the properties panel and the main window, and what reaches the files.
// The zone here is built in code. With LU_CLIENT_DIR set, copies of real zones are used too.
#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include "main_window.h"
#include "path_resolve.h"
#include "properties_panel.h"
#include "vec_edit_widget.h"
#include "zone_document.h"

#include "netdevil/common/ldf/ldf_reader.h"
#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/luz/luz_writer.h"
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"

#include <algorithm>
#include <cstring>
#include <fstream>

using namespace zone_editor;
using namespace lu::assets;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {

constexpr float kExact = 0.70710678f;  // more digits than the old four-decimal boxes kept

Bytes read_all(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_all(const fs::path& p, const Bytes& b) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), b.size());
}

LuzPath make_path(LuzPathType type, const char* name) {
    LuzPath p;
    p.path_version = 18;
    p.name = name;
    p.path_type = type;
    LuzWaypoint wp;
    wp.position = {1.23456789f, 1e-7f, 5e6f};
    p.waypoints.push_back(wp);
    return p;
}

LuzFile make_luz() {
    LuzFile luz;
    luz.version = 41;
    luz.world_id = 3000000000u;  // above INT_MAX
    luz.has_zone_name = luz.has_zone_description = true;
    luz.zone_name = "Test";
    luz.zone_description = "two\nlines";
    luz.spawn_rotation = {0, kExact, 0, kExact};
    LuzScene scene;
    scene.filename = "scene.lvl";
    luz.scenes.push_back(scene);
    luz.paths.push_back(make_path(LuzPathType::Rail, "rail"));
    luz.paths[0].waypoints[0].rotation = {kExact, 0, 0, kExact};
    luz.paths[0].waypoints[0].rail_speed = 12.3456789f;
    luz.paths[0].waypoints[0].config = {{"spot", "0:1\x1f" "2"}, {"plain", "4"}};
    luz.paths.push_back(make_path(LuzPathType::Property, "property"));
    luz.paths.push_back(make_path(LuzPathType::MovingPlatform, "platform"));
    luz.paths.push_back(make_path(LuzPathType::NPC, "npc"));
    return luz;
}

LvlFile make_lvl() {
    LvlFile lvl;
    lvl.version = 48;
    lvl.has_objects = true;
    LvlObject o;
    o.object_id = 5;
    o.lot = 3000000000u;
    o.rotation = {0, kExact, 0, kExact};
    o.config_text = "name=0:caf\xC3\xA9\nlevel=1:5";
    o.config = ldf_parse_name_value(o.config_text);
    lvl.objects.push_back(o);
    return lvl;
}

// The widget beside `label`.
QWidget* field(QWidget& panel, const QString& label) {
    for (auto* form : panel.findChildren<QFormLayout*>()) {
        for (int i = 0; i < form->rowCount(); ++i) {
            auto* l = form->itemAt(i, QFormLayout::LabelRole);
            auto* name = l ? qobject_cast<QLabel*>(l->widget()) : nullptr;
            if (name && name->text() == label) return form->itemAt(i, QFormLayout::FieldRole)->widget();
        }
    }
    return nullptr;
}

void focus_in_and_out(QWidget* w) {
    QFocusEvent in(QEvent::FocusIn), out(QEvent::FocusOut);
    QApplication::sendEvent(w, &in);
    QApplication::sendEvent(w, &out);
}

void type_into(QWidget* w, const QString& text) {
    auto* edit = qobject_cast<QLineEdit*>(w);
    if (!edit) edit = w->findChild<QLineEdit*>();
    edit->selectAll();
    QTest::keyClicks(edit, text);
    QTest::keyClick(edit, Qt::Key_Return);
}

std::unique_ptr<ZoneTreeNode> node(NodeType type, int index, int scene = -1, int path = -1) {
    auto n = std::make_unique<ZoneTreeNode>();
    n->type = type;
    n->index = index;
    n->scene_index = scene;
    n->path_index = path;
    return n;
}

struct Panel {
    explicit Panel(ZoneDocument& d) : doc(d) { panel.set_undo_stack(&undo); }
    void show(NodeType type, int index, int scene = -1, int path = -1) {
        panel.show_node(node(type, index, scene, path).get(), &doc);
    }
    // Every node of the document, with every field visited but nothing typed.
    void visit_everything() {
        auto visit = [this](NodeType type, int index, int scene = -1, int path = -1) {
            show(type, index, scene, path);
            for (auto* w : panel.findChildren<QAbstractSpinBox*>()) focus_in_and_out(w);
            for (auto* w : panel.findChildren<QLineEdit*>()) focus_in_and_out(w);
        };
        auto& luz = doc.luz();
        visit(NodeType::ZoneProperties, -1);
        for (size_t i = 0; i < luz.scenes.size(); ++i) {
            visit(NodeType::Scene, i, i);
            if (!doc.has_scene(i)) continue;
            visit(NodeType::EnvironmentGroup, -1, i);
            for (size_t k = 0; k < doc.scene(i).objects.size(); ++k) visit(NodeType::Object, k, i);
            for (size_t k = 0; k < doc.scene(i).particles.size(); ++k) visit(NodeType::Particle, k, i);
        }
        for (size_t i = 0; i < luz.boundaries.size(); ++i) visit(NodeType::Boundary, i);
        for (size_t i = 0; i < luz.transitions.size(); ++i) visit(NodeType::Transition, i);
        for (size_t i = 0; i < luz.paths.size(); ++i) {
            visit(NodeType::Path, i);
            for (size_t k = 0; k < luz.paths[i].waypoints.size(); ++k) visit(NodeType::Waypoint, k, -1, i);
        }
    }
    ZoneDocument& doc;
    QUndoStack undo;
    PropertiesPanel panel;
};

// `original` with one run of bytes replaced; `at` is where the run starts.
Bytes patched(Bytes original, size_t at, const Bytes& run) {
    std::copy(run.begin(), run.end(), original.begin() + at);
    return original;
}

Bytes float_bytes(std::initializer_list<float> values) {
    Bytes b(values.size() * 4);
    std::memcpy(b.data(), values.begin(), b.size());
    return b;
}

Bytes utf16(const std::string& ascii) {
    Bytes b;
    for (char c : ascii) { b.push_back(static_cast<uint8_t>(c)); b.push_back(0); }
    return b;
}

// Answers the next message box; its text goes to `seen`.
void answer(QMessageBox::StandardButton button, QString* seen = nullptr) {
    QTimer::singleShot(0, qApp, [button, seen]() {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) return answer(button, seen);
        if (seen) *seen = box->text();
        box->button(button)->click();
    });
}

} // namespace

class TestEditing : public QObject {
    Q_OBJECT

    QTemporaryDir dir_;
    fs::path maps() const { return fs::path(dir_.path().toStdString()) / "maps"; }
    fs::path luz_file() const { return maps() / "a" / "zone_a.luz"; }
    fs::path lvl_file() const { return maps() / "a" / "scene.lvl"; }

    void open_zone(MainWindow& w, int row) {
        auto* list = w.findChild<ZoneListPanel*>()->findChild<QListWidget*>();
        list->setCurrentRow(row);
        emit list->itemClicked(list->item(row));
    }
    void change_zone_name(MainWindow& w, const QString& name) {
        auto* tree = w.findChild<QTreeView*>();
        tree->setCurrentIndex(tree->model()->index(0, 0));  // Properties
        auto* edit = qobject_cast<QLineEdit*>(field(w, "Zone Name"));
        QVERIFY(edit);
        type_into(edit, name);
    }

private slots:
    void init() {
        fs::remove_all(maps());
        write_all(luz_file(), luz_write(make_luz()));
        write_all(lvl_file(), lvl_write(make_lvl()));
        write_all(maps() / "b" / "zone_b.luz", luz_write(make_luz()));  // its scene is missing
    }

    void visiting_fields_changes_nothing() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        p.visit_everything();
        QVERIFY(!doc.is_modified());
        QCOMPARE(p.undo.count(), 0);
    }

    void renamed_scene_is_saved_under_its_new_name() {
        const Bytes scene = read_all(lvl_file());
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        const fs::path other = lvl_file().parent_path() / "taken.lvl", renamed = lvl_file().parent_path() / "new.lvl";
        write_all(other, {1, 2, 3});
        doc.luz().scenes[0].filename = "taken.lvl";
        doc.mark_luz_modified();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, doc.save());
        QVERIFY(read_all(other) == (Bytes{1, 2, 3}));
        doc.luz().scenes[0].filename = "new.lvl";
        QVERIFY(doc.save());
        QVERIFY(read_all(renamed) == scene);
        QVERIFY(!doc.is_modified());
        ZoneDocument again;
        QVERIFY(again.load(luz_file(), maps().parent_path()));
        QVERIFY(again.unread_scenes().empty());
        fs::remove(other);
        fs::remove(renamed);
    }

    void scenes_never_share_a_file() {
        LuzFile luz = make_luz();
        LuzScene second;
        second.filename = "two.lvl";
        luz.scenes.push_back(second);
        write_all(luz_file(), luz_write(luz));
        const fs::path two = lvl_file().parent_path() / "two.lvl";
        write_all(two, lvl_write(make_lvl()));
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        for (const char* name : {"two.lvl", "TWO.lvl"}) {
            doc.luz().scenes[0].filename = name;
            doc.mark_luz_modified();
            QVERIFY_THROWS_EXCEPTION(std::runtime_error, doc.save());
        }
        doc.luz().scenes[0].filename = doc.luz().scenes[1].filename = "same.lvl";
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, doc.save());
        QVERIFY(!fs::exists(lvl_file().parent_path() / "same.lvl"));

        // Rename, save, and back again
        doc.luz().scenes[1].filename = "two.lvl";
        doc.luz().scenes[0].filename = "new.lvl";
        QVERIFY(doc.save());
        doc.luz().scenes[0].filename = "scene.lvl";
        doc.mark_luz_modified();
        QVERIFY(doc.save());

        // Fewer scenes than were loaded
        doc.scene(1).objects[0].lot = 77;
        doc.mark_scene_modified(1);
        doc.luz().scenes.pop_back();
        doc.mark_luz_modified();
        const Bytes before = read_all(two);
        QVERIFY(doc.save());
        QVERIFY(doc.save());
        QVERIFY(read_all(two) == before);
        fs::remove(two);
        fs::remove(lvl_file().parent_path() / "new.lvl");
    }

    void unreadable_scene_can_only_be_pointed_at_a_file() {
        ZoneDocument doc;
        QVERIFY(doc.load(maps() / "b" / "zone_b.luz", maps().parent_path()));
        QCOMPARE(doc.unread_scenes().size(), size_t(1));
        doc.luz().scenes[0].filename = "nowhere.lvl";
        doc.mark_luz_modified();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, doc.save());
        write_all(maps() / "b" / "there.lvl", lvl_write(make_lvl()));
        doc.luz().scenes[0].filename = "there.lvl";
        QVERIFY(doc.save());
        ZoneDocument again;
        QVERIFY(again.load(maps() / "b" / "zone_b.luz", maps().parent_path()));
        QVERIFY(again.unread_scenes().empty());
    }

    void new_object_ids_are_unused() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        QCOMPARE(doc.unused_object_id(), uint64_t(6));  // the scene has object 5
        doc.scene(0).objects[0].object_id = (uint64_t(1) << 46) | 9;
        QCOMPARE(doc.unused_object_id(), uint64_t(10));
    }

    void wheel_over_a_field_changes_nothing() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        for (auto [type, path] : {std::pair{NodeType::Path, -1}, {NodeType::Waypoint, 0}}) {
            p.show(type, 0, -1, path);
            auto widgets = p.panel.findChildren<QAbstractSpinBox*>();
            QVERIFY(!widgets.isEmpty());
            QList<QWidget*> all(widgets.begin(), widgets.end());
            for (auto* c : p.panel.findChildren<QComboBox*>()) all << c;
            for (auto* w : all) {
                QWheelEvent e(QPointF(2, 2), QPointF(2, 2), {}, {0, 120}, Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
                QApplication::sendEvent(w, &e);
                if (qobject_cast<QAbstractSpinBox*>(w)) focus_in_and_out(w);
            }
        }
        QVERIFY(!doc.is_modified());
    }

    void typed_float_is_stored_exactly() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        p.show(NodeType::Object, 0, 0);
        auto spins = field(p.panel, "Rotation")->findChildren<QAbstractSpinBox*>();
        QCOMPARE(spins.size(), 4);
        type_into(spins[0], "0.12345678");
        const auto& q = doc.scene(0).objects[0].rotation;
        QCOMPARE(q.x, 0.12345678f);
        QCOMPARE(q.y, kExact);
        QCOMPARE(q.w, kExact);
        type_into(spins[2], "1.5e-9");
        QCOMPARE(doc.scene(0).objects[0].rotation.z, 1.5e-9f);

        // After an undo the panel shows the old value, and leaving the field keeps it.
        p.undo.undo();
        p.undo.undo();
        for (auto* w : p.panel.findChildren<QAbstractSpinBox*>()) focus_in_and_out(w);
        QCOMPARE(doc.scene(0).objects[0].rotation.x, 0.0f);
        QCOMPARE(p.undo.index(), 0);
    }

    void waypoints_show_the_fields_they_store() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        p.show(NodeType::Waypoint, 0, -1, 0);  // rail
        QVERIFY(field(p.panel, "Rotation"));
        QVERIFY(!field(p.panel, "Wait"));
        QVERIFY(p.panel.findChild<QTableWidget*>());
        type_into(field(p.panel, "Speed"), "7.25");
        QCOMPARE(doc.luz().paths[0].waypoints[0].rail_speed, 7.25f);
        p.show(NodeType::Waypoint, 0, -1, 1);  // property: a position and nothing else
        QVERIFY(field(p.panel, "Position"));
        QVERIFY(!field(p.panel, "Rotation"));
        QVERIFY(!field(p.panel, "Speed"));
        QVERIFY(!p.panel.findChild<QTableWidget*>());
        p.show(NodeType::Waypoint, 0, -1, 2);  // moving platform
        type_into(field(p.panel, "Speed"), "3");
        type_into(field(p.panel, "Wait"), "4");
        QCOMPARE(doc.luz().paths[2].waypoints[0].platform_speed, 3.0f);
        QCOMPARE(doc.luz().paths[2].waypoints[0].platform_wait, 4.0f);
        p.show(NodeType::Waypoint, 0, -1, 3);  // NPC
        QVERIFY(!field(p.panel, "Rotation"));
        QVERIFY(p.panel.findChild<QTableWidget*>());

        QVERIFY(doc.save());
        auto again = luz_parse(read_all(luz_file()));
        QCOMPARE(again.paths[0].waypoints[0].rail_speed, 7.25f);
        QCOMPARE(again.paths[2].waypoints[0].platform_wait, 4.0f);
    }

    void changing_the_path_type_changes_the_fields() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        p.show(NodeType::Path, 3);
        QVERIFY(!field(p.panel, "Price"));
        qobject_cast<QComboBox*>(field(p.panel, "Path Type"))->setCurrentIndex(2);
        QTRY_VERIFY(field(p.panel, "Price"));
        p.undo.undo();
        QVERIFY(!field(p.panel, "Price"));
    }

    void object_config_edits_are_saved() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        const Bytes before = read_all(lvl_file());
        Panel p(doc);
        p.show(NodeType::Object, 0, 0);
        auto* table = p.panel.findChild<QTableWidget*>();
        QCOMPARE(table->item(0, 2)->text(), QString::fromUtf8("caf\xC3\xA9"));

        table->item(1, 2)->setText("6");
        table->item(1, 1)->setText("U32 (5)");
        table->item(1, 0)->setText("rank");
        p.panel.findChildren<QPushButton*>()[0]->click();  // Add Entry
        table->item(2, 2)->setText("x");
        QVERIFY(doc.is_modified());
        QVERIFY(doc.save());
        auto obj = lvl_parse(read_all(lvl_file())).objects[0];
        QCOMPARE(obj.config_text, std::string("name=0:caf\xC3\xA9\nrank=5:6\nnew_key=0:x"));

        table->setCurrentCell(0, 0);
        p.panel.findChildren<QPushButton*>()[1]->click();  // Remove Entry
        QCOMPARE(doc.scene(0).objects[0].config.size(), size_t(2));

        // Undoing all of it gives the original file back.
        while (p.undo.canUndo()) p.undo.undo();
        QVERIFY(doc.save());
        QCOMPARE(read_all(lvl_file()), before);
    }

    void config_text_the_client_would_split_is_refused() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        p.show(NodeType::Object, 0, 0);
        answer(QMessageBox::Ok);
        p.panel.findChild<QTableWidget*>()->item(0, 2)->setText("a,b");
        QVERIFY(!doc.is_modified());
        QTRY_COMPARE(p.panel.findChild<QTableWidget*>()->item(0, 2)->text(), QString::fromUtf8("caf\xC3\xA9"));
    }

    void waypoint_config_edits_are_saved() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        Panel p(doc);
        p.show(NodeType::Waypoint, 0, -1, 0);
        auto* table = p.panel.findChild<QTableWidget*>();
        // The list delimiter is visible, and an edit can keep it.
        const QString shown = table->item(0, 2)->text();
        QCOMPARE(shown, QString("1") + QChar(0x241F) + "2");
        table->item(0, 2)->setText(shown + "5");
        table->item(1, 2)->setText("9");
        QVERIFY(doc.save());
        LdfConfig expected = {{"spot", "0:1\x1f" "25"}, {"plain", "9"}};
        QVERIFY(luz_parse(read_all(luz_file())).paths[0].waypoints[0].config == expected);
    }

    void failed_load_keeps_the_document() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        doc.mark_luz_modified();
        write_all(maps() / "bad.luz", {41, 0, 0, 0, 1});
        QVERIFY_THROWS_EXCEPTION(LuzError, doc.load(maps() / "bad.luz", maps().parent_path()));
        QVERIFY(doc.is_loaded() && doc.is_modified() && doc.has_scene(0));
    }

    void failed_save_writes_nothing() {
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        const Bytes before = read_all(luz_file());
        doc.luz().zone_name = "changed";
        doc.mark_luz_modified();
        doc.scene(0).objects[0].config[0].raw_value = "only half an edit";
        doc.mark_scene_modified(0);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, doc.save());
        QCOMPARE(read_all(luz_file()), before);
        QVERIFY(doc.is_modified());
    }

    void unreadable_scene_is_reported_and_copied() {
        const Bytes junk = {1, 2, 3};
        write_all(lvl_file(), junk);
        ZoneDocument doc;
        QVERIFY(doc.load(luz_file(), maps().parent_path()));
        QCOMPARE(doc.unread_scenes().size(), size_t(1));
        QVERIFY(doc.unread_scenes()[0].exists);
        QVERIFY(doc.save_as(maps() / "copy"));
        QCOMPARE(read_all(maps() / "copy" / "scene.lvl"), junk);
    }

    void window_asks_before_dropping_changes() {
        MainWindow w;
        w.show();
        w.open_client_dir(dir_.path().toStdString());
        open_zone(w, 0);
        change_zone_name(w, "Edited");
        QVERIFY(w.windowTitle().contains("zone_a.luz *"));

        // Another zone: cancel stays, save saves (and zone_b's missing scene is announced).
        answer(QMessageBox::Cancel);
        open_zone(w, 1);
        QVERIFY(w.windowTitle().contains("zone_a.luz *"));
        QString seen;
        answer(QMessageBox::Save);
        QTimer::singleShot(50, qApp, [&]() { answer(QMessageBox::Ok, &seen); });
        open_zone(w, 1);
        QVERIFY(w.windowTitle().contains("zone_b.luz"));
        QVERIFY2(seen.contains("scene.lvl"), qPrintable(seen));
        QCOMPARE(luz_parse(read_all(luz_file())).zone_name, std::string("Edited"));
    }

    void window_stays_open_when_saving_fails() {
        MainWindow w;
        w.show();
        w.open_client_dir(dir_.path().toStdString());
        open_zone(w, 0);
        change_zone_name(w, QString(300, 'x'));  // the file holds at most 255 characters
        QString error;
        answer(QMessageBox::Save);
        QTimer::singleShot(50, qApp, [&]() { answer(QMessageBox::Ok, &error); });
        QVERIFY(!w.close());
        QVERIFY(w.isVisible());
        QVERIFY2(error.startsWith("Failed to save"), qPrintable(error));
        QVERIFY(w.windowTitle().endsWith("*"));
        answer(QMessageBox::Discard);
        QVERIFY(w.close());
    }

    // Copies of real zones: visiting every field and saving every file changes no byte, and an
    // edit changes only its own bytes.
    void real_zones() {
        const char* client = std::getenv("LU_CLIENT_DIR");
        if (!client) QSKIP("LU_CLIENT_DIR is not set");
        fs::path from = fs::path(client) / "res" / "maps";
        if (!fs::exists(from)) from = fs::path(client) / "maps";
        int zones = 0, rails = 0, configs = 0;
        for (const char* name : {"01_live_maps/avant_gardens/nd_avant_gardens.luz",
                                 "01_live_maps/gnarled_forest/nd_gnarled_forest.luz",
                                 "01_live_maps/nimbus_station/racetrack/nd_nimbus_station_racetrack.luz",
                                 "njhub/nd_nj_monastery.luz",
                                 "earthgauntlet/nd_nj_earth.luz"}) {
            fs::path source = zone_tools::resolve_case_insensitive(from, name);
            if (!fs::exists(source)) { qInfo("no %s", name); continue; }
            ++zones;
            fs::path copy = maps() / "real" / std::to_string(zones);
            for (auto& e : fs::recursive_directory_iterator(source.parent_path())) {
                auto ext = QString::fromStdString(e.path().extension().string()).toLower();
                if (ext == ".luz" || ext == ".lvl")
                    write_all(copy / fs::relative(e.path(), source.parent_path()), read_all(e.path()));
            }
            const fs::path luz_copy = copy / source.filename();

            ZoneDocument doc;
            QVERIFY(doc.load(luz_copy, maps()));
            QVERIFY(doc.unread_scenes().empty());
            Panel p(doc);
            p.visit_everything();
            QVERIFY(!doc.is_modified());

            auto scene_path = [&](uint32_t i, const fs::path& root) {
                return zone_tools::resolve_case_insensitive(root, doc.luz().scenes[i].filename);
            };
            doc.mark_luz_modified();
            for (uint32_t i = 0; i < doc.scene_count(); ++i) doc.mark_scene_modified(i);
            QVERIFY(doc.save());
            const Bytes luz_before = read_all(source);
            QVERIFY(read_all(luz_copy) == luz_before);
            for (uint32_t i = 0; i < doc.scene_count(); ++i)
                QVERIFY(read_all(scene_path(i, copy)) == read_all(scene_path(i, source.parent_path())));

            // The speed of a rail waypoint, found in the file by its position and rotation.
            for (size_t i = 0; i < doc.luz().paths.size(); ++i) {
                auto& path = doc.luz().paths[i];
                if (path.path_type != LuzPathType::Rail || path.path_version <= 16 || path.waypoints.empty()) continue;
                const auto wp = path.waypoints[0];
                const Bytes key = float_bytes({wp.position.x, wp.position.y, wp.position.z, wp.rotation.w,
                                               wp.rotation.x, wp.rotation.y, wp.rotation.z, wp.rail_speed});
                auto at = std::search(luz_before.begin(), luz_before.end(), key.begin(), key.end());
                QVERIFY(at != luz_before.end());
                p.show(NodeType::Waypoint, 0, -1, static_cast<int>(i));
                type_into(field(p.panel, "Speed"), "43.21");
                QVERIFY(doc.save());
                QVERIFY(read_all(luz_copy) ==
                        patched(luz_before, at - luz_before.begin() + 28, float_bytes({43.21f})));
                ++rails;
                break;
            }

            // One rotation component and one config value of an object.
            bool done = false;
            for (uint32_t i = 0; i < doc.scene_count() && !done; ++i) {
                for (size_t k = 0; k < doc.scene(i).objects.size() && !done; ++k) {
                    const LvlObject obj = doc.scene(i).objects[k];
                    size_t row = 0;
                    while (row < obj.config.size() && obj.config[row].raw_value.empty()) ++row;
                    if (row == obj.config.size() || obj.config_text.find("\xC3") != std::string::npos) continue;
                    const Bytes before = read_all(scene_path(i, copy));
                    const Bytes text = utf16(obj.config_text);
                    const Bytes key = float_bytes({obj.position.x, obj.position.y, obj.position.z,
                                                   obj.rotation.w, obj.rotation.x});
                    auto pos = std::search(before.begin(), before.end(), key.begin(), key.end());
                    QVERIFY(pos != before.end());
                    auto cfg = std::search(pos, before.end(), text.begin(), text.end());
                    QVERIFY(cfg != before.end());

                    p.show(NodeType::Object, static_cast<int>(k), static_cast<int>(i));
                    type_into(field(p.panel, "Rotation")->findChildren<QAbstractSpinBox*>()[0], "0.12345678");
                    Bytes expected = patched(before, pos - before.begin() + 16, float_bytes({0.12345678f}));
                    // Same length, so every other byte stays where it was.
                    const std::string value(obj.config[row].raw_value.size(), '1');
                    size_t offset = 0;
                    for (size_t r = 0; r < row; ++r) offset = obj.config_text.find('\n', offset) + 1;
                    offset = obj.config_text.find(':', offset) + 1;
                    expected = patched(expected, cfg - before.begin() + 2 * offset, utf16(value));
                    p.panel.findChild<QTableWidget*>()->item(static_cast<int>(row), 2)
                        ->setText(QString::fromStdString(value));
                    QVERIFY(doc.save());
                    QVERIFY(read_all(scene_path(i, copy)) == expected);

                    ZoneDocument again;
                    QVERIFY(again.load(luz_copy, maps()));
                    QCOMPARE(again.scene(i).objects[k].rotation.x, 0.12345678f);
                    QCOMPARE(again.scene(i).objects[k].config[row].raw_value, value);
                    done = true;
                    ++configs;
                }
            }
        }
        qInfo("%d zones, %d rail speeds, %d object edits", zones, rails, configs);
        QVERIFY(zones > 0);
    }
};

int main(int argc, char* argv[]) {
    QTemporaryDir settings;  // the window stores the last client directory
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QApplication app(argc, argv);
    app.setOrganizationName("LU-Rebuilt");
    app.setApplicationName("zone_tools_edit_tests");
    TestEditing test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_editing.moc"
