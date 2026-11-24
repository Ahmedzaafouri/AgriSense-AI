idf_component_register(SRCS "app_main.cpp"
                       REQUIRES esp-dl driver esp_timer
                       EMBED_FILES "test_images/fire.jpg" "test_images/flood.jpg"
                                   "test_images/normal.jpg" "test_images/rain.jpg")

# embed the YOLO model (farm_cls.espdl) into flash, 16-byte aligned
idf_build_get_property(component_targets __COMPONENT_TARGETS)
if ("___idf_espressif__esp-dl" IN_LIST component_targets)
    idf_component_get_property(espdl_dir espressif__esp-dl COMPONENT_DIR)
else()
    idf_component_get_property(espdl_dir esp-dl COMPONENT_DIR)
endif()
set(cmake_dir ${espdl_dir}/fbs_loader/cmake)
include(${cmake_dir}/utilities.cmake)
target_add_aligned_binary_data(${COMPONENT_LIB} "model/farm_cls.espdl" BINARY)
