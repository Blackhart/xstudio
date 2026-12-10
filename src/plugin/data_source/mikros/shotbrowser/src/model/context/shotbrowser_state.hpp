// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/context/shotbrowser_state.hpp
 * @brief Selected ids, the left tab, the right tab, and the version sort.
 *
 * `dal.hpp` includes this header so a screen can name the enums.
 * Only `dal.cpp` uses `ShotbrowserState`.
 */
#pragma once

#include "pms/ir.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace xstudio::mikros_shotbrowser {

/**
 * @brief Left tab of the panel.
 *
 * `Shot` shows the sequence tree. `Asset` shows the asset list.
 * Shelves sit beside that tree and are not a tab.
 */
enum class BrowserMode {
    Shot,  ///< Sequence and shot tree.
    Asset, ///< Asset list.
};

/**
 * @brief Right tab of the panel.
 *
 * `Versions` shows the version list. `Playlist` shows the playlist tree.
 */
enum class ResultView {
    Versions, ///< Version list.
    Playlist, ///< Playlist tree.
};

/**
 * @brief Project, sequence, shot, asset, and the two tabs the panel is showing.
 *
 * `-1` means nothing is selected. Screens ask the DAL for these values.
 * That read does not say a click just happened.
 */
class ShotbrowserState {
  public:
    /**
     * @brief Id of the current project.
     * @return The project id, or `-1` when none is selected.
     */
    std::int64_t selectedProject() const { return selected_project_; }

    /**
     * @brief Remembers the project the user picked.
     * @param projectId Project id, or `-1` when the combo is on None.
     */
    void setSelectedProject(std::int64_t projectId) { selected_project_ = projectId; }

    /**
     * @brief Id of the current sequence.
     * @return The sequence id, or `-1` when none is selected.
     */
    std::int64_t selectedSequence() const { return selected_sequence_; }

    /**
     * @brief Remembers the sequence the user picked.
     * @param sequenceId Sequence id, or `-1` when none is selected.
     */
    void setSelectedSequence(std::int64_t sequenceId) { selected_sequence_ = sequenceId; }

    /**
     * @brief Id of the current shot.
     * @return The shot id, or `-1` when none is selected.
     */
    std::int64_t selectedShot() const { return selected_shot_; }

    /**
     * @brief Remembers the shot the user picked.
     * @param shotId Shot id, or `-1` when none is selected.
     */
    void setSelectedShot(std::int64_t shotId) { selected_shot_ = shotId; }

    /**
     * @brief Id of the current asset.
     * @return The asset id, or `-1` when none is selected.
     */
    std::int64_t selectedAsset() const { return selected_asset_; }

    /**
     * @brief Remembers the asset the user picked.
     * @param assetId Asset id, or `-1` when none is selected.
     */
    void setSelectedAsset(std::int64_t assetId) { selected_asset_ = assetId; }

    /**
     * @brief Left tab of the panel.
     * @return `Shot` or `Asset`.
     */
    BrowserMode browserMode() const { return browser_mode_; }

    /**
     * @brief Remembers the left tab the user picked.
     * @param mode `Shot` or `Asset`.
     */
    void setBrowserMode(BrowserMode mode) { browser_mode_ = mode; }

    /**
     * @brief Right tab of the panel.
     * @return `Versions` or `Playlist`.
     */
    ResultView resultView() const { return result_view_; }

    /**
     * @brief Remembers the right tab the user picked.
     * @param view `Versions` or `Playlist`.
     */
    void setResultView(ResultView view) { result_view_ = view; }

    /**
     * @brief True when a user shelf is selected.
     * @return True when a user shelf is selected.
     */
    bool hasActiveShelf() const { return has_active_shelf_; }

    /**
     * @brief Active shelf filters by domain entity.
     * @return Map of entity name to ExprNode. Empty when no shelf is selected.
     */
    const std::map<std::string, std::shared_ptr<const pms::ExprNode>> &activeShelfFilters() const {
        return active_shelf_filters_;
    }

    /**
     * @brief Clears the active shelf so version loads use the tree scope only.
     */
    void clearActiveShelf() {
        has_active_shelf_ = false;
        active_shelf_filters_.clear();
    }

    /**
     * @brief Stores the shelf the user picked.
     * @param filters Per-entity ExprNode map. Empty when the shelf adds no terms.
     */
    void setActiveShelf(std::map<std::string, std::shared_ptr<const pms::ExprNode>> filters) {
        has_active_shelf_ = true;
        active_shelf_filters_ = std::move(filters);
    }

    /**
     * @brief Version list order.
     * @return The sort last stored. The default is `version.id` ascending.
     */
    const pms::Sort &versionSort() const { return version_sort_; }

    /**
     * @brief Remembers the version list order.
     * @param sort Field and direction from the sort menu.
     */
    void setVersionSort(pms::Sort sort) { version_sort_ = std::move(sort); }

  private:
    std::int64_t selected_project_ = -1;  ///< Current project, or `-1` for None.
    std::int64_t selected_sequence_ = -1; ///< Current sequence, or `-1` when none.
    std::int64_t selected_shot_ = -1;     ///< Current shot, or `-1` when none.
    std::int64_t selected_asset_ = -1;    ///< Current asset, or `-1` when none.
    BrowserMode browser_mode_ = BrowserMode::Shot; ///< Left tab. `Shot` until a preference says otherwise.
    ResultView result_view_ = ResultView::Versions; ///< Right tab. `Versions` until a preference says otherwise.
    bool has_active_shelf_ = false; ///< True after a user shelf is selected.
    std::map<std::string, std::shared_ptr<const pms::ExprNode>> active_shelf_filters_; ///< Active search.
    pms::Sort version_sort_ = pms::defaultVersionSort(); ///< Version list order.
};

} // namespace xstudio::mikros_shotbrowser
