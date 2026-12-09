// SPDX-License-Identifier: Apache-2.0
import QtQuick

import xStudio 1.0
import xstudio.qml.helpers 1.0
import xstudio.qml.models 1.0

// Context menus for a user shelf. Writes ExportShelf / ImportShelf for the view model.
Item {
    id: menu

    XsModuleData {
        id: attributes
        modelDataName: "mikros_shotbrowser_attributes"
    }

    XsAttributeValue {
        id: exportShelfRequest
        attributeTitle: "ExportShelf"
        model: attributes
    }

    XsAttributeValue {
        id: importShelfRequest
        attributeTitle: "ImportShelf"
        model: attributes
    }

    function localPath(fileUrl) {
        if (!fileUrl)
            return ""
        const url = (typeof fileUrl === "string") ? fileUrl : fileUrl.toString()
        if (url.startsWith("file://"))
            return decodeURIComponent(url.substring(7))
        return url
    }

    function exportShelf() {
        dialogHelpers.showFileDialog(function(fileUrl) {
            const path = localPath(fileUrl)
            if (!path)
                return
            // Clear first so a second export of the same shelf still notifies C++.
            exportShelfRequest.value = {}
            exportShelfRequest.value = { id: exportMenu.shelfId, path: path }
        }, file_functions.defaultSessionFolder(), "Export shelf", "json",
           ["JSON (*.json)"], false, false)
    }

    function importShelf() {
        dialogHelpers.showFileDialog(function(fileUrl) {
            const path = localPath(fileUrl)
            if (!path)
                return
            // Clear first so a second import of the same file still notifies C++.
            importShelfRequest.value = ""
            importShelfRequest.value = path
        }, file_functions.defaultSessionFolder(), "Import shelf", "json",
           ["JSON (*.json)"], true, false)
    }

    XsPopupMenu {
        id: exportMenu
        visible: false
        menu_model_name: "mikros_shelf_export_menu_" + exportMenu
        property string shelfId: ""
        property var panelContext: helpers.contextPanel(exportMenu)

        function showFor(shelfId, item, x, y) {
            exportMenu.shelfId = shelfId
            showMenu(item, x, y)
        }
    }

    XsMenuModelItem {
        text: "Export shelf"
        menuItemType: "button"
        menuPath: ""
        menuItemPosition: 1
        menuModelName: exportMenu.menu_model_name
        panelContext: exportMenu.panelContext
        onActivated: menu.exportShelf()
    }

    XsPopupMenu {
        id: importMenu
        visible: false
        menu_model_name: "mikros_shelf_import_menu_" + importMenu
        property var panelContext: helpers.contextPanel(importMenu)
    }

    XsMenuModelItem {
        text: "Import shelf"
        menuItemType: "button"
        menuPath: ""
        menuItemPosition: 1
        menuModelName: importMenu.menu_model_name
        panelContext: importMenu.panelContext
        onActivated: menu.importShelf()
    }

    function showExport(shelfId, item, x, y) {
        exportMenu.showFor(shelfId, item, x, y)
    }

    function showImport(item, x, y) {
        importMenu.showMenu(item, x, y)
    }
}
