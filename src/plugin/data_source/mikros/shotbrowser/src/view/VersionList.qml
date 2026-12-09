// SPDX-License-Identifier: Apache-2.0
import QtQuick

import xStudio 1.0
import xstudio.qml.models 1.0
import mikros.shotbrowser.versions 1.0

// Which version cards to show, the server total footer, load-more bumps, and the loaded flag.
Item {
    id: versions

    property string resultMode: "versions"
    property int switcherHeight: XsStyleSheet.widgetStdHeight + 4
    property int switcherSpacing: 2

    signal resultChosen(string mode)
    signal previewRequested(var row)
    signal openRequested(var row)
    signal menuRequested(var row, var item, real x, real y)

    function versionListPlaceholder() {
        const projectId = String(selectedProject.value ?? "")
        if (!projectId || projectId === "-1")
            return "No project selected"
        if (String(browserMode.value ?? "") === "shelf" && !String(selectedShelf.value ?? ""))
            return "No filter selected"
        if (!versionsLoaded.value)
            return "Loading…"
        return "No results"
    }

    XsModuleData {
        id: attributes
        modelDataName: "mikros_shotbrowser_attributes"
    }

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
        id: statusStylesAttr
        attributeTitle: "StatusStyles"
        model: attributes
    }
    readonly property var statusStyles: statusStylesAttr.value && typeof statusStylesAttr.value === "object"
            ? statusStylesAttr.value : ({})

    CatalogValue { id: footer; title: "VersionListFooter"; source: attributes }

    XsAttributeValue {
        id: versionsLoaded
        attributeTitle: "VersionsLoaded"
        model: attributes
    }

    XsAttributeValue {
        id: loadMoreVersions
        attributeTitle: "LoadMoreVersions"
        model: attributes
    }

    XsAttributeValue {
        id: versionSearch
        attributeTitle: "VersionSearch"
        model: attributes
    }

    property int loadMoreToken: 0
    property int previewedVersionId: 0 ///< Last previewed card; orange contour stays on it.

    Connections {
        target: VersionListBridge.cards
        function onModelReset() { versions.previewedVersionId = 0 }
    }

    // Drop the highlight when the list context changes (project, mode, or shelf).
    property string previewContextKey: String(selectedProject.value ?? "")
                                       + "|" + String(browserMode.value ?? "")
                                       + "|" + String(selectedShelf.value ?? "")
    onPreviewContextKeyChanged: previewedVersionId = 0

    NameColumn {
        id: versionColumn
        anchors.fill: parent
        resultSwitcher: true
        switcherHeight: versions.switcherHeight
        switcherSpacing: versions.switcherSpacing
        resultMode: versions.resultMode
        onResultChosen: function(mode) { versions.resultChosen(mode) }
        loadedFooter: true
        customFooter: true
        footerText: footer.value
        listColor: XsStyleSheet.panelBgColor
        names: VersionListBridge.cards
        infiniteScroll: true
        onLoadMoreRequested: {
            versions.loadMoreToken += 1
            loadMoreVersions.value = String(versions.loadMoreToken)
        }
        onSearchSubmitted: function(text) {
            versionSearch.value = text
        }
        placeholder: {
            selectedProject.value
            browserMode.value
            selectedShelf.value
            versionsLoaded.value
            return versions.versionListPlaceholder()
        }
        rowDelegate: versionRow
    }

    Component {
        id: versionRow

        VersionCard {
            id: card
            statusStyles: versions.statusStyles
            chosen: card.versionId !== 0 && card.versionId === versions.previewedVersionId
            onPreviewCurrent: {
                versions.previewedVersionId = card.versionId
                versions.previewRequested(card.payload())
            }
            onOpenCurrent: versions.openRequested(card.payload())
            onMenuRequested: function(x, y) {
                versions.menuRequested(card.payload(), card, x, y)
            }
        }
    }
}
