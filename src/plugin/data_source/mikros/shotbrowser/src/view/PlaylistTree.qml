// SPDX-License-Identifier: Apache-2.0
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import xStudio 1.0
import xstudio.qml.models 1.0
import mikros.shotbrowser.playlists 1.0

// Playlist names, and the versions revealed when one row is expanded.
Item {
    id: playlists

    property string resultMode: "playlist"
    property int switcherHeight: XsStyleSheet.widgetStdHeight + 4
    property int switcherSpacing: 2

    signal resultChosen(string mode)
    signal previewRequested(var row)
    signal openRequested(var row)
    signal menuRequested(var row, var item, real x, real y)
    signal openPlaylistRequested(var row)
    signal menuPlaylistRequested(var row, var item, real x, real y)

    readonly property int playlistRowHeight: XsStyleSheet.widgetStdHeight * 2
    readonly property int versionRowHeight: (XsStyleSheet.widgetStdHeight + 1) * 4

    function listPlaceholder() {
        const projectId = String(selectedProject.value ?? "")
        if (!projectId || projectId === "-1")
            return "No project selected"
        if (!playlistsLoaded.value)
            return "Loading…"
        return "No results"
    }

    function reopenOpenPlaylists() {
        playlistView.forceLayout() ///< expand() needs the rows the reset just published.
        const model = PlaylistTreeBridge.rows
        const count = model.rowCount()
        for (let playlistIndex = 0; playlistIndex < count; ++playlistIndex) {
            if (!PlaylistTreeBridge.isPlaylistOpen(playlistIndex))
                continue
            const visual = playlistView.rowAtIndex(model.index(playlistIndex, 0))
            if (visual >= 0 && !playlistView.isExpanded(visual))
                playlistView.expand(visual) ///< A kept node stays open across a name-page reset.
        }
    }

    function maybeRequestMore() {
        if (playlistView.rows <= 0)
            return
        let visual = playlistView.bottomRow ///< Last row actually inside the viewport.
        if (visual < 0)
            return
        while (visual > 0 && playlistView.depth(visual) !== 0)
            visual -= 1 ///< Versions do not count toward the last playlist names.
        const playlistIndex = playlistView.index(visual, 0).row
        const rootCount = PlaylistTreeBridge.rows.rowCount()
        if (playlistIndex >= 0 && playlistIndex >= rootCount - 15) {
            playlists.loadMoreToken += 1
            loadMorePlaylists.value = String(playlists.loadMoreToken)
        }
    }

    XsModuleData {
        id: attributes
        modelDataName: "mikros_shotbrowser_attributes"
    }

    XsAttributeValue {
        id: statusStylesAttr
        attributeTitle: "StatusStyles"
        model: attributes
    }
    readonly property var statusStyles: statusStylesAttr.value && typeof statusStylesAttr.value === "object"
            ? statusStylesAttr.value : ({})

    XsAttributeValue {
        id: selectedProject
        attributeTitle: "SelectedProject"
        model: attributes
    }

    XsAttributeValue {
        id: browserMode
        attributeTitle: "BrowserMode"
        model: attributes
    }

    XsAttributeValue {
        id: selectedShelf
        attributeTitle: "SelectedShelf"
        model: attributes
    }

    XsAttributeValue {
        id: playlistsLoaded
        attributeTitle: "PlaylistsLoaded"
        model: attributes
    }

    XsAttributeValue {
        id: loadMorePlaylists
        attributeTitle: "LoadMorePlaylists"
        model: attributes
    }

    XsAttributeValue {
        id: playlistSearch
        attributeTitle: "PlaylistSearch"
        model: attributes
    }

    CatalogValue { id: footer; title: "PlaylistTreeFooter"; source: attributes }

    property int loadMoreToken: 0
    property int previewedVersionId: 0 ///< Last previewed version card under a playlist.

    Timer {
        id: reopenAfterReset
        interval: 1
        repeat: false
        onTriggered: playlists.reopenOpenPlaylists()
    }

    Connections {
        target: PlaylistTreeBridge.rows
        function onModelReset() {
            playlists.previewedVersionId = 0
            reopenAfterReset.restart() ///< The view folds on reset; open nodes expand again.
        }
        function onRowsInserted(parent) {
            if (!parent || !parent.valid)
                return
            const playlistIndex = parent.row
            if (!PlaylistTreeBridge.isPlaylistOpen(playlistIndex))
                return
            Qt.callLater(function() {
                const visual = playlistView.rowAtIndex(PlaylistTreeBridge.rows.index(playlistIndex, 0))
                if (visual >= 0 && !playlistView.isExpanded(visual))
                    playlistView.expand(visual) ///< Versions arrived after the chevron opened an empty row.
            })
        }
    }

    property string previewContextKey: String(selectedProject.value ?? "")
                                       + "|" + String(browserMode.value ?? "")
                                       + "|" + String(selectedShelf.value ?? "")
    onPreviewContextKeyChanged: previewedVersionId = 0

    component Bar: RowLayout {
        property int barHeight: XsStyleSheet.widgetStdHeight
        spacing: 4
        Layout.fillWidth: true
        Layout.fillHeight: false
        Layout.preferredHeight: barHeight
        Layout.minimumHeight: barHeight
        Layout.maximumHeight: barHeight
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: XsStyleSheet.panelPadding

        Bar {
            barHeight: playlists.switcherHeight
            spacing: playlists.switcherSpacing

            XsPrimaryButton {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 0
                Layout.fillHeight: true
                text: "Versions"
                isActive: playlists.resultMode === "versions"
                onClicked: playlists.resultChosen("versions")
            }

            XsPrimaryButton {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 0
                Layout.fillHeight: true
                text: "Playlist"
                isActive: playlists.resultMode === "playlist"
                onClicked: playlists.resultChosen("playlist")
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 2
            color: XsStyleSheet.panelBgColor
        }

        Bar {
            barHeight: playlists.switcherHeight

            XsSearchBar {
                id: resultSearch
                Layout.fillWidth: true
                Layout.fillHeight: true
                placeholderText: "Search name or id…"

                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        playlistSearch.value = text
                        event.accepted = true
                    }
                }

                function clearSearch() {
                    text = ""
                    playlistSearch.value = "" ///< Clear also reloads without a filter.
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: XsStyleSheet.panelBgColor

            XsLabel {
                anchors.fill: parent
                visible: playlistView.rows === 0
                text: {
                    selectedProject.value
                    playlistsLoaded.value
                    return playlists.listPlaceholder()
                }
                color: XsStyleSheet.hintColor
                font.pixelSize: XsStyleSheet.fontSize * 1.2
                font.weight: Font.Medium
            }

            TreeView {
                id: playlistView
                anchors.fill: parent
                clip: true
                visible: rows > 0
                boundsBehavior: Flickable.StopAtBounds
                flickDeceleration: 100000
                maximumFlickVelocity: 800
                selectionBehavior: TableView.SelectionDisabled
                reuseItems: true
                rowSpacing: XsStyleSheet.panelPadding
                model: PlaylistTreeBridge.rows
                rowHeightProvider: function (row) {
                    return playlistView.depth(row) === 0
                            ? playlists.playlistRowHeight
                            : playlists.versionRowHeight
                }
                // Leave room for the vertical scrollbar so cards are not clipped.
                property int rightSpacing: height < contentHeight ? 12 : 0
                Behavior on rightSpacing { NumberAnimation { duration: 150 } }
                columnWidthProvider: function (column) { return Math.max(1, width - rightSpacing) }
                onRightSpacingChanged: forceLayout()

                onContentYChanged: playlists.maybeRequestMore()
                onContentHeightChanged: playlists.maybeRequestMore()
                onHeightChanged: playlists.maybeRequestMore()

                ScrollBar.vertical: XsScrollBar {
                    visible: playlistView.height < playlistView.contentHeight
                    policy: ScrollBar.AsNeeded
                }

                // Same step as the version list: one notch moves `widgetStdHeight`.
                WheelHandler {
                    onWheel: function(event) {
                        const row = XsStyleSheet.widgetStdHeight
                        const step = event.angleDelta.y !== 0
                                     ? (event.angleDelta.y / 120) * row
                                     : Math.max(-row, Math.min(row, event.pixelDelta.y))
                        const limit = Math.max(0, playlistView.contentHeight - playlistView.height)
                        playlistView.contentY = Math.max(0, Math.min(playlistView.contentY - step, limit))
                        playlists.maybeRequestMore() ///< A notch already at the end does not move contentY.
                        event.accepted = true
                    }
                }

                delegate: TreeViewDelegate {
                    id: line

                    readonly property bool versionLine: depth !== 0

                    implicitHeight: versionLine ? playlists.versionRowHeight : playlists.playlistRowHeight
                    indentation: 0
                    leftMargin: 0
                    rightMargin: 0
                    leftPadding: 0
                    rightPadding: 0
                    topPadding: 0
                    bottomPadding: 0
                    spacing: 0
                    indicator: Item { width: 0; height: 0 }
                    background: Item {}

                    contentItem: Loader {
                        width: line.width
                        height: line.height
                        sourceComponent: line.versionLine ? versionLineCard : playlistLineCard
                    }

                    Component {
                        id: playlistLineCard

                        PlaylistCard {
                            id: playlistCard
                            visible: !line.versionLine
                            width: parent.width
                            height: parent.height
                            name: String(line.model.name ?? "")
                            rowId: Number(line.model.rowId ?? 0)
                            versionCount: Number(line.model.versionCount ?? 0)
                            openNotesCount: Number(line.model.openNotesCount ?? 0)
                            departments: String(line.model.departments ?? "")
                            createdAt: String(line.model.createdAt ?? "")
                            category: String(line.model.category ?? "")
                            author: String(line.model.author ?? "")
                            expandable: !!line.model.isParent
                            expanded: line.expanded || !!line.model.open
                            onToggleRequested: {
                                const opening = !playlistCard.expanded
                                if (!opening)
                                    playlistView.collapse(line.row)
                                else if (line.isTreeNode)
                                    playlistView.expand(line.row) ///< Already loaded: the view can show the children.
                                PlaylistTreeBridge.setPlaylistOpen(line.model.name, opening)
                            }
                            onOpenRequested: playlists.openPlaylistRequested({
                                playlistId: playlistCard.rowId,
                                name: playlistCard.name
                            })
                            onMenuRequested: function(x, y) {
                                playlists.menuPlaylistRequested({
                                    playlistId: playlistCard.rowId,
                                    name: playlistCard.name
                                }, playlistCard, x, y)
                            }
                        }
                    }

                    Component {
                        id: versionLineCard

                        // The Loader resizes its root item and drops that item's width binding.
                        Item {
                            VersionCard {
                                id: versionCard
                                x: indent
                                width: parent.width - indent
                                height: parent.height
                                visible: line.versionLine
                                name: String(line.model.name ?? "")
                                rowId: Number(line.model.rowId ?? 0)
                                image: String(line.model.image ?? "")
                                author: String(line.model.author ?? "")
                                createdAt: String(line.model.createdAt ?? "")
                                frameRange: String(line.model.frameRange ?? "")
                                description: String(line.model.description ?? "")
                                step: String(line.model.step ?? "")
                                status: String(line.model.status ?? "")
                                artisticStatus: String(line.model.artisticStatus ?? "")
                                sites: String(line.model.sites ?? "")
                                openNotesCount: Number(line.model.openNotesCount ?? 0)
                                syncedToClient: !!line.model.syncedToClient
                                frames: String(line.model.frames ?? "")
                                movie: String(line.model.movie ?? "")
                                uploadedMovie: String(line.model.uploadedMovie ?? "")
                                statusStyles: playlists.statusStyles
                                indent: XsStyleSheet.widgetStdHeight / 1.2
                                chosen: versionCard.versionId !== 0
                                        && versionCard.versionId === playlists.previewedVersionId
                                onPreviewCurrent: {
                                    playlists.previewedVersionId = versionCard.versionId
                                    playlists.previewRequested(versionCard.payload())
                                }
                                onOpenCurrent: playlists.openRequested(versionCard.payload())
                                onMenuRequested: function(x, y) {
                                    playlists.menuRequested(versionCard.payload(), versionCard, x, y)
                                }
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 2
            Layout.maximumHeight: 2
            color: XsStyleSheet.panelBgColor
        }

        XsText {
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.preferredHeight: implicitHeight
            Layout.maximumHeight: implicitHeight
            text: footer.value
            color: "white"
            font.pixelSize: XsStyleSheet.fontSize * 0.8
            horizontalAlignment: Text.AlignRight
            verticalAlignment: Text.AlignVCenter
            rightPadding: XsStyleSheet.panelPadding
        }
    }
}
