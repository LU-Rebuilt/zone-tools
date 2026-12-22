#pragma once

#include "zone_document.h"
#include "zone_tree_model.h"

#include <QWidget>
#include <QDoubleSpinBox>
#include <QScrollArea>
#include <QFormLayout>
#include <QUndoStack>
#include <functional>
#include <type_traits>

namespace zone_editor {

class PropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(QWidget* parent = nullptr);

    void set_undo_stack(QUndoStack* stack) { undo_stack_ = stack; }
    void set_client_context(const ClientContext* ctx) { ctx_ = ctx; }
    void show_node(ZoneTreeNode* node, ZoneDocument* doc);
    void clear();
    // Applies what is typed in a field that still has the focus.
    void commit_pending();

signals:
    void data_changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Shows the current node again from the document, after an undo or a changed path type.
    void refresh();
    void ignore_wheel_without_focus(QWidget* w);

    template <typename T>
    void apply_edit(const QString& label, const std::function<T&()>& accessor,
                    const std::type_identity_t<T>& new_val, const std::function<void()>& dirty);
    template <typename Config>
    void edit_config(const std::function<Config&()>& accessor, const std::function<void()>& dirty,
                     const std::function<void(Config&)>& change, void (*check)(const Config&));

    void show_zone_properties(ZoneDocument* doc);
    void show_scene(ZoneTreeNode* node, ZoneDocument* doc);
    void show_environment(ZoneTreeNode* node, ZoneDocument* doc);
    void show_object(ZoneTreeNode* node, ZoneDocument* doc);
    void show_particle(ZoneTreeNode* node, ZoneDocument* doc);
    void show_boundary(ZoneTreeNode* node, ZoneDocument* doc);
    void show_transition(ZoneTreeNode* node, ZoneDocument* doc);
    void show_path(ZoneTreeNode* node, ZoneDocument* doc);
    void show_waypoint(ZoneTreeNode* node, ZoneDocument* doc);

    // Helpers to add editable rows
    void add_float(const QString& label, float value,
                   std::function<float&()> accessor, std::function<void()> dirty);
    void add_u32(const QString& label, uint32_t value,
                 std::function<uint32_t&()> accessor, std::function<void()> dirty);
    void add_s32(const QString& label, int32_t value,
                 std::function<int32_t&()> accessor, std::function<void()> dirty);
    void add_u64(const QString& label, uint64_t value,
                 std::function<uint64_t&()> accessor, std::function<void()> dirty);
    void add_string(const QString& label, const std::string& value,
                    std::function<std::string&()> accessor, std::function<void()> dirty);
    void add_bool(const QString& label, bool value,
                  std::function<bool&()> accessor, std::function<void()> dirty);
    void add_vec3(const QString& label, const lu::assets::Vec3& value,
                  std::function<lu::assets::Vec3&()> accessor, std::function<void()> dirty);
    void add_quat(const QString& label, const lu::assets::Quat& value,
                  std::function<lu::assets::Quat&()> accessor, std::function<void()> dirty);
    void add_readonly(const QString& label, const QString& value);
    void add_enum_u32(const QString& label, uint32_t value,
                      const QStringList& names,
                      std::function<uint32_t&()> accessor, std::function<void()> dirty);
    void add_lot(const QString& label, uint32_t lot,
                 std::function<uint32_t&()> accessor, std::function<void()> dirty);

    void add_config(std::function<std::vector<lu::assets::LdfEntry>&()> accessor,
                    std::function<void()> dirty);
    void add_config(std::function<lu::assets::LdfConfig&()> accessor, std::function<void()> dirty);
    QDoubleSpinBox* make_u32_spin(uint32_t value);

    ZoneTreeNode shown_;  // where the shown node is (no children, no parent)
    ZoneDocument* shown_doc_ = nullptr;
    QScrollArea* scroll_;
    QWidget* form_widget_;
    QFormLayout* form_;
    QUndoStack* undo_stack_ = nullptr;
    const ClientContext* ctx_ = nullptr;
};

} // namespace zone_editor
