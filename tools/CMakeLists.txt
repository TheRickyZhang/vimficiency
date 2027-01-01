# =============================================================================
# Exploration collector binary
# =============================================================================
# Collects A* explored states for dashboard visualization.
# Run with: VIMFY_SEED_MODE=fixed ./vimfy_explore
#
# Only configured when VIMF_TRACK_STATES=ON: the binary's whole job is to
# emit explored-state traces, and without tracking it trips a static_assert
# in ExplorationCollector.cpp. Gating the target here (rather than letting
# the assert fire) keeps the default `cmake --build build` clean.
if(VIMF_TRACK_STATES)
  file(GLOB VIMFY_EXPLORE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Exploration/*.cpp
  )

  file(GLOB VIMFY_EXPLORE_MODULES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Exploration/*.cppm
  )

  add_executable(vimfy_explore
    ${VIMFY_EXPLORE_SOURCES}
  )
  target_sources(vimfy_explore PRIVATE
    FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} FILES ${VIMFY_EXPLORE_MODULES}
  )
  vimfy_enable_modules(vimfy_explore)

  target_link_libraries(vimfy_explore
    PRIVATE
      test_utils
  )
endif()

# =============================================================================
# VimGolf comparison binary
# =============================================================================
# Compares the optimizer's key counts with VimGolf's best scores.
# Run with: scripts/golf-fetch.sh <dir>, then ./vimfy_golf <dir>
add_executable(vimfy_golf Golf/Golf.cpp)
vimfy_enable_modules(vimfy_golf)

target_link_libraries(vimfy_golf
  PRIVATE
    vimfy_core
    nlohmann_json::nlohmann_json
)

# =============================================================================
# Answer quality comparison binary
# =============================================================================
# Compares versions of the optimizer on a frozen set of recorded problems.
# Run with: ./vimfy_quality run <out.tsv>, then ./vimfy_quality compare <base.tsv> <new.tsv>
add_executable(vimfy_quality Quality/Quality.cpp)
vimfy_enable_modules(vimfy_quality)

target_link_libraries(vimfy_quality PRIVATE vimfy_journal_lib nlohmann_json::nlohmann_json)
