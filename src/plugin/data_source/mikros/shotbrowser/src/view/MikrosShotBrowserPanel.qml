// SPDX-License-Identifier: Apache-2.0
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import xStudio 1.0
import xstudio.qml.models 1.0

Item {
    id: panel
    anchors.fill: parent

    readonly property int rowHeight: XsStyleSheet.widgetStdHeight
    readonly property int tabHeight: XsStyleSheet.widgetStdHeight + 4
    readonly property int buttonSpacing: 1
    readonly property int panelPadding: XsStyleSheet.panelPadding
    readonly property real leftRatio: 0.3
    readonly property real treeRatio: 0.6
    readonly property int splitMin: 80
    readonly property int shelfMin: 140
    readonly property int splitFreeMax: 100000

    property string browserMode: "shot"
    property string resultView: "versions"
    property string treeQuery: ""
    property real leftPaneWidth: 0
    property real treePaneWidth: 0

    function restoreMode() {
        Qt.callLater(function() {
            const saved = modePref.value
            if (saved === "shot" || saved === "asset")
                browserMode = saved
            else
                browserMode = "shot" ///< A saved "shelf" tab is no longer a mode.
            browserModeAttr.value = browserMode
        })
    }

    function restoreResult() {
        Qt.callLater(function() {
            const saved = resultPref.value
            if (saved === "versions" || saved === "playlist")
                resultView = saved
            resultViewAttr.value = resultView
        })
    }

    function restoreWidth() {
        Qt.callLater(function() {
            const width = Number(widthPref.value)
            if (width >= splitMin)
                leftPaneWidth = width
        })
    }

    function rememberWidth(width) {
        if (width < splitMin)
            return
        leftPaneWidth = width
        widthPref.value = width
    }

    function restoreTreeWidth() {
        Qt.callLater(function() {
            const width = Number(treeWidthPref.value)
            if (width >= splitMin)
                treePaneWidth = width
        })
    }

    function rememberTreeWidth(width) {
        if (width < splitMin)
            return
        treePaneWidth = width
        treeWidthPref.value = width
    }

    function chooseResult(mode) {
        resultView = mode
        resultPref.value = mode
        resultViewAttr.value = mode
    }

    // Row whose height cannot grow with the column.
    component Bar: RowLayout {
        property int barHeight: XsStyleSheet.widgetStdHeight
        spacing: 4
        Layout.fillWidth: true
        Layout.fillHeight: false
        Layout.preferredHeight: barHeight
        Layout.minimumHeight: barHeight
        Layout.maximumHeight: barHeight
    }

    XsModuleData {
        id: shotbrowserAttributes
        modelDataName: "mikros_shotbrowser_attributes"
    }

    XsAttributeValue {
        id: browserModeAttr
        attributeTitle: "BrowserMode"
        model: shotbrowserAttributes
    }

    XsAttributeValue {
        id: resultViewAttr
        attributeTitle: "ResultView"
        model: shotbrowserAttributes
    }

    XsAttributeValue {
        id: assetSearch
        attributeTitle: "AssetSearch"
        model: shotbrowserAttributes
    }

    XsPreference {
        id: modePref
        path: "/plugin/data_source/mikros_shotbrowser/browser_mode"
        onValueChanged: panel.restoreMode()
    }

    XsPreference {
        id: resultPref
        path: "/plugin/data_source/mikros_shotbrowser/result_view"
        onValueChanged: panel.restoreResult()
    }

    XsPreference {
        id: widthPref
        path: "/plugin/data_source/mikros_shotbrowser/left_pane_width"
        onValueChanged: panel.restoreWidth()
    }

    XsPreference {
        id: treeWidthPref
        path: "/plugin/data_source/mikros_shotbrowser/tree_pane_width"
        onValueChanged: panel.restoreTreeWidth()
    }

    OpenMediaMenu {
        id: openMenu
    }

    OpenPlaylistMenu {
        id: openPlaylistMenu
    }

    XsSplitView {
        id: mainSplit
        anchors.fill: parent

        // Until the user drags, or a saved width is restored, the left pane
        // stays at leftRatio. SplitView otherwise keeps the implicit width.
        property bool dragging: false
        readonly property bool widthSaved: panel.leftPaneWidth >= panel.splitMin
        readonly property bool widthFree: widthSaved || dragging
        readonly property real startupWidth: Math.max(1, width * panel.leftRatio)

        handle: Rectangle {
            id: splitHandle
            implicitWidth: XsStyleSheet.panelPadding / 2
            implicitHeight: XsStyleSheet.panelPadding / 2
            color: XsStyleSheet.panelBgColor

            Rectangle {
                anchors.fill: parent
                color: parent.SplitHandle.pressed ? XsStyleSheet.accentColor
                     : (parent.SplitHandle.hovered ? XsStyleSheet.primaryTextColor : "transparent")
            }

            property bool handlePressed: SplitHandle.pressed
            onHandlePressedChanged: {
                mainSplit.dragging = handlePressed
                if (!handlePressed && panel.leftPaneWidth >= panel.splitMin)
                    widthPref.value = panel.leftPaneWidth
            }
        }

        Item {
            id: leftPane
            SplitView.fillHeight: true
            SplitView.minimumWidth: panel.splitMin
            SplitView.preferredWidth: mainSplit.widthSaved ? panel.leftPaneWidth : mainSplit.startupWidth
            SplitView.maximumWidth: mainSplit.widthFree ? panel.splitFreeMax : mainSplit.startupWidth
            onWidthChanged: {
                if (mainSplit.dragging)
                    panel.leftPaneWidth = width
            }

            XsGradientRectangle {
                anchors.fill: parent
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: panel.panelPadding
                spacing: panel.panelPadding

                Bar {
                    barHeight: panel.tabHeight
                    spacing: panel.buttonSpacing

                    XsPrimaryButton {
                        Layout.preferredWidth: panel.tabHeight
                        Layout.fillHeight: true
                        imgSrc: "qrc:/icons/movie.svg"
                        toolTip: "Shot Tree View"
                        isActive: panel.browserMode === "shot"
                        onClicked: {
                            panel.browserMode = "shot"
                            modePref.value = "shot"
                            browserModeAttr.value = "shot"
                            panel.treeQuery = treeSearch.text ///< Keep the shot-tree client filter.
                        }
                    }

                    XsPrimaryButton {
                        Layout.preferredWidth: panel.tabHeight
                        Layout.fillHeight: true
                        imgSrc: "qrc:/icons/deployed_cube.svg"
                        toolTip: "Asset Tree View"
                        isActive: panel.browserMode === "asset"
                        onClicked: {
                            panel.browserMode = "asset"
                            modePref.value = "asset"
                            browserModeAttr.value = "asset"
                            assetSearch.value = treeSearch.text ///< Reload assets with the bar text.
                        }
                    }

                    Item {
                        Layout.preferredWidth: XsStyleSheet.panelPadding * 4
                        Layout.fillHeight: true
                    }

                    ProjectSelector {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 2
                    color: XsStyleSheet.panelBgColor
                }

                Bar {
                    barHeight: panel.tabHeight
                    spacing: panel.buttonSpacing

                    XsSearchBar {
                        id: treeSearch
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        placeholderText: "Search..."
                        onTextChanged: {
                            if (panel.browserMode === "asset")
                                assetSearch.value = text
                            else if (panel.browserMode === "shot")
                                panel.treeQuery = text
                        }
                    }
                }

                XsSplitView {
                    id: treeSplit
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    // Until the user drags, or a saved width is restored, the tree
                    // stays at treeRatio. SplitView otherwise keeps the implicit width.
                    property bool dragging: false
                    readonly property bool widthSaved: panel.treePaneWidth >= panel.splitMin
                    readonly property bool widthFree: widthSaved || dragging
                    readonly property real startupWidth: Math.max(1, width * panel.treeRatio)

                    handle: Rectangle {
                        implicitWidth: XsStyleSheet.panelPadding / 2
                        implicitHeight: XsStyleSheet.panelPadding / 2
                        color: XsStyleSheet.panelBgColor

                        Rectangle {
                            anchors.fill: parent
                            color: parent.SplitHandle.pressed ? XsStyleSheet.accentColor
                                 : (parent.SplitHandle.hovered ? XsStyleSheet.primaryTextColor : "transparent")
                        }

                        property bool handlePressed: SplitHandle.pressed
                        onHandlePressedChanged: {
                            treeSplit.dragging = handlePressed
                            if (!handlePressed)
                                panel.rememberTreeWidth(panel.treePaneWidth)
                        }
                    }

                    Item {
                        id: treePane
                        SplitView.fillHeight: true
                        SplitView.minimumWidth: panel.splitMin
                        SplitView.preferredWidth: treeSplit.widthSaved ? panel.treePaneWidth : treeSplit.startupWidth
                        SplitView.maximumWidth: treeSplit.widthFree ? panel.splitFreeMax : treeSplit.startupWidth
                        onWidthChanged: {
                            if (treeSplit.dragging)
                                panel.treePaneWidth = width
                        }

                        // Gradient gutter on the shelf side, same width as the pane margin
                        // before the version list.
                        Item {
                            anchors.fill: parent
                            anchors.rightMargin: panel.panelPadding

                            ShotTree {
                                anchors.fill: parent
                                visible: panel.browserMode === "shot"
                                query: panel.treeQuery
                            }

                            AssetList {
                                anchors.fill: parent
                                visible: panel.browserMode === "asset"
                            }
                        }
                    }

                    Item {
                        SplitView.fillWidth: true
                        SplitView.fillHeight: true
                        SplitView.minimumWidth: panel.shelfMin

                        Item {
                            anchors.fill: parent
                            anchors.leftMargin: panel.panelPadding

                            ShelfList {
                                anchors.fill: parent
                            }
                        }
                    }
                }
            }
        }

        Item {
            SplitView.fillWidth: true
            SplitView.fillHeight: true
            SplitView.minimumWidth: 500

            XsGradientRectangle {
                anchors.fill: parent
            }

            VersionList {
                anchors.fill: parent
                anchors.margins: 4
                visible: panel.resultView === "versions"
                resultMode: panel.resultView
                switcherHeight: panel.tabHeight
                switcherSpacing: panel.buttonSpacing * 2
                onResultChosen: function(mode) { panel.chooseResult(mode) }
                onPreviewRequested: function(row) { openMenu.previewVersion(row) }
                onOpenRequested: function(row) { openMenu.openInCurrent(row) }
                onMenuRequested: function(row, item, x, y) { openMenu.showFor(row, item, x, y) }
            }

            PlaylistTree {
                anchors.fill: parent
                anchors.margins: 4
                visible: panel.resultView === "playlist"
                resultMode: panel.resultView
                switcherHeight: panel.tabHeight
                switcherSpacing: panel.buttonSpacing * 2
                onResultChosen: function(mode) { panel.chooseResult(mode) }
                onPreviewRequested: function(row) { openMenu.previewVersion(row) }
                onOpenRequested: function(row) { openMenu.openInCurrent(row) }
                onMenuRequested: function(row, item, x, y) { openMenu.showFor(row, item, x, y) }
                onOpenPlaylistRequested: function(row) { openPlaylistMenu.openPlaylist(row) }
                onMenuPlaylistRequested: function(row, item, x, y) {
                    openPlaylistMenu.showFor(row, item, x, y)
                }
            }
        }
    }
}
