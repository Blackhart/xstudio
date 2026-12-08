
if("${STUDIO_PLUGINS}" STREQUAL "mikros")
	# Shared lib first so shotbrowser (and later plugins) can link pms::pms.
	add_subdirectory(mikros/pms)
	# The sign-in window needs Qt WebEngine, which the xSTUDIO Qt build may omit.
	find_package(Qt6 QUIET COMPONENTS WebEngineWidgets)
	if(TARGET Qt6::WebEngineWidgets)
		add_src_and_test(mikros/shotgrid)
	else()
		message(STATUS "mikros_shotgrid: Qt6 WebEngineWidgets not found, sign-in plugin skipped")
	endif()
	add_src_and_test(mikros/shotbrowser)
	add_src_and_test(mikros/media_details)
else()
	build_studio_plugins("${STUDIO_PLUGINS}")
endif()

# Uncomment the line below to build the demo plugin
# build_studio_plugins("demo")
