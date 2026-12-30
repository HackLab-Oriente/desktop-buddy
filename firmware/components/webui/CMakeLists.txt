idf_component_register(
  SRCS "webui.cpp"
  INCLUDE_DIRS "include"
  EMBED_FILES www/setup.html
  PRIV_REQUIRES brain bus timers net notes reminders berry_host config home pack esp_http_server lwip voice
)

# The pages, compressed: see send_gzip(). Not setup.html, which some phones open
# in a browser of their own.
idf_build_get_property(python PYTHON)
foreach(page index.html app.js settings.html settings.js actions.html actions.js home.js memory.html memory.js zone.js clocks.js cues.js personality.html personality.js personality.css packfile.js packcheck.js face.js buddy.js unlock.js board.js terminal.js berry.js
             program.js blocks.js blockdefs.js style.css blocks.css favicon.svg clock.woff2 mono.woff2 slab.woff2
             cinzel.woff2 josefin.woff2 barlow.woff2
             blockly/blockly_compressed.js blockly/blocks_compressed.js blockly/es.js)
  get_filename_component(name ${page} NAME)
  set(source ${CMAKE_CURRENT_SOURCE_DIR}/www/${page})
  set(packed ${CMAKE_CURRENT_BINARY_DIR}/${name}.gz)
  add_custom_command(
    OUTPUT ${packed}
    COMMAND ${python} ${CMAKE_CURRENT_SOURCE_DIR}/gzip_page.py ${source} ${packed}
    DEPENDS ${source} gzip_page.py
    VERBATIM
  )
  target_add_binary_data(${COMPONENT_LIB} ${packed} BINARY)
endforeach()
