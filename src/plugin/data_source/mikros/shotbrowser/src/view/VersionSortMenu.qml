// SPDX-License-Identifier: Apache-2.0
import QtQuick
import QtQuick.Controls.Basic

import xStudio 1.0
import xstudio.qml.models 1.0

// Sort button and menu for the version search bar.
Item {
    id: menu

    implicitWidth: XsStyleSheet.widgetStdHeight + 4
    implicitHeight: XsStyleSheet.widgetStdHeight + 4

    XsModuleData {
        id: attributes
        modelDataName: "mikros_shotbrowser_attributes"
    }

    XsAttributeValue {
        id: versionSort
        attributeTitle: "VersionSort"
        model: attributes
    }

    XsAttributeValue {
        id: sortFields
        attributeTitle: "VersionSortFields"
        model: attributes
    }

    function currentSort() {
        const raw = versionSort.value
        if (raw && typeof raw === "object" && raw.entity && raw.key)
            return raw
        return { entity: "version", key: "id", direction: "asc" }
    }

    function directionLabel() {
        return menu.currentSort().direction === "desc" ? "Descending" : "Ascending"
    }

    function isDefaultSort() {
        const sort = menu.currentSort()
        return sort.entity === "version" && sort.key === "id" && sort.direction === "asc"
    }

    function groups() {
        let raw = sortFields.value
        if (!raw)
            return []
        if (typeof raw === "string") {
            try {
                raw = JSON.parse(raw)
            } catch (error) {
                return []
            }
        }
        return raw.length ? raw : []
    }

    function writeSort(entity, key, direction) {
        versionSort.value = {
            entity: entity,
            key: key,
            direction: direction
        }
    }

    XsPrimaryButton {
        id: sortButton
        anchors.fill: parent
        imgSrc: "qrc:/icons/sort.svg"
        toolTip: "Sort versions"
        isActive: !menu.isDefaultSort()
        onClicked: {
            if (sortPopup.visible)
                sortPopup.visible = false
            else
                sortPopup.showMenu(sortButton, width / 2, height / 2)
        }
    }

    XsPopupMenu {
        id: sortPopup
        menu_model_name: "mikros_version_sort_menu_" + sortPopup
        visible: false
        closePolicy: sortButton.hovered
            ? Popup.CloseOnEscape
            : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    }

    XsMenuModelItem {
        id: orderGroup
        menuItemType: "radiogroup"
        text: ""
        menuPath: ""
        menuItemPosition: 1
        choices: ["Ascending", "Descending"]
        currentChoice: menu.directionLabel()
        menuModelName: sortPopup.menu_model_name
        property bool applyingChoice: false

        onCurrentChoiceChanged: {
            if (applyingChoice)
                return
            const sort = menu.currentSort()
            const direction = currentChoice === "Descending" ? "desc" : "asc"
            if (sort.direction === direction)
                return
            menu.writeSort(sort.entity, sort.key, direction)
        }
    }

    Connections {
        target: versionSort
        function onValueChanged() {
            const next = menu.directionLabel()
            if (orderGroup.currentChoice === next)
                return
            orderGroup.applyingChoice = true
            orderGroup.currentChoice = next
            orderGroup.applyingChoice = false
        }
    }

    Repeater {
        model: menu.groups()
        Item {
            id: group
            readonly property string entityName: modelData.entity
            readonly property string entityLabel: modelData.label
            readonly property int entityPosition: index + 2

            Repeater {
                model: modelData.fields
                Item {
                    readonly property string fieldKey: String(modelData)
                    XsMenuModelItem {
                        text: fieldKey
                        menuItemType: "toggle"
                        menuPath: group.entityLabel
                        menuItemPosition: index
                        menuModelName: sortPopup.menu_model_name
                        isChecked: menu.currentSort().entity === group.entityName
                                && menu.currentSort().key === fieldKey
                        onActivated: menu.writeSort(
                            group.entityName, fieldKey, menu.currentSort().direction)
                        Component.onCompleted: {
                            if (index === 0)
                                setMenuPathPosition(group.entityLabel, group.entityPosition)
                        }
                    }
                }
            }
        }
    }
}
