project(mikros_shotgrid VERSION ${XSTUDIO_GLOBAL_VERSION} LANGUAGES CXX)

find_package(Qt6 COMPONENTS Core Gui Widgets Network WebEngineWidgets REQUIRED)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)

set(SOURCES
	model/sign_in.cpp
	model/session_store.cpp
	view/login_dialog.cpp
	viewModel/sign_in.cpp
	mikros_shotgrid.cpp
)

add_library(${PROJECT_NAME} SHARED ${SOURCES})

target_include_directories(${PROJECT_NAME}
	PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(${PROJECT_NAME}
	PUBLIC
		xstudio::utility
		xstudio::global_store
		xstudio::plugin_manager
		Qt6::Core
		Qt6::Gui
		Qt6::Widgets
		Qt6::Network
		Qt6::WebEngineWidgets
	PRIVATE
		pms::pms
)

set_target_properties(${PROJECT_NAME} PROPERTIES
	LINK_DEPENDS_NO_SHARED true
	BUILD_RPATH "$ORIGIN"
	INSTALL_RPATH "$ORIGIN"
)

add_preference(
	plugin_utility_mikros_shotgrid.json
	${CMAKE_CURRENT_SOURCE_DIR}/../share/preference
	${PROJECT_NAME})

default_plugin_options(${PROJECT_NAME})
