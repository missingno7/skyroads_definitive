# Track editor: document model, campaign packaging and the editor view.
# Included by the root CMakeLists.txt right after SKYROADS_ENGINE_EXTRA_SOURCES.
list(APPEND SKYROADS_ENGINE_EXTRA_SOURCES
    src/editor/road_cell_semantics.cpp
    src/editor/editor_document.cpp
    src/editor/campaign_builder.cpp
    src/app/editor_view.cpp
)

# Headless inspection tool: renders the editor view of a road to a .ppm.
# (Target names in target_link_libraries resolve at generate time, so
# skyroads-engine may be defined after this fragment.)
if(SKYROADS_BUILD_TOOLS AND NOT ANDROID)
    add_executable(skyroads-editor-snapshot src/app/editor_snapshot.cpp)
    target_link_libraries(skyroads-editor-snapshot PRIVATE skyroads-engine)
    skyroads_warnings(skyroads-editor-snapshot)
endif()
