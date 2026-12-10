// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/version_sort.hpp
 * @brief Version sort menu: the chosen field and the list of choices.
 */
#pragma once

#include "xstudio/plugin_manager/plugin_base.hpp"

using namespace xstudio;

#include <QObject>

namespace xstudio::mikros_shotbrowser {

/**
 * @brief View model of the version list order.
 *
 * Publishes the eleven sortable fields and the current choice. A write stores
 * the sort in the DAL and emits `onVersionSortSelected`. The version list
 * reloads from that signal. It does not read this object's fields.
 */
class VersionSort : public QObject {
    Q_OBJECT

  public:
    /**
     * @brief Publishes VersionSort and VersionSortFields.
     * @param panel Panel actor that owns the attributes.
     */
    explicit VersionSort(plugin::StandardPlugin &panel);

    /**
     * @brief Applies a VersionSort write.
     * @param attr_uuid Attribute the panel changed.
     * @param role Role that changed. Only Value is a choice.
     */
    void attribute_changed(const utility::Uuid &attr_uuid, int role);

  signals:
    /**
     * @brief Emitted after a new sort is stored in the DAL.
     */
    void onVersionSortSelected();

  private:
    /**
     * @brief Publishes VersionSort and VersionSortFields.
     * @param panel Panel actor that owns the attributes.
     */
    void initQmlAttributes(plugin::StandardPlugin &panel);

    /**
     * @brief Publishes the eleven fields, grouped by entity.
     */
    void publishSortFields();

    /**
     * @brief Writes the current DAL sort back to the attribute.
     */
    void publishSort();

    /**
     * @brief Stores a menu write when the field is allowed and the choice changed.
     */
    void applySort();

    plugin::StandardPlugin &panel_; ///< Panel actor that owns the attributes.
    module::JsonAttribute *version_sort_ = nullptr; ///< `{entity, key, direction}` written by the menu.
    module::JsonAttribute *sort_fields_ = nullptr;  ///< Grouped fields the menu lists.
    bool publishing_ = false; ///< True while publishSort writes the attribute.
};

} // namespace xstudio::mikros_shotbrowser
