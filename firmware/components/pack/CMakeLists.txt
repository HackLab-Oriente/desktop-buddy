idf_component_register(
  SRCS "pack.cpp" "pack_store.cpp"
  INCLUDE_DIRS "include" "."
  REQUIRES expressions lines
  PRIV_REQUIRES bus
)

# packs/zero travels inside the app and pack_start() puts it in flash. As an
# image of the storage partition, every `idf.py flash` erased what the owner had
# written from the web.
set(zero ${CMAKE_CURRENT_LIST_DIR}/../../../packs/zero)
file(GLOB_RECURSE zero_files CONFIGURE_DEPENDS ${zero}/*)
idf_build_get_property(python PYTHON)
set(image ${CMAKE_CURRENT_BINARY_DIR}/zero_pack.bin)
add_custom_command(
  OUTPUT ${image}
  COMMAND ${python} ${CMAKE_CURRENT_SOURCE_DIR}/pack_image.py ${zero} ${image}
  DEPENDS ${zero_files} pack_image.py
  VERBATIM
)
target_add_binary_data(${COMPONENT_LIB} ${image} BINARY)
